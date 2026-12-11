"""Equal-budget evaluation of baseline TAGE-SC-L-style vs. TAGE-SC-L + Plan 1 corrector.
Writes results/*.csv, results/*.json, results/*.png and results/summary.md.
Corrector parameters come from results/tuning_32kb.csv (top row, tuning traces only)."""
import csv
import json
import os
import statistics as st

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

from runlib import EVAL_TRACES, ROOT, name_of, run_many

RES = os.path.join(ROOT, "results")
CONFIGS = ["base", "plan1", "plan1_stock", "plan1_ungated"]
BUDGETS = [32, 64]
WINDOW = 100000
WARMUP = 5000000


def suite_of(path):
    return "champsim" if "/champsim/" in path else ("qemu" if "/qemu/" in path else "synthetic")


def tuned_params():
    with open(os.path.join(RES, "tuning_32kb.csv")) as f:
        top = next(csv.DictReader(f))
    return tuple(top["params"].split()), top


def main_runs(params):
    jobs = [dict(config=c, budget=b, traces=[t], params=params, window=WINDOW, warmup=WARMUP)
            for b in BUDGETS for c in CONFIGS for t in EVAL_TRACES]
    res = run_many(jobs)
    rows, raw = [], {}
    for j, r in zip(jobs, res):
        s, cs = r["segments"][0], r.get("corrector_stats", {})
        key = (j["budget"], j["config"], name_of(j["traces"][0]))
        raw[key] = r
        rows.append(dict(
            budget_kb=j["budget"], config=j["config"], trace=name_of(j["traces"][0]), suite=suite_of(j["traces"][0]),
            inst=s["inst"], cond=s["cond"], miss=s["miss"], mpki=1000 * s["miss"] / s["inst"],
            steady_mpki=1000 * s["meas_miss"] / max(1, s["meas_inst"]),
            base_component_miss=s["base_miss"],
            overrides=s["overrides"], good_overrides=s["good_overrides"], bad_overrides=s["bad_overrides"],
            override_rate_per_kcond=1000 * s["overrides"] / max(1, s["cond"]),
            at_lookups=cs.get("at_lookups", 0), helper_lookups=cs.get("helper_lookups", 0),
            helper_hits=cs.get("helper_hits", 0), helper_trains=cs.get("helper_trains", 0),
            admissions=cs.get("admissions", 0), evictions=cs.get("evictions", 0),
            total_bits=r["storage"]["total"], tage_bits=r["storage"]["tage"], loop_bits=r["storage"]["loop"],
            sc_bits=r["storage"]["sc"], history_bits=r["storage"]["history"], corrector_bits=r["storage"]["corrector"],
            corrector_admission_bits=r["storage"]["corrector_admission"]))
    return rows, raw


def write_csv(path, rows):
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader(); w.writerows(rows)


def cold_start(raw, budget, traces, n_windows=50):
    """Average windowed MPKI over traces for the first n_windows windows from reset."""
    out = {}
    for c in ["base", "plan1"]:
        curves = []
        for t in traces:
            wm = raw[(budget, c, name_of(t))]["window_miss"][:n_windows]
            curves.append([1000 * m / WINDOW for m in wm])
        out[c] = [st.mean(x) for x in zip(*curves)]
    return out


PHASES = [  # (A, B): run A 10M -> B 10M -> A 10M (resumed) without resetting predictor state
    ("traces/champsim/445.gobmk-17B.bpt", "traces/champsim/458.sjeng-1088B.bpt"),
    ("traces/champsim/403.gcc-16B.bpt", "traces/champsim/483.xalancbmk-127B.bpt"),
    ("traces/qemu/python_interp.bpt", "traces/qemu/sqlite_queries.bpt"),
    ("traces/qemu/perl_regex.bpt", "traces/champsim/400.perlbench-41B.bpt"),
]
SEG = 10000000


