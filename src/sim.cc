// Trace-driven functional simulator for the Plan 1 prototype.
// Usage:
//   bpsim --config base|plan1|plan1_ungated|plan1_norel|plan1_stock --budget-kb 32
//         [--window 100000] [--set key=value ...] [--warmup N] seg1.bpt[:maxInst] [seg2.bpt[:maxInst] ...]
// Multiple segments are simulated back-to-back WITHOUT resetting predictor state (phase-change runs).
// Prints one JSON object with storage accounting, per-segment and total statistics, and windowed misses.
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <sstream>

#include "predictors.h"

using namespace bp;

struct SegStats {
    std::string name;
    uint64_t inst = 0, cond = 0, miss = 0, baseMiss = 0, measInst = 0, measMiss = 0;
    uint64_t ovr = 0, goodOvr = 0, badOvr = 0;
};

static void setParam(HBCConfig &c, const std::string &kv) {
    auto eq = kv.find('=');
    std::string k = kv.substr(0, eq); int v = atoi(kv.c_str() + eq + 1);
    std::map<std::string, int *> m = {
        {"atSets", &c.atSets}, {"atWays", &c.atWays}, {"admitMisses", &c.admitMisses}, {"entries", &c.entries},
        {"denseBits", &c.denseBits}, {"sparseSlots", &c.sparseSlots}, {"maxPos", &c.maxPos}, {"localBits", &c.localBits},
        {"exploreEvery", &c.exploreEvery}, {"overrideTheta", &c.overrideTheta}, {"maxTageConf", &c.maxTageConf},
        {"decayPeriod", &c.decayPeriod}, {"scoutWidth", &c.scoutWidth}, {"scoutPeriod", &c.scoutPeriod},
        {"scoutPromote", &c.scoutPromote}, {"relPenalty", &c.relPenalty}, {"atCtrBits", &c.atCtrBits}, {"weightBits", &c.weightBits}};
    if (k == "useReliability") { c.useReliability = v != 0; return; }
    if (!m.count(k)) { fprintf(stderr, "unknown param %s\n", k.c_str()); exit(1); }
    *m[k] = v;
}

