"""Experiment 1: bias-free global history at equal storage budget.

1. Tune the filter (entries, tag bits, also dropping direct jumps/calls, hybrid split point, periodic
   reset, max history length) on the 7 real TUNING traces only, at 32 KB.
2. Evaluate the selected filter on the evaluation traces at 32 KB and 64 KB against the equal-budget
   baseline, with and without the Plan 1 corrector, and against a baseline given the same longer
   history (control for "longer history" vs "cleaner history").
Writes results/exp1_tuning.csv, results/exp1_per_trace.csv and results/exp1_biasfree.md.
"""
import csv
import itertools
import os
import sys

from runlib import ROOT, name_of, run_many, tuned_plan1_params

QD = "traces/qemu_v2"
TUNE_REAL = ["traces/champsim/445.gobmk-30B.bpt", "traces/champsim/458.sjeng-283B.bpt",
             "traces/champsim/473.astar-42B.bpt", "traces/champsim/429.mcf-22B.bpt",
             f"{QD}/tune_gzip_text.bpt", f"{QD}/tune_sort_lines.bpt", f"{QD}/tune_python.bpt"]
EVAL_CHAMPSIM = ["400.perlbench-41B", "401.bzip2-226B", "403.gcc-16B", "429.mcf-184B", "445.gobmk-17B",
                 "456.hmmer-191B", "458.sjeng-1088B", "462.libquantum-714B", "464.h264ref-30B",
                 "471.omnetpp-188B", "473.astar-153B", "483.xalancbmk-127B"]
EVAL_QEMU = ["gzip9_gccbin", "bzip2_text", "xz6_gccbin", "sort_lines", "sqlite_queries", "python_interp", "perl_regex"]
EVAL_SYN = ["syn_longcorr", "syn_xorcorr", "syn_noise"]
SUITES = {"ChampSim (12)": [f"traces/champsim/{t}.bpt" for t in EVAL_CHAMPSIM],
          "QEMU real programs (7)": [f"{QD}/{t}.bpt" for t in EVAL_QEMU],
          "Synthetic (3)": [f"traces/synthetic/{t}.bpt" for t in EVAL_SYN]}
EVAL = [t for v in SUITES.values() for t in v]
DEFAULT_HIST = {32: 640, 64: 1000}

GRID = {"entries": [1024, 4096, 16384], "tagBits": [0, 6], "filterUncond": [0, 1],
        "splitTable": [0, 4, 6, 8], "resetPeriod": [0, 1 << 20]}
HIST_SCALE = [1, 2]  # max history = scale x default


def mpki(s):
    return 1000.0 * s["miss"] / s["inst"]


def bf_extra(bf, budget, hscale):
    ex = [x for kv in bf for x in ("--bf", kv)]
    return ex + ["--max-hist", str(DEFAULT_HIST[budget] * hscale)]


