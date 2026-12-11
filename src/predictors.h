// Branch direction predictors for the Plan 1 prototype.
//
//   TageSCL       : TAGE + loop predictor + statistical corrector (a simplified, independently
//                   written "TAGE-SC-L-style" baseline; NOT the CBP-2016 reference code).
//   HardBranchCorrector : Plan 1 helper. Small admission table that finds branches the baseline
//                   keeps mispredicting, plus a few per-branch sparse perceptron entries that may
//                   override the baseline only on a qualified disagreement (TAGE provider
//                   low-confidence, helper |sum| above an override threshold, and a per-entry
//                   override-reliability counter non-negative).
//   Plan1Predictor: TageSCL followed by the corrector.
//
// Interface (mirrors the gem5 BPredUnit / ConditionalPredictor lifecycle so it can be wrapped):
//   predict(pc, info)            -> direction; fills a per-branch record (like gem5 bp_history)
//   update(pc, taken, info)      -> train committed state from the resolved outcome
//   updateHistory(pc, type, taken, target, info) -> speculative history update for every branch
// The trace-driven simulator resolves each branch immediately, so there is no wrong path;
// Hist::Checkpoint is provided so a gem5 wrapper can restore histories on a squash.
#pragma once
#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <vector>

#include "trace.h"

namespace bp {

static inline int satInc(int v, int max) { return v < max ? v + 1 : v; }
static inline int satDec(int v, int min) { return v > min ? v - 1 : v; }
static inline int ceilLog2(uint64_t n) { int l = 0; while ((1ull << l) < n) l++; return l; }

struct Rng {  // deterministic xorshift, used for allocation randomization and sparse exploration
    uint64_t s = 0x9E3779B97F4A7C15ull;
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (uint32_t)s; }
};

// ---------------------------------------------------------------- global & path history
struct Folded {
    uint32_t comp = 0; int clen = 1, olen = 1, outpoint = 0;
    void init(int original, int compressed) { olen = original; clen = std::max(1, compressed); outpoint = olen % clen; comp = 0; }
    void update(const uint8_t *h, int ptr, int mask) {
        comp = (comp << 1) ^ h[ptr & mask];
        comp ^= (uint32_t)h[(ptr + olen) & mask] << outpoint;
        comp ^= comp >> clen;
        comp &= (1u << clen) - 1;
    }
};

class Hist {
  public:
    static constexpr int kSize = 4096, kMask = kSize - 1;
    uint8_t bits[kSize] = {};  // bits[(ptr+i)&kMask] = outcome i branches ago (0 = newest)
    int ptr = 0;
    uint64_t path = 0;
    std::vector<Folded *> folds;  // registered by components that need folded views
    uint64_t pushes = 0;

    void push(int bit, uint64_t pc) {
        ptr = (ptr - 1) & kMask;
        bits[ptr] = (uint8_t)bit;
        path = (path << 1) ^ ((pc >> 2) & 1);
        for (Folded *f : folds) f->update(bits, ptr, kMask);
        pushes++;
    }
    int get(int i) const { return bits[(ptr + i) & kMask]; }

    // Checkpoint for squash recovery in an out-of-order model (unused by the trace simulator).
    struct Checkpoint { int ptr; uint64_t path; std::vector<uint32_t> comps; };
    Checkpoint save() const { Checkpoint c{ptr, path, {}}; for (auto *f : folds) c.comps.push_back(f->comp); return c; }
    void restore(const Checkpoint &c) { ptr = c.ptr; path = c.path; for (size_t i = 0; i < folds.size(); i++) folds[i]->comp = c.comps[i]; }

    // Bits charged: the circular buffer up to the longest history used, plus path and folded registers.
    uint64_t storageBits(int longest) const {
        uint64_t b = longest + 64;
        for (auto *f : folds) b += f->clen;
        return b;
    }
};

// History bit inserted for each branch: direction for conditionals, one hashed target bit otherwise.
static inline int histBit(uint64_t pc, uint8_t type, bool taken, uint64_t target) {
    if (type == BR_COND) return taken;
    return (int)(((pc >> 2) ^ (target >> 3)) & 1);
}

// ---------------------------------------------------------------- offline hints (Exp. 2)
// One hint per hard static branch, produced offline from a PROFILE run (a different input or
// SimPoint) and delivered as instruction metadata keyed by branch PC.
//   Whisper-style formula: up to 4 features (history positions 0..1023, or 1024 = the baseline's own
//   prediction) select one of 2^k cells; `table` holds the predicted direction per cell and `mask`
//   which cells were seen in the profile (unseen cells fall back to the baseline).
//   mode 0 = no formula, 1 = apply always, 2 = apply only when TAGE confidence is low.
//   `sparse` = offline-selected history positions for the Plan 1 helper (offline sparse variant).
static constexpr int kHintBaseFeature = 1024;
struct Hint {
    uint8_t mode = 0, k = 0; uint16_t pos[4] = {0, 0, 0, 0}; uint16_t table = 0, mask = 0;
    std::vector<uint16_t> sparse;
};
using HintMap = std::unordered_map<uint64_t, Hint>;
// Encoded size of one hint in the binary (not predictor storage): PC-relative branch id (16) +
// mode (2) + k (3) + 4 x 11-bit feature ids + 16-bit table + 16-bit mask.
static constexpr int kHintEncodingBits = 16 + 2 + 3 + 4 * 11 + 16 + 16;

inline bool loadHints(const std::string &path, HintMap &m) {
    FILE *f = fopen(path.c_str(), "r");
    if (!f) return false;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        if (line[0] == '#') continue;
        unsigned long long pc; unsigned mode, k, p[4], table, mask, ns; int off = 0;
        if (sscanf(line, "%llx %u %u %u %u %u %u %u %u %u%n", &pc, &mode, &k, &p[0], &p[1], &p[2], &p[3], &table, &mask, &ns, &off) != 10) continue;
        Hint h; h.mode = (uint8_t)mode; h.k = (uint8_t)k; for (int i = 0; i < 4; i++) h.pos[i] = (uint16_t)p[i];
        h.table = (uint16_t)table; h.mask = (uint16_t)mask;
        const char *q = line + off;
        for (unsigned i = 0; i < ns; i++) { int v, n2; if (sscanf(q, "%d%n", &v, &n2) != 1) break; h.sparse.push_back((uint16_t)v); q += n2; }
        m[pc] = h;
    }
    fclose(f);
    return true;
}

