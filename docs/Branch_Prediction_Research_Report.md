# Branch Prediction for Embedded Processors: Architectures, Workloads, and Measured Priorities

**Prepared by:** Ben Herr
**Date:** December 11, 2026
**Scope:** conditional-branch direction prediction for microcontroller and embedded application cores (64 B – 8 KB of predictor storage), measured on Embench-IoT and CoreMark compiled for RISC-V.

---

## Summary

This report replaces the earlier server-class study ("Beyond TAGE"), whose central result was negative: a sparse, confidence-gated corrector added to a 32–64 KB TAGE-SC-L-style predictor gave no net gain on real programs (Appendix A). Embedded cores change the problem. Predictor budgets are 100–1,000× smaller, mispredict penalties are 1–7 cycles instead of 15–20, many cores ship no dynamic predictor at all, and timing predictability, energy, and code size (`-Os`) matter as much as average speed. The approach was rebuilt around those constraints: 20 embedded benchmarks, a RISC-V tracing path, and a simulator of embedded-sized predictors that charges every bit of state against the budget.

**Main findings (simulation, conditional-direction MPKI, geomean over 20 benchmarks unless noted):**

1. **Any dynamic predictor beats static prediction by a wide margin.** Backward-taken/forward-not-taken (BTFN) gives 20.7 MPKI; a 64-byte TAGE-lite gives 6.5; a 1 KB TAGE-lite gives 2.2. Not-taken (no predictor) gives 62.1.
2. **A small loop predictor is the best use of the next few bits.** Adding a 4-entry loop predictor (156 bits) cuts geomean MPKI by about 30–43% at every budget from 64 B to 8 KB, for both gshare and TAGE-lite (16 of 20 benchmarks better at 1 KB with TAGE-lite).
3. **TAGE-lite is the right base from about 256 B upward.** At 1 KB it gives 2.20 MPKI against 5.16 for gshare and 8.32 for bimodal. Its cost is energy and lookup width: it reads 24–54 bits per prediction against 2 bits for bimodal/gshare.
4. **Profile-guided static hint bits matter only at the smallest budgets.** Hinting branches that are ≥99% biased in a profile cuts MPKI by 29–34% at 64 B but by about 1% at 1 KB with TAGE-lite, and makes it 3.5% worse at 8 KB. Hints are an alternative to storage, not an addition to a well-sized predictor.
5. **The Plan 1 corrector still does not earn its storage.** Scaled to 1,260 bits it is not usable at 64 B, hurts at 256 B (+14% MPKI on TAGE-lite), and is within ±4% of TAGE-lite at 1–8 KB, better on only 10–13 of 20 benchmarks. It helps gshare (−12% to −16% at 1–8 KB), but TAGE-lite+loop is better than gshare+corrector at the same budget.
6. **The cost of mispredictions depends mostly on pipeline depth.** Under an assumed linear CPI model, BTFN loses about 6% of cycles on a 2–3-stage MCU and about 26% on an 8–9-stage dual-issue core. A 1 KB TAGE-lite reduces those losses to 1.6% and 7.5%.

**Recommendation:** for MCU-class cores (Ibex, CV32E40P, Cortex-M4 class), measure whether a 64–256 B predictor with a 4-entry loop predictor pays for its area against the 2–3-cycle taken-branch penalty, and treat profile hint bits as the low-area alternative. For deeper embedded cores (SiFive E3/E7, VeeR EH1, Cortex-M7 class, CVA6), the evidence favors replacing gshare or bimodal tables with a 1 KB TAGE-lite plus loop predictor before investing in correctors. The research priority shifts from "new information for TAGE" (server) to **loop structure and storage efficiency** (embedded).

All numbers come from the accompanying prototype (`branch_predictor_prototype`, files `results/embedded_summary.md` and `results/embedded_raw.csv`). They come from functional trace simulation, not RTL or silicon.

---

