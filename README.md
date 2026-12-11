# NSU-MSEE-Thesis-Sim
NSU MSEE Thesis Simulator Code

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
>
> **Follow-up experiments (§9):** a bias-free global history did not help (−0.1% to −1.1% suite-mean
> change). Offline hints from a held-out profile were within ±1% on real programs, except
> `sqlite_queries` (+5.4% with the offline Plan 1 map) and `perl_regex` (+2.4% with Whisper-style
> hints). In a dependence-chain analysis of the 7 real programs, 79% of baseline mispredictions depend on
> a load whose address a stride predictor misses. Only 15% have a short, repeatable chain that a runahead
> engine could plausibly precompute. Combined summary: `results/followup_summary.md`.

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
| `tools/mkhints.cc` | Offline hint builder (Exp. 2): profiles a held-out run, emits Whisper-style formulas and an offline sparse map (`bin/mkhints`) |
| `scripts/exp1_biasfree.py`, `exp2_offline.py`, `exp3_runahead.py` | Follow-up experiments → `results/exp1_*`, `exp2_*`, `exp3_*`, `followup_summary.md` |
| `traces/qemu_v2/`, `traces/qemu_dep/` | QEMU traces regenerated in one session together with the profile inputs (Exp. 1–2), and with dependence-slice records (Exp. 3) |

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

### 9. Follow-up experiments (bias-free history, offline hints, runahead feasibility)

All three use the same trace simulator, budgets and accounting as §5. The QEMU traces for these runs
are in `traces/qemu_v2/`. They were regenerated in one session together with the profile inputs, so that
static-branch addresses match between profile and evaluation runs. Their baseline MPKI differs from
`traces/qemu/` by under 1%. Full tables: `results/exp1_biasfree.md`, `results/exp2_offline.md` and
`results/exp3_runahead.md`. The combined summary is `results/followup_summary.md`.

**Exp. 1: Bias-free history** (`biasfree`, `--bf key=value`; Gope & Lipasti-style). A conditional branch
enters the global/path history only after a 2-bit-per-entry filter has seen it go both ways. In the
hybrid mode (`splitTable=k`), only tagged tables ≥ k read the filtered history; the short tables, the
SC and the helper keep the normal history. The filter, the second history buffer and its folded
registers are charged against TAGE.
- Tuning covered 192 configurations on the 7 real tuning traces. The parameters were filter size,
  tag bits, also filtering direct jumps and calls, split point, periodic reset, and 1x/2x history length.
  **No configuration beat the baseline.** The best was the mildest one: `entries=1024 splitTable=8`,
  at −0.014%.
- Evaluation of that configuration (suite mean of per-trace % change; positive is better):
  - 32 KB: ChampSim −0.36%, QEMU −0.13%.
  - 64 KB: ChampSim −0.40%, QEMU −1.10%.
  - Combined with Plan 1, it was no better than Plan 1 alone.
- The largest loss was `perl_regex` at −2.1% (32 KB) and −6.8% (64 KB). The filter removes 58% of its
  conditional branches from history.
- Doubling history length without the filter was also worse (−1.09% on tuning). On these traces the
  longer reach that filtering buys is not useful, which is consistent with §5.

**Exp. 2: Offline hints from a held-out profile** (`hint`, `plan1_offline`, `--hints FILE`, `bin/mkhints`).
- **Profiles are always a different run of the same binary.** For ChampSim this is a different SimPoint; for
  the QEMU programs a different input file, query set or options; for the synthetic traces a different seed.
- **Which branches get hints.** `mkhints` replays the equal-budget baseline on the profile and takes the top 64
  static branches by mispredictions.
- **Whisper-style formulas.** For each of those branches, `mkhints` greedily picks up to 4 features from
  history positions 0–1023 and the baseline's own prediction. These features index a 16-cell direction
  table. A formula is kept only if it saves ≥1% (≥10) of mispredictions on held-out profile samples. It is
  applied either always or only at low TAGE confidence. This is a simplified form of Whisper, not the
  paper's hashed-history formulas.
- **Offline Plan 1 map.** The same branches form a whitelist for the helper. Each one gets its top-8
  history positions ranked by correlation with the outcome, and online scouting is turned off for it.
- **Storage.** Each active hint is charged 97 bits plus history up to 1023. Each whitelist entry is charged
  16 bits.

Results:
- **32 KB QEMU suite** (mean per-trace % change vs. baseline):

  | Plan 1 online | Whisper-style hints | Plan 1 offline map |
  |---|---|---|
  | +0.74% | +0.71% | +0.92% |

  Suite-mean MPKI is 2.529 for the baseline, 2.521 with hints and 2.526 with the offline map.
- **Per program.** These are the only results that clear noise:
  - `sqlite_queries`: +5.4% with the offline map (288 correct / 2 wrong overrides), against +4.5% online.
  - `perl_regex`: +2.4% with hints.