// ---------------------------------------------------------------- per-branch record
struct BranchInfo {
    // TAGE
    int provider = -1, alt = -1;     // tagged table index (-1 = bimodal)
    uint32_t idx[24]; uint32_t tag[24];
    uint32_t bimIdx = 0;
    bool provPred = false, altPred = false, tagePred = false, newAlloc = false, usedAlt = false;
    int provCtr = 0;
    int tageConf = 0;               // 0 = low, 1 = medium, 2 = high
    // loop
    bool loopHit = false, loopValid = false, loopPred = false; int loopWay = -1; uint32_t loopSet = 0;
    bool afterLoop = false;
    // statistical corrector
    int scSum = 0; bool scPred = false; bool scUsed = false; uint32_t scIdx[16]; int scN = 0;
    bool basePred = false;          // final TageSCL prediction
    // corrector (Plan 1)
    int hbEntry = -1; int hbSum = 0; bool hbPred = false; bool hbEligible = false;
    std::bitset<160> hbX;           // helper inputs captured at prediction time (dense|sparse|local)
    uint32_t hbScout = 0;           // scout candidate history bits captured at prediction time
    bool override_ = false;         // corrector (or hint) replaced the baseline direction
    bool hintCovered = false;       // PC has an offline hint
    bool finalPred = false;
};

// ---------------------------------------------------------------- TAGE
struct TageConfig {
    int nTables = 12;
    int bimEntries = 8192;
    std::vector<int> entries;      // per tagged table (need not be a power of two)
    std::vector<int> tagBits;
    std::vector<int> histLen;
    int ctrBits = 3, uBits = 2;
};

class Tage {
  public:
    TageConfig cfg;
    struct Entry { int8_t ctr = 0; uint16_t tag = 0; uint8_t u = 0; };
    std::vector<std::vector<Entry>> tables;
    std::vector<int8_t> bim;       // 2-bit counters, values 0..3
    std::vector<Folded> fIdx, fTag0, fTag1;
    int useAltOnNa = 0;            // 4-bit signed
    uint64_t updates = 0;
    Rng rng;
    Hist *h = nullptr;
    Hist *h2 = nullptr; int split = 1 << 30;  // tables >= split read history h2 (bias-free hybrid)
    Hist *H(int i) const { return (h2 && i >= split) ? h2 : h; }

    void init(const TageConfig &c, Hist *hist, Hist *hist2 = nullptr, int splitTable = 1 << 30) {
        cfg = c; h = hist; h2 = hist2; split = splitTable;
        tables.assign(cfg.nTables, {});
        fIdx.resize(cfg.nTables); fTag0.resize(cfg.nTables); fTag1.resize(cfg.nTables);
        for (int i = 0; i < cfg.nTables; i++) {
            tables[i].assign(cfg.entries[i], Entry{});
            int lg = ceilLog2(cfg.entries[i]);
            fIdx[i].init(cfg.histLen[i], lg);
            fTag0[i].init(cfg.histLen[i], cfg.tagBits[i]);
            fTag1[i].init(cfg.histLen[i], cfg.tagBits[i] - 1);
        }
        for (int i = 0; i < cfg.nTables; i++) { H(i)->folds.push_back(&fIdx[i]); H(i)->folds.push_back(&fTag0[i]); H(i)->folds.push_back(&fTag1[i]); }
        bim.assign(cfg.bimEntries, 2);
    }

    uint32_t index(uint64_t pc, int i) const {
        uint64_t p = pc >> 2;
        int lg = ceilLog2(cfg.entries[i]);
        uint64_t path = H(i)->path & ((1ull << std::min(cfg.histLen[i], 16)) - 1);
        uint64_t x = p ^ (p >> (lg - (i & 3))) ^ fIdx[i].comp ^ (path * 0x9E3779B1ull >> (i + 3)) ^ (path << 1);
        x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 31;
        return (uint32_t)(x % (uint64_t)cfg.entries[i]);
    }
    uint32_t tagOf(uint64_t pc, int i) const {
        uint32_t t = (uint32_t)((pc >> 2) ^ ((pc >> 2) >> cfg.tagBits[i])) ^ fTag0[i].comp ^ (fTag1[i].comp << 1);
        return t & ((1u << cfg.tagBits[i]) - 1);
    }

    void predict(uint64_t pc, BranchInfo &bi) {
        bi.provider = bi.alt = -1;
        for (int i = 0; i < cfg.nTables; i++) { bi.idx[i] = index(pc, i); bi.tag[i] = tagOf(pc, i); }
        for (int i = cfg.nTables - 1; i >= 0; i--) {
            if (tables[i][bi.idx[i]].tag == bi.tag[i]) {
                if (bi.provider < 0) bi.provider = i;
                else { bi.alt = i; break; }
            }
        }
        bi.bimIdx = (uint32_t)((pc >> 2) % (uint64_t)cfg.bimEntries);
        bool bimPred = bim[bi.bimIdx] >= 2;
        if (bi.provider >= 0) {
            Entry &e = tables[bi.provider][bi.idx[bi.provider]];
            bi.provPred = e.ctr >= 0;
            bi.provCtr = e.ctr;
            bi.altPred = bi.alt >= 0 ? tables[bi.alt][bi.idx[bi.alt]].ctr >= 0 : bimPred;
            bi.newAlloc = e.u == 0 && (e.ctr == 0 || e.ctr == -1);
            bi.usedAlt = bi.newAlloc && useAltOnNa >= 0;
            bi.tagePred = bi.usedAlt ? bi.altPred : bi.provPred;
            int s = std::abs(2 * e.ctr + 1);   // 1,3,5,7 for 3-bit counters
            bi.tageConf = bi.usedAlt ? 0 : (s >= 7 ? 2 : (s >= 5 ? 1 : 0));
        } else {
            bi.provPred = bi.altPred = bi.tagePred = bimPred;
            bi.provCtr = bim[bi.bimIdx] - 2;
            bi.newAlloc = bi.usedAlt = false;
            bi.tageConf = (bim[bi.bimIdx] == 0 || bim[bi.bimIdx] == 3) ? 1 : 0;
        }
    }