## 1. Why embedded branch prediction is a different problem

| Dimension | Server / desktop (previous study) | Embedded (this study) |
|---|---|---|
| Direction-predictor storage | 32–64 KB+ | 0 B (static) to ~8 KB |
| Mispredict penalty | ~15–20+ cycles | ~1–3 cycles (MCU), ~5–8 cycles (dual-issue / application-class embedded) |
| Typical baseline | TAGE-SC-L variants | none, BTFN, bimodal, gshare, small BHT |
| Workload | large code, deep call graphs, interpreters, databases | small kernels: DSP, crypto, control/state machines, parsing, compression |
| Code generation | `-O2`/`-O3`, PGO common | `-Os` common, code-size limited, often no profile |
| Other constraints | throughput | worst-case execution time (WCET) analysis, energy per operation, area |

Three consequences shaped the method:

- **Budgets must be accounted for down to individual bits.** At 64 B, history registers, tags, and loop-predictor fields are a large share of the budget. The simulator charges all of them.
- **Static and profile-guided schemes are serious competitors.** Many embedded cores ship without a dynamic predictor, so "add a predictor" is itself the decision to evaluate.
- **Loops dominate.** Embedded kernels spend most of their time in counted loops. Some embedded ISAs and cores add hardware loops for this reason (Section 2), so loop handling has to be compared explicitly.

## 2. Embedded processor landscape (prediction-relevant features)

Only features confirmed in primary documentation are listed. Where documentation does not state a figure, the table says so.

| Core | Class | Branch handling (documented) | Source |
|---|---|---|---|
| lowRISC **Ibex** | 2-stage RV32 MCU | No predictor by default. Taken branches stall 2–N cycles (1–N with the optional branch-target ALU). An optional `BranchPredictor` parameter (default 0) is marked *experimental* and not verified to the standard of the rest of the core. | [1], [2] |
| OpenHW **CV32E40P** | 4-stage RV32 MCU | No branch prediction. Branches resolve in EX; a taken branch costs 3 cycles (4 for a misaligned non-compressed target). Optional CORE-V hardware loops remove branch overhead for small loops. | [3] |
| Arm **Cortex-M4** | 3-stage Armv7E-M MCU | No dynamic predictor; branch speculation fetches the target from decode. Taken branches cost a pipeline refill. | [4] |
| SiFive **E31** (FE310-G002) | 5-stage RV32 embedded | 40-entry BTB, 128-entry branch history table, 2-entry return-address stack (configuration in FE310-G002). | [5] |
| Arm **Cortex-M7** | 6-stage dual-issue Armv7E-M | Prefetch unit with a 64-entry branch target address cache (BTAC); falls back to static prediction when the BTAC is disabled (`ACTLR.DISBTACREAD`). | [6], [7] |
| CHIPS Alliance **VeeR EH1** | 9-stage dual-issue RV32 | Dynamic predictor in the fetch unit with build-time-configurable BTB size (`veer.config`). The public reference manual does not document the direction-predictor algorithm or table sizes. | [8], [9] |
| OpenHW **CVA6** | 6-stage RV64/RV32 application | Configurable `BTBEntries`, `BHTEntries`, `RASDepth`, `BPType` (bimodal BHT or private-history BHT). The cv64a6_imafdch_sv39 configuration uses 32 BTB, 128 BHT, 2 RAS entries; some 32-bit configurations use 0 BTB entries and 32 BHT entries. | [10], [11], [12] |

**What the landscape implies.** Shipped embedded predictors range from none to a few hundred two-bit counters (a 128-entry BHT is 32 bytes of direction state). None of the documented cores ships a TAGE-class direction predictor. The simulated design space below therefore starts at 0 B and spans 64 B – 8 KB, which brackets every core in the table.

## 3. Method

### 3.1 Workloads

