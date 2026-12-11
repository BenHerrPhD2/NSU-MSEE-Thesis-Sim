# E7b — what to retain across a predictor flush

TAGE-lite + 4-entry loop predictor; dynamic state flushed every N instructions except the retained parts. `seedN` = separate N-entry 2-bit bimodal kept powered (2N bits, taken from the budget) that shadows every update and re-seeds the TAGE base table after each flush. `retained bits` = state that must survive the flush. Recovery = share of the flush loss (flushed − warm) won back.

## 1 KB, all 20 benchmarks (warm 1.26 MPKI)

| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |
|---|---:|---:|---:|---:|---:|
| none | 0 | 6.22 | 0% | 2.79 | 0% |
| loop (E7) | 156 | 4.39 | 37% | 2.34 | 29% |
| loop+hist | 188 | 4.37 | 37% | 2.35 | 29% |
| loop+seed16 | 188 | 4.79 | 29% | 2.41 | 25% |
| loop+seed64 | 284 | 5.54 | 14% | 2.57 | 14% |
| loop+seed256 | 668 | 5.21 | 21% | 2.47 | 21% |
| loop+hist+seed64 | 316 | 5.47 | 15% | 2.57 | 14% |
| loop+base bimodal | 2164 | 3.17 | 62% | 1.94 | 55% |
| loop+tagged | 6136 | 1.79 | 89% | 1.50 | 84% |
| loop+hist+bim | 2196 | 3.13 | 62% | 1.93 | 56% |
| everything (check) | 8176 | 1.31 | 99% | 1.29 | 98% |

## 1 KB, seeded 5 benchmarks (warm 1.08 MPKI)

| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |
|---|---:|---:|---:|---:|---:|
| none | 0 | 2.46 | 0% | 1.52 | 0% |
| loop (E7) | 156 | 1.49 | 70% | 1.21 | 69% |
| loop+hist | 188 | 1.50 | 69% | 1.21 | 69% |
| loop+seed16 | 188 | 1.83 | 45% | 1.32 | 44% |
| loop+seed64 | 284 | 2.17 | 21% | 1.37 | 35% |
| loop+seed256 | 668 | 2.02 | 32% | 1.33 | 43% |
| loop+hist+seed64 | 316 | 2.16 | 22% | 1.38 | 31% |
| loop+base bimodal | 2164 | 1.45 | 73% | 1.19 | 74% |
| loop+tagged | 6136 | 1.15 | 95% | 1.13 | 88% |
| loop+hist+bim | 2196 | 1.45 | 73% | 1.19 | 73% |
| everything (check) | 8176 | 1.07 | 100% | 1.07 | 100% |

## 64 B, all 20 benchmarks (warm 4.56 MPKI)

| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |
|---|---:|---:|---:|---:|---:|
| none | 0 | 8.04 | 0% | 5.73 | 0% |
| loop (E7) | 156 | 6.43 | 46% | 5.27 | 39% |
| loop+hist | 172 | 6.40 | 47% | 5.26 | 40% |
| loop+seed16 | 188 | 6.34 | 49% | 4.92 | 69% |
| loop+seed64 | 284 | 7.01 | 29% | 5.54 | 16% |
| loop+seed256 | — | over budget | | | |
| loop+hist+seed64 | 300 | 7.00 | 30% | 5.55 | 15% |
| loop+base bimodal | 244 | 5.80 | 64% | 5.08 | 56% |
| loop+tagged | 402 | 5.06 | 86% | 4.67 | 90% |
| loop+hist+bim | 260 | 5.80 | 64% | 5.07 | 56% |
| everything (check) | 506 | 4.63 | 98% | 4.76 | 83% |

## 64 B, seeded 5 benchmarks (warm 1.68 MPKI)

| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |
|---|---:|---:|---:|---:|---:|
| none | 0 | 2.85 | 0% | 1.98 | 0% |
| loop (E7) | 156 | 1.85 | 86% | 1.69 | 98% |
| loop+hist | 172 | 1.85 | 86% | 1.69 | 97% |
| loop+seed16 | 188 | 2.15 | 60% | 1.80 | 60% |
| loop+seed64 | 284 | 2.32 | 46% | 1.85 | 44% |
| loop+seed256 | — | over budget | | | |
| loop+hist+seed64 | 300 | 2.33 | 45% | 1.85 | 44% |
| loop+base bimodal | 244 | 1.76 | 93% | 1.67 | 103% |
| loop+tagged | 402 | 1.74 | 95% | 1.68 | 101% |
| loop+hist+bim | 260 | 1.77 | 93% | 1.67 | 103% |
| everything (check) | 506 | 1.65 | 102% | 1.68 | 100% |

## With bias hints (1 KB, flush 10K)

| Config | all 20 | seeded 5 |
|---|---:|---:|
| bias+loop+seed64 | 2.92 | 1.52 |
| bias+loop (E7) | 2.69 | 1.52 |

## Per benchmark (1 KB, flush 10K, MPKI)

| Bench | warm | none | loop | loop+hist | loop+seed64 | loop+seed256 | loop+base bim | loop+tagged |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| aha-mont64 | 17.63 | 46.99 | 45.93 | 45.90 | 46.36 | 45.84 | 45.88 | 17.54 |
| coremark* | 12.34 | 17.03 | 16.72 | 16.73 | 16.46 | 16.62 | 15.63 | 13.00 |
| crc32* | 0.08 | 0.09 | 0.08 | 0.08 | 0.28 | 0.28 | 0.08 | 0.08 |
| depthconv | 0.04 | 1.09 | 0.05 | 0.05 | 0.35 | 0.16 | 0.05 | 0.04 |
| edn | 0.31 | 1.04 | 0.79 | 0.79 | 1.04 | 1.11 | 0.79 | 0.53 |
| huffbench | 21.79 | 25.26 | 25.02 | 25.00 | 25.12 | 25.49 | 24.67 | 22.07 |
| matmult-int* | 0.06 | 0.83 | 0.08 | 0.08 | 0.14 | 0.10 | 0.08 | 0.07 |
| md5sum | 1.49 | 4.20 | 4.20 | 4.16 | 4.41 | 5.12 | 3.86 | 1.58 |
| nettle-aes | 0.06 | 1.24 | 1.06 | 1.00 | 1.08 | 0.95 | 0.73 | 0.11 |
| nettle-sha256 | 0.03 | 1.74 | 1.01 | 1.01 | 1.75 | 1.76 | 0.19 | 0.04 |
| nsichneu | 0.11 | 45.05 | 45.05 | 45.05 | 25.53 | 27.39 | 5.01 | 5.82 |
| picojpeg | 3.48 | 8.09 | 8.09 | 8.08 | 8.74 | 9.34 | 5.91 | 3.80 |
| qrduino | 24.35 | 27.27 | 27.07 | 27.06 | 27.24 | 27.53 | 26.41 | 24.94 |
| sglib-combined | 27.47 | 32.78 | 32.77 | 32.76 | 32.21 | 32.51 | 31.29 | 28.90 |
| slre | 4.01 | 15.28 | 15.09 | 15.09 | 13.83 | 15.31 | 10.00 | 4.77 |
| statemate | 0.09 | 2.17 | 1.60 | 1.57 | 2.50 | 1.63 | 0.48 | 0.15 |
| tarfind* | 3.74 | 9.12 | 9.07 | 9.09 | 9.14 | 9.31 | 8.19 | 3.87 |
| ud | 2.16 | 18.78 | 18.78 | 18.60 | 18.83 | 19.12 | 17.78 | 3.17 |
| wikisort* | 6.80 | 7.74 | 7.70 | 7.69 | 8.07 | 8.16 | 7.25 | 6.86 |
| xgboost | 27.46 | 33.92 | 33.88 | 33.85 | 34.08 | 33.86 | 33.59 | 27.55 |
