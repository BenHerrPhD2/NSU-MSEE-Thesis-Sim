from m5.objects.BranchPredictor import ConditionalPredictor
from m5.params import *


class Plan1BP(ConditionalPredictor):
    """TAGE-SC-L-style baseline, optionally with the Plan 1 sparse confidence-gated corrector.
    The predictor classes are shared with the standalone trace simulator (src/predictors.h)."""

    type = "Plan1BP"
    cxx_class = "gem5::branch_prediction::Plan1BP"
    cxx_header = "plan1/plan1_bp.hh"

    variant = Param.String("plan1", "base | plan1 (equal budget) | plan1_stock")
    budgetKB = Param.Unsigned(32, "Total storage budget in KB")
    overrideTheta = Param.Int(48, "Helper |sum| needed to override")
    maxTageConf = Param.Int(0, "Override only if TAGE confidence <= this")
    helperEntries = Param.Int(16, "Helper entries")
    admitMisses = Param.Int(6, "Baseline misses to admit a branch")