- **Embench-IoT 2.x**, all 19 programs in the suite, plus **EEMBC CoreMark** (performance run), 20 benchmarks in total [13], [14].
- Cross-compiled with GCC 12.2 for **RV64GC** (`-march=rv64gc -mabi=lp64d`), statically linked, at `-O2` (main study) and `-Os` (sensitivity). Embench was built at scale factor 4. Script: `scripts/build_embedded.sh`.
- **Inputs.** A small runtime hook (`EMB_SEED`) reseeds the benchmark's random generator, so profile and evaluation runs use the *same binary* (same PCs) with different data. The seed changes input data only for crc32, matmult-int, tarfind, wikisort, and CoreMark. For the other 15 benchmarks the profile run is identical to the evaluation run, so profile-guided results for them are an **upper bound**. Section 4.4 reports the 5 honestly seeded benchmarks separately.

### 3.2 Tracing

The QEMU user-mode branch-tracing plugin from the earlier study was extended to RISC-V: it classifies conditional branches, `jal`/`jalr` calls and returns (via link registers x1/x5), and records the static target of not-taken conditionals so the simulator can tell backward from forward branches. Each trace covers the first 20M instructions (CoreMark reaches the cap; the other benchmarks run 1–19M instructions to completion). Script: `scripts/gen_embedded_traces.sh`.

### 3.3 Simulated predictors (`bin/embsim`, `src/embsim.cc`)

| Family | Description |
|---|---|
| `nt`, `btfn` | Static not-taken; static backward-taken/forward-not-taken. No storage. |
| `bimodal` | PC-indexed 2-bit counters. |
| `gshare` | Global history XOR PC, 2-bit counters; the history register is charged. |
| `tage` (TAGE-lite) | Bimodal base plus 2–4 tagged tables with geometric history lengths (for example, 1 KB = bimodal 1,024 + 3×169 entries at histories 4/11/32, 8-bit tags = 8,168 bits). Sized to the largest configuration that fits. |
| `+loop=4` | 4-entry fully associative loop predictor on backward branches (156 bits). |
| `+loophint` | Loop predictor allocated only for profile-identified constant-trip loops, with the profiled trip count preinstalled. |
| `+bias=0.99` | Profile-guided static hint bit for branches with ≥64 profile executions and ≥99% bias. Hinted branches bypass the dynamic tables. Hint bits live in the instruction encoding and are not charged. |
| `+corr=1` | The Plan 1 sparse confidence-gated corrector scaled down (16×2 admission table, 4 perceptron entries, 64-bit history window), costing 1,260 bits. |

**Budget rule.** Every table, tag, counter, history register, loop-predictor field, and corrector field is charged inside the stated budget, and the base predictor shrinks to pay for add-ons. Budgets: 512, 2,048, 8,192, 32,768, and 65,536 bits (64 B, 256 B, 1 KB, 4 KB, 8 KB).

**Metric.** Conditional-direction mispredictions per 1,000 instructions (MPKI), cold start, full trace. The suite figure is the geometric mean. Arithmetic means appear in `results/embedded_summary.md` because a few high-MPKI benchmarks dominate them.

**Cycle model (assumption).** QEMU traces have no timing, so cycle impact is estimated as CPI = CPI₀ + MPKI/1000 × penalty with three illustrative core classes: 2–3-stage MCU (CPI₀ 1.0, penalty 2), 4–5-stage in-order (1.0, 3), and 8–9-stage dual-issue (0.7, 7). Penalties are chosen to be in line with Section 2, not taken from any one core's documentation.

Reproduce with: `scripts/build_embedded.sh`, `scripts/gen_embedded_traces.sh`, `make bin/embsim`, `python3 scripts/exp_embedded.py`.

## 4. Results

### 4.1 Budget curve

![Geomean MPKI vs storage](branch_predictor_prototype/results/embedded_mpki_vs_budget.png)

*Figure 1. Geomean conditional MPKI vs direction-predictor storage (file `results/embedded_mpki_vs_budget.png`). Dashed line: BTFN.*

