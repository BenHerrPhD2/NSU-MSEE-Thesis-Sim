# E8 — two tasks time-sharing one predictor

Task A (measured) runs QA instructions, then task B (another benchmark, code placed in a separate address region) runs QB instructions, repeating until A finishes. Context-switch policies: **shared** = all state shared; **saveloop** = TAGE shared, loop predictor (156 bits) saved/restored per task; **flushall** = all dynamic state flushed at every switch; **flushsave** = TAGE flushed, loop predictor saved/restored per task; **flushkeep** = TAGE flushed, one loop predictor retained but shared by both tasks (E7 retention without per-task save). Bias hints (bias=0.99) use each task's own profile (same-input: optimistic).

## All benchmarks

Task A geomean conditional MPKI (each A paired with 2 different B tasks; 40 pairs).

| Config | Solo warm | Solo flush 10K | Solo flush 10K, loop retained (E7) | Quanta | shared | saveloop | flushall | flushsave | flushkeep |
|---|---:|---:|---:|---|---:|---:|---:|---:|---:|
| tage:B=8192 | 2.20 | 6.60 | — | RTOS 10K/10K | 2.59 | — | 6.60 | — | — |
| | | | | RTOS 100K/100K | 2.37 | — | 3.45 | — | — |
| | | | | ISR-like 10K/1K | 2.46 | — | 6.60 | — | — |
| tage:B=8192:loop=4 | 1.26 | 6.22 | 4.39 | RTOS 10K/10K | 1.80 | 1.52 | 6.22 | 4.40 | 5.73 |
| | | | | RTOS 100K/100K | 1.64 | 1.39 | 2.78 | 2.34 | 2.79 |
| | | | | ISR-like 10K/1K | 1.55 | 1.44 | 6.22 | 4.40 | 5.15 |
| tage:B=512:loop=4 | 4.56 | 8.04 | 6.43 | RTOS 10K/10K | 7.06 | 6.01 | 8.00 | 6.41 | 7.55 |
| | | | | RTOS 100K/100K | 5.67 | 5.16 | 5.70 | 5.24 | 5.73 |
| | | | | ISR-like 10K/1K | 6.15 | 5.49 | 8.00 | 6.41 | 7.09 |
| tage:B=8192:bias=0.99:loop=4 | 1.26 | 4.34 | 2.69 | RTOS 10K/10K | 1.79 | 1.44 | 4.31 | 2.66 | 3.44 |
| | | | | RTOS 100K/100K | 1.60 | 1.33 | 2.19 | 1.76 | 2.12 |
| | | | | ISR-like 10K/1K | 1.46 | 1.35 | 4.31 | 2.66 | 3.01 |

## Seeded subset (honest profile transfer)

Task A geomean conditional MPKI (each A paired with 2 different B tasks; 10 pairs).

| Config | Solo warm | Solo flush 10K | Solo flush 10K, loop retained (E7) | Quanta | shared | saveloop | flushall | flushsave | flushkeep |
|---|---:|---:|---:|---|---:|---:|---:|---:|---:|
| tage:B=8192 | 1.68 | 2.62 | — | RTOS 10K/10K | 1.85 | — | 2.63 | — | — |
| | | | | RTOS 100K/100K | 1.73 | — | 1.86 | — | — |
| | | | | ISR-like 10K/1K | 1.80 | — | 2.63 | — | — |
| tage:B=8192:loop=4 | 1.08 | 2.46 | 1.49 | RTOS 10K/10K | 1.49 | 1.14 | 2.47 | 1.51 | 2.10 |
| | | | | RTOS 100K/100K | 1.36 | 1.13 | 1.52 | 1.21 | 1.54 |
| | | | | ISR-like 10K/1K | 1.35 | 1.14 | 2.47 | 1.51 | 1.87 |
| tage:B=512:loop=4 | 1.68 | 2.85 | 1.85 | RTOS 10K/10K | 2.53 | 1.90 | 2.85 | 1.84 | 2.51 |
| | | | | RTOS 100K/100K | 2.09 | 1.74 | 1.99 | 1.69 | 2.03 |
| | | | | ISR-like 10K/1K | 2.12 | 1.74 | 2.85 | 1.84 | 2.27 |
| tage:B=8192:bias=0.99:loop=4 | 1.16 | 2.43 | 1.52 | RTOS 10K/10K | 1.48 | 1.19 | 2.43 | 1.52 | 1.98 |
| | | | | RTOS 100K/100K | 1.33 | 1.17 | 1.52 | 1.25 | 1.53 |
| | | | | ISR-like 10K/1K | 1.34 | 1.19 | 2.43 | 1.52 | 1.80 |

