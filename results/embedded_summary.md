# Embedded branch-prediction study (Embench-IoT 2.x + CoreMark, RV64GC, -O2)

20 benchmarks, traces capped at 20M instructions, conditional-direction MPKI only.
All storage (tables, tags, histories, loop and corrector state) is charged inside the budget.
Profile input differs from the evaluation input only for: coremark, crc32, matmult-int, tarfind, wikisort; for the rest the profile is the evaluation run itself (an upper bound for hints).

## 1. Geomean / arithmetic-mean MPKI vs budget

| Variant | 64B | 256B | 1KB | 4KB | 8KB |
|---|---|---|---|---|---|
| bimodal | 9.37 / 19.36 | 9.02 / 17.98 | 8.32 / 16.69 | 7.41 / 16.52 | 7.41 / 16.52 |
| gshare | 8.00 / 18.76 | 6.22 / 13.70 | 5.16 / 10.95 | 3.53 / 8.62 | 3.44 / 8.23 |
| tage | 6.51 / 17.76 | 4.51 / 11.73 | 2.20 / 8.06 | 1.11 / 5.75 | 1.11 / 4.88 |
| gshare+loop=4 | 5.62 / 18.90 | 4.13 / 13.70 | 3.09 / 9.83 | 2.08 / 7.74 | 2.00 / 7.44 |
| tage+loop=4 | 4.56 / 18.02 | 2.75 / 11.52 | 1.26 / 7.67 | 0.63 / 5.45 | 0.64 / 4.64 |
| tage+loop=4+loophint=1 | 5.06 / 17.98 | 3.15 / 11.64 | 1.42 / 7.73 | 0.78 / 5.48 | 0.76 / 4.67 |
| gshare+bias=0.99 | 5.32 / 13.87 | 4.64 / 11.78 | 4.15 / 10.00 | 3.10 / 8.36 | 3.02 / 8.01 |
| tage+bias=0.99 | 4.60 / 13.67 | 3.87 / 11.41 | 2.17 / 8.13 | 1.10 / 5.79 | 1.15 / 4.92 |
| tage+bias=0.99+loop=4+loophint=1 | 3.13 / 13.50 | 2.55 / 11.21 | 1.37 / 7.77 | 0.73 / 5.50 | 0.73 / 4.71 |
| gshare+corr=1 | n/a | 6.35 / 16.44 | 4.48 / 10.55 | 3.10 / 8.23 | 2.90 / 7.77 |
| tage+corr=1 | n/a | 5.15 / 15.46 | 2.10 / 7.96 | 1.11 / 5.72 | 1.09 / 4.88 |

Static baselines: not-taken 62.06 / 74.22; BTFN 20.68 / 34.30 (geo / arith).

## 2. Per-benchmark MPKI at 1 KB (8192 bits)

| Benchmark | cond/KI | BTFN | bimodal | gshare | TAGE-lite | TAGE+loop | TAGE+loop+hint | TAGE+bias | TAGE+corr |
|---|---|---|---|---|---|---|---|---|---|
| aha-mont64 | 199 | 57.42 | 44.42 | 21.94 | 16.86 | 17.63 | 17.90 | 17.52 | 16.07 |
| coremark* | 176 | 34.94 | 20.07 | 18.87 | 13.38 | 12.34 | 12.25 | 14.23 | 13.77 |
| crc32* | 44 | 0.52 | 0.15 | 0.14 | 0.09 | 0.08 | 0.08 | 0.09 | 0.09 |
| depthconv | 107 | 46.40 | 15.79 | 0.69 | 0.64 | 0.04 | 0.04 | 0.64 | 0.64 |
| edn | 102 | 3.82 | 3.35 | 2.89 | 1.59 | 0.31 | 0.52 | 1.59 | 1.57 |
| huffbench | 207 | 33.26 | 32.85 | 25.35 | 24.05 | 21.79 | 22.60 | 24.05 | 23.33 |
| matmult-int* | 125 | 6.81 | 6.24 | 6.22 | 0.40 | 0.06 | 0.12 | 0.40 | 0.39 |
| md5sum | 100 | 18.46 | 4.96 | 1.65 | 1.54 | 1.49 | 1.54 | 1.54 | 1.57 |
| nettle-aes | 16 | 4.05 | 1.19 | 0.76 | 0.11 | 0.06 | 0.11 | 0.11 | 0.11 |
| nettle-sha256 | 10 | 2.95 | 1.03 | 0.33 | 0.06 | 0.03 | 0.06 | 0.06 | 0.06 |
| nsichneu | 344 | 83.78 | 3.65 | 12.54 | 0.24 | 0.11 | 0.11 | 0.20 | 0.25 |
| picojpeg | 91 | 39.67 | 6.02 | 5.16 | 3.35 | 3.48 | 3.20 | 3.42 | 3.37 |
| qrduino | 143 | 51.86 | 35.86 | 27.26 | 24.93 | 24.35 | 24.35 | 25.02 | 25.25 |
| sglib-combined | 197 | 74.37 | 37.82 | 31.01 | 27.35 | 27.47 | 27.51 | 27.33 | 28.24 |
| slre | 192 | 57.71 | 14.73 | 8.53 | 3.78 | 4.01 | 4.00 | 3.81 | 3.11 |
| statemate | 94 | 47.47 | 4.72 | 4.69 | 0.60 | 0.09 | 0.09 | 0.58 | 0.59 |
| tarfind* | 110 | 19.67 | 10.79 | 5.78 | 3.97 | 3.74 | 3.72 | 4.17 | 3.91 |
| ud | 153 | 46.58 | 46.05 | 9.31 | 3.45 | 2.16 | 2.16 | 3.01 | 1.72 |
| wikisort* | 84 | 18.17 | 7.67 | 7.39 | 6.94 | 6.80 | 6.87 | 6.93 | 6.85 |
| xgboost | 119 | 37.98 | 36.43 | 28.49 | 27.86 | 27.46 | 27.44 | 27.93 | 28.25 |