| Predictor (geomean MPKI) | 64 B | 256 B | 1 KB | 4 KB | 8 KB |
|---|---|---|---|---|---|
| bimodal | 9.37 | 9.02 | 8.32 | 7.41 | 7.41 |
| gshare | 8.00 | 6.22 | 5.16 | 3.53 | 3.44 |
| TAGE-lite | 6.51 | 4.51 | 2.20 | 1.11 | 1.11 |
| gshare + loop | 5.62 | 4.13 | 3.09 | 2.08 | 2.00 |
| **TAGE-lite + loop** | 4.56 | **2.75** | **1.26** | **0.63** | **0.64** |
| TAGE-lite + bias hints | 4.60 | 3.87 | 2.17 | 1.10 | 1.15 |
| **TAGE-lite + bias hints + loop (hinted)** | **3.13** | 2.55 | 1.37 | 0.73 | 0.73 |
| TAGE-lite + corrector | does not fit | 5.15 | 2.10 | 1.11 | 1.09 |

Static: not-taken 62.06, BTFN 20.68.

- **Static → dynamic is the largest step.** Even 64 B cuts geomean MPKI 3–4× relative to BTFN.
- **Returns flatten above 4 KB.** TAGE-lite reaches 1.11 MPKI at 4 KB and stays there at 8 KB. Bimodal saturates at 4 KB. For these workloads, 4 KB is past the useful range, and 1 KB captures most of the benefit.
- **Bimodal barely improves with storage** (9.4 → 7.4). Its misses come from branches whose direction depends on history, not from aliasing.

### 4.2 Effect of each add-on (same base, same total budget)

| Add-on | 64 B | 256 B | 1 KB | 4 KB | 8 KB |
|---|---|---|---|---|---|
| gshare + loop | −29.7% (8/20) | −33.5% (16/20) | −40.1% (18/20) | −41.1% (19/20) | −41.9% (17/20) |
| TAGE-lite + loop | −30.0% (9/20) | −39.0% (12/20) | −42.6% (16/20) | −43.3% (18/20) | −42.0% (19/20) |
| TAGE-lite + loop (profile-hinted) | −22.3% (8/20) | −30.3% (13/20) | −35.3% (17/20) | −29.9% (14/20) | −31.1% (16/20) |
| gshare + bias hints | −33.5% (19/20) | −25.4% (19/20) | −19.6% (19/20) | −12.1% (19/20) | −12.2% (19/20) |
| TAGE-lite + bias hints | −29.3% (17/20) | −14.2% (17/20) | −1.0% (11/20) | −1.0% (14/20) | +3.5% (13/20) |
| gshare + corrector | does not fit | +2.2% (4/20) | −13.3% (16/20) | −12.2% (19/20) | −15.7% (18/20) |
| TAGE-lite + corrector | does not fit | +14.0% (6/20) | −4.2% (10/20) | −0.5% (11/20) | −1.8% (13/20) |

*Geomean MPKI change; parentheses give the number of benchmarks with fewer mispredictions. Negative is better.*

**Loop predictor.** Loop predictors are the most robust add-on. The gain comes from loops with constant trip counts that exceed what a short history can capture: depthconv (0.64 → 0.04 MPKI at 1 KB), statemate (0.60 → 0.09), matmult-int (0.40 → 0.06), and edn (1.59 → 0.31). At 64 B, the 156 loop bits displace a large share of the tables, so fewer benchmarks improve (8–9/20), but the geomean still drops about 30%.

**Profile-hinted loop predictor is worse than the plain one.** Restricting allocation to profile-identified constant-trip loops and preinstalling trip counts lost about 7–13 percentage points of the reduction, even though the profile is the evaluation run itself for 15 benchmarks. A likely explanation, not verified, is that the dynamic loop predictor also captures loops whose trip count varies between executions but repeats for long stretches, and the hinted version never allocates those. **A software-assisted loop predictor (Plan 3 of the earlier report) does not beat a hardware one in this setting.**

