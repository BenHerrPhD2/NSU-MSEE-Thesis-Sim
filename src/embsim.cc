// Embedded-class branch direction simulator (trace-driven, functional).
//
//   embsim [--profile prof.bpt] [--warmup N] --cfg SPEC [--cfg SPEC ...] trace.bpt
//
// SPEC = family[:key=value...]   family = nt | btfn | bimodal | gshare | tage
//   B=<bits>      total direction-predictor budget in bits (all extras below are charged inside it)
//   loop=<n>      add an n-entry fully associative loop predictor (backward branches only)
//   loophint=1    profile-guided loop predictor: only profile-identified constant-trip-count loops are
//                 allocated, and the profiled trip count is installed on allocation (needs --profile)
//   bias=<thr>    profile-guided static hints: branches with >= 64 profile executions and bias >= thr are
//                 predicted from a per-branch hint bit and never touch the dynamic tables (needs --profile)
//   corr=1        Plan 1 corrector scaled to embedded size (admission table + 4 sparse perceptron entries)
//   theta=<n>     corrector override threshold (default 24)
//
// The trace resolves every branch immediately (no wrong path). One JSON line per SPEC.
// Storage is charged for every table, tag, counter and history register. Hint bits live in the
// instruction encoding and are reported (hinted static branches) but not charged as predictor storage.
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <unordered_map>

#include "predictors.h"  // Hist, BranchInfo, HardBranchCorrector (Plan 1), trace I/O

namespace emb {
using bp::ceilLog2;

static inline uint64_t pcIdx(uint64_t pc) { return pc >> 1; }  // RVC: 2-byte instruction granularity
static inline uint64_t mix64(uint64_t x) { x ^= x >> 31; x *= 0xBF58476D1CE4E5B9ull; x ^= x >> 29; return x; }

// Global direction history, newest bit in bit 0 of w[0]. Up to 256 bits.
struct GHist {
    uint64_t w[4] = {0, 0, 0, 0};
    void push(int b) {
        w[3] = (w[3] << 1) | (w[2] >> 63); w[2] = (w[2] << 1) | (w[1] >> 63);
        w[1] = (w[1] << 1) | (w[0] >> 63); w[0] = (w[0] << 1) | (uint64_t)(b & 1);
    }
    int bit(int i) const { return (w[i >> 6] >> (i & 63)) & 1; }
    // XOR-fold the newest `len` bits into `width` bits.
    uint32_t fold(int len, int width) const {
        if (width <= 0 || len <= 0) return 0;
        uint64_t acc = 0; int pos = 0;
        while (pos < len) {
            int take = std::min(width, len - pos);
            uint64_t chunk = 0;
            for (int i = 0; i < take; i++) chunk |= (uint64_t)bit(pos + i) << i;
            acc ^= chunk; pos += take;
        }
        return (uint32_t)(acc & ((1ull << width) - 1));
    }
};

struct Dir {
    virtual ~Dir() {}
    virtual bool predict(uint64_t pc, uint64_t tgt, int &conf) = 0;  // conf: 0 weak, 1 strong
    virtual void update(uint64_t pc, uint64_t tgt, bool taken) = 0;
    virtual void pushHist(int bit) {}
    virtual uint64_t bits() const = 0;       // persistent storage
    virtual uint64_t readBits() const = 0;   // bits read per lookup (activity proxy)
    virtual int histLen() const { return 0; }
    virtual std::string desc() const = 0;
};

struct NotTaken : Dir {
    bool predict(uint64_t, uint64_t, int &c) override { c = 0; return false; }
    void update(uint64_t, uint64_t, bool) override {}
    uint64_t bits() const override { return 0; }
    uint64_t readBits() const override { return 0; }
    std::string desc() const override { return "always-not-taken"; }
};
struct Btfn : Dir {  // backward taken, forward not taken (static target is in the trace)
    bool predict(uint64_t pc, uint64_t tgt, int &c) override { c = 0; return tgt != 0 && tgt < pc; }
    void update(uint64_t, uint64_t, bool) override {}
    uint64_t bits() const override { return 0; }
    uint64_t readBits() const override { return 0; }
    std::string desc() const override { return "BTFN"; }
};

static inline void ctr2(int8_t &c, bool t) { c = t ? std::min<int8_t>(c + 1, 3) : std::max<int8_t>(c - 1, 0); }

struct Bimodal : Dir {
    std::vector<int8_t> t; uint32_t i = 0;
    explicit Bimodal(uint64_t n) : t(std::max<uint64_t>(n, 1), 2) {}
    bool predict(uint64_t pc, uint64_t, int &c) override { i = pcIdx(pc) % t.size(); c = t[i] == 0 || t[i] == 3; return t[i] >= 2; }
    void update(uint64_t, uint64_t, bool tk) override { ctr2(t[i], tk); }
    uint64_t bits() const override { return 2 * t.size(); }
    uint64_t readBits() const override { return 2; }
    std::string desc() const override { return "bimodal " + std::to_string(t.size()); }
};

struct Gshare : Dir {
    std::vector<int8_t> t; GHist g; int h, lg; uint32_t i = 0;
    Gshare(uint64_t n, int hl) : t(std::max<uint64_t>(n, 1), 2), h(hl), lg(ceilLog2(std::max<uint64_t>(n, 2))) {}
    bool predict(uint64_t pc, uint64_t, int &c) override {
        i = (uint32_t)((pcIdx(pc) ^ g.fold(h, lg)) % t.size()); c = t[i] == 0 || t[i] == 3; return t[i] >= 2;
    }
    void update(uint64_t, uint64_t, bool tk) override { ctr2(t[i], tk); }
    void pushHist(int b) override { g.push(b); }
    uint64_t bits() const override { return 2 * t.size() + h; }
    uint64_t readBits() const override { return 2; }
    int histLen() const override { return h; }
    std::string desc() const override { return "gshare " + std::to_string(t.size()) + "x2b h" + std::to_string(h); }
};

// Small TAGE: bimodal base + T partially tagged tables, 3-bit counters, 1-bit usefulness.
struct TageLite : Dir {
    struct E { int8_t c = 0; uint16_t tag = 0; uint8_t u = 0; };
    int T, tb; std::vector<int> L, n; std::vector<std::vector<E>> tab; std::vector<int8_t> bim;
    GHist g; bp::Rng rng; int useAlt = 0; uint64_t upd = 0;
    // per-lookup state
    uint32_t idx[8], tg[8], bi = 0; int prov = -1, alt = -1; bool provP = false, altP = false, pred = false, weakNew = false;