    void update(uint64_t, bool taken, BranchInfo &bi) {
        updates++;
        int ctrMax = (1 << (cfg.ctrBits - 1)) - 1, ctrMin = -(1 << (cfg.ctrBits - 1)), uMax = (1 << cfg.uBits) - 1;
        if (bi.provider >= 0 && bi.newAlloc && bi.provPred != bi.altPred)
            useAltOnNa = (bi.altPred == taken) ? satInc(useAltOnNa, 7) : satDec(useAltOnNa, -8);

        // allocation on a TAGE misprediction
        if (bi.tagePred != taken && bi.provider < cfg.nTables - 1) {
            int start = bi.provider + 1;
            if (start < cfg.nTables - 1 && (rng.next() & 1)) start++;
            bool done = false;
            for (int i = start; i < cfg.nTables; i++) {
                Entry &e = tables[i][bi.idx[i]];
                if (e.u == 0) { e.tag = (uint16_t)bi.tag[i]; e.ctr = taken ? 0 : -1; done = true; break; }
            }
            if (!done) for (int i = bi.provider + 1; i < cfg.nTables; i++) { Entry &e = tables[i][bi.idx[i]]; if (e.u) e.u--; }
        }
        // counters
        if (bi.provider >= 0) {
            Entry &e = tables[bi.provider][bi.idx[bi.provider]];
            if (bi.newAlloc) {  // also train the alternate when the provider is fresh
                if (bi.alt >= 0) { Entry &a = tables[bi.alt][bi.idx[bi.alt]]; a.ctr = taken ? satInc(a.ctr, ctrMax) : satDec(a.ctr, ctrMin); }
                else bim[bi.bimIdx] = taken ? satInc(bim[bi.bimIdx], 3) : satDec(bim[bi.bimIdx], 0);
            }
            e.ctr = taken ? satInc(e.ctr, ctrMax) : satDec(e.ctr, ctrMin);
            if (bi.provPred != bi.altPred) e.u = (bi.provPred == taken) ? satInc(e.u, uMax) : satDec(e.u, 0);
        } else {
            bim[bi.bimIdx] = taken ? satInc(bim[bi.bimIdx], 3) : satDec(bim[bi.bimIdx], 0);
        }
        // graceful usefulness aging
        if ((updates & ((1u << 19) - 1)) == 0)
            for (auto &t : tables) for (auto &e : t) e.u >>= 1;
    }

    uint64_t storageBits() const {
        uint64_t b = (uint64_t)cfg.bimEntries * 2 + 4;
        for (int i = 0; i < cfg.nTables; i++) b += (uint64_t)cfg.entries[i] * (cfg.ctrBits + cfg.uBits + cfg.tagBits[i]);
        return b;
    }
};

// ---------------------------------------------------------------- loop predictor
class LoopPred {
  public:
    static constexpr int kSets = 16, kWays = 4, kTagBits = 10, kIterBits = 10, kConfMax = 7;
    struct Entry { uint16_t tag = 0, past = 0, cur = 0; uint8_t conf = 0, age = 0; bool dir = false; };
    Entry t[kSets][kWays];
    int withLoop = -1;  // 7-bit signed chooser: is loop better than TAGE when they disagree?

    void predict(uint64_t pc, BranchInfo &bi) {
        bi.loopSet = (uint32_t)((pc >> 2) % kSets);
        uint16_t tag = (uint16_t)(((pc >> 2) / kSets) & ((1 << kTagBits) - 1));
        bi.loopHit = bi.loopValid = false; bi.loopWay = -1;
        for (int w = 0; w < kWays; w++) {
            Entry &e = t[bi.loopSet][w];
            if (e.tag == tag && e.age > 0) {
                bi.loopHit = true; bi.loopWay = w;
                bi.loopValid = e.conf == kConfMax;
                bi.loopPred = (e.cur + 1 == e.past) ? !e.dir : e.dir;
                return;
            }
        }
    }
    void update(uint64_t pc, bool taken, BranchInfo &bi, bool tageMispred) {
        if (bi.loopHit) {
            Entry &e = t[bi.loopSet][bi.loopWay];
            if (bi.loopValid) {
                if (bi.loopPred != bi.tagePred) withLoop = (bi.loopPred == taken) ? satInc(withLoop, 63) : satDec(withLoop, -64);
                if (taken != bi.loopPred) { e = Entry{}; return; }
                if (bi.loopPred != bi.tagePred) e.age = (uint8_t)satInc(e.age, 255);
            }
            e.cur = (uint16_t)((e.cur + 1) & ((1 << kIterBits) - 1));
            if (e.cur > e.past && e.past != 0) { e.conf = 0; e = Entry{}; return; }
            if (taken != e.dir) {  // loop exit
                if (e.cur == e.past) { e.conf = (uint8_t)satInc(e.conf, kConfMax); if (e.past < 3) { e = Entry{}; return; } }
                else if (e.past == 0) { e.past = e.cur; e.conf = 0; }
                else { e = Entry{}; return; }
                e.cur = 0;
            }
        } else if (tageMispred) {
            uint32_t set = (uint32_t)((pc >> 2) % kSets);
            uint16_t tag = (uint16_t)(((pc >> 2) / kSets) & ((1 << kTagBits) - 1));
            for (int w = 0; w < kWays; w++) {
                Entry &e = t[set][w];
                if (e.age == 0) { e = Entry{}; e.tag = tag; e.dir = !taken; e.age = 7; return; }
            }
            for (int w = 0; w < kWays; w++) t[set][w].age--;
        }
    }
    uint64_t storageBits() const { return (uint64_t)kSets * kWays * (kTagBits + 2 * kIterBits + 3 + 8 + 1) + 7; }
};

// ---------------------------------------------------------------- statistical corrector
class StatCorrector {
  public:
    // bias tables + global-history GEHL + local-history GEHL; 6-bit counters
    int biasEntries = 1024, gEntries = 1024, lEntries = 1024, localRegs = 256, localBits = 11;
    std::vector<int> gLen{6, 12, 21, 32}, lLen{6, 11};
    std::vector<std::vector<int8_t>> tabs;  // [bias, biasSK, g..., l...]
    std::vector<Folded> gF;
    std::vector<uint16_t> lhist;
    int theta = 18, tc = 0;
    int firstH = 0, secondH = 0;  // choosers for overriding medium / high confidence TAGE
    Hist *h = nullptr;

