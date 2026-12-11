# Plan 1 prototype: a sparse, confidence-gated corrector for hard branches

This directory holds a working prototype and evaluation harness for **Plan 1** from
`Branch_Prediction_Research_Report.md` (§8). Plan 1 adds a small admission table plus a sparse
perceptron helper to a TAGE-SC-L-style baseline. The helper may change the baseline's direction only on a
*qualified disagreement*, and it is compared with the baseline at equal storage budgets of 32 KB and 64 KB.

> **Bottom line (measured, simulator-only):** On the 19 real-program traces, the corrector **does not
> beat** the equal-budget baseline in any meaningful way. Suite-mean MPKI changes by −0.04% to +0.2%.
> Per-trace changes fall between −4.9% and +0.9%. Only one trace (`sqlite_queries`) improved by more
> than 1%. The report's example go/no-go gate of a 5% MPKI reduction is **not met**. The corrector
> does help on the synthetic patterns it was built for: −1.9% MPKI on `syn_longcorr` and −0.7% on
> `syn_xorcorr`. Without the confidence gate, it is clearly harmful on real programs.
> All numbers come from `results/summary.md` and `results/per_trace.csv`.

---

### 1. What is in here

| Path | Contents |
|---|---|
| `src/predictors.h` | All predictor classes: `Hist` (global/path history with folded registers and checkpoint/restore), `Tage`, `LoopPred`, `StatCorrector`, `TageSCL` (baseline), `HardBranchCorrector` (Plan 1 helper), `BaselinePredictor` / `Plan1Predictor`, and `fitBaseline()` for equal-budget sizing |
| `src/sim.cc` | Trace-driven functional simulator (`bin/bpsim`). Its JSON output includes storage accounting, statistics and windowed misses |
| `src/trace.h` | Compact `BPTRACE1` branch-trace format (24 B per branch) |
| `src/gen_synthetic.cc` | Generator for the labelled synthetic traces |
| `tools/champsim2bpt.cc` | Converter from ChampSim `input_instr` traces to `BPTRACE1` (uses ChampSim's branch-type heuristic) |
| `tools/qemu_branch_plugin.cc` | QEMU 7.2 user-mode TCG plugin plus Capstone decoder that traces real x86-64 programs (no Pin needed) |
| `scripts/fetch_champsim.sh` | Streams the first 30M instructions of public DPC-3 ChampSim traces |
| `scripts/gen_qemu_traces.sh`, `scripts/make_inputs.py` | Builds deterministic inputs and traces the real programs under QEMU |
| `scripts/tune.py` | Parameter selection on the **tuning** traces only → `results/tuning_32kb.csv` |
| `scripts/evaluate.py` | Equal-budget evaluation, cold-start and phase-change runs → `results/` |
| `gem5_ext/plan1/` | gem5 v26 wrapper (`Plan1BP`, a `ConditionalPredictor` used by `BPredUnit`) around the same `predictors.h` classes |
| `gem5_ext/run_gem5.py` | gem5 SE configuration that uses X86O3CPU with `Plan1BP` |
| `results/` | `summary.md`, `per_trace.csv`, `phase_change.csv`, `tuning_32kb.csv`, and the `cold_start_*.png` / `phase_change_*.png` plots |

### 2. Build and run

```bash
sudo apt-get install -y build-essential libcapstone-dev libglib2.0-dev qemu-user xz-utils curl
make                                   # bin/bpsim, bin/gen_synthetic, tools/champsim2bpt, tools/libqemu_branch.so
scripts/fetch_champsim.sh              # ~12 eval traces (30M instr each); TRACES="..." picks others
TRACES="445.gobmk-30B 458.sjeng-283B 473.astar-42B 429.mcf-22B" scripts/fetch_champsim.sh   # tuning traces
scripts/gen_qemu_traces.sh             # real programs traced under qemu-x86_64 + plugin
for k in longcorr xorcorr noise; do bin/gen_synthetic $k traces/synthetic/syn_$k.bpt 30000000 42; done
bin/gen_synthetic longcorr traces/synthetic/tune_syn_longcorr.bpt 30000000 7
python3 scripts/tune.py                # picks corrector parameters on tuning traces only
python3 scripts/evaluate.py            # writes results/summary.md, CSVs and plots
```

A single run looks like this:
`bin/bpsim --config plan1 --budget-kb 32 --set overrideTheta=80 traces/qemu/sqlite_queries.bpt`.
The available configs are `base`, `plan1` (equal budget), `plan1_stock` (full baseline plus corrector bits),
`plan1_ungated`, and `plan1_norel`. If you pass several traces, the simulator runs them back-to-back
without resetting state, which gives a phase-change run.

### 3. Workloads used (exactly)

SPEC CPU is licensed and was not run. Three groups of workloads were used.

**(a) Public DPC-3 ChampSim traces.** These are SimPoint slices derived from SPEC CPU2006, downloaded from
`dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu/`. They are traces of SPEC regions, not SPEC
runs, and the results are not SPEC scores. Only the first 30M instructions of each trace were used.
- Evaluation: 400.perlbench-41B, 401.bzip2-226B, 403.gcc-16B, 429.mcf-184B, 445.gobmk-17B, 456.hmmer-191B,
  458.sjeng-1088B, 462.libquantum-714B, 464.h264ref-30B, 471.omnetpp-188B, 473.astar-153B, 483.xalancbmk-127B.
- Tuning only: 445.gobmk-30B, 458.sjeng-283B, 473.astar-42B, 429.mcf-22B. These are different SimPoints of the same programs.

**(b) Real open-source programs.** These are Debian 12 x86-64 binaries traced under `qemu-x86_64` with
the plugin. They use 30M instructions after skipping startup; the skip values are in `gen_qemu_traces.sh`.
- Evaluation: `gzip -9` of the gcc-12 binary, `bzip2 -9` of a generated text, `xz -6` of the gcc-12 binary,
  `sort --parallel=1` of 200K generated lines, `sqlite3` running inserts, an index and GROUP BY/JOIN queries,
  `python3` running a quicksort/BST/dict script, and `perl` running a regex word-classification script.
- Tuning only (different inputs or options): `gzip -6` of a different text, `sort -r` of different lines,
  and `python3` running a different script (collatz/sieve/sort).
- `grep` was dropped because it finished in under 1M instructions. Multithreaded `sort` crashed under the
  single-thread plugin, so `--parallel=1` was used.

**(c) Synthetic patterns.** These are clearly labelled as not programs. `syn_longcorr` has a branch that
copies the outcome from exactly 600 conditional branches earlier, plus a 90/10 branch keyed to distance
250, surrounded by 50/50 noise. `syn_xorcorr` uses the XOR of two distant outcomes, which is not linearly
separable. `syn_noise` is unpredictable plus biased branches and is used to measure harmful overrides.
`tune_syn_longcorr` is the same generator with a different seed and is used for tuning only.

### 4. Design

**Baseline: `TageSCL`.** This is a simplified TAGE-SC-L-style predictor that I wrote independently; it is
*not* Seznec's CBP-2016 code and *not* gem5's `TAGE_SC_L`.
- Bimodal table plus 12 tagged tables. History lengths are geometric from 4 to 640 at 32 KB and 4 to 1000
  at 64 KB. Tags are 8–13 bits, with 3-bit counters and 2-bit usefulness.
- Path history, folded index and tag histories, USE_ALT_ON_NA, randomized allocation into longer tables,
  and periodic usefulness aging.
- A 64-entry loop predictor with a global "withLoop" chooser.
- A statistical corrector with 2 bias tables, 4 global-history GEHL tables (lengths 6/12/21/32), 2 local-history
  GEHL tables, an adaptive threshold, and choosers for overriding medium- and high-confidence TAGE predictions.
- Tagged-table sizes are chosen by binary search (`fitBaseline`) so that **total bits ≤ budget**.

**Plan 1 corrector: `HardBranchCorrector`.** It sits after the baseline. The baseline prediction is always
produced first.
1. **Admission table.** 64 sets × 4 ways, with a 12-bit tag and a 4-bit miss counter. It counts *baseline*
   mispredictions per branch and halves all counters every 64K conditional branches. A branch is admitted
   to the helper after `admitMisses` misses.
2. **Helper entries.** These are fully associative. Replacement uses a usefulness counter, and an entry with
   nonzero usefulness is aged rather than evicted. Each entry is a perceptron with 6-bit weights over:
   - a bias weight;
   - a weight on the baseline's own prediction;
   - `denseBits` most-recent global history bits;
   - `sparseSlots` *sparse* history positions chosen online from [denseBits, 1024);
   - `localBits` of per-entry local history.
3. **Sparse feature selection.** A per-entry *correlation scout* checks 8 candidate positions per 64
   executions while sweeping the whole range. A strongly correlated candidate replaces the weakest sparse
   slot. Periodic random re-selection is kept as a fallback.
4. **Qualified disagreement (gate).** An override happens only when all of these hold:
   - the helper disagrees with the baseline;
   - TAGE confidence ≤ `maxTageConf` (0 = low only; 1 = low or medium);
   - the loop predictor did not supply the prediction;
   - |sum| ≥ `overrideTheta`;
   - the per-entry reliability counter (+1 for a correct disagreement, −2 for a wrong one) is ≥ 0.
5. **Training.** The perceptron is trained on mispredictions or when |sum| is below θ. Training uses
   **prediction-time features stored in the per-branch record**, so the logic is correct when history
   moves on before commit (as in gem5 O3).

**Storage charged** (`storageBits()`): all tables, tags, counters and weights; sparse position fields;
scout counters; per-entry local history; reliability, usefulness and execution counters; the admission
table; and global history beyond the baseline's longest length. Speculative checkpoints and in-flight
records are **not** charged. The report asks for them to be reported separately, and this prototype does
not model them.

**Selected parameters.** These were chosen by `tune.py` on tuning traces only: the best mean equal-budget
change across the 7 real tuning traces, out of 72 configurations.
`entries=8 overrideTheta=80 maxTageConf=1 admitMisses=6 denseBits=16 sparseSlots=8 localBits=8`
(7,824 bits at 32 KB).
**Every one of the 72 configurations had a negative mean** (a regression) on the real tuning traces. The best
was −0.0055 MPKI (see `results/tuning_32kb.csv`). The smallest corrector came out on top mainly because
it takes the fewest bits from TAGE.

### 5. Results (measured; full tables in `results/summary.md`)

Direction MPKI is mispredicted conditional branches per 1000 instructions over the full 30M-instruction
trace, starting cold. Suite values are arithmetic means of per-trace MPKI.

| Budget | Suite | Baseline | Plan 1 (equal budget) | Plan 1 stock (baseline + 7.8 Kbit) | Plan 1 ungated | Plan 1 wins / losses | Correct / wrong overrides |
|---|---|---|---|---|---|---|---|
| 32 KB | ChampSim (12) | 3.680 | 3.681 | 3.679 | 3.717 | 5 / 5 | 1678 / 1259 |
| 32 KB | QEMU real programs (7) | 2.516 | 2.521 | 2.514 | 2.535 | 3 / 4 | 1168 / 754 |
| 32 KB | Synthetic (3) | 43.858 | 43.471 | 43.462 | 42.474 | 3 / 0 | 46733 / 11193 |
| 64 KB | ChampSim (12) | 3.495 | 3.494 | 3.495 | 3.530 | 6 / 4 | 1262 / 1205 |
| 64 KB | QEMU real programs (7) | 2.431 | 2.430 | 2.429 | 2.446 | 4 / 3 | 1183 / 749 |
| 64 KB | Synthetic (3) | 43.861 | 43.434 | 43.461 | 42.081 | 3 / 0 | 46801 / 11114 |

Notable per-trace results at 32 KB / 64 KB:
- `sqlite_queries`: 0.218 → 0.209 (−4.3%) and 0.214 → 0.204 (−4.9%). There were 261 correct and 10 wrong overrides.
- `syn_longcorr`: −1.9% / −2.0%.
- Worst regressions: `xz6_gccbin` +0.66% at 32 KB and `473.astar-153B` +0.92% at 64 KB.
  On astar there were almost no overrides (0 correct / 1 wrong), so the regression comes from TAGE storage shrinking by 1.8% at 64 KB (3.8% at 32 KB).

**Override rate.** At 32 KB this was 0.00–0.22 overrides per 1000 conditional branches on real traces,
and 1.0–6.8 on synthetic traces.

**Helper accesses.** The admission-table lookup and the helper tag check happen on every conditional branch
(for example, 4.35M of each on gobmk). Helper hits, meaning weight reads, range from 6K on gcc-16B to
6.1M on gzip. Training events, admissions and evictions are in `per_trace.csv`.

**Storage at 32 KB (bits)**

| Structure | Baseline | Plan 1 |
|---|---|---|
| TAGE | 206,260 | 198,376 |
| Loop | 2,695 | 2,695 |
| SC | 51,996 | 51,996 |
| History | 1,110 | 1,110 |
| Corrector (of which admission table 4,352) | 0 | 7,824 |
| **Total / budget 262,144** | 262,061 | 262,001 |

At 64 KB the totals are 524,165 and 524,231 bits against a budget of 524,288.

**Cold start and phase change.** See `results/cold_start_{32,64}kb.png`, `results/phase_change_{32,64}kb.png`
and `results/phase_change.csv`.
- Cold start: mean misses in the first 2M instructions were 6,850 (baseline) vs 6,830 (Plan 1) at 32 KB,
  and 6,706 vs 6,694 at 64 KB. The curves are almost on top of each other.
- Phase change (A 10M → B 10M → A 10M, no reset, 4 pairs): excess misses after a switch and the
  instructions needed to return within 10% of steady state differ by small amounts in both directions.
  First-use and resumed-context segments are reported separately. There is no consistent advantage
  either way.

**What the ablations show**
- *Ungated* (override on any disagreement above θ) is worse than the baseline on real programs: +1.0% on
  ChampSim at 32 KB. On synthetic traces it is much better (−3.2%). The confidence gate is what prevents
  harm on real code, and it also blocks most of the helper's potential on patterns where TAGE is
  confidently wrong.
- *Stock* (full baseline plus the corrector's extra bits) is never worse than the baseline on suite means.
  Its gains are very small (≤0.1%), so the helper's own net contribution on real code is close to zero.
  At equal budget, that contribution is roughly cancelled by the TAGE capacity it gives up.
- Changes of a few tenths of a percent on single traces are within the run-to-run sensitivity of TAGE to
  small changes in table size. For example, on the tuning traces python and sort, shrinking TAGE by about 5%
  *lowered* the base-component MPKI. Do not read those small per-trace differences as real effects.

### 6. gem5 status

gem5 v26 **was built and run** here (see §8 for the measured check). The wrapper is in `gem5_ext/plan1/`. In gem5
v26 the extension point for a direction predictor is `ConditionalPredictor`, which plugs into `BPredUnit`
(`BranchPredictor.conditionalBranchPred`); `BPredUnit` itself is no longer subclassed for this. The
wrapper behaves as follows:
- It checkpoints global, path and folded history at each lookup.
- On `squash` it restores history.
- When `update(squashed=true)` is called, it rewinds history and inserts the resolved outcome.
- It trains durable state only from committed `update(squashed=false)` calls, using the indices and
  features recorded at prediction time.

Build it out of tree:
`scons EXTRAS=/path/to/branch_predictor_prototype/gem5_ext build/X86/gem5.opt`.

### 7. Limitations (read before using any number)

- **Simulator-only, functional results.** There is no timing model, no IPC, no wrong-path effects, and no
  modelled override deadline or redirect cost in the trace simulator. Each branch is predicted and then
  trained immediately. "Late override" counts and redirect bubbles, which the report's protocol asks for,
  are **not measured**.
- **No RTL, area, power or timing claims.** The bit counts are storage accounting only.
- **Not SPEC.** The ChampSim inputs are public SPEC-derived 30M-instruction slices. The QEMU traces are
  short (30M instructions) runs of everyday utilities on generated inputs. The synthetic traces are
  hand-built patterns that favour the corrector by construction.
- **Direction only.** Indirect-target and return prediction (separate target MPKI) is not modelled. The
  "no regression in other classes" criterion was therefore not evaluated.
- **The baseline is a simplified TAGE-SC-L-style design**, not the championship reference. It has no IMLI,
  no bank interleaving, and a simplified loop predictor and SC. A stronger baseline would probably leave
  even less room for the corrector.
- **Online admission only.** The offline sparse-feature-map variant in Plan 1 was not built.
- **Local histories are non-speculative.** In the SC and helper, local history is updated at commit. In the
  trace simulator this is exact. In gem5 it is an approximation.
- **Single thread only.** SMT and isolation policies (flush or partition at domain switches) are not
  implemented.
- **One tuning pass.** The tuning set is small: 8 traces and 72 configurations at 32 KB, with the same
  parameters reused at 64 KB.

### 8. gem5 build/run outcome

**gem5 built and ran.** gem5 v26.0.0.0 (`stable` branch) was built for `build/X86/gem5.opt` with
`EXTRAS=gem5_ext`, so `Plan1BP` was compiled into the binary. The run used SE mode, X86O3CPU, 32 KB L1
I and D caches, SimpleMemory, and `gem5_ext/run_gem5.py`. The workload was `gem5_ext/workloads/kernels`,
a small static C program with data-dependent branches, quicksort, BST pointer chasing and a switch
interpreter. Raw output is in `gem5_runs/{base,plan1}/stats.txt`.

| 32 KB, kernels (32,440,642 instr) | Committed cond. | Cond. mispredicted | MPKI | Overrides (correct / wrong) | IPC (sanity only) |
|---|---|---|---|---|---|
| gem5 `Plan1BP variant=base` | 6,570,593 | 980,369 | 30.22 | – | 0.7580 |
| gem5 `Plan1BP variant=plan1` | 6,570,593 | 984,308 | 30.34 | 896 (495 / 401) | 0.7571 |
| trace sim, same program (QEMU trace), base | 6,583,812 | — | 30.09 | – | – |
| trace sim, same program, plan1 | — | — | 30.13 | 768 (414 / 354) | – |

The gem5 and trace-simulator MPKI agree to within about 0.7%. The remaining gap is expected: gem5
updates history speculatively and trains at commit, and its instruction accounting differs. On this
program, the corrector is slightly worse than the equal-budget baseline in both models. The IPC comes
from an uncalibrated memory system and covers one small program, so it is not a performance claim.

Known gem5-wrapper issues:
- The `storageBits` statistic reads 0 because it is assigned before gem5 resets statistics; use the
  `bpsim` storage numbers instead.
- The wrapper supports only one thread.
- Local histories are updated at commit.

Only this one program was run in gem5. All the suite results in §5 come from the trace simulator.

Reproduce:
```bash
cd ~/gem5 && scons EXTRAS=$HOME/branch_predictor_prototype/gem5_ext build/X86/gem5.opt -j8
cd ~/branch_predictor_prototype && gcc -O2 -static -o gem5_ext/workloads/kernels gem5_ext/workloads/kernels.c
~/gem5/build/X86/gem5.opt -d gem5_runs/plan1 gem5_ext/run_gem5.py --variant plan1 --budget-kb 32 gem5_ext/workloads/kernels
```