int main(int argc, char **argv) {
    std::string config = "base";
    int budgetKB = 32, window = 100000;
    uint64_t warmup = 5000000;  // instructions excluded from the steady-state MPKI of each segment
    HBCConfig hc;
    std::vector<std::pair<std::string, uint64_t>> segs;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--config") config = argv[++i];
        else if (a == "--budget-kb") budgetKB = atoi(argv[++i]);
        else if (a == "--window") window = atoi(argv[++i]);
        else if (a == "--warmup") warmup = strtoull(argv[++i], nullptr, 10);
        else if (a == "--set") setParam(hc, argv[++i]);
        else {
            auto c = a.rfind(':');
            if (c != std::string::npos && c > 0 && a.find(".bpt", c) == std::string::npos)
                segs.push_back({a.substr(0, c), strtoull(a.c_str() + c + 1, nullptr, 10)});
            else segs.push_back({a, ~0ull});
        }
    }
    if (segs.empty()) { fprintf(stderr, "no trace\n"); return 1; }

    const uint64_t budget = (uint64_t)budgetKB * 1024 * 8;
    const int scScale = budgetKB >= 64 ? 2 : 1;
    const int maxHist = budgetKB >= 64 ? 1000 : 640;
    if (config == "plan1_ungated") { hc.maxTageConf = 2; hc.useReliability = false; }
    if (config == "plan1_norel") hc.useReliability = false;

    std::unique_ptr<DirectionPredictor> pred;
    uint64_t hbcBits = 0;
    {
        HardBranchCorrector probe; Hist dummy; probe.init(hc, &dummy); probe.baseLongest = maxHist;
        hbcBits = probe.storageBits();
    }
    if (config == "base") pred.reset(new BaselinePredictor(fitBaseline(budget, 0, scScale, maxHist)));
    else if (config == "plan1_stock") pred.reset(new Plan1Predictor(fitBaseline(budget, 0, scScale, maxHist), hc));
    else if (config.rfind("plan1", 0) == 0) pred.reset(new Plan1Predictor(fitBaseline(budget, hbcBits, scScale, maxHist), hc));
    else { fprintf(stderr, "unknown config\n"); return 1; }

    TageSCL *b = pred->base();
    HardBranchCorrector *hb = pred->corrector();
    std::vector<SegStats> stats;
    std::vector<uint32_t> winMiss;  // misses per window of `window` instructions (global timeline)
    uint64_t gInst = 0, nextWin = window; uint32_t curWin = 0;

    for (auto &sg : segs) {
        std::vector<BrRec> tr;
        if (!loadTrace(sg.first, tr)) { fprintf(stderr, "cannot load %s\n", sg.first.c_str()); return 1; }
        SegStats s; s.name = sg.first;
        for (const BrRec &r : tr) {
            if (s.inst >= sg.second) break;
            s.inst += r.ninst; gInst += r.ninst;
            while (gInst >= nextWin) { winMiss.push_back(curWin); curWin = 0; nextWin += window; }
            if (r.type == BR_COND) {
                BranchInfo bi;
                bool p = pred->predict(r.pc, bi);
                bool t = r.taken;
                s.cond++;
                if (p != t) { s.miss++; curWin++; if (s.inst > warmup) s.measMiss++; }
                if (bi.basePred != t) s.baseMiss++;
                if (bi.override_) { s.ovr++; if (bi.hbPred == t) s.goodOvr++; else s.badOvr++; }
                pred->update(r.pc, t, bi);
            }
            pred->updateHistory(r.pc, r.type, r.taken, r.target);
        }
        s.measInst = s.inst > warmup ? s.inst - warmup : 0;
        stats.push_back(s);
    }
    winMiss.push_back(curWin);

    // ---- JSON output
    std::ostringstream o;
    o << "{\"config\":\"" << config << "\",\"budget_kb\":" << budgetKB << ",\"budget_bits\":" << budget;
    o << ",\"storage\":{\"total\":" << pred->storageBits() << ",\"tage\":" << b->tage.storageBits() << ",\"loop\":" << b->loop.storageBits()
      << ",\"sc\":" << b->sc.storageBits() << ",\"history\":" << b->hist.storageBits(b->longest)
      << ",\"corrector\":" << (hb ? hb->storageBits() : 0) << ",\"corrector_admission\":" << (hb ? hb->atBits() : 0)
      << ",\"tage_entries\":[";
    for (int i = 0; i < b->tage.cfg.nTables; i++) o << (i ? "," : "") << b->tage.cfg.entries[i];
    o << "],\"hist_len\":[";
    for (int i = 0; i < b->tage.cfg.nTables; i++) o << (i ? "," : "") << b->tage.cfg.histLen[i];
    o << "],\"bim_entries\":" << b->tage.cfg.bimEntries << "}";
    o << ",\"segments\":[";
    for (size_t i = 0; i < stats.size(); i++) {
        auto &s = stats[i];
        o << (i ? "," : "") << "{\"trace\":\"" << s.name << "\",\"inst\":" << s.inst << ",\"cond\":" << s.cond << ",\"miss\":" << s.miss
          << ",\"base_miss\":" << s.baseMiss << ",\"meas_inst\":" << s.measInst << ",\"meas_miss\":" << s.measMiss
          << ",\"overrides\":" << s.ovr << ",\"good_overrides\":" << s.goodOvr << ",\"bad_overrides\":" << s.badOvr << "}";
    }
    o << "]";
    if (hb) {
        o << ",\"corrector_stats\":{\"at_lookups\":" << hb->atLookups << ",\"helper_lookups\":" << hb->helperLookups
          << ",\"helper_hits\":" << hb->helperHits << ",\"helper_trains\":" << hb->helperTrains << ",\"admissions\":" << hb->admissions
          << ",\"evictions\":" << hb->evictions << ",\"disagreements\":" << hb->disagreements << ",\"overrides\":" << hb->overrides
          << ",\"good_overrides\":" << hb->goodOverrides << ",\"bad_overrides\":" << hb->badOverrides
          << ",\"sparse_reselections\":" << hb->reselections << "}";
    }
    o << ",\"window\":" << window << ",\"window_miss\":[";
    for (size_t i = 0; i < winMiss.size(); i++) o << (i ? "," : "") << winMiss[i];
    o << "]}";
    printf("%s\n", o.str().c_str());
    return 0;
}