    void init(Hist *hist, int scale) {  // scale = 1 (32KB) or 2 (64KB)
        h = hist;
        biasEntries *= scale; gEntries *= scale; lEntries *= scale;
        tabs.clear();
        tabs.push_back(std::vector<int8_t>(biasEntries, 0));
        tabs.push_back(std::vector<int8_t>(biasEntries, 0));
        for (size_t i = 0; i < gLen.size(); i++) tabs.push_back(std::vector<int8_t>(gEntries, 0));
        for (size_t i = 0; i < lLen.size(); i++) tabs.push_back(std::vector<int8_t>(lEntries, 0));
        gF.resize(gLen.size());
        for (size_t i = 0; i < gLen.size(); i++) { gF[i].init(gLen[i], ceilLog2(gEntries)); }
        for (auto &f : gF) h->folds.push_back(&f);
        lhist.assign(localRegs, 0);
    }
    static uint32_t mix(uint64_t x) { x *= 0x9E3779B97F4A7C15ull; x ^= x >> 29; return (uint32_t)x; }

    void predict(uint64_t pc, BranchInfo &bi, bool interPred) {
        uint64_t p = pc >> 2;
        int n = 0, sum = 0;
        bi.scIdx[n++] = (uint32_t)(((p << 1) ^ interPred) % biasEntries);
        bi.scIdx[n++] = (uint32_t)(mix((p << 3) ^ (interPred << 2) ^ (bi.tageConf)) % biasEntries);
        for (size_t i = 0; i < gLen.size(); i++)
            bi.scIdx[n++] = (uint32_t)(mix(p ^ ((uint64_t)gF[i].comp << 20) ^ (i << 40) ^ ((uint64_t)interPred << 50)) % gEntries);
        uint16_t lh = lhist[p % localRegs];
        for (size_t i = 0; i < lLen.size(); i++)
            bi.scIdx[n++] = (uint32_t)(mix(p ^ ((uint64_t)(lh & ((1 << lLen[i]) - 1)) << 24) ^ (i << 44)) % lEntries);
        bi.scN = n;
        for (int i = 0; i < n; i++) sum += 2 * tabs[i][bi.scIdx[i]] + 1;
        // centered contribution of the incoming prediction, weighted by TAGE confidence
        sum += (interPred ? 1 : -1) * (8 + 8 * bi.tageConf);
        bi.scSum = sum; bi.scPred = sum >= 0;
    }
    // Decide whether SC overrides the incoming prediction.
    bool choose(BranchInfo &bi, bool interPred) {
        if (bi.scPred == interPred) return interPred;
        int a = std::abs(bi.scSum);
        if (bi.tageConf == 2) { if (a < theta || secondH < 0) return interPred; }
        else if (bi.tageConf == 1) { if (a < theta / 2 || firstH < 0) return interPred; }
        bi.scUsed = true;
        return bi.scPred;
    }
    void update(uint64_t pc, bool taken, BranchInfo &bi, bool interPred) {
        if (bi.scPred != interPred) {
            if (bi.tageConf == 2 && std::abs(bi.scSum) >= theta) secondH = (bi.scPred == taken) ? satInc(secondH, 63) : satDec(secondH, -64);
            if (bi.tageConf == 1 && std::abs(bi.scSum) >= theta / 2) firstH = (bi.scPred == taken) ? satInc(firstH, 63) : satDec(firstH, -64);
        }
        if (bi.scPred != taken || std::abs(bi.scSum) < theta) {
            for (int i = 0; i < bi.scN; i++) { int8_t &c = tabs[i][bi.scIdx[i]]; c = (int8_t)(taken ? satInc(c, 31) : satDec(c, -32)); }
            if (bi.scPred != taken) { tc++; if (tc > 31) { tc = 0; theta = std::min(theta + 1, 255); } }
            else { tc--; if (tc < -32) { tc = 0; theta = std::max(theta - 1, 4); } }
        }
        uint16_t &lh = lhist[(pc >> 2) % localRegs];
        lh = (uint16_t)(((lh << 1) | taken) & ((1 << localBits) - 1));
    }
    uint64_t storageBits() const {
        uint64_t b = 0;
        for (auto &t : tabs) b += t.size() * 6;
        b += (uint64_t)localRegs * localBits + 8 + 6 + 7 * 2;
        return b;
    }
};

// ---------------------------------------------------------------- bias-free history filter (Exp. 1)
// Gope & Lipasti-style (MICRO 2014) filter: a conditional branch is pushed into the global/path
// history only once it has been observed going BOTH ways (non-biased). A branch that has only ever
// gone one way -- including a branch not seen yet -- is left out, so the same number of history bits
// reaches further back. Optionally, direct unconditional branches (whose history bit is a constant
// per PC) are also left out. The decision is made at prediction time from the state at that moment,
// as a fetch-time speculative history update would. State per entry: 0 = unseen, 1 = always taken,
// 2 = always not-taken, 3 = non-biased; optional partial tag (a tag miss reads as unseen).
struct BiasFilterConfig {
    bool enabled = false;
    int entries = 4096;       // direct-mapped
    int tagBits = 0;
    bool filterUncond = false; // also drop direct jumps / direct calls from the history
    int resetPeriod = 0;      // if > 0, clear all states every N conditional branches (phase adaptivity)
    int splitTable = 0;       // 0: one filtered history feeds all of TAGE and the SC. k > 0: hybrid --
                              // tagged tables >= k read a second, filtered history; shorter tables,
                              // the SC and the helper keep the ordinary unfiltered history.
};

class BiasFilter {
  public:
    BiasFilterConfig c;
    std::vector<uint8_t> st; std::vector<uint16_t> tg;
    uint64_t cond = 0, filteredCond = 0, filteredOther = 0, pushed = 0, updCount = 0;
    void init(const BiasFilterConfig &cfg) { c = cfg; st.assign(c.entries, 0); tg.assign(c.entries, 0); }
    uint32_t idx(uint64_t pc) const { return (uint32_t)(((pc >> 2) ^ (pc >> 15)) % (uint64_t)c.entries); }
    uint16_t tagOf(uint64_t pc) const { return c.tagBits ? (uint16_t)(((pc >> 2) / c.entries) & ((1u << c.tagBits) - 1)) : 0; }
    bool nonBiased(uint64_t pc) const { uint32_t i = idx(pc); return st[i] == 3 && tg[i] == tagOf(pc); }
    void update(uint64_t pc, bool taken) {
        uint32_t i = idx(pc); uint16_t t = tagOf(pc);
        if (tg[i] != t) { tg[i] = t; st[i] = 0; }
        uint8_t s = st[i];
        if (s == 0) st[i] = taken ? 1 : 2;
        else if ((s == 1 && !taken) || (s == 2 && taken)) st[i] = 3;
        if (c.resetPeriod > 0 && ++updCount % (uint64_t)c.resetPeriod == 0) std::fill(st.begin(), st.end(), 0);
    }
    uint64_t storageBits() const { return c.enabled ? (uint64_t)c.entries * (2 + c.tagBits) + (c.resetPeriod ? 20 : 0) : 0; }
};