**Static bias hints.** About 31% of dynamic conditional branches are hinted at ≥99% bias, and only 0.29% of hinted executions mispredict. Removing them from tiny tables relieves aliasing, which is why hints help most at 64 B (−29% to −34%). Once the tables are large enough (≥1 KB TAGE-lite), the dynamic predictor already gets these branches right, and the hint's inability to adapt costs slightly more than it saves (+3.5% at 8 KB). Combined with a loop predictor, hints give the best 64 B result (3.13 MPKI, about half of plain TAGE-lite at 64 B).

**Plan 1 corrector, scaled down.** The corrector consumes 1,260 bits, which is 62% of a 256 B budget, and the TAGE-lite base shrinks to bim98 + 2×26 tagged entries, so the net effect is a loss. At 1–8 KB it is close to neutral on TAGE-lite (−4.2% to −1.8%, with as many losses as wins). It helps gshare more because gshare lacks long-history correlation, but TAGE-lite+loop at 1 KB (1.26) beats gshare+corrector at 8 KB (2.90). The earlier server-class verdict carries over: **the corrector is not a good use of storage when a TAGE-style base is available.**

### 4.3 Per-benchmark behavior at 1 KB

![Per-benchmark MPKI at 1 KB](branch_predictor_prototype/results/embedded_per_bench_1kb.png)

*Figure 2. Per-benchmark conditional MPKI at 1 KB, symmetric-log scale (file `results/embedded_per_bench_1kb.png`).*

| Benchmark | Cond. branches / KI | BTFN | gshare | TAGE-lite | TAGE-lite + loop |
|---|---|---|---|---|---|
| aha-mont64 | 199 | 57.42 | 21.94 | 16.86 | 17.63 |
| coremark* | 176 | 34.94 | 18.87 | 13.38 | 12.34 |
| huffbench | 207 | 33.26 | 25.35 | 24.05 | 21.79 |
| nsichneu | 344 | 83.78 | 12.54 | 0.24 | 0.11 |
| qrduino | 143 | 51.86 | 27.26 | 24.93 | 24.35 |
| sglib-combined | 197 | 74.37 | 31.01 | 27.35 | 27.47 |
| slre | 192 | 57.71 | 8.53 | 3.78 | 4.01 |
| ud | 153 | 46.58 | 9.31 | 3.45 | 2.16 |
| xgboost | 119 | 37.98 | 28.49 | 27.86 | 27.46 |
| statemate | 94 | 47.47 | 4.69 | 0.60 | 0.09 |
| depthconv | 107 | 46.40 | 0.69 | 0.64 | 0.04 |

*Selected rows; all 20 rows and all variants are in `results/embedded_summary.md` §2. `*` = profile input differs from evaluation input.*

The benchmarks fall into three groups:

- **Solved by any history predictor**: nsichneu (a large state machine, 344 branches/KI), statemate, depthconv, crc32, nettle-*, matmult-int. TAGE-lite+loop is below 0.15 MPKI. These benchmarks need a dynamic predictor, but they do not distinguish between good ones.
- **Loop-sensitive**: edn, ud, depthconv, statemate, huffbench. The loop predictor is the difference.
- **Data-dependent residue**: aha-mont64 (carry chains), huffbench, qrduino, sglib-combined (sorting and lists), xgboost (tree traversal), CoreMark. These stay at 12–28 MPKI at 1 KB and drop only modestly at 8 KB. They are the embedded counterpart of the server study's "hard branches". Their misses depend on data values, so neither more history nor a corrector helps much.

### 4.4 Profile transfer (honest subset)

For the 5 benchmarks whose profile input differs from the evaluation input (geomean MPKI at 1 KB): TAGE-lite 1.68, +loop 1.08, +loop (hinted) 1.23, +bias hints 1.72, +bias hints + hinted loop 1.16. With genuinely different inputs, hints again fail to beat the plain dynamic loop predictor. The suite-wide hint results for the other 15 benchmarks should be read as optimistic.