- **ChampSim.** Hints give −0.05% and the offline map −0.92%. For mcf, astar, bzip2 and xalancbmk the profile
  SimPoint and the evaluation SimPoint execute disjoint code, so 0% of evaluation misses fall on hinted
  branches. A profile from a different phase of the same binary often does not transfer.
- **Synthetic.** Hints give +12.4% on `syn_longcorr` and +6.6% on `syn_xorcorr`. They capture the planted
  non-linear and long-distance correlations that the online helper only partly learns.
- **Interpretation.** Real programs rarely have a few-bit history formula that survives a change of input. The
  self-profile reference, which builds hints from the evaluation trace itself, is only +0.82% on QEMU. So
  the main limit is the signal, not the transfer from profile to evaluation.

**Exp. 3: Branch-runahead feasibility** (QEMU plugin option `deps=FILE`; `DEPS=1 TDIR=traces/qemu_dep
scripts/gen_qemu_traces.sh`).
- **What the plugin records.** It tracks register data flow from Capstone's explicit and implicit read/write
  sets, with sub-registers folded together and RSP/RIP treated as always ready. It tracks memory data flow
  as store→load at 8-byte granularity. For every conditional branch it writes an 18-byte record describing
  the backward slice, back to the previous instance of the same branch (as in Branch Runahead's chain
  extraction). The record contains size, depth, loads, loads whose address a stride predictor misses, the
  distance to those loads, the iteration length, and a static-signature hash.
- **How it is analysed.** `exp3_runahead.py` replays the 32 KB baseline (`bpsim --dump-miss`) and classifies its
  mispredictions. A misprediction counts as "feasible" when its slice is bounded, ≤32 instructions,
  repeatable, and contains no unpredictable-address load.
- **Overall result.** Miss-weighted over 531K mispredictions: **79% have an unpredictable-address load in the
  chain, and only 15% are feasible.**

  | Program | Feasible share of mispredictions |
  |---|---|
  | bzip2 | 97% (few branches, stride loads; base MPKI only 0.24) |
  | sqlite | 49% |
  | gzip | 27% |
  | xz | 20% |
  | python | 14% |
  | perl | 12% |
  | sort | 8% (87% of its misses depend on an unpredictable-address load, likely in the line comparisons) |

- **Interpretation.** Runahead for these programs would mostly need value or address prediction for the loads
  in the chain (Plan 2 territory), not just early execution of the chain itself.
- **Limits.** This is a trace analysis only: no timing, no runahead engine model, and no MPKI change claimed.
  Chains crossing more than 4096 instructions or 255 nodes are truncated. The stride predictor is
  last-address + last-stride with unlimited entries, which is optimistic.

### 10. Embedded study (Embench-IoT + CoreMark on RISC-V, 64 B – 8 KB predictors)

The project focus moved to embedded processors; the report's embedded revision is based on this section.

| Step | Command | Output |
|---|---|---|
| Fetch workloads | `git clone --depth 1 https://github.com/embench/embench-iot workloads/embedded/embench-iot` and `git clone --depth 1 https://github.com/eembc/coremark workloads/embedded/coremark` | git-ignored |
| Build (RV64GC static, needs `gcc-riscv64-linux-gnu`) | `SCALE=4 scripts/build_embedded.sh`; `SCALE=4 OPT=-Os SUFFIX=_Os scripts/build_embedded.sh` | `workloads/embedded/bin*/` |
| Trace (needs `qemu-user`, `libcapstone-dev`, `libglib2.0-dev`; `make tools/libqemu_branch.so`) | `scripts/gen_embedded_traces.sh` | `traces/embedded/{eval,prof,os}_<bench>.bpt` (≈2.6 GB, 20M-instruction cap) |
| Simulate | `make bin/embsim`; `python3 scripts/exp_embedded.py` | `results/embedded_summary.md`, `results/embedded_raw.csv`, `results/embedded_*.png` |

- `tools/qemu_branch_plugin.cc` now decodes RISC-V control transfers (conditional branches, `jal`/`jalr` calls/returns via x1/x5) and stores the static target of not-taken conditionals.
- `bin/embsim` simulates nt, BTFN, bimodal, gshare and TAGE-lite with optional loop predictor, profile-hinted loop predictor, profile bias hints and a scaled-down Plan 1 corrector; every bit of state is charged inside the budget (`--cfg family:B=bits[:loop=4][:loophint=1][:bias=0.99][:corr=1][:theta=n]`).
- `EMB_SEED` reseeds inputs at run time so profile and evaluation runs share the same binary; it only changes data for crc32, matmult-int, tarfind, wikisort and CoreMark.
- Headline (geomean conditional MPKI, -O2): BTFN 20.7; 1 KB gshare 5.16, TAGE-lite 2.20, TAGE-lite + 4-entry loop predictor 1.26. Loop predictor −30 to −43% at all budgets; bias hints help only at 64–256 B; the corrector is neutral-to-negative on TAGE-lite.
- Limits: functional only (no timing), direction only, RV64 rather than RV32, cold 1–20M-instruction runs.
