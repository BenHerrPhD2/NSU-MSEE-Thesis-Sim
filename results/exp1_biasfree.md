# Experiment 1: bias-free global history (equal budget)

Selected on the 7 real tuning traces at 32 KB (best mean % MPKI change vs baseline out of 192 filter configurations): `entries=1024 tagBits=0 filterUncond=0 splitTable=8 resetPeriod=0`, max history = 1 x default (640 at 32 KB, 1000 at 64 KB).

Tuning: top 5 rows of `exp1_tuning.csv` (positive = fewer mispredictions than the baseline):

| Config | Max hist | Mean % change (7 real tuning traces) |
|---|---|---|
| `entries=1024 tagBits=0 filterUncond=0 splitTable=8 resetPeriod=0` | 640 | -0.014% |
| `entries=1024 tagBits=0 filterUncond=1 splitTable=8 resetPeriod=0` | 640 | -0.126% |
| `entries=1024 tagBits=0 filterUncond=0 splitTable=8 resetPeriod=1048576` | 640 | -0.164% |
| `entries=1024 tagBits=0 filterUncond=1 splitTable=8 resetPeriod=1048576` | 640 | -0.208% |
| `entries=4096 tagBits=0 filterUncond=0 splitTable=8 resetPeriod=1048576` | 640 | -0.303% |
| control: `base max-hist=1280` (no filter) | 1280 | -1.092% |

Note: the selected max history is 1x default, so the "Base, long hist" column is the same configuration as the baseline. The tuning control row above (baseline with 2x history, 1280) is the long-history control: it was 1.09% worse.

Evaluation (suite mean MPKI; % = mean of per-trace % reduction vs equal-budget baseline, positive is better):

| Budget | Suite | Baseline | Base, long hist | Bias-free | Plan 1 | Bias-free + Plan 1 | Bias-free wins/losses (>0.5%) |
|---|---|---|---|---|---|---|---|
| 32 KB | ChampSim (12) | 3.680 | 3.680 (+0.00%) | 3.689 (-0.36%) | 3.681 (-0.07%) | 3.704 (-0.65%) | 1 / 5 |
| 32 KB | QEMU real programs (7) | 2.529 | 2.529 (+0.00%) | 2.526 (-0.13%) | 2.526 (+0.74%) | 2.533 (+0.30%) | 2 / 1 |
| 32 KB | Synthetic (3) | 43.858 | 43.858 (+0.00%) | 43.932 (-0.16%) | 43.471 (+0.86%) | 43.461 (+0.87%) | 0 / 0 |
| 64 KB | ChampSim (12) | 3.495 | 3.495 (+0.00%) | 3.503 (-0.40%) | 3.494 (-0.05%) | 3.505 (-0.57%) | 1 / 6 |
| 64 KB | QEMU real programs (7) | 2.439 | 2.439 (+0.00%) | 2.449 (-1.10%) | 2.441 (+0.59%) | 2.449 (-0.62%) | 0 / 1 |
| 64 KB | Synthetic (3) | 43.861 | 43.861 (+0.00%) | 43.851 (+0.02%) | 43.434 (+0.94%) | 43.442 (+0.93%) | 0 / 0 |

Per-trace bias-free change at 32 KB / 64 KB (% MPKI reduction; positive is better):

| Trace | 32 KB | 64 KB | Cond. branches filtered out of history |
|---|---|---|---|
| 400.perlbench-41B | -0.94% | -0.50% | 12% |
| 401.bzip2-226B | +1.38% | -1.28% | 52% |
| 403.gcc-16B | -1.19% | -1.28% | 2% |
| 429.mcf-184B | -0.00% | -0.21% | 14% |
| 445.gobmk-17B | -0.15% | +0.29% | 7% |
| 456.hmmer-191B | -0.13% | +0.57% | 2% |
| 458.sjeng-1088B | -0.32% | -0.88% | 10% |
| 462.libquantum-714B | +0.00% | +0.00% | 74% |
| 464.h264ref-30B | -0.75% | -0.17% | 11% |
| 471.omnetpp-188B | -0.53% | -0.70% | 29% |
| 473.astar-153B | -1.65% | -0.74% | 24% |
| 483.xalancbmk-127B | -0.11% | +0.14% | 21% |
| gzip9_gccbin | +0.70% | -0.32% | 10% |
| bzip2_text | -0.04% | -0.03% | 40% |
| xz6_gccbin | -0.07% | -0.26% | 13% |
| sort_lines | -0.11% | +0.07% | 63% |
| sqlite_queries | +0.02% | +0.02% | 42% |
| python_interp | +0.63% | -0.44% | 3% |
| perl_regex | -2.05% | -6.75% | 58% |
| syn_longcorr | -0.28% | +0.07% | 0% |
| syn_xorcorr | -0.21% | +0.04% | 0% |
| syn_noise | +0.00% | -0.05% | 0% |

Storage at 32 KB (bias-free, bits): total 262132, TAGE 204118, history 1275, filter 2048 (baseline TAGE 206260).
