"""Experiment 2: offline hints, built from a held-out PROFILE run, at equal storage budget.

For each evaluation trace, bin/mkhints profiles a DIFFERENT run of the same binary (another SimPoint
for ChampSim, another input for the QEMU programs, another seed for the synthetic patterns) and emits:
  * Whisper-style hints: per hard static branch, a <=4-feature boolean formula over global history /
    the baseline prediction, kept only if it beats the baseline on held-out profile samples;
  * an offline sparse feature map: hard-branch whitelist + per-branch sparse history positions for
    the Plan 1 helper (online scouting disabled for those entries).
Variants (equal budget; hint buffers / whitelist charged against TAGE):
  base, plan1 (online admission), hint, plan1_offline, and hint_self = hints built from the evaluation
  trace itself (NOT a valid result; a reference for what this hint form can extract).
Writes results/exp2_per_trace.csv and results/exp2_offline.md.
"""
import csv
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

from runlib import ROOT, name_of, run_many, tuned_plan1_params

QD = "traces/qemu_v2"
CS = "traces/champsim"
PAIRS = {  # evaluation trace -> profile trace (same binary, different SimPoint / input / seed)
    f"{CS}/400.perlbench-41B.bpt": f"{CS}/400.perlbench-50B.bpt",
    f"{CS}/401.bzip2-226B.bpt": f"{CS}/401.bzip2-38B.bpt",
    f"{CS}/403.gcc-16B.bpt": f"{CS}/403.gcc-17B.bpt",
    f"{CS}/429.mcf-184B.bpt": f"{CS}/429.mcf-22B.bpt",
    f"{CS}/445.gobmk-17B.bpt": f"{CS}/445.gobmk-30B.bpt",
    f"{CS}/456.hmmer-191B.bpt": f"{CS}/456.hmmer-88B.bpt",
    f"{CS}/458.sjeng-1088B.bpt": f"{CS}/458.sjeng-283B.bpt",
    f"{CS}/462.libquantum-714B.bpt": f"{CS}/462.libquantum-1343B.bpt",
    f"{CS}/464.h264ref-30B.bpt": f"{CS}/464.h264ref-57B.bpt",
    f"{CS}/473.astar-153B.bpt": f"{CS}/473.astar-42B.bpt",
    f"{CS}/483.xalancbmk-127B.bpt": f"{CS}/483.xalancbmk-716B.bpt",
    f"{QD}/gzip9_gccbin.bpt": f"{QD}/tune_gzip_text.bpt",
    f"{QD}/bzip2_text.bpt": f"{QD}/prof_bzip2_text.bpt",
    f"{QD}/xz6_gccbin.bpt": f"{QD}/prof_xz6_perlbin.bpt",
    f"{QD}/sort_lines.bpt": f"{QD}/tune_sort_lines.bpt",
    f"{QD}/sqlite_queries.bpt": f"{QD}/prof_sqlite.bpt",
    f"{QD}/python_interp.bpt": f"{QD}/tune_python.bpt",
    f"{QD}/perl_regex.bpt": f"{QD}/prof_perl_regex.bpt",
    "traces/synthetic/syn_longcorr.bpt": "traces/synthetic/tune_syn_longcorr.bpt",
    "traces/synthetic/syn_xorcorr.bpt": "traces/synthetic/prof_syn_xorcorr.bpt",
    "traces/synthetic/syn_noise.bpt": "traces/synthetic/prof_syn_noise.bpt",
}
SUITES = {"ChampSim (11; omnetpp has no second SimPoint)": [t for t in PAIRS if t.startswith(CS)],
          "QEMU real programs (7)": [t for t in PAIRS if t.startswith(QD)],
          "Synthetic (3)": [t for t in PAIRS if t.startswith("traces/synthetic")]}
HD = os.path.join(ROOT, "hints")


def hint_path(t, b, kind):
    return os.path.join(HD, f"{name_of(t)}_{b}kb_{kind}.txt")


def build_hints():
    os.makedirs(HD, exist_ok=True)
    cmds = []
    for t, prof in PAIRS.items():
        for b in (32, 64):
            cmds.append([os.path.join(ROOT, "bin", "mkhints"), "--budget-kb", str(b), "--out", hint_path(t, b, "heldout"), prof])
            cmds.append([os.path.join(ROOT, "bin", "mkhints"), "--budget-kb", str(b), "--out", hint_path(t, b, "self"), t])
    with ThreadPoolExecutor(8) as ex:
        logs = list(ex.map(lambda c: subprocess.run(c, cwd=ROOT, check=True, capture_output=True, text=True).stderr.strip(), cmds))
    print("\n".join(logs))


def mpki(s):
    return 1000.0 * s["miss"] / s["inst"]