// ---------------------------------------------------------------- baseline: TAGE-SC-L-style
struct BaseConfig { TageConfig tage; int scScale = 1; BiasFilterConfig bf; };

class TageSCL {
  public:
    Hist hist; Tage tage; LoopPred loop; StatCorrector sc; BiasFilter bf;
    Hist hist2; bool hybrid = false;  // filtered history for the long tables (bias-free hybrid only)
    int longest = 0;
    bool pendingPush = true;   // bias-filter decision for the conditional branch being predicted
    TageSCL() = default;
    TageSCL(const TageSCL &) = delete;             // folded-history pointers must not be copied
    TageSCL &operator=(const TageSCL &) = delete;
    void init(const BaseConfig &c) {
        hybrid = c.bf.enabled && c.bf.splitTable > 0;
        tage.init(c.tage, &hist, hybrid ? &hist2 : nullptr, hybrid ? c.bf.splitTable : 1 << 30);
        sc.init(&hist, c.scScale); bf.init(c.bf);
        longest = *std::max_element(c.tage.histLen.begin(), c.tage.histLen.end());
    }
    bool predict(uint64_t pc, BranchInfo &bi) {
        if (bf.c.enabled) pendingPush = bf.nonBiased(pc);
        tage.predict(pc, bi);
        loop.predict(pc, bi);
        bool inter = bi.tagePred;
        bi.afterLoop = false;
        if (bi.loopValid && loop.withLoop >= 0) { inter = bi.loopPred; bi.afterLoop = true; }
        sc.predict(pc, bi, inter);
        bi.basePred = bi.afterLoop ? inter : sc.choose(bi, inter);
        return bi.basePred;
    }
    void update(uint64_t pc, bool taken, BranchInfo &bi) {
        bool inter = bi.afterLoop ? bi.loopPred : bi.tagePred;
        sc.update(pc, taken, bi, inter);
        loop.update(pc, taken, bi, bi.tagePred != taken);
        tage.update(pc, taken, bi);
        if (bf.c.enabled) bf.update(pc, taken);
    }
    void updateHistory(uint64_t pc, uint8_t type, bool taken, uint64_t target) {
        const int bit = histBit(pc, type, taken, target);
        if (bf.c.enabled) {
            if (hybrid) hist.push(bit, pc);  // unfiltered stream for short tables / SC / helper
            Hist &fh = hybrid ? hist2 : hist;
            bool keep = true;
            if (type == BR_COND) { bf.cond++; if (!pendingPush) { bf.filteredCond++; keep = false; } pendingPush = true; }
            else if (bf.c.filterUncond && (type == BR_JUMP || type == BR_CALL)) { bf.filteredOther++; keep = false; }
            if (keep) { bf.pushed++; fh.push(bit, pc); }
            return;
        }
        hist.push(bit, pc);
    }
    // In the hybrid, the unfiltered buffer only needs the longest unfiltered table's length (plus SC's 32).
    uint64_t histBits() const {
        if (!hybrid) return hist.storageBits(longest);
        int shortLongest = std::max(32, tage.cfg.histLen[std::max(0, bf.c.splitTable - 1)]);
        return hist.storageBits(shortLongest) + hist2.storageBits(longest);
    }
    uint64_t storageBits() const { return tage.storageBits() + loop.storageBits() + sc.storageBits() + histBits() + bf.storageBits(); }
};

// ---------------------------------------------------------------- Plan 1 corrector
struct HBCConfig {
    int atSets = 64, atWays = 4, atTagBits = 12, atCtrBits = 4;
    int admitMisses = 6;            // baseline misses (since last decay) needed for admission
    int entries = 32;               // helper entries (fully associative)
    int tagBits = 14;
    int denseBits = 24;             // most recent global history bits, all weighted
    int sparseSlots = 12;           // sparse positions selected online from [denseBits, maxPos)
    int maxPos = 1024;
    int localBits = 12;
    int weightBits = 6;
    int exploreEvery = 512;         // executions between random sparse-slot re-selections
    int scoutWidth = 8;             // candidate history positions evaluated in parallel per entry
    int scoutPeriod = 64;           // executions per scout window
    int scoutPromote = 20;          // |agreement count| in a window needed to promote a candidate
    int relPenalty = 2;             // reliability: +1 on a correct disagreement, -relPenalty on a wrong one
    int overrideTheta = 40;         // |sum| needed to override
    int maxTageConf = 0;            // override only if TAGE conf <= this (0 = low only); 2 = ungated
    bool useReliability = true;     // require per-entry override reliability counter >= 0
    int decayPeriod = 65536;        // conditional branches between AT / usefulness decay
};

class HardBranchCorrector {
  public:
    HBCConfig c;
    int baseLongest = 0;            // longest baseline history (shared buffer; only the excess is charged)
    struct AtEntry { uint16_t tag = 0; uint8_t ctr = 0; bool valid = false; };
    struct HEntry {
        bool valid = false; uint32_t tag = 0;
        int bias = 0; std::vector<int8_t> dense, sparseW, localW; std::vector<uint16_t> sparsePos;
        int8_t wBase = 0;           // weight on the baseline's own prediction
        uint16_t lhist = 0; int rel = 0; int useful = 0; uint32_t execs = 0;
        uint16_t scoutBase = 0; std::vector<int8_t> scout;  // correlation scout over candidate positions
        bool fixed = false;         // sparse positions loaded from an offline hint (no online scouting)
    };
    std::vector<AtEntry> at;
    std::vector<HEntry> he;
    Hist *h = nullptr;
    const HintMap *offline = nullptr;  // offline sparse variant: admit only hinted PCs, use hinted positions
    Rng rng;
    int thetaTrain = 0, wMax = 31, wMin = -32;
    uint64_t condCount = 0;
    // statistics
    uint64_t atLookups = 0, helperLookups = 0, helperHits = 0, helperTrains = 0, admissions = 0,
             evictions = 0, disagreements = 0, eligible = 0, overrides = 0, goodOverrides = 0, badOverrides = 0,
             reselections = 0;

