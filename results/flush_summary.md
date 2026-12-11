# E6 — predictor state loss (flush every F instructions)

Geomean conditional MPKI over 20 embedded benchmarks (-O2). Flush = all dynamic tables and history reset; static bias/trip hints live in the instruction encoding and survive. Bias hints use the same-input profile (optimistic; see seeded-subset caveat in embedded_summary.md).

| Config | no flush | 1M | 100K | 10K | Δ at 10K |
|---|---:|---:|---:|---:|---:|
| btfn (stateless) | 20.68 | — | — | — | 0% |
| bimodal:B=512 | 9.37 | 9.66 | 9.75 | 10.65 | +14% |
| tage:B=512 | 6.51 | 6.49 | 7.05 | 8.93 | +37% |
| bimodal:B=512:bias=0.99 | 7.17 | 7.37 | 7.34 | 7.54 | +5% |
| tage:B=512:bias=0.99:loop=4:loophint=1 | 3.13 | 3.20 | 3.66 | 5.10 | +63% |
| bimodal:B=8192 | 8.32 | 8.44 | 8.78 | 10.42 | +25% |
| gshare:B=8192 | 5.16 | 5.33 | 6.12 | 9.37 | +82% |
| tage:B=8192 | 2.20 | 2.43 | 3.45 | 6.60 | +201% |
| tage:B=8192:loop=4 | 1.26 | 1.62 | 2.79 | 6.22 | +394% |
| tage:B=8192:bias=0.99 | 2.17 | 2.29 | 2.84 | 4.61 | +112% |
| tage:B=8192:bias=0.99:loop=4:loophint=1 | 1.37 | 1.50 | 2.15 | 4.19 | +205% |
