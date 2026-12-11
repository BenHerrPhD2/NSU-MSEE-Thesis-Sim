// Offline hint builder for Experiment 2 (Whisper-style hints + offline sparse feature map).
// Runs the equal-budget baseline over PROFILE traces only (a different input / SimPoint of the same
// binary than the evaluation trace), finds the static branches the baseline mispredicts most, and for
// each one searches for a small boolean formula over up to 4 features (global-history positions
// 0..1023 or the baseline's own prediction) that beats the baseline on held-out profile samples.
// It also ranks history positions by correlation with the outcome for the offline Plan 1 variant.
//
// Usage: mkhints --budget-kb 32 [--top 64] [--samples 16000] --out hints.txt profile.bpt [...]
// Output line: pc mode k p0 p1 p2 p3 table mask nsparse s0 s1 ...   (format read by loadHints)
#include <cstdio>
#include <map>

#include "../src/predictors.h"

using namespace bp;
static constexpr int kF = kHintBaseFeature + 1;  // 1024 history bits + baseline prediction
struct Sample { std::bitset<kF> x; bool taken, base; uint8_t conf; };

template <class F> static void replay(const std::vector<std::string> &files, int budgetKB, F onCond) {
    for (auto &fn : files) {
        std::vector<BrRec> tr;
        if (!loadTrace(fn, tr)) { fprintf(stderr, "cannot read %s\n", fn.c_str()); exit(1); }
        int maxHist = budgetKB >= 64 ? 1000 : 640;
        BaselinePredictor p(fitBaseline((uint64_t)budgetKB * 8192, 0, budgetKB >= 64 ? 2 : 1, maxHist));
        for (auto &r : tr) {
            if (r.type == BR_COND) {
                BranchInfo bi;
                p.predict(r.pc, bi);
                onCond(r, bi, p.b.hist);
                p.update(r.pc, r.taken, bi);
            }
            p.updateHistory(r.pc, r.type, r.taken, r.target);
        }
    }
}

struct Formula { int mode = 0, k = 0; int pos[4] = {0, 0, 0, 0}; uint16_t table = 0, mask = 0; long gain = 0; };

static int feat(const Sample &s, int f) { return s.x[f]; }

// Greedy feature search on `tr`; evaluation of the final formula on `va` (both pre-filtered by mode).
static Formula search(const std::vector<const Sample *> &tr, const std::vector<const Sample *> &va, int mode) {
    Formula fm; fm.mode = mode;
    if (tr.size() < 200 || va.size() < 200) { fm.gain = -1; return fm; }
    std::vector<int> chosen;
    long bestAcc = 0;
    for (auto *s : tr) bestAcc += s->base == s->taken;  // start from "follow the baseline"
    for (int step = 0; step < 4; step++) {
        int bestF = -1; long bestA = -1;
        for (int f = 0; f < kF; f++) {
            if (std::find(chosen.begin(), chosen.end(), f) != chosen.end()) continue;
            long cnt[32][2] = {};
            for (auto *s : tr) {
                int c = 0;
                for (int g : chosen) c = c * 2 + feat(*s, g);
                c = c * 2 + feat(*s, f);
                cnt[c][s->taken]++;
            }
            long a = 0;
            for (int c = 0; c < (2 << step); c++) a += std::max(cnt[c][0], cnt[c][1]);
            if (a > bestA) { bestA = a; bestF = f; }
        }
        if (bestA - bestAcc < (long)(0.005 * tr.size()) + 2) break;  // needs >= 0.5% more training accuracy
        chosen.push_back(bestF); bestAcc = bestA;
    }
    fm.k = (int)chosen.size();
    if (fm.k == 0) { fm.gain = -1; return fm; }
    for (int i = 0; i < fm.k; i++) fm.pos[i] = chosen[i];
    long cnt[16][2] = {};
    auto cellOf = [&](const Sample &s) { int c = 0; for (int g : chosen) c = c * 2 + feat(s, g); return c; };
    for (auto *s : tr) cnt[cellOf(*s)][s->taken]++;
    long minCell = std::max<long>(8, (long)(0.01 * tr.size()));
    for (int c = 0; c < (1 << fm.k); c++) {
        long n = cnt[c][0] + cnt[c][1];
        if (n < minCell) continue;
        fm.mask |= 1 << c;
        if (cnt[c][1] > cnt[c][0]) fm.table |= 1 << c;
    }
    long g = 0;  // validation: misses saved versus the baseline on the samples the formula would replace
    for (auto *s : va) {
        int c = cellOf(*s);
        if (!((fm.mask >> c) & 1)) continue;
        bool p = (fm.table >> c) & 1;
        g += (p == s->taken) - (s->base == s->taken);
    }
    fm.gain = g;
    return fm;
}

