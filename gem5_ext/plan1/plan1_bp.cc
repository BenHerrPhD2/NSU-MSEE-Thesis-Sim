#include "plan1/plan1_bp.hh"

#include "base/logging.hh"

namespace gem5
{
namespace branch_prediction
{

Plan1BP::Plan1BP(const Plan1BPParams &p)
    : ConditionalPredictor(p), stats(this)
{
    fatal_if(p.numThreads != 1, "Plan1BP prototype supports one thread");
    const uint64_t budget = (uint64_t)p.budgetKB * 1024 * 8;
    const int scScale = p.budgetKB >= 64 ? 2 : 1;
    const int maxHist = p.budgetKB >= 64 ? 1000 : 640;
    bp::HBCConfig hc;
    hc.overrideTheta = p.overrideTheta;
    hc.maxTageConf = p.maxTageConf;
    hc.entries = p.helperEntries;
    hc.admitMisses = p.admitMisses;
    hc.denseBits = 16; hc.sparseSlots = 8; hc.localBits = 8;
    bp::HardBranchCorrector probe; bp::Hist dummy;
    probe.init(hc, &dummy); probe.baseLongest = maxHist;
    if (p.variant == "base") {
        pred.reset(new bp::BaselinePredictor(bp::fitBaseline(budget, 0, scScale, maxHist)));
    } else if (p.variant == "plan1_stock") {
        pred.reset(new bp::Plan1Predictor(bp::fitBaseline(budget, 0, scScale, maxHist), hc));
    } else if (p.variant == "plan1") {
        pred.reset(new bp::Plan1Predictor(
            bp::fitBaseline(budget, probe.storageBits(), scScale, maxHist), hc));
    } else {
        fatal("Plan1BP: unknown variant %s", p.variant);
    }
    hist = &pred->base()->hist;
    stats.storageBits = pred->storageBits();
}

Plan1BP::Plan1Stats::Plan1Stats(statistics::Group *parent)
    : statistics::Group(parent),
      ADD_STAT(condCommitted, statistics::units::Count::get(), "committed conditional branches"),
      ADD_STAT(condMispredicted, statistics::units::Count::get(), "committed conditional mispredictions"),
      ADD_STAT(overrides, statistics::units::Count::get(), "committed corrector overrides"),
      ADD_STAT(goodOverrides, statistics::units::Count::get(), "overrides that were correct"),
      ADD_STAT(badOverrides, statistics::units::Count::get(), "overrides that were wrong"),
      ADD_STAT(storageBits, statistics::units::Count::get(), "total predictor storage bits")
{
}

Prediction
Plan1BP::lookup(ThreadID tid, Addr pc, void *&bp_history)
{
    History *h = new History;
    h->cond = true;
    h->ckpt = hist->save();
    bool taken = pred->predict(pc, h->bi);
    bp_history = h;
    return predictWithDefaultLatency(taken);
}

void
Plan1BP::updateHistories(ThreadID tid, Addr pc, bool uncond, bool taken,
                         Addr target, const StaticInstPtr &inst,
                         void *&bp_history)
{
    if (!bp_history) {
        assert(uncond);
        History *h = new History;
        h->ckpt = hist->save();
        bp_history = h;
    }
    History *h = static_cast<History *>(bp_history);
    pred->updateHistory(pc, uncond ? bp::BR_JUMP : bp::BR_COND, taken, target);
    h->histPushed = true;
}

void
Plan1BP::squash(ThreadID tid, void *&bp_history)
{
    History *h = static_cast<History *>(bp_history);
    hist->restore(h->ckpt);
    delete h;
    bp_history = nullptr;
}

void
Plan1BP::update(ThreadID tid, Addr pc, bool taken, void *&bp_history,
                bool squashed, const StaticInstPtr &inst, Addr target)
{
    History *h = static_cast<History *>(bp_history);
    assert(h);
    if (squashed) {
        // mispredicted branch: rewind history to just before it and insert the real outcome
        hist->restore(h->ckpt);
        pred->updateHistory(pc, h->cond ? bp::BR_COND : bp::BR_JUMP, taken, target);
        return;
    }
    if (h->cond) {
        stats.condCommitted++;
        if (h->bi.finalPred != taken) stats.condMispredicted++;
        if (h->bi.override_) {
            stats.overrides++;
            if (h->bi.hbPred == taken) stats.goodOverrides++;
            else stats.badOverrides++;
        }
        // durable state is trained only from committed outcomes
        pred->update(pc, taken, h->bi);
    }
    delete h;
    bp_history = nullptr;
}

} // namespace branch_prediction
} // namespace gem5