## Loop-predictor coverage for task A (1 KB TAGE+loop, RTOS 10K/10K, summed over pairs)

| Policy | A conds predicted by loop | loop accuracy |
|---|---:|---:|
| shared | 14.3% | 99.84% |
| saveloop | 18.3% | 99.89% |
| flushall | 13.5% | 99.78% |
| flushsave | 17.2% | 99.84% |
| flushkeep | 14.3% | 99.82% |

## Per-benchmark (1 KB TAGE+loop, RTOS 10K/10K, mean over the 2 partners)

| Task A | solo warm | shared | saveloop | flushall | flushsave | flushkeep | E7 retained |
|---|---:|---:|---:|---:|---:|---:|---:|
| aha-mont64 | 17.63 | 20.02 | 19.83 | 46.96 | 46.51 | 46.84 | 45.93 |
| coremark* | 12.34 | 12.56 | 12.49 | 17.01 | 16.70 | 16.76 | 16.72 |
| crc32* | 0.08 | 0.08 | 0.08 | 0.09 | 0.08 | 0.09 | 0.08 |
| depthconv | 0.04 | 0.17 | 0.04 | 1.09 | 0.05 | 0.81 | 0.05 |
| edn | 0.31 | 0.62 | 0.60 | 1.05 | 0.79 | 0.97 | 0.79 |
| huffbench | 21.79 | 22.55 | 22.39 | 25.27 | 25.02 | 25.18 | 25.02 |
| matmult-int* | 0.06 | 0.37 | 0.07 | 0.83 | 0.08 | 0.47 | 0.08 |
| md5sum | 1.49 | 1.66 | 1.60 | 4.24 | 4.24 | 4.24 | 4.20 |
| nettle-aes | 0.06 | 0.19 | 0.17 | 1.29 | 1.08 | 1.06 | 1.06 |
| nettle-sha256 | 0.03 | 0.06 | 0.03 | 1.64 | 0.99 | 1.64 | 1.01 |
| nsichneu | 0.11 | 0.26 | 0.18 | 45.09 | 45.09 | 45.09 | 45.05 |
| picojpeg | 3.48 | 4.25 | 4.25 | 8.08 | 8.08 | 8.08 | 8.09 |
| qrduino | 24.35 | 25.27 | 25.14 | 27.20 | 26.99 | 27.17 | 27.07 |
| sglib-combined | 27.47 | 28.82 | 28.82 | 32.73 | 32.73 | 32.73 | 32.77 |
| slre | 4.01 | 5.00 | 4.98 | 15.27 | 15.08 | 15.17 | 15.09 |
| statemate | 0.09 | 0.13 | 0.13 | 2.13 | 1.57 | 1.85 | 1.60 |
| tarfind* | 3.74 | 3.94 | 3.90 | 9.14 | 9.10 | 9.16 | 9.07 |
| ud | 2.16 | 2.44 | 2.28 | 18.66 | 18.70 | 18.67 | 18.78 |
| wikisort* | 6.80 | 7.04 | 7.02 | 7.74 | 7.70 | 7.71 | 7.70 |
| xgboost | 27.46 | 28.53 | 28.50 | 33.84 | 33.80 | 33.83 | 33.88 |