def tune():
    jobs = [dict(config="base", budget=32, traces=[t]) for t in TUNE_REAL]
    jobs += [dict(config="base", budget=32, traces=[t], extra=("--max-hist", "1280")) for t in TUNE_REAL]
    combos = [(tuple(f"{k}={v}" for k, v in zip(GRID, vals)), hs)
              for vals in itertools.product(*GRID.values()) for hs in HIST_SCALE]
    for bf, hs in combos:
        jobs += [dict(config="biasfree", budget=32, traces=[t], extra=bf_extra(bf, 32, hs)) for t in TUNE_REAL]
    res = run_many(jobs, workers=8)
    n = len(TUNE_REAL)
    base = [mpki(r["segments"][0]) for r in res[:n]]
    base2 = [mpki(r["segments"][0]) for r in res[n:2 * n]]
    rows = [dict(config="base max-hist=1280", max_hist=1280, bits=res[n]["storage"]["total"],
                 mean_pct=sum(100 * (b - x) / b for b, x in zip(base, base2)) / n,
                 **{name_of(t): round(100 * (b - x) / b, 3) for t, b, x in zip(TUNE_REAL, base, base2)})]
    for i, (bf, hs) in enumerate(combos):
        rr = res[(i + 2) * n:(i + 3) * n]
        pct = [100 * (b - mpki(r["segments"][0])) / b for b, r in zip(base, rr)]
        rows.append(dict(config=" ".join(bf), max_hist=640 * hs, bits=rr[0]["storage"]["total"], mean_pct=sum(pct) / n,
                         **{name_of(t): round(p, 3) for t, p in zip(TUNE_REAL, pct)}))
    rows.sort(key=lambda r: -r["mean_pct"])
    with open(os.path.join(ROOT, "results", "exp1_tuning.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys())); w.writeheader(); w.writerows(rows)
    for r in rows[:10]:
        print("%+.3f%% %5d %s" % (r["mean_pct"], r["max_hist"], r["config"]))
    best = next(r for r in rows if not r["config"].startswith("base"))
    return tuple(best["config"].split()), best["max_hist"] // 640, rows


def evaluate(bf, hs):
    p1 = tuned_plan1_params()
    variants = {
        "base": lambda b: dict(config="base"),
        "base_longhist": lambda b: dict(config="base", extra=("--max-hist", str(DEFAULT_HIST[b] * hs))),
        "biasfree": lambda b: dict(config="biasfree", extra=bf_extra(bf, b, hs)),
        "plan1": lambda b: dict(config="plan1", params=p1),
        "biasfree_plan1": lambda b: dict(config="biasfree_plan1", params=p1, extra=bf_extra(bf, b, hs)),
    }
    jobs, keys = [], []
    for b in (32, 64):
        for v, mk in variants.items():
            for t in EVAL:
                jobs.append(dict(budget=b, traces=[t], **mk(b))); keys.append((b, v, t))
    res = run_many(jobs, workers=8)
    R = {k: r for k, r in zip(keys, res)}
    rows = []
    for (b, v, t), r in R.items():
        s = r["segments"][0]; bs = R[(b, "base", t)]["segments"][0]
        rows.append(dict(budget=b, variant=v, trace=name_of(t), mpki=round(mpki(s), 4), base_mpki=round(mpki(bs), 4),
                         pct_vs_base=round(100 * (mpki(bs) - mpki(s)) / mpki(bs), 3), bits=r["storage"]["total"],
                         tage_bits=r["storage"]["tage"], filtered_cond_frac=round(r["bf_stats"]["filtered_cond"] / max(1, r["bf_stats"]["cond"]), 3)))
    with open(os.path.join(ROOT, "results", "exp1_per_trace.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys())); w.writeheader(); w.writerows(rows)
    return R


def report(bf, hs, tune_rows, R):
    L = ["# Experiment 1: bias-free global history (equal budget)", "",
         "Selected on the 7 real tuning traces at 32 KB (best mean % MPKI change vs baseline out of "
         f"{len(tune_rows) - 1} filter configurations): `{' '.join(bf)}`, max history = {hs} x default "
         f"({640 * hs} at 32 KB, {1000 * hs} at 64 KB).", "",
         "Tuning: top 5 rows of `exp1_tuning.csv` (positive = fewer mispredictions than the baseline):", "",
         "| Config | Max hist | Mean % change (7 real tuning traces) |", "|---|---|---|"]
    for r in tune_rows[:5]:
        L.append(f"| `{r['config']}` | {r['max_hist']} | {r['mean_pct']:+.3f}% |")
    ctrl = next(r for r in tune_rows if r["config"].startswith("base"))
    L += [f"| control: `{ctrl['config']}` (no filter) | 1280 | {ctrl['mean_pct']:+.3f}% |", "",
          "Evaluation (suite mean MPKI; % = mean of per-trace % reduction vs equal-budget baseline, positive is better):", "",
          "| Budget | Suite | Baseline | Base, long hist | Bias-free | Plan 1 | Bias-free + Plan 1 | Bias-free wins/losses (>0.5%) |",
          "|---|---|---|---|---|---|---|---|"]
    for b in (32, 64):
        for sname, ts in SUITES.items():
            def m(v):
                return sum(mpki(R[(b, v, t)]["segments"][0]) for t in ts) / len(ts)

            def p(v):
                return sum(100 * (mpki(R[(b, "base", t)]["segments"][0]) - mpki(R[(b, v, t)]["segments"][0])) /
                           mpki(R[(b, "base", t)]["segments"][0]) for t in ts) / len(ts)
            pcts = [100 * (mpki(R[(b, "base", t)]["segments"][0]) - mpki(R[(b, "biasfree", t)]["segments"][0])) /
                    mpki(R[(b, "base", t)]["segments"][0]) for t in ts]
            wl = f"{sum(x > 0.5 for x in pcts)} / {sum(x < -0.5 for x in pcts)}"
            L.append(f"| {b} KB | {sname} | {m('base'):.3f} | {m('base_longhist'):.3f} ({p('base_longhist'):+.2f}%) | "
                     f"{m('biasfree'):.3f} ({p('biasfree'):+.2f}%) | {m('plan1'):.3f} ({p('plan1'):+.2f}%) | "
                     f"{m('biasfree_plan1'):.3f} ({p('biasfree_plan1'):+.2f}%) | {wl} |")
    L += ["", "Per-trace bias-free change at 32 KB / 64 KB (% MPKI reduction; positive is better):", "",
          "| Trace | 32 KB | 64 KB | Cond. branches filtered out of history |", "|---|---|---|---|"]
    for t in EVAL:
        a = [100 * (mpki(R[(b, "base", t)]["segments"][0]) - mpki(R[(b, "biasfree", t)]["segments"][0])) /
             mpki(R[(b, "base", t)]["segments"][0]) for b in (32, 64)]
        st = R[(32, "biasfree", t)]["bf_stats"]
        L.append(f"| {name_of(t)} | {a[0]:+.2f}% | {a[1]:+.2f}% | {100 * st['filtered_cond'] / max(1, st['cond']):.0f}% |")
    s32 = R[(32, "biasfree", EVAL[0])]["storage"]
    L += ["", f"Storage at 32 KB (bias-free, bits): total {s32['total']}, TAGE {s32['tage']}, history {s32['history']}, "
          f"filter {R[(32, 'biasfree', EVAL[0])]['storage_bf']} (baseline TAGE {R[(32, 'base', EVAL[0])]['storage']['tage']}).", ""]
    open(os.path.join(ROOT, "results", "exp1_biasfree.md"), "w").write("\n".join(L))
    print("\n".join(L))


if __name__ == "__main__":
    bf, hs, rows = tune()
    if len(sys.argv) > 1 and sys.argv[1] == "--tune-only":
        sys.exit(0)
    R = evaluate(bf, hs)
    report(bf, hs, rows, R)