def main():
    build_hints()
    p1 = tuned_plan1_params()
    variants = {
        "base": lambda t, b: dict(config="base"),
        "plan1": lambda t, b: dict(config="plan1", params=p1),
        "hint": lambda t, b: dict(config="hint", extra=("--hints", hint_path(t, b, "heldout"))),
        "plan1_offline": lambda t, b: dict(config="plan1_offline", params=p1, extra=("--hints", hint_path(t, b, "heldout"))),
        "hint_self": lambda t, b: dict(config="hint", extra=("--hints", hint_path(t, b, "self"))),
    }
    jobs, keys = [], []
    for b in (32, 64):
        for v, mk in variants.items():
            for t in PAIRS:
                jobs.append(dict(budget=b, traces=[t], **mk(t, b))); keys.append((b, v, t))
    R = dict(zip(keys, run_many(jobs, workers=8)))

    rows = []
    for (b, v, t), r in R.items():
        s = r["segments"][0]; bs = R[(b, "base", t)]["segments"][0]
        rows.append(dict(budget=b, variant=v, trace=name_of(t), mpki=round(mpki(s), 4), base_mpki=round(mpki(bs), 4),
                         pct_vs_base=round(100 * (mpki(bs) - mpki(s)) / mpki(bs), 3), bits=r["storage"]["total"],
                         tage_bits=r["storage"]["tage"], overrides=s["overrides"], good=s["good_overrides"], bad=s["bad_overrides"],
                         hinted_pcs=r.get("hint_count", ""), active_hints=r.get("active_hints", ""),
                         miss_share_on_hinted_pcs=round(s["cov_base_miss"] / max(1, s["base_miss"]), 3) if "hint_count" in r else ""))
    with open(os.path.join(ROOT, "results", "exp2_per_trace.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys())); w.writeheader(); w.writerows(rows)

    def pct(b, v, t):
        x, y = mpki(R[(b, "base", t)]["segments"][0]), mpki(R[(b, v, t)]["segments"][0])
        return 100 * (x - y) / x

    L = ["# Experiment 2: offline hints from a held-out profile (equal budget)", "",
         "Profile = a different SimPoint (ChampSim), a different input (QEMU programs) or a different seed (synthetic).",
         "Hard branches = top 64 static branches by baseline mispredictions on the profile (>= 50 misses).",
         "`hint_self` profiles the evaluation trace itself: a reference for how much this hint form can extract when the",
         "profile matches exactly; it is NOT a valid result and, because formula selection is greedy and thresholded, not a strict bound.",
         "Storage: each active hint is charged 97 bits (on-chip hint buffer) plus history bits up to position 1023; nothing is",
         "charged when no hint is active. The offline Plan 1 map charges 16 bits per whitelisted branch.", "",
         "Suite mean MPKI (mean per-trace % reduction vs equal-budget baseline; positive is better):", "",
         "| Budget | Suite | Baseline | Plan 1 online | Whisper-style hints | Plan 1 offline map | Hints, self-profile (reference) |",
         "|---|---|---|---|---|---|---|"]
    for b in (32, 64):
        for sn, ts in SUITES.items():
            cells = []
            for v in ("base", "plan1", "hint", "plan1_offline", "hint_self"):
                m = sum(mpki(R[(b, v, t)]["segments"][0]) for t in ts) / len(ts)
                cells.append(f"{m:.3f}" if v == "base" else f"{m:.3f} ({sum(pct(b, v, t) for t in ts) / len(ts):+.2f}%)")
            L.append(f"| {b} KB | {sn} | " + " | ".join(cells) + " |")
    L += ["", "Per trace at 32 KB (% MPKI reduction; overrides correct/wrong):", "",
          "| Trace | Base MPKI | Base misses on hinted PCs | Active hints | Hints | Hint overrides | Plan 1 offline | Offline overrides | Plan 1 online | Self-profile reference |",
          "|---|---|---|---|---|---|---|---|---|---|"]
    for t in PAIRS:
        h = R[(32, "hint", t)]; o = R[(32, "plan1_offline", t)]; hs, os_ = h["segments"][0], o["segments"][0]
        L.append(f"| {name_of(t)} | {mpki(R[(32, 'base', t)]['segments'][0]):.3f} | {100 * hs['cov_base_miss'] / max(1, hs['base_miss']):.0f}% | "
                 f"{h['active_hints']} | {pct(32, 'hint', t):+.2f}% | {hs['good_overrides']}/{hs['bad_overrides']} | "
                 f"{pct(32, 'plan1_offline', t):+.2f}% | {os_['good_overrides']}/{os_['bad_overrides']} | {pct(32, 'plan1', t):+.2f}% | "
                 f"{pct(32, 'hint_self', t):+.2f}% |")
    open(os.path.join(ROOT, "results", "exp2_offline.md"), "w").write("\n".join(L) + "\n")
    print("\n".join(L))


if __name__ == "__main__":
    main()