`*` = profile input differs from evaluation input.

## 3. Effect of each add-on (geomean MPKI change vs the same base at the same budget)

| Add-on | 64B | 256B | 1KB | 4KB | 8KB |
|---|---|---|---|---|---|
| gshare+loop | -29.7% (8/20 better) | -33.5% (16/20 better) | -40.1% (18/20 better) | -41.1% (19/20 better) | -41.9% (17/20 better) |
| tage+loop | -30.0% (9/20 better) | -39.0% (12/20 better) | -42.6% (16/20 better) | -43.3% (18/20 better) | -42.0% (19/20 better) |
| tage+loop+hint | -22.3% (8/20 better) | -30.3% (13/20 better) | -35.3% (17/20 better) | -29.9% (14/20 better) | -31.1% (16/20 better) |
| gshare+bias | -33.5% (19/20 better) | -25.4% (19/20 better) | -19.6% (19/20 better) | -12.1% (19/20 better) | -12.2% (19/20 better) |
| tage+bias | -29.3% (17/20 better) | -14.2% (17/20 better) | -1.0% (11/20 better) | -1.0% (14/20 better) | +3.5% (13/20 better) |
| gshare+corr | n/a (does not fit) | +2.2% (4/20 better) | -13.3% (16/20 better) | -12.2% (19/20 better) | -15.7% (18/20 better) |
| tage+corr | n/a (does not fit) | +14.0% (6/20 better) | -4.2% (10/20 better) | -0.5% (11/20 better) | -1.8% (13/20 better) |

## 4. Seeded-input subset only (honest profile transfer)

| Variant @1KB | geomean MPKI (crc32, matmult-int, tarfind, wikisort, coremark) |
|---|---|
| tage | 1.68 |
| tage+loop=4 | 1.08 |
| tage+loop=4+loophint=1 | 1.23 |
| tage+bias=0.99 | 1.72 |
| tage+bias=0.99+loop=4+loophint=1 | 1.16 |

## 5. Cycle model (assumed CPI0 and penalty per core class; arithmetic-mean MPKI)

CPI = CPI0 + MPKI/1000 x penalty. Shown: % cycles lost to conditional mispredictions.

| Core class (CPI0, penalty) | BTFN | bimodal 256B | gshare 1KB | TAGE 1KB | TAGE+loop+hint 1KB | TAGE 8KB |
|---|---|---|---|---|---|---|
| MCU 2-3 stage (Ibex/E2-class) (1.0, 2) | 6.4% | 3.5% | 2.1% | 1.6% | 1.5% | 1.0% |
| 4-5 stage in-order (CV32E40P/E31/M4-class) (1.0, 3) | 9.3% | 5.1% | 3.2% | 2.4% | 2.3% | 1.4% |
| superscalar in-order 8-9 stage (VeeR EH1/M7/M85-class) (0.7, 7) | 25.5% | 15.2% | 9.9% | 7.5% | 7.2% | 4.6% |

## 6. Compiler sensitivity: -Os vs -O2 (geomean MPKI, base families)

| Variant | -O2 | -Os |
|---|---|---|
| btfn@- | 20.68 | 30.89 |
| bimodal@2048 | 9.02 | 9.59 |
| gshare@8192 | 5.16 | 5.80 |
| tage@8192 | 2.20 | 2.22 |
| tage+loop=4@8192 | 1.26 | 1.78 |
| tage@65536 | 1.11 | 1.25 |

## 7. Storage actually used (bits) for the 1 KB TAGE-lite configuration

`tage bim1024 169@4 169@11 169@32 tag8` = 8168 bits; with loop=4: base 8020 + loop 156 bits.
