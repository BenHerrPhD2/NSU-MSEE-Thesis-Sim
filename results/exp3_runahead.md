# Experiment 3: branch-runahead feasibility on 7 real programs (32 KB baseline mispredictions)

All shares are fractions of the baseline's conditional mispredictions in each 30M-instruction trace.
'Feasible' = slice bounded by the previous instance of the branch, <= 32 instructions, repeatable (dominant static signature), and no load with a stride-unpredictable address. Trace analysis only: no timing.

| Program | Base MPKI | Misses | Top-16 PCs share | Slice size med / p90 | Iter. length med | Bounded | Short | Repeatable | A: no loads | B: predictable loads | C: unpredictable load | C, load >= 100 instr early | Feasible | Feasible incl. early C |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| gzip9_gccbin | 1.103 | 33094 | 88% | 6 / 80 | 24 | 96% | 80% | 58% | 9% | 27% | 64% | 1% | 27% | 27% |
| bzip2_text | 0.242 | 7255 | 99% | 10 / 10 | 47 | 99% | 100% | 98% | 3% | 96% | 0% | 0% | 97% | 97% |
| xz6_gccbin | 2.660 | 79816 | 64% | 21 / 190 | 90 | 86% | 61% | 42% | 12% | 15% | 73% | 12% | 20% | 20% |
| sort_lines | 7.244 | 217312 | 100% | 16 / 16 | 78 | 100% | 97% | 45% | 0% | 13% | 87% | 0% | 8% | 8% |
| sqlite_queries | 0.220 | 6593 | 73% | 4 / 141 | 7 | 63% | 74% | 77% | 3% | 58% | 40% | 12% | 49% | 49% |
| python_interp | 5.596 | 167874 | 26% | 21 / 252 | 93 | 69% | 61% | 34% | 10% | 9% | 80% | 6% | 14% | 14% |
| perl_regex | 0.641 | 19245 | 90% | 8 / 151 | 13 | 75% | 58% | 57% | 6% | 12% | 82% | 11% | 12% | 12% |

Miss-weighted over all 7 programs (531189 mispredictions): feasible 15%, feasible incl. early C 15%, C (unpredictable-address load in chain) 79%, A 6%, B 15%.