    TageLite(uint64_t budget) {
        T = budget <= 2048 ? 2 : (budget <= 16384 ? 3 : 4);
        tb = T == 4 ? 9 : (budget <= 2048 ? 7 : 8);
        int lmax = T == 2 ? 16 : (T == 3 ? 32 : 64), lmin = 4;
        for (int i = 0; i < T; i++) L.push_back((int)std::lround(lmin * std::pow((double)lmax / lmin, T == 1 ? 0 : (double)i / (T - 1))));
        uint64_t nb = std::max<uint64_t>(16, budget / 8);  // ~25% of the budget in 2-bit base counters
        uint64_t rest = budget > 2 * nb + lmax + 4 ? budget - 2 * nb - lmax - 4 : 0;
        int eb = 3 + 1 + tb;
        uint64_t per = rest / (uint64_t)(T * eb);
        for (int i = 0; i < T; i++) n.push_back((int)std::max<uint64_t>(per, 1));
        bim.assign(nb, 2); tab.assign(T, {});
        for (int i = 0; i < T; i++) tab[i].assign(n[i], E{});
    }
    bool predict(uint64_t pc, uint64_t, int &conf) override {
        uint64_t p = pcIdx(pc);
        prov = alt = -1;
        for (int i = 0; i < T; i++) {
            int lg = ceilLog2(std::max(n[i], 2));
            idx[i] = (uint32_t)(mix64(p ^ ((uint64_t)g.fold(L[i], lg) << 20) ^ ((uint64_t)i << 40)) % (uint64_t)n[i]);
            tg[i] = (uint32_t)((p ^ (p >> tb) ^ g.fold(L[i], tb) ^ (g.fold(L[i], tb - 1) << 1)) & ((1u << tb) - 1));
        }
        for (int i = T - 1; i >= 0; i--) if (tab[i][idx[i]].tag == tg[i]) { if (prov < 0) prov = i; else { alt = i; break; } }
        bi = (uint32_t)(p % bim.size());
        bool bp_ = bim[bi] >= 2;
        if (prov >= 0) {
            E &e = tab[prov][idx[prov]];
            provP = e.c >= 0; altP = alt >= 0 ? tab[alt][idx[alt]].c >= 0 : bp_;
            weakNew = e.u == 0 && (e.c == 0 || e.c == -1);
            pred = (weakNew && useAlt >= 0) ? altP : provP;
            conf = (!weakNew && (e.c == 3 || e.c == -4)) ? 1 : 0;
        } else { provP = altP = pred = bp_; weakNew = false; conf = bim[bi] == 0 || bim[bi] == 3; }
        return pred;
    }
    void update(uint64_t, uint64_t, bool tk) override {
        upd++;
        if (prov >= 0 && weakNew && provP != altP) useAlt = (altP == tk) ? std::min(useAlt + 1, 7) : std::max(useAlt - 1, -8);
        if (pred != tk && prov < T - 1) {
            int start = prov + 1; if (start < T - 1 && (rng.next() & 1)) start++;
            bool done = false;
            for (int i = start; i < T && !done; i++) { E &e = tab[i][idx[i]]; if (!e.u) { e.tag = (uint16_t)tg[i]; e.c = tk ? 0 : -1; done = true; } }
            if (!done) for (int i = prov + 1; i < T; i++) tab[i][idx[i]].u = 0;
        }
        if (prov >= 0) {
            E &e = tab[prov][idx[prov]];
            if (weakNew) { if (alt >= 0) { E &a = tab[alt][idx[alt]]; a.c = tk ? std::min(a.c + 1, 3) : std::max(a.c - 1, -4); } else ctr2(bim[bi], tk); }
            e.c = (int8_t)(tk ? std::min(e.c + 1, 3) : std::max(e.c - 1, -4));
            if (provP != altP) e.u = provP == tk;
        } else ctr2(bim[bi], tk);
        if ((upd & ((1u << 18) - 1)) == 0) for (auto &t : tab) for (auto &e : t) e.u = 0;
    }
    void pushHist(int b) override { g.push(b); }
    uint64_t bits() const override {
        uint64_t b = 2 * bim.size() + 4 + L.back();
        for (int i = 0; i < T; i++) b += (uint64_t)n[i] * (4 + tb);
        return b;
    }
    uint64_t readBits() const override { uint64_t b = 2; for (int i = 0; i < T; i++) b += 4 + tb; return b; }
    int histLen() const override { return L.back(); }
    std::string desc() const override {
        std::string s = "tage bim" + std::to_string(bim.size());
        for (int i = 0; i < T; i++) s += " " + std::to_string(n[i]) + "@" + std::to_string(L[i]);
        return s + " tag" + std::to_string(tb);
    }
};

// Small fully associative loop predictor for backward conditional branches.
struct Loop {
    static constexpr int kTag = 12, kIter = 10, kConfMax = 3;
    struct E { bool v = false; uint16_t tag = 0, past = 0, cur = 0; uint8_t conf = 0, age = 0; };
    std::vector<E> t; int with = 0; bool hinted = false;
    const std::unordered_map<uint64_t, int> *trip = nullptr;  // loop hints: pc -> profiled trip count
    int hit = -1; bool valid = false, lp = false;
    explicit Loop(int n) : t(n) {}
    uint16_t tagOf(uint64_t pc) const { return (uint16_t)(mix64(pcIdx(pc)) & ((1u << kTag) - 1)); }
    // Loop branches are backward; "in-loop" direction = taken, exit = not taken after `past` takens.
    bool predict(uint64_t pc, uint64_t tgt) {
        hit = -1; valid = false;
        if (!(tgt && tgt < pc)) return false;
        uint16_t tg = tagOf(pc);
        for (size_t i = 0; i < t.size(); i++) if (t[i].v && t[i].tag == tg) { hit = (int)i; break; }
        if (hit < 0) return false;
        E &e = t[hit];
        valid = e.conf >= kConfMax && e.past > 0;
        lp = e.cur < e.past;  // taken while fewer than `past` takens have been seen in this visit
        return valid;
    }
    void allocate(uint64_t pc, int pastHint) {
        int v = 0;
        for (size_t i = 0; i < t.size(); i++) { if (!t[i].v) { v = (int)i; break; } if (t[i].age < t[v].age) v = (int)i; }
        if (t[v].v && t[v].age > 0) { for (auto &e : t) if (e.age) e.age--; return; }
        t[v] = E{}; t[v].v = true; t[v].tag = tagOf(pc); t[v].age = 7;
        if (pastHint > 0) { t[v].past = (uint16_t)std::min(pastHint, (1 << kIter) - 1); t[v].conf = kConfMax; }
    }
    void update(uint64_t pc, uint64_t tgt, bool tk, bool basePred, bool baseMiss) {
        if (!(tgt && tgt < pc)) return;
        if (hit >= 0) {
            E &e = t[hit];
            if (valid && lp != basePred) with = (lp == tk) ? std::min(with + 1, 7) : std::max(with - 1, -8);
            if (valid && lp != tk) { if (hinted) { e.cur = 0; e.conf = 0; e.past = 0; } else e = E{}; return; }
            if (valid && lp != basePred) e.age = 7;
            if (tk) { e.cur++; if (e.cur >= (1 << kIter) - 1) { e = E{}; } return; }
            // exit
            if (e.past == e.cur && e.past > 0) e.conf = (uint8_t)std::min<int>(e.conf + 1, kConfMax);
            else { e.past = e.cur; e.conf = 0; }
            e.cur = 0;
            return;
        }
        if (hinted) {
            auto it = trip->find(pc);
            if (it != trip->end()) allocate(pc, it->second);
        } else if (baseMiss) allocate(pc, 0);
    }
    uint64_t bits() const { return t.size() * (1 + kTag + 2 * kIter + 2 + 3) + 4; }
};

// ---------------------------------------------------------------- profile (offline hints)
struct Profile {
    std::unordered_map<uint64_t, int> biasDir;  // pc -> hinted direction (0/1)
    std::unordered_map<uint64_t, int> trip;     // pc -> constant trip count (loop hints)
    uint64_t staticCond = 0;
};
static void buildProfile(const std::vector<BrRec> &tr, double thr, Profile &P) {
    struct S { uint64_t n = 0, t = 0; uint32_t cur = 0, visits = 0, same = 0, last = 0; std::map<uint32_t, uint32_t> trips; };
    std::unordered_map<uint64_t, S> m;
    for (const BrRec &r : tr) {
        if (r.type != BR_COND) continue;
        S &s = m[r.pc]; s.n++; s.t += r.taken;
        if (r.target && r.target < r.pc) {
            if (r.taken) s.cur++;
            else { s.trips[s.cur]++; s.visits++; s.cur = 0; }
        }
    }
    P.staticCond = m.size();
    for (auto &kv : m) {
        const S &s = kv.second;
        double b = (double)std::max(s.t, s.n - s.t) / (double)s.n;
        if (thr > 0 && s.n >= 64 && b >= thr) P.biasDir[kv.first] = s.t * 2 >= s.n;
        if (s.visits >= 4) {  // constant trip count in >= 95% of visits
            auto best = std::max_element(s.trips.begin(), s.trips.end(), [](auto &a, auto &b2) { return a.second < b2.second; });
            if (best->first > 0 && best->second >= 0.95 * s.visits) P.trip[kv.first] = (int)best->first;
        }
    }
}

// ---------------------------------------------------------------- configuration
struct Spec {
    std::string fam = "bimodal", text; uint64_t B = 8192; int loop = 0; bool loopHint = false; double bias = 0; bool corr = false; int theta = 24; uint64_t flush = 0; bool retainLoop = false;
    bool retainHist = false, retainBim = false, retainTagged = false; uint64_t rbim = 0;  // E7b
};
static Spec parseSpec(const std::string &s) {
    Spec c; c.text = s;
    std::stringstream ss(s); std::string tok; bool first = true;
    while (std::getline(ss, tok, ':')) {
        if (first) { c.fam = tok; first = false; continue; }
        auto eq = tok.find('='); std::string k = tok.substr(0, eq), v = tok.substr(eq + 1);
        if (k == "B") c.B = strtoull(v.c_str(), nullptr, 10);
        else if (k == "loop") c.loop = atoi(v.c_str());
        else if (k == "loophint") c.loopHint = atoi(v.c_str()) != 0;
        else if (k == "bias") c.bias = atof(v.c_str());
        else if (k == "corr") c.corr = atoi(v.c_str()) != 0;
        else if (k == "theta") c.theta = atoi(v.c_str());
        else if (k == "flush") c.flush = strtoull(v.c_str(), nullptr, 10);
        else if (k == "retain") {  // '+'-separated subset of loop,hist,bim,tagged
            std::stringstream ss(v); std::string t;
            while (std::getline(ss, t, '+')) {
                if (t == "loop") c.retainLoop = true; else if (t == "hist") c.retainHist = true;
                else if (t == "bim") c.retainBim = true; else if (t == "tagged") c.retainTagged = true;
                else { fprintf(stderr, "bad retain %s\n", t.c_str()); exit(1); }
            }
        }
        else if (k == "rbim") c.rbim = strtoull(v.c_str(), nullptr, 10);  // E7b: retained N-entry seed bimodal
        else { fprintf(stderr, "bad spec key %s\n", k.c_str()); exit(1); }
    }
    return c;
}
static bp::HBCConfig microHbc(int theta) {
    bp::HBCConfig h;
    h.atSets = 16; h.atWays = 2; h.atTagBits = 8; h.atCtrBits = 3; h.admitMisses = 4;
    h.entries = 4; h.tagBits = 10; h.denseBits = 12; h.sparseSlots = 4; h.maxPos = 64; h.localBits = 4;
    h.weightBits = 5; h.scoutWidth = 4; h.scoutPeriod = 64; h.scoutPromote = 16; h.exploreEvery = 256;
    h.overrideTheta = theta; h.maxTageConf = 0; h.decayPeriod = 16384;
    return h;
}
// Largest base predictor of the family that fits in `avail` bits.
static std::unique_ptr<Dir> makeBase(const std::string &fam, uint64_t avail) {
    if (fam == "nt") return std::make_unique<NotTaken>();
    if (fam == "btfn") return std::make_unique<Btfn>();
    if (fam == "bimodal") return std::make_unique<Bimodal>(avail / 2);
    if (fam == "gshare") {
        uint64_t n = avail / 2; int h = ceilLog2(std::max<uint64_t>(n, 2));
        while (n > 1 && 2 * n + h > avail) n--;
        h = std::min(h, ceilLog2(std::max<uint64_t>(n, 2)));
        return std::make_unique<Gshare>(n, h);
    }
    if (fam == "tage") {
        uint64_t b = avail;
        auto t = std::make_unique<TageLite>(b);
        while (t->bits() > avail && b > 64) { b -= 16; t = std::make_unique<TageLite>(b); }
        return t;
    }
    fprintf(stderr, "unknown family %s\n", fam.c_str()); exit(1);
}

struct Result {
    uint64_t inst = 0, cond = 0, miss = 0, missBack = 0, missFwd = 0, condBack = 0, measInst = 0, measMiss = 0;
    uint64_t hintCond = 0, hintMiss = 0, loopUsed = 0, loopMiss = 0, ovr = 0, goodOvr = 0, badOvr = 0;
};

static std::string run(const Spec &sp, const std::vector<BrRec> &tr, const Profile *P, uint64_t warmup) {
    if ((sp.bias > 0 || sp.loopHint) && !P) { fprintf(stderr, "spec %s needs --profile\n", sp.text.c_str()); exit(1); }
    std::unique_ptr<Loop> loop;
    if (sp.loop > 0) { loop.reset(new Loop(sp.loop)); if (sp.loopHint) { loop->hinted = true; loop->trip = &P->trip; } }
    std::unique_ptr<bp::HardBranchCorrector> hb; bp::Hist hh;
    uint64_t extras = loop ? loop->bits() : 0;
    if (sp.corr) {
        hb.reset(new bp::HardBranchCorrector); hb->init(microHbc(sp.theta), &hh); hb->baseLongest = 0;
        extras += hb->storageBits();  // includes its own 64-bit history window (charged in full)
    }
    // E7b: separate retained seed bimodal (2*rbim bits, charged to the budget); it shadows every update
    // and re-seeds the TAGE base table on each flush.
    std::vector<int8_t> seed(sp.rbim, 2);
    extras += 2 * sp.rbim;
    if (extras > sp.B && sp.fam != "nt" && sp.fam != "btfn") { printf("{\"spec\":\"%s\",\"error\":\"extras exceed budget\"}\n", sp.text.c_str()); return ""; }
    if ((sp.retainHist || sp.retainBim || sp.retainTagged || sp.rbim) && sp.fam != "tage") { fprintf(stderr, "E7b retention needs tage\n"); exit(1); }
    std::unique_ptr<Dir> base = makeBase(sp.fam, sp.B > extras ? sp.B - extras : 0);
    uint64_t retainedBits = (sp.retainLoop && loop ? loop->bits() : 0) + 2 * sp.rbim;
    if (auto *tl = dynamic_cast<TageLite *>(base.get())) {
        if (sp.retainHist) retainedBits += tl->L.back();
        if (sp.retainBim) retainedBits += 2 * tl->bim.size();
        if (sp.retainTagged) { retainedBits += 4; for (int i = 0; i < tl->T; i++) retainedBits += (uint64_t)tl->n[i] * (4 + tl->tb); }
    }
    Result r; uint64_t nextFlush = sp.flush ? sp.flush : ~0ull, nFlush = 0;
    for (const BrRec &b : tr) {
        r.inst += b.ninst;
        if (r.inst >= nextFlush) {  // model loss of predictor state (power-gated sleep / full eviction by other task)
            std::unique_ptr<Dir> nb = makeBase(sp.fam, sp.B > extras ? sp.B - extras : 0);
            auto *o = dynamic_cast<TageLite *>(base.get()), *n = dynamic_cast<TageLite *>(nb.get());
            if (o && n) {
                if (!seed.empty()) for (size_t i = 0; i < n->bim.size(); i++) n->bim[i] = seed[i % seed.size()];
                if (sp.retainHist) n->g = o->g;
                if (sp.retainBim) n->bim = o->bim;
                if (sp.retainTagged) { n->tab = o->tab; n->useAlt = o->useAlt; }
            }
            base = std::move(nb);
            if (loop && !sp.retainLoop) { loop.reset(new Loop(sp.loop)); if (sp.loopHint) { loop->hinted = true; loop->trip = &P->trip; } }
            nextFlush += sp.flush; nFlush++;
        }
        if (b.type == BR_COND) {
            bool back = b.target && b.target < b.pc;
            int conf = 0; bool pred, hinted = false;
            auto hit = P && sp.bias > 0 ? P->biasDir.find(b.pc) : std::unordered_map<uint64_t, int>::const_iterator();
            if (P && sp.bias > 0 && hit != P->biasDir.end()) { hinted = true; pred = hit->second; }
            else pred = base->predict(b.pc, b.target, conf);
            bool basePred = pred, usedLoop = false;
            if (!hinted && loop && loop->predict(b.pc, b.target) && loop->with >= 0) { pred = loop->lp; usedLoop = true; }
            bp::BranchInfo bi;
            if (hb && !hinted) {
                bi.basePred = pred; bi.tageConf = usedLoop ? 2 : conf; bi.afterLoop = usedLoop;
                pred = hb->predict(b.pc, bi);
            }
            bool t = b.taken;
            r.cond++; r.condBack += back;
            if (pred != t) { r.miss++; (back ? r.missBack : r.missFwd)++; if (r.inst > warmup) r.measMiss++; }
            if (hinted) { r.hintCond++; r.hintMiss += pred != t; }
            if (usedLoop) { r.loopUsed++; r.loopMiss += loop->lp != t; }
            if (bi.override_) { r.ovr++; (bi.hbPred == t ? r.goodOvr : r.badOvr)++; }
            if (!hinted) {
                if (!seed.empty()) ctr2(seed[pcIdx(b.pc) % seed.size()], t);
                base->update(b.pc, b.target, t);
                if (loop) loop->update(b.pc, b.target, t, basePred, basePred != t);
                if (hb) hb->update(b.pc, t, bi);
            }
        }
        int hbit = bp::histBit(b.pc, b.type, b.taken, b.target);
        base->pushHist(hbit);
        if (hb) hh.push(hbit, b.pc);
    }
    r.measInst = r.inst > warmup ? r.inst - warmup : 0;
    std::ostringstream o;
    uint64_t total = base->bits() + extras;
    o << "{\"spec\":\"" << sp.text << "\",\"family\":\"" << sp.fam << "\",\"budget_bits\":" << sp.B << ",\"bits\":" << total
      << ",\"base_bits\":" << base->bits() << ",\"loop_bits\":" << (loop ? loop->bits() : 0) << ",\"corr_bits\":" << (hb ? hb->storageBits() : 0)
      << ",\"read_bits\":" << base->readBits() << ",\"desc\":\"" << base->desc() << "\""
      << ",\"inst\":" << r.inst << ",\"cond\":" << r.cond << ",\"cond_back\":" << r.condBack << ",\"miss\":" << r.miss
      << ",\"miss_back\":" << r.missBack << ",\"miss_fwd\":" << r.missFwd << ",\"meas_inst\":" << r.measInst << ",\"meas_miss\":" << r.measMiss
      << ",\"hint_cond\":" << r.hintCond << ",\"hint_miss\":" << r.hintMiss << ",\"loop_used\":" << r.loopUsed << ",\"loop_miss\":" << r.loopMiss
      << ",\"overrides\":" << r.ovr << ",\"good_overrides\":" << r.goodOvr << ",\"bad_overrides\":" << r.badOvr << ",\"flushes\":" << nFlush << ",\"retained_bits\":" << retainedBits;
    if (P) o << ",\"hinted_static\":" << (sp.bias > 0 ? P->biasDir.size() : 0) << ",\"loop_hints\":" << (sp.loopHint ? P->trip.size() : 0)
             << ",\"profile_static_cond\":" << P->staticCond;
    o << "}";
    return o.str();
}
// ---------------------------------------------------------------- E8: two tasks time-sharing one predictor
// Task A (measured) runs qa instructions, then task B runs qb instructions, repeat until A's trace ends
// (B wraps around). B's code is placed in a distinct address region (PC + kBOffset), as two tasks in
// separate flash regions would be. ctx selects what happens at each switch:
//   shared    - nothing; both tasks share all predictor state (pollution only)
//   saveloop  - TAGE/bimodal shared; the loop predictor is saved/restored per task (156 bits of context)
//   flushall  - all dynamic state flushed at every switch (isolation, e.g. a security barrier)
//   flushsave - base flushed at every switch, loop predictor saved/restored per task
//   flushkeep - base flushed at every switch, one loop predictor retained but shared by both tasks
struct MTSpec { Spec s; uint64_t qa = 10000, qb = 10000; std::string ctx = "shared"; };
static constexpr uint64_t kBOffset = 0x40000000ull;

static std::string runMT(const MTSpec &m, const std::vector<BrRec> &A, const std::vector<BrRec> &B,
                         const Profile *PA, const Profile *PB) {
    const Spec &sp = m.s;
    if (sp.corr || sp.loopHint || sp.flush) { fprintf(stderr, "runMT: corr/loophint/flush unsupported\n"); exit(1); }
    if (sp.bias > 0 && (!PA || !PB)) { fprintf(stderr, "runMT: bias needs both profiles\n"); exit(1); }
    bool perTaskLoop = m.ctx == "saveloop" || m.ctx == "flushsave", flushBase = m.ctx == "flushall" || m.ctx == "flushsave" || m.ctx == "flushkeep";
    bool keepShared = m.ctx == "flushkeep";
    if (!perTaskLoop && !flushBase && m.ctx != "shared") { fprintf(stderr, "bad ctx %s\n", m.ctx.c_str()); exit(1); }
    std::unique_ptr<Loop> loops[2];
    if (sp.loop > 0) { loops[0].reset(new Loop(sp.loop)); loops[1].reset(new Loop(sp.loop)); }
    uint64_t extras = loops[0] ? loops[0]->bits() : 0;
    auto avail = [&] { return sp.B > extras ? sp.B - extras : 0; };
    std::unique_ptr<Dir> base = makeBase(sp.fam, avail());
    struct St { uint64_t inst = 0, cond = 0, miss = 0, loopUsed = 0, loopMiss = 0, hintCond = 0; } st[2];
    uint64_t switches = 0, bWraps = 0; size_t ia = 0, ib = 0; int task = 0; uint64_t left = m.qa;
    while (ia < A.size()) {
        BrRec b;
        if (task == 0) b = A[ia++];
        else { b = B[ib++]; b.pc += kBOffset; if (b.target) b.target += kBOffset; if (ib == B.size()) { ib = 0; bWraps++; } }
        Loop *loop = loops[perTaskLoop ? task : 0].get();
        const Profile *P = task == 0 ? PA : PB;
        St &s = st[task];
        s.inst += b.ninst;
        if (b.type == BR_COND) {
            int conf = 0; bool pred, hinted = false;
            if (sp.bias > 0) {
                auto hit = P->biasDir.find(task == 0 ? b.pc : b.pc - kBOffset);
                if (hit != P->biasDir.end()) { hinted = true; pred = hit->second; }
            }
            if (!hinted) pred = base->predict(b.pc, b.target, conf);
            bool basePred = pred, usedLoop = false;
            if (!hinted && loop && loop->predict(b.pc, b.target) && loop->with >= 0) { pred = loop->lp; usedLoop = true; }
            bool t = b.taken;
            s.cond++; s.miss += pred != t; s.hintCond += hinted;
            if (usedLoop) { s.loopUsed++; s.loopMiss += loop->lp != t; }
            if (!hinted) { base->update(b.pc, b.target, t); if (loop) loop->update(b.pc, b.target, t, basePred, basePred != t); }
        }
        base->pushHist(bp::histBit(b.pc, b.type, b.taken, b.target));
        if (b.ninst >= left) {  // quantum expired: context switch
            task ^= 1; left = task ? m.qb : m.qa; switches++;
            if (flushBase) {
                base = makeBase(sp.fam, avail());
                if (loops[0] && !perTaskLoop && !keepShared) loops[0].reset(new Loop(sp.loop));
            }
        } else left -= b.ninst;
    }
    std::ostringstream o;
    o << "{\"spec\":\"" << sp.text << "\",\"ctx\":\"" << m.ctx << "\",\"qa\":" << m.qa << ",\"qb\":" << m.qb
      << ",\"bits\":" << base->bits() + extras << ",\"ctx_bits\":" << (perTaskLoop ? extras : 0)
      << ",\"switches\":" << switches << ",\"b_wraps\":" << bWraps;
    const char *nm[2] = {"a", "b"};
    for (int k = 0; k < 2; k++)
        o << ",\"" << nm[k] << "_inst\":" << st[k].inst << ",\"" << nm[k] << "_cond\":" << st[k].cond << ",\"" << nm[k] << "_miss\":" << st[k].miss
          << ",\"" << nm[k] << "_loop_used\":" << st[k].loopUsed << ",\"" << nm[k] << "_loop_miss\":" << st[k].loopMiss
          << ",\"" << nm[k] << "_hint_cond\":" << st[k].hintCond;
    o << "}";
    return o.str();
}
}  // namespace emb