def phase_runs(params, budget):
    jobs = []
    for a, b in PHASES:
        segs = [f"{a}:{SEG}", f"{b}:{SEG}", f"{a}:{SEG}"]
        for c in ["base", "plan1"]:
            jobs.append(dict(config=c, budget=budget, traces=segs, params=params, window=WINDOW, warmup=0))
    res = run_many(jobs)
    rows, curves = [], {}
    for j, r in zip(jobs, res):
        a, b = name_of(j["traces"][0].split(":")[0]), name_of(j["traces"][1].split(":")[0])
        wm = r["window_miss"]
        per = SEG // WINDOW
        curves[(a, b, j["config"])] = [1000 * m / WINDOW for m in wm[:3 * per]]
        for k, label in enumerate(["A first use (from reset)", "B first use (after switch)", "A resumed"]):
            seg = wm[k * per:(k + 1) * per]
            steady = st.mean(seg[per // 2:])          # last 5M instructions of the segment
            excess = sum(max(0, m - steady) for m in seg[:20])  # first 2M instructions
            # instructions until a 5-window moving average is within 10% of steady state
            settle = None
            for i in range(0, per - 5):
                if st.mean(seg[i:i + 5]) <= 1.10 * steady + 1:
                    settle = i * WINDOW; break
            rows.append(dict(budget_kb=budget, pair=f"{a} -> {b}", config=j["config"], segment=label,
                             segment_mpki=1000 * sum(seg) / SEG, steady_mpki=1000 * steady / WINDOW,
                             excess_misses_first_2M=excess, instr_to_within_10pct=settle))
    return rows, curves


def summarize(rows, budget):
    lines = []
    by = {(r["config"], r["trace"]): r for r in rows if r["budget_kb"] == budget}
    traces = [name_of(t) for t in EVAL_TRACES]
    lines.append(f"\n#### {budget} KB budget — per-trace direction MPKI (whole 30M-instruction trace, from cold start)\n")
    lines.append("| Trace | Suite | Baseline | Plan 1 (equal budget) | Δ % | Plan 1 stock (+corr. bits) | Plan 1 ungated | Overrides /1K cond | Correct / wrong overrides | Helper hits | Admissions |")
    lines.append("|---|---|---|---|---|---|---|---|---|---|---|")
    for t in traces:
        b, p, s, u = by[("base", t)], by[("plan1", t)], by[("plan1_stock", t)], by[("plan1_ungated", t)]
        d = 100 * (p["mpki"] - b["mpki"]) / b["mpki"]
        lines.append(f"| {t} | {b['suite']} | {b['mpki']:.3f} | {p['mpki']:.3f} | {d:+.2f} | {s['mpki']:.3f} | {u['mpki']:.3f} | "
                     f"{p['override_rate_per_kcond']:.3f} | {p['good_overrides']} / {p['bad_overrides']} | {p['helper_hits']} | {p['admissions']} |")
    lines.append(f"\n#### {budget} KB budget — suite means (arithmetic mean of per-trace MPKI)\n")
    lines.append("| Suite | Baseline | Plan 1 (equal budget) | Plan 1 stock | Plan 1 ungated | Plan 1 wins / losses vs baseline | Σ correct overrides | Σ wrong overrides |")
    lines.append("|---|---|---|---|---|---|---|---|")
    for suite in ["champsim", "qemu", "synthetic"]:
        ts = [t for t in traces if by[("base", t)]["suite"] == suite]
        m = {c: st.mean(by[(c, t)]["mpki"] for t in ts) for c in CONFIGS}
        wins = sum(by[("plan1", t)]["mpki"] < by[("base", t)]["mpki"] for t in ts)
        losses = sum(by[("plan1", t)]["mpki"] > by[("base", t)]["mpki"] for t in ts)
        g = sum(by[("plan1", t)]["good_overrides"] for t in ts); w = sum(by[("plan1", t)]["bad_overrides"] for t in ts)
        lines.append(f"| {suite} | {m['base']:.3f} | {m['plan1']:.3f} | {m['plan1_stock']:.3f} | {m['plan1_ungated']:.3f} | {wins} / {losses} | {g} | {w} |")
    b0, p0 = by[("base", traces[0])], by[("plan1", traces[0])]
    lines.append(f"\n#### {budget} KB budget — storage charged (bits)\n")
    lines.append("| Structure | Baseline | Plan 1 (equal budget) |")
    lines.append("|---|---|---|")
    for k, lab in [("tage_bits", "TAGE (bimodal + tagged tables)"), ("loop_bits", "Loop predictor"), ("sc_bits", "Statistical corrector"),
                   ("history_bits", "Global/path history + folded registers"), ("corrector_admission_bits", "Corrector: admission table"),
                   ("corrector_bits", "Corrector: total (admission + helper entries + extra history + control)"), ("total_bits", "**Total**")]:
        lines.append(f"| {lab} | {b0[k]} | {p0[k]} |")
    lines.append(f"| Budget | {budget * 8192} | {budget * 8192} |")
    return lines


def plot_cold(cold, budget, path):
    plt.figure(figsize=(7, 3.6))
    x = [(i + 1) * WINDOW / 1e6 for i in range(len(cold["base"]))]
    plt.plot(x, cold["base"], label="Baseline TAGE-SC-L-style")
    plt.plot(x, cold["plan1"], label="TAGE-SC-L + Plan 1 corrector (equal budget)")
    plt.xlabel("Instructions from reset (millions)"); plt.ylabel("Direction MPKI (100K-instr windows)")
    plt.title(f"Cold start, mean over 19 real-program traces, {budget} KB")
    plt.legend(); plt.grid(alpha=0.3); plt.tight_layout(); plt.savefig(path, dpi=130); plt.close()


def plot_phase(curves, budget, path):
    fig, axes = plt.subplots(len(PHASES), 1, figsize=(8, 2.4 * len(PHASES)), sharex=True)
    for ax, (a, b) in zip(axes, PHASES):
        an, bn = name_of(a), name_of(b)
        for c, lab in [("base", "Baseline"), ("plan1", "Plan 1 (equal budget)")]:
            y = curves[(an, bn, c)]
            ax.plot([(i + 1) * WINDOW / 1e6 for i in range(len(y))], y, label=lab, lw=0.9)
        for xv in (10, 20): ax.axvline(xv, color="k", ls="--", lw=0.7)
        ax.set_title(f"{an} → {bn} → {an} (no reset)", fontsize=9); ax.set_ylabel("MPKI"); ax.grid(alpha=0.3)
    axes[0].legend(fontsize=8); axes[-1].set_xlabel("Instructions (millions)")
    fig.tight_layout(); fig.savefig(path, dpi=120); plt.close(fig)


def main():
    params, top = tuned_params()
    print("tuned params:", params)
    rows, raw = main_runs(params)
    write_csv(os.path.join(RES, "per_trace.csv"), rows)
    md = ["# Measured results (generated by scripts/evaluate.py)\n",
          f"Corrector parameters (selected on tuning traces only): `{' '.join(params)}`\n",
          "MPKI = conditional-direction mispredictions per 1000 instructions over the full 30M-instruction trace "
          "(predictor starts cold). Steady-state MPKI (after a 5M-instruction warm-up) is in per_trace.csv.\n"]
    real = [t for t in EVAL_TRACES if "/synthetic/" not in t]
    all_phase = []
    for b in BUDGETS:
        md += summarize(rows, b)
        by = {(r["config"], r["trace"]): r for r in rows if r["budget_kb"] == b}
        for c in ["base", "plan1"]:
            pass
        cold = cold_start(raw, b, real)
        plot_cold(cold, b, os.path.join(RES, f"cold_start_{b}kb.png"))
        ex = {c: sum(cold[c][:20]) * WINDOW / 1000 for c in cold}
        md.append(f"\nCold start ({b} KB): mean misses in the first 2M instructions per trace — baseline {ex['base']:.0f}, Plan 1 {ex['plan1']:.0f}. Plot: `cold_start_{b}kb.png`.\n")
        prow, curves = phase_runs(params, b)
        all_phase += prow
        plot_phase(curves, b, os.path.join(RES, f"phase_change_{b}kb.png"))
        md.append(f"\n#### {b} KB budget — phase change / resumed context (A 10M → B 10M → A 10M, no reset)\n")
        md.append("| Pair | Segment | Baseline seg. MPKI | Plan 1 seg. MPKI | Baseline excess misses (first 2M) | Plan 1 excess misses (first 2M) | Baseline instr. to within 10% | Plan 1 instr. to within 10% |")
        md.append("|---|---|---|---|---|---|---|---|")
        pb = {(r["pair"], r["segment"], r["config"]): r for r in prow}
        for (pair, seg, c) in pb:
            if c != "base": continue
            x, y = pb[(pair, seg, "base")], pb[(pair, seg, "plan1")]
            md.append(f"| {pair} | {seg} | {x['segment_mpki']:.3f} | {y['segment_mpki']:.3f} | {x['excess_misses_first_2M']:.0f} | "
                      f"{y['excess_misses_first_2M']:.0f} | {x['instr_to_within_10pct']} | {y['instr_to_within_10pct']} |")
    write_csv(os.path.join(RES, "phase_change.csv"), all_phase)
    with open(os.path.join(RES, "summary.md"), "w") as f:
        f.write("\n".join(md) + "\n")
    print("\n".join(md))


if __name__ == "__main__":
    main()