    void init(const HBCConfig &cfg, Hist *hist) {
        c = cfg; h = hist;
        if (c.denseBits + c.sparseSlots + c.localBits > 160 || c.scoutWidth > 32 || c.localBits > 16 || c.maxPos > Hist::kSize - 64) {
            fprintf(stderr, "HBCConfig out of range\n"); abort();
        }
        at.assign(c.atSets * c.atWays, AtEntry{});
        he.assign(c.entries, HEntry{});
        for (auto &e : he) resetEntry(e, 0);
        int n = 2 + c.denseBits + c.sparseSlots + c.localBits;
        thetaTrain = (int)(1.93 * n + 14);
        wMax = (1 << (c.weightBits - 1)) - 1; wMin = -(1 << (c.weightBits - 1));
    }
    void resetEntry(HEntry &e, uint32_t tag) {
        e.valid = tag != 0; e.tag = tag; e.fixed = false; e.bias = 0; e.wBase = 0; e.lhist = 0; e.rel = 0; e.useful = 4; e.execs = 0;
        e.dense.assign(c.denseBits, 0); e.sparseW.assign(c.sparseSlots, 0); e.localW.assign(c.localBits, 0);
        e.sparsePos.resize(c.sparseSlots);
        e.scoutBase = (uint16_t)c.denseBits; e.scout.assign(c.scoutWidth, 0);
        for (int i = 0; i < c.sparseSlots; i++)  // spread initial positions geometrically
            e.sparsePos[i] = (uint16_t)(c.denseBits + (int)((c.maxPos - c.denseBits - 1) * std::pow((i + 1.0) / c.sparseSlots, 2.0)));
    }
    uint32_t htag(uint64_t pc) const { uint32_t t = (uint32_t)(((pc >> 2) ^ (pc >> 17)) & ((1u << c.tagBits) - 1)); return t ? t : 1; }

    // Captures the helper's input bits so training uses prediction-time features even when the
    // global history has advanced (as it does between lookup and commit in an out-of-order core).
    void capture(const HEntry &e, BranchInfo &bi) const {
        int k = 0;
        for (int i = 0; i < c.denseBits; i++) bi.hbX[k++] = h->get(i);
        for (int i = 0; i < c.sparseSlots; i++) bi.hbX[k++] = h->get(e.sparsePos[i]);
        for (int i = 0; i < c.localBits; i++) bi.hbX[k++] = (e.lhist >> i) & 1;
        bi.hbScout = 0;
        for (int j = 0; j < c.scoutWidth; j++) bi.hbScout |= (uint32_t)h->get(e.scoutBase + j) << j;
    }
    int sumOf(const HEntry &e, const BranchInfo &bi) const {
        int s = e.bias + (bi.basePred ? e.wBase : -e.wBase), k = 0;
        for (int i = 0; i < c.denseBits; i++, k++) s += bi.hbX[k] ? e.dense[i] : -e.dense[i];
        for (int i = 0; i < c.sparseSlots; i++, k++) s += bi.hbX[k] ? e.sparseW[i] : -e.sparseW[i];
        for (int i = 0; i < c.localBits; i++, k++) s += bi.hbX[k] ? e.localW[i] : -e.localW[i];
        return s;
    }

    bool predict(uint64_t pc, BranchInfo &bi) {
        bi.finalPred = bi.basePred; bi.override_ = false; bi.hbEntry = -1; bi.hbEligible = false;
        helperLookups++;
        uint32_t t = htag(pc);
        for (int i = 0; i < c.entries; i++) if (he[i].valid && he[i].tag == t) { bi.hbEntry = i; break; }
        if (bi.hbEntry < 0) return bi.finalPred;
        helperHits++;
        HEntry &e = he[bi.hbEntry];
        capture(e, bi);
        bi.hbSum = sumOf(e, bi);
        bi.hbPred = bi.hbSum >= 0;
        if (bi.hbPred != bi.basePred) {
            disagreements++;
            bool gate = bi.tageConf <= c.maxTageConf && !bi.afterLoop && std::abs(bi.hbSum) >= c.overrideTheta &&
                        (!c.useReliability || e.rel >= 0);
            if (gate) { bi.hbEligible = true; eligible++; bi.override_ = true; bi.finalPred = bi.hbPred; overrides++; }
        }
        return bi.finalPred;
    }

