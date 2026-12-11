# Experiment 2: offline hints from a held-out profile (equal budget)

Profile = a different SimPoint (ChampSim), a different input (QEMU programs) or a different seed (synthetic).
Hard branches = top 64 static branches by baseline mispredictions on the profile (>= 50 misses).
`hint_self` profiles the evaluation trace itself: a reference for how much this hint form can extract when the
profile matches exactly; it is NOT a valid result and, because formula selection is greedy and thresholded, not a strict bound.
Storage: each active hint is charged 97 bits (on-chip hint buffer) plus history bits up to position 1023; nothing is
charged when no hint is active. The offline Plan 1 map charges 16 bits per whitelisted branch.

Suite mean MPKI (mean per-trace % reduction vs equal-budget baseline; positive is better):

| Budget | Suite | Baseline | Plan 1 online | Whisper-style hints | Plan 1 offline map | Hints, self-profile (reference) |
|---|---|---|---|---|---|---|
| 32 KB | ChampSim (11; omnetpp has no second SimPoint) | 3.765 | 3.766 (-0.09%) | 3.764 (-0.05%) | 3.776 (-0.92%) | 3.763 (+0.04%) |
| 32 KB | QEMU real programs (7) | 2.529 | 2.526 (+0.74%) | 2.521 (+0.71%) | 2.526 (+0.92%) | 2.521 (+0.82%) |
| 32 KB | Synthetic (3) | 43.858 | 43.471 (+0.86%) | 40.999 (+6.31%) | 43.472 (+0.85%) | 41.001 (+6.30%) |
| 64 KB | ChampSim (11; omnetpp has no second SimPoint) | 3.567 | 3.566 (-0.07%) | 3.567 (+0.10%) | 3.567 (-0.43%) | 3.566 (+0.05%) |
| 64 KB | QEMU real programs (7) | 2.439 | 2.441 (+0.59%) | 2.435 (+0.57%) | 2.442 (+0.71%) | 2.433 (+0.71%) |
| 64 KB | Synthetic (3) | 43.861 | 43.434 (+0.94%) | 40.929 (+6.47%) | 43.439 (+0.93%) | 40.965 (+6.39%) |

Per trace at 32 KB (% MPKI reduction; overrides correct/wrong):

| Trace | Base MPKI | Base misses on hinted PCs | Active hints | Hints | Hint overrides | Plan 1 offline | Offline overrides | Plan 1 online | Self-profile reference |
|---|---|---|---|---|---|---|---|---|---|
| 400.perlbench-41B | 2.141 | 33% | 0 | +0.00% | 0/0 | -0.63% | 22/18 | -0.57% | +0.20% |
| 401.bzip2-226B | 0.535 | 0% | 1 | +0.28% | 0/0 | -0.19% | 0/0 | +0.63% | +0.00% |
| 403.gcc-16B | 0.124 | 4% | 0 | +0.00% | 0/0 | -1.11% | 0/0 | -0.40% | +0.00% |
| 429.mcf-184B | 19.179 | 0% | 0 | +0.00% | 0/0 | +0.04% | 0/0 | +0.04% | +0.00% |
| 445.gobmk-17B | 10.689 | 44% | 1 | +0.16% | 0/0 | -0.61% | 257/180 | -0.02% | +0.20% |
| 456.hmmer-191B | 0.052 | 62% | 0 | +0.00% | 0/0 | -0.77% | 6/2 | +0.00% | +0.00% |
| 458.sjeng-1088B | 4.217 | 76% | 2 | +0.00% | 7/8 | -0.55% | 112/82 | +0.12% | +0.05% |
| 462.libquantum-714B | 0.001 | 37% | 0 | +0.00% | 0/0 | -5.26% | 0/1 | +0.00% | +0.00% |
| 464.h264ref-30B | 0.486 | 92% | 1 | -0.97% | 36/73 | -0.47% | 8/6 | -0.45% | +0.00% |
| 473.astar-153B | 2.182 | 0% | 0 | +0.00% | 0/0 | -0.64% | 0/0 | -0.42% | +0.00% |
| 483.xalancbmk-127B | 1.815 | 0% | 0 | +0.00% | 0/0 | +0.08% | 0/0 | +0.09% | +0.00% |
| gzip9_gccbin | 1.105 | 80% | 2 | +0.24% | 33/36 | +0.56% | 29/27 | +0.25% | +0.39% |
| bzip2_text | 0.242 | 98% | 0 | +0.00% | 0/0 | -0.10% | 0/0 | -0.10% | +0.00% |
| xz6_gccbin | 2.657 | 93% | 1 | +0.13% | 46/33 | +0.23% | 266/149 | +0.15% | +0.65% |
| sort_lines | 7.233 | 100% | 2 | +0.27% | 638/594 | -0.01% | 302/321 | +0.02% | +0.00% |
| sqlite_queries | 0.218 | 71% | 3 | +1.74% | 407/301 | +5.44% | 288/2 | +4.46% | +1.10% |
| python_interp | 5.606 | 42% | 12 | +0.23% | 1381/1009 | -0.14% | 331/167 | -0.00% | +0.26% |
| perl_regex | 0.643 | 95% | 6 | +2.35% | 2367/1964 | +0.43% | 140/45 | +0.38% | +3.31% |
| syn_longcorr | 45.336 | 100% | 2 | +12.35% | 182305/12589 | +1.87% | 30857/4766 | +1.87% | +12.35% |
| syn_xorcorr | 45.320 | 100% | 2 | +6.57% | 119677/28114 | +0.65% | 13285/3845 | +0.67% | +6.57% |
| syn_noise | 40.919 | 100% | 2 | +0.00% | 435113/434696 | +0.03% | 2612/2701 | +0.03% | -0.01% |