### 4.5 Compiler sensitivity (`-Os` vs `-O2`)

| Predictor (geomean MPKI) | -O2 | -Os |
|---|---|---|
| BTFN | 20.68 | 30.89 |
| bimodal 256 B | 9.02 | 9.59 |
| gshare 1 KB | 5.16 | 5.80 |
| TAGE-lite 1 KB | 2.20 | 2.22 |
| TAGE-lite + loop 1 KB | 1.26 | 1.78 |
| TAGE-lite 8 KB | 1.11 | 1.25 |

Code-size optimization hurts static prediction most (+49% for BTFN), consistent with less loop rotation and fewer laid-out fall-through paths. TAGE-lite is nearly insensitive. The loop predictor gains less at `-Os` (1.78 vs 1.26). This is relevant because `-Os` is the common embedded build, and it widens the gap between static and dynamic prediction.

### 4.6 Estimated cycle impact (assumed model, arithmetic-mean MPKI)

Share of cycles lost to conditional mispredictions:

| Core class (CPI₀, penalty) | BTFN | bimodal 256 B | gshare 1 KB | TAGE-lite 1 KB | TAGE-lite + hinted loop 1 KB | TAGE-lite 8 KB |
|---|---|---|---|---|---|---|
| 2–3-stage MCU (1.0, 2) | 6.4% | 3.5% | 2.1% | 1.6% | 1.5% | 1.0% |
| 4–5-stage in-order (1.0, 3) | 9.3% | 5.1% | 3.2% | 2.4% | 2.3% | 1.4% |
| 8–9-stage dual-issue (0.7, 7) | 25.5% | 15.2% | 9.9% | 7.5% | 7.2% | 4.6% |

On a 2–3-stage MCU, the whole difference between BTFN and an 8 KB TAGE-lite is about 5% of cycles, so a dynamic predictor must be very cheap in area and energy to be worthwhile. On a dual-issue 8–9-stage core, moving from a 256 B bimodal to a 1 KB TAGE-lite recovers about 8% of cycles. This model ignores taken-branch fetch bubbles, BTB misses, and returns, which add to the cost of every row and most of all to the static ones.

### 4.7 Hardware cost beyond storage

- **Read width per prediction:** bimodal and gshare read one 2-bit counter. TAGE-lite reads 24 bits at 64–256 B, 38 bits at 1 KB, and 54 bits at 8 KB (all banks, tags, and counters in parallel). Per-prediction energy therefore grows faster than storage, and an energy-constrained MCU design should weigh this against the MPKI gain.
- **Lookup latency:** TAGE-lite needs folded-history hashing and a tag compare before the prediction is ready. Single-cycle predictor latency at MCU clock rates is plausible but not demonstrated here.
- **Timing analyzability:** history-based predictors make WCET analysis harder than static or bimodal schemes. Profile hint bits and loop predictors with preinstalled trip counts are deterministic, which is an argument for them that does not show up in MPKI.

## 5. Recommendations by core class

| Core class | Recommended direction predictor | Rationale (from Section 4) |
|---|---|---|
| 2–3-stage MCU (Ibex, Cortex-M0/M3/M4 class) | Static BTFN with **profile hint bits**, optionally a 64 B TAGE-lite or gshare with a 4-entry loop predictor | Only ~5% of cycles are at stake. Hints are free in storage and deterministic for WCET. 64 B with hints and loop reaches 3.1 MPKI against 20.7 for BTFN. |
| 4–5-stage in-order (CV32E40P, SiFive E31 class) | 256 B TAGE-lite + loop (2.75 MPKI), or gshare + loop if read energy dominates | Replaces a 128-entry BHT-class design. The loop predictor is the cheapest large gain. |
| 8–9-stage dual-issue (VeeR EH1, Cortex-M7 class) and CVA6 | 1 KB TAGE-lite + loop (1.26 MPKI); 4 KB is the upper limit of useful size | Mispredictions cost 7–25% of cycles. Gains flatten above 4 KB. |
| All | Skip the Plan 1 corrector; do not rely on software loop hints alone | Corrector: neutral to negative on TAGE-lite. Hinted loops: worse than hardware loops. |