    void update(uint64_t pc, bool taken, BranchInfo &bi) {
        condCount++;
        bool baseMiss = bi.basePred != taken;
        // ---- admission table: count baseline misses per branch
        atLookups++;
        uint32_t set = (uint32_t)((pc >> 2) % c.atSets);
        uint16_t tag = (uint16_t)(((pc >> 2) / c.atSets ^ (pc >> 20)) & ((1u << c.atTagBits) - 1));
        AtEntry *hit = nullptr;
        for (int w = 0; w < c.atWays; w++) { AtEntry &a = at[set * c.atWays + w]; if (a.valid && a.tag == tag) hit = &a; }
        if (baseMiss) {
            if (!hit) {  // allocate over the way with the fewest recorded misses
                AtEntry *v = &at[set * c.atWays];
                for (int w = 0; w < c.atWays; w++) { AtEntry &a = at[set * c.atWays + w]; if (!a.valid || a.ctr < v->ctr) v = &a; if (!a.valid) break; }
                *v = AtEntry{tag, 0, true}; hit = v;
            }
            hit->ctr = (uint8_t)satInc(hit->ctr, (1 << c.atCtrBits) - 1);
            if (hit->ctr >= c.admitMisses && bi.hbEntry < 0 && (!offline || offline->count(pc))) { admit(pc); hit->ctr = 0; }
        }
        // ---- helper training
        if (bi.hbEntry >= 0) {
            HEntry &e = he[bi.hbEntry];
            if (bi.override_) {
                if (bi.hbPred == taken) goodOverrides++; else badOverrides++;
            }
            if (bi.hbPred != bi.basePred) {  // reliability of a disagreement, whether or not it was used
                e.rel = (bi.hbPred == taken) ? std::min(e.rel + 1, 7) : std::max(e.rel - c.relPenalty, -8);
                e.useful = (bi.hbPred == taken) ? satInc(e.useful, 15) : satDec(e.useful, 0);
            }
            if (bi.hbPred != taken || std::abs(bi.hbSum) < thetaTrain) {
                helperTrains++;
                int d = taken ? 1 : -1;
                auto tr = [&](int8_t &w, int x) { int v = w + d * x; w = (int8_t)std::max(wMin, std::min(wMax, v)); };
                e.bias = std::max(wMin, std::min(wMax, e.bias + d));
                tr(e.wBase, bi.basePred ? 1 : -1);
                int k = 0;
                for (int i = 0; i < c.denseBits; i++, k++) tr(e.dense[i], bi.hbX[k] ? 1 : -1);
                for (int i = 0; i < c.sparseSlots; i++, k++) tr(e.sparseW[i], bi.hbX[k] ? 1 : -1);
                for (int i = 0; i < c.localBits; i++, k++) tr(e.localW[i], bi.hbX[k] ? 1 : -1);
            }
            e.lhist = (uint16_t)(((e.lhist << 1) | taken) & ((1u << c.localBits) - 1));
            for (int j = 0; j < c.scoutWidth; j++) {
                int8_t &s = e.scout[j];
                s = (int8_t)(((int)((bi.hbScout >> j) & 1) == (int)taken) ? std::min(s + 1, 31) : std::max(s - 1, -32));
            }
            ++e.execs;
            if (!e.fixed && e.execs % c.scoutPeriod == 0) scoutStep(e);
            if (!e.fixed && e.execs % c.exploreEvery == 0) reselect(e);
        }
        // ---- periodic decay (keeps the admission table and helper usefulness phase-adaptive)
        if (condCount % c.decayPeriod == 0) {
            for (auto &a : at) a.ctr >>= 1;
            for (auto &e : he) if (e.valid) e.useful = satDec(e.useful, 0);
        }
    }

    void admit(uint64_t pc) {
        int v = 0;
        for (int i = 0; i < c.entries; i++) {
            if (!he[i].valid) { v = i; break; }
            if (he[i].useful < he[v].useful) v = i;
        }
        if (he[v].valid && he[v].useful > 0) { he[v].useful--; return; }  // protect useful entries
        if (he[v].valid) evictions++;
        admissions++;
        resetEntry(he[v], htag(pc));
        if (offline) {
            auto it = offline->find(pc);
            if (it != offline->end() && (int)it->second.sparse.size() == c.sparseSlots) {
                for (int i = 0; i < c.sparseSlots; i++) he[v].sparsePos[i] = it->second.sparse[i];
                he[v].fixed = true;
            }
        }
    }

    // Correlation scout: promote a strongly (anti-)correlated candidate position into the weakest
    // sparse slot, then move the scout window to the next block of positions.
    void scoutStep(HEntry &e) {
        int best = 0;
        for (int j = 1; j < c.scoutWidth; j++) if (std::abs(e.scout[j]) > std::abs(e.scout[best])) best = j;
        uint16_t p = (uint16_t)(e.scoutBase + best);
        if (std::abs(e.scout[best]) >= c.scoutPromote &&
            std::find(e.sparsePos.begin(), e.sparsePos.end(), p) == e.sparsePos.end()) {
            int weakest = 0;
            for (int i = 1; i < c.sparseSlots; i++) if (std::abs(e.sparseW[i]) < std::abs(e.sparseW[weakest])) weakest = i;
            if (std::abs(e.sparseW[weakest]) < 16) { e.sparsePos[weakest] = p; e.sparseW[weakest] = 0; reselections++; }
        }
        e.scoutBase = (uint16_t)(e.scoutBase + c.scoutWidth);
        if (e.scoutBase + c.scoutWidth > c.maxPos) e.scoutBase = (uint16_t)c.denseBits;
        std::fill(e.scout.begin(), e.scout.end(), 0);
    }

    // Sparse feature selection: replace the weakest sparse slot with an unused random position.
    void reselect(HEntry &e) {
        int weakest = 0;
        for (int i = 1; i < c.sparseSlots; i++) if (std::abs(e.sparseW[i]) < std::abs(e.sparseW[weakest])) weakest = i;
        if (std::abs(e.sparseW[weakest]) >= 6) return;
        for (int tries = 0; tries < 8; tries++) {
            uint16_t p = (uint16_t)(c.denseBits + rng.next() % (c.maxPos - c.denseBits));
            if (std::find(e.sparsePos.begin(), e.sparsePos.end(), p) == e.sparsePos.end()) {
                e.sparsePos[weakest] = p; e.sparseW[weakest] = 0; reselections++; return;
            }
        }
    }

    // Bits charged for every persistent structure of the corrector.
    uint64_t storageBits() const {
        uint64_t atBits = (uint64_t)c.atSets * c.atWays * (1 + c.atTagBits + c.atCtrBits);
        int posBits = ceilLog2(c.maxPos);
        uint64_t perEntry = 1 + c.tagBits + 2 * c.weightBits /*bias, wBase*/ + (uint64_t)c.denseBits * c.weightBits +
                            (uint64_t)c.sparseSlots * (c.weightBits + posBits) + (uint64_t)c.localBits * (c.weightBits + 1) +
                            4 /*rel*/ + 4 /*useful*/ + ceilLog2(c.exploreEvery) /*execs*/ +
                            posBits + (uint64_t)c.scoutWidth * 6 /*scout*/;
        uint64_t extraHist = std::max(0, c.maxPos - baseLongest);  // history bits beyond what the baseline keeps
        return atBits + perEntry * c.entries + extraHist + 32 /*decay counter, LFSR*/;
    }
    uint64_t atBits() const { return (uint64_t)c.atSets * c.atWays * (1 + c.atTagBits + c.atCtrBits); }
};

// ---------------------------------------------------------------- composite predictors
class DirectionPredictor {
  public:
    virtual ~DirectionPredictor() {}
    virtual bool predict(uint64_t pc, BranchInfo &bi) = 0;
    virtual void update(uint64_t pc, bool taken, BranchInfo &bi) = 0;
    virtual void updateHistory(uint64_t pc, uint8_t type, bool taken, uint64_t target) = 0;
    virtual uint64_t storageBits() const = 0;
    virtual HardBranchCorrector *corrector() { return nullptr; }
    virtual const HintMap *hints() const { return nullptr; }
    virtual TageSCL *base() = 0;
};