int main(int argc, char **argv) {
    int budgetKB = 32, top = 64, maxSamples = 16000, sparseSlots = 8, denseBits = 16;
    std::string out; std::vector<std::string> files;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--budget-kb") budgetKB = atoi(argv[++i]);
        else if (a == "--top") top = atoi(argv[++i]);
        else if (a == "--samples") maxSamples = atoi(argv[++i]);
        else if (a == "--sparse") sparseSlots = atoi(argv[++i]);
        else if (a == "--dense") denseBits = atoi(argv[++i]);
        else if (a == "--out") out = argv[++i];
        else files.push_back(a);
    }
    if (out.empty() || files.empty()) { fprintf(stderr, "usage: mkhints --budget-kb N --out f profile.bpt...\n"); return 1; }

    // pass 1: per-PC baseline misses on the profile
    std::unordered_map<uint64_t, std::pair<uint64_t, uint64_t>> stat;  // pc -> (execs, misses)
    uint64_t totalMiss = 0;
    replay(files, budgetKB, [&](const BrRec &r, BranchInfo &bi, Hist &) {
        auto &s = stat[r.pc]; s.first++; if (bi.basePred != (bool)r.taken) { s.second++; totalMiss++; }
    });
    std::vector<std::pair<uint64_t, uint64_t>> byMiss;
    for (auto &kv : stat) if (kv.second.second >= 50) byMiss.push_back({kv.second.second, kv.first});
    std::sort(byMiss.rbegin(), byMiss.rend());
    if ((int)byMiss.size() > top) byMiss.resize(top);
    std::unordered_map<uint64_t, int> sel; std::unordered_map<uint64_t, uint64_t> stride, seen;
    uint64_t selMiss = 0;
    for (size_t i = 0; i < byMiss.size(); i++) {
        uint64_t pc = byMiss[i].second; sel[pc] = (int)i; selMiss += byMiss[i].first;
        stride[pc] = std::max<uint64_t>(1, stat[pc].first / maxSamples);
    }
    // pass 2: collect prediction-time samples for the selected PCs (uniformly strided)
    std::vector<std::vector<Sample>> smp(byMiss.size());
    replay(files, budgetKB, [&](const BrRec &r, BranchInfo &bi, Hist &h) {
        auto it = sel.find(r.pc);
        if (it == sel.end() || seen[r.pc]++ % stride[r.pc]) return;
        Sample s; for (int i = 0; i < kHintBaseFeature; i++) s.x[i] = h.get(i);
        s.x[kHintBaseFeature] = bi.basePred; s.base = bi.basePred; s.taken = r.taken; s.conf = (uint8_t)bi.tageConf;
        smp[it->second].push_back(s);
    });
    FILE *f = fopen(out.c_str(), "w");
    fprintf(f, "# mkhints budget=%dKB top=%d profile_misses=%llu selected_pc_misses=%llu files=", budgetKB, top,
            (unsigned long long)totalMiss, (unsigned long long)selMiss);
    for (auto &fn : files) fprintf(f, "%s ", fn.c_str());
    fprintf(f, "\n# pc mode k p0 p1 p2 p3 table mask nsparse sparse...  (validation_gain samples)\n");
    int nUseful = 0;
    for (size_t i = 0; i < byMiss.size(); i++) {
        auto &S = smp[i];
        std::vector<const Sample *> tr[3], va[3];  // index = mode (1 all, 2 low-confidence only)
        for (size_t j = 0; j < S.size(); j++) {
            for (int m = 1; m <= 2; m++) {
                if (m == 2 && S[j].conf != 0) continue;
                (j % 2 ? va : tr)[m].push_back(&S[j]);
            }
        }
        Formula a = search(tr[1], va[1], 1), b = search(tr[2], va[2], 2);
        Formula best = a.gain >= b.gain ? a : b;
        // keep only a formula that saves misses on held-out profile samples (>= 1% of them, >= 10 misses)
        long need = std::max<long>(10, (long)(0.01 * (best.mode == 1 ? va[1].size() : va[2].size())));
        if (best.gain < need) best = Formula{};
        else nUseful++;
        // offline sparse map: positions in [denseBits, 1024) ranked by |corr(history bit, outcome)|
        std::vector<std::pair<double, int>> cr;
        for (int p = denseBits; p < kHintBaseFeature; p++) {
            long n11 = 0, n1 = 0, nt = 0;
            for (auto *s : tr[1]) { n1 += s->x[p]; nt += s->taken; n11 += s->x[p] && s->taken; }
            double n = std::max<size_t>(1, tr[1].size()), px = n1 / n, pt = nt / n;
            double cov = n11 / n - px * pt, den = std::sqrt(px * (1 - px) * pt * (1 - pt));
            cr.push_back({den > 1e-9 ? std::fabs(cov / den) : 0.0, p});
        }
        std::sort(cr.rbegin(), cr.rend());
        fprintf(f, "%llx %d %d %d %d %d %d %u %u %d", (unsigned long long)byMiss[i].second, best.mode, best.k, best.pos[0],
                best.pos[1], best.pos[2], best.pos[3], best.table, best.mask, sparseSlots);
        for (int s = 0; s < sparseSlots && s < (int)cr.size(); s++) fprintf(f, " %d", cr[s].second);
        fprintf(f, "   # gain=%ld samples=%zu profile_misses=%llu\n", best.gain, S.size(), (unsigned long long)byMiss[i].first);
    }
    fclose(f);
    fprintf(stderr, "%s: %zu hard PCs (%.1f%% of profile misses), %d with a useful formula\n", out.c_str(), byMiss.size(),
            100.0 * selMiss / std::max<uint64_t>(1, totalMiss), nUseful);
    return 0;
}