## 6. Revised research plan

| Priority | Experiment | Question | Status |
|---|---|---|---|
| E1 | **Timed RTL-level evaluation of TAGE-lite + loop at 256 B / 1 KB** in an open core (CVA6's BHT slot or VeeR EH1's predictor) | Does the MPKI gain survive single-cycle lookup, and what are the area and energy? | Not started; needs RTL and synthesis |
| E2 | **Hardware loops vs loop predictor**: compare CORE-V hardware loops (compiler-emitted) with the 4-entry loop predictor on the same benchmarks | Is ISA-level loop support a cheaper substitute? | Not started; needs a toolchain with hardware-loop support |
| E3 | **Hint bits with honest profiles**: a richer seeded-input set for all 20 benchmarks, plus cross-benchmark training | How much of the 64 B hint gain survives realistic profile mismatch? | Partially done (5 benchmarks, Section 4.4) |
| E4 | **Data-dependent residue** (aha-mont64, huffbench, qrduino, sglib, xgboost, CoreMark) | Can if-conversion or predication in the compiler remove these misses more cheaply than prediction? | Not started |
| E5 | **WCET-aware predictors**: analyzable static + loop predictors versus TAGE-lite | What is the average-case cost of keeping prediction analyzable? | Not started |
| — | Plan 1 sparse corrector | — | Dropped: no gain in either the server or embedded setting |

## 7. Limits of this evaluation

- **Functional simulation only.** There is no timing, no predictor latency, and no wrong-path effects. The cycle model in Section 4.6 is an illustrative assumption.
- **Direction prediction only.** BTB, return stack, and indirect jumps are not modelled, and these matter on embedded cores where a taken branch with a BTB miss still costs a redirect.
- **RV64GC, not RV32.** The cores in Section 2 are mostly RV32 or Arm Thumb-2. Instruction mix and branch counts per instruction will differ somewhat, although Embench's control structure does not depend on word size.
- **Short runs.** Embench at scale factor 4 runs 1–19M instructions, CoreMark is capped at 20M, and every run starts cold. Embedded firmware with interrupts, context switches, and an RTOS was not modelled.
- **Profile identity.** For 15 of 20 benchmarks, the profile equals the evaluation run (Section 3.1).
- **Simulator predictors.** TAGE-lite is this prototype's own small TAGE, not a published configuration, and was not tuned per budget beyond fitting the storage.
- **Core facts.** Section 2 lists only documented features. Unpublished predictor internals (VeeR EH1 direction tables, Arm Cortex-M7 direction state) are not compared.

---

## Appendix A: Server-class results from the earlier study (for reference)

The earlier study evaluated three ideas against a 32–64 KB TAGE-SC-L-style baseline on 12 SPEC CPU2006-derived ChampSim traces, 7 real x86-64 programs traced under QEMU, and 3 synthetic patterns. The details remain in `branch_predictor_prototype/results/summary.md` and `results/followup_summary.md`.

| Experiment | Result on real programs | Verdict |
|---|---|---|
| Plan 1 sparse confidence-gated corrector (3% of a 32 KB budget) | Suite-mean MPKI change between −0.04% and +0.20% at 32 / 64 KB; overrides 57–61% correct; gem5 O3 run 0.4% worse MPKI, 0.12% lower IPC | No-go |
| Bias-free history filtering (192 configurations) | ChampSim −0.36% / −0.40%, QEMU −0.13% / −1.10% | No gain |
| Whisper-style offline hints | ChampSim −0.05% / +0.10%, QEMU +0.71% / +0.57% | Within noise except two programs |
| Offline Plan 1 map | ChampSim −0.92% / −0.43%, QEMU +0.92% / +0.71% (sqlite +5.4%) | Helps only where profile and evaluation code overlap |
| Runahead feasibility | 79% of mispredictions depend on a stride-unpredictable load; 15% have a short, repeatable chain | Runahead alone helps a minority |