int main(int argc, char **argv) {
    std::vector<std::string> specs, mts; std::string trace, prof, other, otherProf; uint64_t warmup = 0; double thr = 0.99;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--cfg") specs.push_back(argv[++i]);
        else if (a == "--profile") prof = argv[++i];
        else if (a == "--warmup") warmup = strtoull(argv[++i], nullptr, 10);
        else if (a == "--other") other = argv[++i];               // E8: second task's trace
        else if (a == "--other-profile") otherProf = argv[++i];
        else if (a == "--mt") mts.push_back(argv[++i]);           // E8: "QA,QB,CTX"
        else trace = a;
    }
    if (trace.empty() || specs.empty()) { fprintf(stderr, "usage: embsim [--profile p.bpt] --cfg SPEC ... trace.bpt\n"); return 1; }
    std::vector<emb::Spec> sp;
    for (auto &s : specs) { sp.push_back(emb::parseSpec(s)); if (sp.back().bias > 0) thr = sp.back().bias; }
    std::vector<BrRec> tr;
    if (!loadTrace(trace, tr)) { fprintf(stderr, "cannot load %s\n", trace.c_str()); return 1; }
    std::unique_ptr<emb::Profile> P;
    if (!prof.empty()) {
        std::vector<BrRec> pt;
        if (!loadTrace(prof, pt)) { fprintf(stderr, "cannot load %s\n", prof.c_str()); return 1; }
        P.reset(new emb::Profile); emb::buildProfile(pt, thr, *P);
    }
    if (!mts.empty()) {
        if (other.empty()) { fprintf(stderr, "--mt needs --other\n"); return 1; }
        std::vector<BrRec> trB;
        if (!loadTrace(other, trB) || trB.empty()) { fprintf(stderr, "cannot load %s\n", other.c_str()); return 1; }
        std::unique_ptr<emb::Profile> PB;
        if (!otherProf.empty()) {
            std::vector<BrRec> pt;
            if (!loadTrace(otherProf, pt)) { fprintf(stderr, "cannot load %s\n", otherProf.c_str()); return 1; }
            PB.reset(new emb::Profile); emb::buildProfile(pt, thr, *PB);
        }
        for (auto &m : mts) {
            emb::MTSpec ms; char ctx[32] = {0};
            unsigned long long qa, qb;
            if (sscanf(m.c_str(), "%llu,%llu,%31s", &qa, &qb, ctx) != 3 || !qa || !qb) { fprintf(stderr, "bad --mt %s\n", m.c_str()); return 1; }
            ms.qa = qa; ms.qb = qb; ms.ctx = ctx;
            for (auto &s : sp) { ms.s = s; printf("%s\n", emb::runMT(ms, tr, trB, P.get(), PB.get()).c_str()); }
        }
        return 0;
    }
    for (auto &s : sp) { std::string out = emb::run(s, tr, P.get(), warmup); if (!out.empty()) printf("%s\n", out.c_str()); }
    return 0;
}
