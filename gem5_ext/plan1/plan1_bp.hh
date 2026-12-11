// gem5 wrapper around the shared predictor classes in src/predictors.h.
// In gem5 v26 a direction predictor is a ConditionalPredictor plugged into BPredUnit
// (BranchPredictor.conditionalBranchPred); BPredUnit drives lookup/updateHistories/update/squash.
#ifndef __PLAN1_PLAN1_BP_HH__
#define __PLAN1_PLAN1_BP_HH__

#include <memory>

#include "cpu/pred/conditional.hh"
#include "params/Plan1BP.hh"
#include "../../src/predictors.h"

namespace gem5
{
namespace branch_prediction
{

class Plan1BP : public ConditionalPredictor
{
  public:
    Plan1BP(const Plan1BPParams &p);
    Prediction lookup(ThreadID tid, Addr pc, void *&bp_history) override;
    void updateHistories(ThreadID tid, Addr pc, bool uncond, bool taken,
                         Addr target, const StaticInstPtr &inst,
                         void *&bp_history) override;
    void squash(ThreadID tid, void *&bp_history) override;
    void update(ThreadID tid, Addr pc, bool taken, void *&bp_history,
                bool squashed, const StaticInstPtr &inst,
                Addr target) override;

  private:
    struct History
    {
        bp::BranchInfo bi;
        bp::Hist::Checkpoint ckpt;   // global/path/folded history before this branch
        bool cond = false;
        bool histPushed = false;
    };
    std::unique_ptr<bp::DirectionPredictor> pred;
    bp::Hist *hist = nullptr;

    struct Plan1Stats : public statistics::Group
    {
        Plan1Stats(statistics::Group *parent);
        statistics::Scalar condCommitted, condMispredicted, overrides,
                           goodOverrides, badOverrides, storageBits;
    } stats;
};

} // namespace branch_prediction
} // namespace gem5

#endif