*Percentages are mean per-trace MPKI reductions against the equal-budget baseline (positive = better), except the Plan 1 row, where a positive change means worse.*

**Link to the embedded results.** Both settings point the same way. At large budgets, the remaining misses are data-dependent and resist more history. At embedded budgets, the gains come from basic structure (any dynamic state, loops, and storage efficiency), not from correlation tricks.

---

## References

1. lowRISC, *Ibex Documentation — Core Integration (Parameters: `BranchPredictor`)*. <https://ibex-core.readthedocs.io/en/latest/02_user/integration.html>
2. lowRISC, *Ibex Documentation — Pipeline Details*. <https://ibex-core.readthedocs.io/en/latest/03_reference/pipeline_details.html>
3. OpenHW Group, *CV32E40P User Manual — Pipeline Details* (and CORE-V hardware loops). <https://docs.openhwgroup.org/projects/cv32e40p-user-manual/en/latest/pipeline.html>
4. Arm, *Cortex-M4 Processor Datasheet*. <https://www.arm.com/-/media/Arm%20Developer%20Community/PDF/Processor%20Datasheets/Arm%20Cortex-M4%20Processor%20Datasheet.pdf>
5. SiFive, *FE310-G002 Preliminary Datasheet*, §3.2 (E31 Core Complex). <https://pages.hmc.edu/harris/class/e85/fe310-g002-ds.pdf>
6. Arm, *Cortex-M7 Processor Technical Reference Manual (DDI 0489F) — Prefetch Unit*. <https://support.arm.com/documentation/ddi0489/f/introduction/component-blocks/prefetch-unit>
7. Arm, *Cortex-M7 TRM — Auxiliary Control Register*. <https://support.arm.com/documentation/ddi0489/f/system-control/register-descriptions/auxiliary-control-register>
8. CHIPS Alliance, *Cores-VeeR-EH1* (RTL and `veer.config`). <https://github.com/chipsalliance/Cores-VeeR-EH1>
9. Western Digital, *RISC-V SweRV EH1 Programmer's Reference Manual*. <https://raw.githubusercontent.com/westerndigitalcorporation/swerv_eh1/d9204cf238aeb98996ad1f95c173eca2c3b91d1f/docs/RISC-V_SweRV_EH1_PRM.pdf>
10. OpenHW Group, *CVA6 User Manual — Parameters and Configuration*. <https://docs.openhwgroup.org/projects/cva6-user-manual/01_cva6_user/Parameters_Configuration.html>
11. OpenHW Group, *CVA6 `cv64a6_imafdch_sv39_config_pkg.sv`*. <https://github.com/openhwgroup/cva6/blob/master/core/include/cv64a6_imafdch_sv39_config_pkg.sv>
12. OpenHW Group, *CVA6 frontend `bht.sv`*. <https://github.com/openhwgroup/cva6/blob/master/core/frontend/bht.sv>
13. Embench, *Embench-IoT benchmark suite*. <https://github.com/embench/embench-iot>
14. EEMBC, *CoreMark*. <https://github.com/eembc/coremark>
15. A. Seznec, "A New Case for the TAGE Branch Predictor," MICRO 2011. <https://www.cs.cmu.edu/~18742/papers/Seznec2011.pdf>
16. A. Seznec, *Branch prediction research (TAGE, loop predictor, TAGE-SC-L)*. <https://team.inria.fr/pacap/members/andre-seznec/branch-prediction-research/>
