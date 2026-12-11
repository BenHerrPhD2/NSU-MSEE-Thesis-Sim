# Follow-up experiments: combined summary (trace simulator, equal budget, 30M-instruction traces)

| Experiment | What was tested | Real-program result (32 KB / 64 KB) | Verdict |
|---|---|---|---|
| 1. Bias-free history | Gope & Lipasti-style filter (hybrid: long TAGE tables only), 192 configs tuned on tuning traces | ChampSim −0.36% / −0.40%, QEMU −0.13% / −1.10% (mean per-trace MPKI change; negative = worse) | No gain; no tuning configuration beat the baseline |
| 2a. Whisper-style hints | ≤4-feature formulas from a held-out profile run | ChampSim −0.05% / +0.10%, QEMU +0.71% / +0.57% (sqlite +1.7%, perl +2.4% at 32 KB) | Within noise except two programs; large gains only on synthetic patterns (+6–12%) |
| 2b. Offline Plan 1 map | Profile-selected hard-branch whitelist + sparse positions for the helper | ChampSim −0.92% / −0.43%, QEMU +0.92% / +0.71% (sqlite +5.4%, 288 correct / 2 wrong overrides) | Better than online admission only on sqlite; hurts when profile code does not overlap |
| 3. Runahead feasibility | QEMU plugin dependence slices for every conditional branch; 32 KB baseline mispredictions classified | 79% of mispredictions depend on a stride-unpredictable load; 15% have a short, repeatable, load-predictable chain (bzip2 97%, sqlite 49%, sort 8%) | Runahead alone is feasible for a minority; most misses need load value/address prediction |

Notes:
- Percentages are means of per-trace % MPKI reduction against the equal-budget baseline, so traces with
  very low MPKI (e.g. sqlite 0.22) weigh as much as high-MPKI ones; suite MPKI is in each detail file.
- Single-trace changes below ~0.5% are within the TAGE table-size sensitivity seen in §5 of the README.
- ChampSim profile SimPoints for mcf, astar, bzip2 and xalancbmk execute disjoint code from the
  evaluation SimPoints (0% of evaluation misses on hinted branches); omnetpp has no second SimPoint.
- Exp. 3 is a trace analysis with no timing model; it does not claim any MPKI or IPC change.

Details: `exp1_biasfree.md` (+ `exp1_tuning.csv`, `exp1_per_trace.csv`), `exp2_offline.md`
(+ `exp2_per_trace.csv`, hints in `../hints/`), `exp3_runahead.md` (+ `exp3_per_program.csv`).
