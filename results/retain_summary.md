# E7 — partial retention (loop predictor kept powered across state loss)

Geomean conditional MPKI, 20 embedded benchmarks (-O2). Every F instructions all dynamic state is reset (TAGE/bimodal tables, global history, and the loop predictor unless 'loop retained'). Bias hints are in the instruction encoding and survive. Loop predictor = 156 bits, included in the budget.

## All benchmarks (bias hints from same-input profile: optimistic)

| Budget | Config | no flush | 1M | 100K | 10K |
|---|---|---:|---:|---:|---:|
| 0 | BTFN (stateless) | 20.68 | — | — | — |
| 64 B | TAGE | 6.51 | 6.49 | 7.05 | 8.93 |
| 64 B | TAGE+loop | 4.56 | 4.80 | 5.73 | 8.04 |
| 64 B | TAGE+loop, loop retained | 4.56 | 4.70 | 5.27 | 6.43 |
| 64 B | TAGE+bias+loop | 2.81 | 2.93 | 3.62 | 5.23 |
| 64 B | TAGE+bias+loop, loop retained | 2.81 | 2.82 | 3.07 | 3.55 |
| 64 B | TAGE+bias+hinted loop | 3.13 | 3.20 | 3.66 | 5.10 |
| 64 B | bimodal+bias | 7.17 | 7.37 | 7.34 | 7.54 |
| 256 B | TAGE | 4.51 | 4.72 | 5.39 | 7.99 |
| 256 B | TAGE+loop | 2.75 | 3.16 | 4.14 | 7.05 |
| 256 B | TAGE+loop, loop retained | 2.75 | 3.06 | 3.64 | 5.22 |
| 256 B | TAGE+bias+loop | 2.21 | 2.47 | 3.21 | 5.00 |
| 256 B | TAGE+bias+loop, loop retained | 2.21 | 2.38 | 2.73 | 3.36 |
| 256 B | TAGE+bias+hinted loop | 2.55 | 2.73 | 3.27 | 4.88 |
| 256 B | bimodal+bias | 7.16 | 7.36 | 7.34 | 7.54 |
| 1024 B | TAGE | 2.20 | 2.43 | 3.45 | 6.60 |
| 1024 B | TAGE+loop | 1.26 | 1.62 | 2.79 | 6.22 |
| 1024 B | TAGE+loop, loop retained | 1.26 | 1.54 | 2.34 | 4.39 |
| 1024 B | TAGE+bias+loop | 1.26 | 1.44 | 2.18 | 4.34 |
| 1024 B | TAGE+bias+loop, loop retained | 1.26 | 1.36 | 1.75 | 2.69 |
| 1024 B | TAGE+bias+hinted loop | 1.37 | 1.50 | 2.15 | 4.19 |
| 1024 B | bimodal+bias | 7.37 | 7.38 | 7.34 | 7.54 |

## Seeded subset (coremark, crc32, matmult-int, tarfind, wikisort): honest profile transfer

| Budget | Config | no flush | 1M | 100K | 10K |
|---|---|---:|---:|---:|---:|
| 0 | BTFN (stateless) | 8.48 | — | — | — |
| 64 B | TAGE | 3.65 | 3.67 | 3.76 | 4.12 |
| 64 B | TAGE+loop | 1.68 | 1.74 | 1.98 | 2.85 |
| 64 B | TAGE+loop, loop retained | 1.68 | 1.67 | 1.69 | 1.85 |
| 64 B | TAGE+bias+loop | 1.65 | 1.71 | 1.95 | 2.73 |
| 64 B | TAGE+bias+loop, loop retained | 1.65 | 1.65 | 1.67 | 1.78 |
| 64 B | TAGE+bias+hinted loop | 1.64 | 1.69 | 1.92 | 2.69 |
| 64 B | bimodal+bias | 4.37 | 4.38 | 4.41 | 4.44 |
| 256 B | TAGE | 3.45 | 3.45 | 3.57 | 4.03 |
| 256 B | TAGE+loop | 1.51 | 1.60 | 1.88 | 2.78 |
| 256 B | TAGE+loop, loop retained | 1.51 | 1.53 | 1.58 | 1.77 |
| 256 B | TAGE+bias+loop | 1.54 | 1.62 | 1.87 | 2.71 |
| 256 B | TAGE+bias+loop, loop retained | 1.54 | 1.56 | 1.60 | 1.75 |
| 256 B | TAGE+bias+hinted loop | 1.53 | 1.60 | 1.84 | 2.68 |
| 256 B | bimodal+bias | 4.37 | 4.38 | 4.41 | 4.44 |
| 1024 B | TAGE | 1.68 | 1.70 | 1.86 | 2.62 |
| 1024 B | TAGE+loop | 1.08 | 1.20 | 1.52 | 2.46 |
| 1024 B | TAGE+loop, loop retained | 1.08 | 1.11 | 1.21 | 1.49 |
| 1024 B | TAGE+bias+loop | 1.16 | 1.24 | 1.52 | 2.43 |
| 1024 B | TAGE+bias+loop, loop retained | 1.16 | 1.18 | 1.25 | 1.52 |
| 1024 B | TAGE+bias+hinted loop | 1.16 | 1.23 | 1.50 | 2.40 |
| 1024 B | bimodal+bias | 4.38 | 4.38 | 4.41 | 4.44 |

## Per-benchmark effect of retaining the loop predictor (1 KB TAGE+loop, flush every 10K)

| Benchmark | warm | flushed | flushed, loop retained | recovered |
|---|---:|---:|---:|---:|
| aha-mont64 | 17.63 | 46.99 | 45.93 | 4% |
| coremark* | 12.34 | 17.03 | 16.72 | 7% |
| crc32* | 0.08 | 0.09 | 0.08 | 68% |
| depthconv | 0.04 | 1.09 | 0.05 | 99% |
| edn | 0.31 | 1.04 | 0.79 | 35% |
| huffbench | 21.79 | 25.26 | 25.02 | 7% |
| matmult-int* | 0.06 | 0.83 | 0.08 | 98% |
| md5sum | 1.49 | 4.20 | 4.20 | 0% |
| nettle-aes | 0.06 | 1.24 | 1.06 | 15% |
| nettle-sha256 | 0.03 | 1.74 | 1.01 | 42% |
| nsichneu | 0.11 | 45.05 | 45.05 | 0% |
| picojpeg | 3.48 | 8.09 | 8.09 | 0% |
| qrduino | 24.35 | 27.27 | 27.07 | 7% |
| sglib-combined | 27.47 | 32.78 | 32.77 | 0% |
| slre | 4.01 | 15.28 | 15.09 | 2% |
| statemate | 0.09 | 2.17 | 1.60 | 27% |
| tarfind* | 3.74 | 9.12 | 9.07 | 1% |
| ud | 2.16 | 18.78 | 18.78 | -0% |
| wikisort* | 6.80 | 7.74 | 7.70 | 5% |
| xgboost | 27.46 | 33.92 | 33.88 | 1% |