class BaselinePredictor : public DirectionPredictor {
  public:
    TageSCL b;
    explicit BaselinePredictor(const BaseConfig &c) { b.init(c); }
    bool predict(uint64_t pc, BranchInfo &bi) override { bi.finalPred = b.predict(pc, bi); return bi.finalPred; }
    void update(uint64_t pc, bool taken, BranchInfo &bi) override { b.update(pc, taken, bi); }
    void updateHistory(uint64_t pc, uint8_t type, bool taken, uint64_t target) override { b.updateHistory(pc, type, taken, target); }
    uint64_t storageBits() const override { return b.storageBits(); }
    TageSCL *base() override { return &b; }
};

class Plan1Predictor : public DirectionPredictor {
  public:
    TageSCL b; HardBranchCorrector hbc; HintMap hm;
    Plan1Predictor(const BaseConfig &c, const HBCConfig &hc) { b.init(c); hbc.init(hc, &b.hist); hbc.baseLongest = b.longest; }
    // Offline sparse variant: only hinted PCs are admitted and their sparse positions come from the hint.
    void setOffline(HintMap m) { hm = std::move(m); hbc.offline = &hm; }
    static constexpr int kOfflinePcBits = 16;  // charged per hinted PC: on-chip admission whitelist entry
    const HintMap *hints() const override { return hbc.offline ? &hm : nullptr; }
    bool predict(uint64_t pc, BranchInfo &bi) override { b.predict(pc, bi); return hbc.predict(pc, bi); }
    void update(uint64_t pc, bool taken, BranchInfo &bi) override { b.update(pc, taken, bi); hbc.update(pc, taken, bi); }
    void updateHistory(uint64_t pc, uint8_t type, bool taken, uint64_t target) override { b.updateHistory(pc, type, taken, target); }
    uint64_t storageBits() const override {
        // the shared global history is charged once, at the longer of the two lengths
        return b.storageBits() + hbc.storageBits() + (hbc.offline ? hm.size() * kOfflinePcBits : 0);
    }
    HardBranchCorrector *corrector() override { return &hbc; }
    TageSCL *base() override { return &b; }
};

// Baseline + offline Whisper-style hints. The hint is evaluated on the global history at prediction
// time; it replaces the baseline direction only for hinted PCs, under the hint's mode, and only for
// cells seen in the profile. The baseline is always trained normally.
class HintedPredictor : public DirectionPredictor {
  public:
    TageSCL b; HintMap hm; uint64_t applied = 0;
    HintedPredictor(const BaseConfig &c, HintMap m) : hm(std::move(m)) { b.init(c); }
    bool predict(uint64_t pc, BranchInfo &bi) override {
        bi.finalPred = b.predict(pc, bi);
        auto it = hm.find(pc);
        if (it == hm.end()) return bi.finalPred;
        bi.hintCovered = true;
        const Hint &h = it->second;
        if (h.mode == 0 || (h.mode == 2 && bi.tageConf != 0)) return bi.finalPred;
        int cell = 0;
        for (int i = 0; i < h.k; i++) cell = cell * 2 + (h.pos[i] == kHintBaseFeature ? (int)bi.basePred : b.hist.get(h.pos[i]));
        if (!((h.mask >> cell) & 1)) return bi.finalPred;
        applied++;
        bool p = (h.table >> cell) & 1;
        if (p != bi.basePred) { bi.override_ = true; bi.hbPred = p; }
        bi.finalPred = p;
        return p;
    }
    void update(uint64_t pc, bool taken, BranchInfo &bi) override { b.update(pc, taken, bi); }
    void updateHistory(uint64_t pc, uint8_t type, bool taken, uint64_t target) override { b.updateHistory(pc, type, taken, target); }
    // Charged conservatively as if every active hint sat in an on-chip hint buffer (kHintEncodingBits
    // each), plus history bits beyond the baseline's longest length (hint positions reach 1023).
    static uint64_t activeHints(const HintMap &m) { uint64_t n = 0; for (auto &kv : m) n += kv.second.mode != 0; return n; }
    static uint64_t extraBits(int longest, const HintMap &m) {  // nothing is charged when no hint is active
        uint64_t n = activeHints(m);
        return n ? (uint64_t)std::max(0, kHintBaseFeature - longest) + n * kHintEncodingBits : 0;
    }
    uint64_t storageBits() const override { return b.storageBits() + extraBits(b.longest, hm); }
    const HintMap *hints() const override { return &hm; }
    TageSCL *base() override { return &b; }
};

// ---------------------------------------------------------------- budget-driven configuration
// Builds a TAGE-SC-L-style config whose tagged-table entries are scaled so that the TOTAL storage
// (baseline + optional extra bits for a helper) is as close as possible to, but not above, budgetBits.
inline TageConfig makeTage(double scale, int maxHist) {
    TageConfig t;
    t.nTables = 12;
    const int baseEntries[12] = {1024, 1024, 2048, 2048, 2048, 2048, 2048, 2048, 1024, 1024, 1024, 1024};
    const int tags[12] = {8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    for (int i = 0; i < 12; i++) {
        t.entries.push_back(std::max(64, (int)(baseEntries[i] * scale)));
        t.tagBits.push_back(tags[i]);
        double minH = 4.0, r = std::pow(maxHist / minH, 1.0 / 11);
        t.histLen.push_back((int)(minH * std::pow(r, i) + 0.5));
    }
    t.bimEntries = std::max(1024, (int)(8192 * std::min(2.0, std::max(0.5, scale))));
    return t;
}

inline BaseConfig fitBaseline(uint64_t budgetBits, uint64_t reservedBits, int scScale, int maxHist,
                              const BiasFilterConfig &bf = BiasFilterConfig{}) {
    double lo = 0.05, hi = 8.0;
    BaseConfig best;
    for (int it = 0; it < 60; it++) {
        double mid = 0.5 * (lo + hi);
        BaseConfig c; c.tage = makeTage(mid, maxHist); c.scScale = scScale; c.bf = bf;
        TageSCL tmp; tmp.init(c);
        if (tmp.storageBits() + reservedBits <= budgetBits) { lo = mid; best = c; } else hi = mid;
    }
    return best;
}

}  // namespace bp
