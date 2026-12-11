# Embedded Branch Prediction: Factors That Are Usually Left Out, and Which Ones Matter

*Ben Herr: follow-up to "Branch Prediction for Embedded Processors". Prepared 11 December 2026.*

## Bottom line

Yes, but with a caveat. Most of the individual ideas have appeared somewhere in the literature. What is missing is evaluating them together, under conditions that are normal for embedded systems. Predictor papers usually report accuracy against storage size, with warm tables and steady-state runs, on code compiled for speed. Embedded parts do not run that way: their predictors lose state, run code compiled for size, and are judged on energy and worst-case timing. Our traces show that this changes which design wins:

1. **Losing predictor state reverses the ranking (new measurement, E6).** We reset predictor state every 10K instructions, which stands in for power-gated sleep or a task that evicts everything. Under that reset, the 1 KB TAGE-lite+loop goes from 1.26 to 6.22 MPKI (+394%). A 64-byte predictor that uses static hints goes from 3.13 to 5.10 and now beats it. Hints stored in the instruction encoding survive any state loss.
2. **Compiling for size (`-Os`) shifts the trade-offs.** It makes static BTFN 49% worse (20.68 → 30.89 MPKI) and shrinks the gain from the loop predictor (1.26 → 1.78 MPKI). TAGE alone barely changes (2.20 → 2.22).
3. **Static hints work as storage that takes no area.** At 64 B they cut MPKI by 29–34%. At 1 KB and above they add nothing.
4. **Energy per lookup grows much faster than accuracy.** A 1 KB TAGE reads 38 bits per prediction; bimodal and gshare read 2.
5. **A large share of mispredictions is not a predictor problem.** Six of 20 benchmarks keep 12–28 MPKI even at 1 KB TAGE. A larger or smarter corrector did not fix that residue in either our embedded or our server runs. Removing those branches (if-conversion, Zicond) is the likelier fix. That is a hypothesis we have not tested.

My recommendation: evaluate any embedded predictor on four axes, not one. They are MPKI per stored bit, MPKI under state loss, the result at `-O2` and at `-Os`, and bits read per prediction.

**Update (E7, partial retention, measured):** I tested the hybrid suggested above. Keeping only the 156-bit loop predictor powered through each state loss, about 2% of a 1 KB budget, recovers a large part of the damage. See §2.1b.
- **1 KB, flushed every 10K, all benchmarks:**
  - TAGE+loop improves from 6.22 to 4.39 MPKI.
  - TAGE + bias hints + hardware loop, with the loop retained, reaches **2.69**, the best flushed result of any configuration so far (E6 best was 4.19).
- **Seeded subset (honest profile):** retaining the loop predictor recovers 70% of the loss (2.46 → 1.49; warm 1.08). Bias hints add nothing on top there.

The recovery is very uneven. It is nearly complete on loop-heavy kernels and zero on code whose accuracy lives in the learned TAGE tables (nsichneu, ud, md5sum, picojpeg).

**Update (E7b, what else to keep across a flush, measured):** the loss is in the learned tables, not in the history register. See §2.1d.
- **Keeping the global history register adds nothing.** At 1 KB, flushed every 10K, loop+history scores 4.37 vs 4.39 for loop alone. A 16-bit history refills within 16 branches.
- **A small separate "seed" bimodal (16–256 entries) that re-seeds the base table after a flush is a negative result.** At 1 KB it is worse than the loop predictor alone (4.79–5.54 vs 4.39), because aliased seed counters overwrite the neutral starting state with wrong biases. It helps only nsichneu (45.0 → 25.5).
- **Keeping the TAGE base bimodal (+2008 bits at 1 KB) raises recovery from 37% to 62%** (3.17 MPKI). It fixes nsichneu almost entirely (45.0 → 5.0).
- **Keeping the tagged tables (+5980 bits) raises recovery to 89%** (1.79 MPKI). This is what ud, md5sum, aha-mont64 and picojpeg need.
- **At 64 B the whole predictor is only 506 bits.** Keeping all of it recovers 98% at a 10K flush interval. For tiny predictors, retaining everything is the practical answer.

**Update (E8, two tasks sharing one predictor, measured):** E7's retention benefit holds under RTOS switching only if the loop predictor is saved and restored per task. See §2.1c.
- **A loop predictor shared by two tasks keeps little of E7's gain.** Each task's loop entries get evicted by the other. At 1 KB with a TAGE flush at every 10K/10K switch:
  - shared retained loop: 5.73 MPKI
  - per-task saved loop: 4.40 MPKI, matching E7's 4.39
  - nothing retained: 6.22 MPKI
  - The shared loop keeps 27% of the benefit; the per-task loop keeps all of it.
- **Without flushes, sharing the predictor with another task is mild.** It costs +43% at 1 KB, against +394% for a full flush. Saving the 156-bit loop predictor per task cuts that loss roughly in half (all benchmarks) or by 85% (seeded subset).
- **The 156 bits fit in a thread control block.** That is about 5 words to save and restore per switch; this cost is estimated, not modelled.

How to read the evidence labels below:
- **[Measured]**: our trace-driven simulation (embsim, 20 Embench-IoT/CoreMark RV64 workloads).
- **[Literature]**: published work found in a targeted search.
- **[Hypothesis]**: plausible but not tested by us.

---

## 1. How the factors line up

| Factor | Evidence | Key number | Covered in literature? |
|---|---|---|---|
| State loss (sleep, ISR, RTOS switch) | Measured (E6) | TAGE+loop 1 KB: +394% at 10K | Partly: desktop-era studies |
| Hints as state-free storage | Measured | −29% to −34% at 64 B | Yes, in isolation |
| `-Os` code layout | Measured | BTFN +49% vs -O2 | Rarely in predictor work |
| Loop-dominated control flow | Measured | Loop predictor: −30% to −43% | Yes (loop predictors) |
| Bits read per prediction (energy) | Measured | 38 vs 2 bits at 1 KB | Energy work exists; seldom reported with MPKI |
| Data-dependent residue | Measured | 12–28 MPKI on 6 of 20 | Not in an embedded setting |
| WCET analyzability | Literature | — | Yes (separate research line) |
| Flash wait states, taken-branch bubbles | Literature + assumed model | BTFN loses 6–26% of cycles | Mostly in vendor documentation |
| Penalty that changes with DVFS | Hypothesis | — | Not found |

The pattern is consistent: each factor has been studied on its own, but not together and not on MCU-class workloads.

---

## 2. Factors with our own measurements

### 2.1 State loss: the largest effect we found [Measured, new this turn]

Embedded cores lose predictor state routinely: deep sleep with the predictor power-gated, interrupt handlers, RTOS task switches, and secure/non-secure world changes. We added a `flush=N` option to the simulator. It clears every dynamic table and the history register every N instructions; hints stored in the instruction encoding survive.

Geomean conditional MPKI, 20 benchmarks, -O2:

| Config | Budget | No flush | Every 1M | Every 100K | Every 10K |
|---|---|---:|---:|---:|---:|
| BTFN (stateless) | 0 | 20.68 | 20.68 | 20.68 | 20.68 |
| bimodal | 64 B | 9.37 | 9.66 | 9.75 | 10.65 |
| bimodal + bias hints | 64 B | 7.17 | 7.37 | 7.34 | **7.54** |
| TAGE-lite | 64 B | 6.51 | 6.49 | 7.05 | 8.93 |
| TAGE-lite + bias + hinted loop | 64 B | 3.13 | 3.20 | 3.66 | 5.10 |
| gshare | 1 KB | 5.16 | 5.33 | 6.12 | 9.37 |
| TAGE-lite | 1 KB | 2.20 | 2.43 | 3.45 | 6.60 |
| TAGE-lite + loop | 1 KB | **1.26** | 1.62 | 2.79 | 6.22 |
| TAGE-lite + bias + hinted loop | 1 KB | 1.37 | 1.50 | 2.15 | **4.19** |

What this shows:
- **Loss scales with how much the predictor relies on history.** Bimodal + hints loses 5%; TAGE+loop loses 394%.
  - nsichneu is the extreme case: 0.11 MPKI warm, 45.0 MPKI flushed every 10K. Its accuracy comes entirely from learned history.
- **Hints are the only state that survives.** Without a flush, hints are worth about nothing at 1 KB (+9%, 1.26 → 1.37). With a flush every 10K they are the difference between 6.22 and 4.19 MPKI (−33%).
- **The best design depends on how often state is lost.** The hinted 64-byte predictor beats the 1 KB TAGE+loop once state is lost every 10K instructions. A storage-only comparison cannot show that.

How this relates to prior work: context-switch studies exist. UCI work around 2003 measured 2–7% accuracy loss for small predictors and found that saving 32–128 bits of state helps. CSAF (2018) and OPTS (2002) proposed state management. Those studies used OS time slices of 75K to 1M instructions and desktop predictors. We did not find a study of power-gated sleep without retention, or of hints as a defence against state loss, for MCU-class predictors. I would call that "rarely evaluated", not "never".

Caveats:
- A full reset is a crude model. A real ISR partly overwrites the predictor rather than wiping it, which can be milder or worse.
- The bias hints here use a profile from the same input, which is optimistic. In the seeded subset, hints transferred honestly but bias hints alone gave no gain at 1 KB.
- These are user-mode QEMU traces of Linux binaries. Real interrupt rates were not modelled.

### 2.1b Partial retention: keep the loop predictor powered [Measured, E7]

Same setup as E6, with one change: the `retain=loop` option keeps the 156-bit loop predictor through each reset, while the TAGE/bimodal tables and global history are still wiped. That is the predictor equivalent of retention flops or a small always-on SRAM. The loop bits count against the budget as before, so totals are unchanged (8,176 bits at 1 KB).

Geomean conditional MPKI, all 20 benchmarks. The bias hints here are optimistic because they come from the same-input profile.

| Budget | Config | No flush | 1M | 100K | 10K |
|---|---|---:|---:|---:|---:|
| 64 B | TAGE+loop | 4.56 | 4.80 | 5.73 | 8.04 |
| 64 B | TAGE+loop, loop retained | 4.56 | 4.70 | 5.27 | 6.43 |
| 64 B | TAGE+bias+loop, loop retained | 2.81 | 2.82 | 3.07 | **3.55** |
| 256 B | TAGE+loop | 2.75 | 3.16 | 4.14 | 7.05 |
| 256 B | TAGE+loop, loop retained | 2.75 | 3.06 | 3.64 | 5.22 |
| 256 B | TAGE+bias+loop, loop retained | 2.21 | 2.38 | 2.73 | **3.36** |
| 1 KB | TAGE+loop | 1.26 | 1.62 | 2.79 | 6.22 |
| 1 KB | TAGE+loop, loop retained | 1.26 | 1.54 | 2.34 | 4.39 |
| 1 KB | TAGE+bias+loop (not retained) | 1.26 | 1.44 | 2.18 | 4.34 |
| 1 KB | TAGE+bias+loop, loop retained | 1.26 | 1.36 | 1.75 | **2.69** |
| 1 KB | TAGE+bias+hinted loop (E6 best) | 1.37 | 1.50 | 2.15 | 4.19 |

Seeded subset (coremark, crc32, matmult-int, tarfind, wikisort), where the profile transfers honestly:

| Budget | Config | No flush | 10K | 10K, loop retained |
|---|---|---:|---:|---:|
| 64 B | TAGE+loop | 1.68 | 2.85 | **1.85** |
| 1 KB | TAGE+loop | 1.08 | 2.46 | **1.49** |
| 1 KB | TAGE+bias+loop | 1.16 | 2.43 | 1.52 |

What this shows:
- **A small retained structure gives back much of what was lost.** At 1 KB, flushed every 10K:
  - Retaining the loop predictor recovers 37% of the loss across all benchmarks ((6.22−4.39)/(6.22−1.26)) and 70% on the seeded subset.
  - With bias hints added, it recovers 54% across all benchmarks.
- **Retention and hints complement each other.** Hints cover biased forward branches; the retained loop predictor covers loop exits. Neither alone gets close to 2.69.
  - The hardware loop predictor, retained, beats hinted trip counts: 2.69 vs 4.19 with flushes, and 1.26 vs 1.37 warm.
  - On the seeded subset, bias hints add nothing (1.49 vs 1.52). Their contribution in the full table is probably inflated by the same-input profile.
- **A retained loop predictor makes small predictors much more robust.** At a flush every 10K, the 64 B TAGE + bias + loop with the loop retained (3.55 MPKI) beats every 1 KB configuration without retention: TAGE 6.60, TAGE+loop 6.22, and the hinted design 4.19. That is 16× less storage.
- **Per benchmark, recovery splits sharply** (1 KB TAGE+loop, flush 10K, per-benchmark table in `results/retain_summary.md`):
  - Loop kernels recover almost fully: depthconv 99%, matmult-int 98%, crc32 68%.
  - Table-driven code recovers nothing: nsichneu, ud, md5sum, picojpeg and sglib at 0%, slre 2%. E7b (§2.1d) shows these programs need the learned base or tagged tables kept; the history register itself does not matter.

Caveats specific to E7:
- **Retention is modelled as perfect.** The same program resumes after each reset, so the retained loop entries are always valid. When a different RTOS task runs in between, it overwrites loop entries. E8 (§2.1c) tested this: a shared retained loop keeps only 27% of the gain, while a per-task saved loop keeps all of it.
- **The cost of retention is not modelled.** Keeping 156 bits powered draws leakage; we count bits, not energy.
- **The hardware-loop-plus-bias configuration is new.** It was not in the main sweep, which only paired bias hints with hinted loops.

### 2.1c Two tasks sharing one predictor: RTOS and ISR interference [Measured, E8]

**Question.** E7 assumed the retained loop entries stay valid between resets. Do they still help when a different task runs in between?

**Setup.** Task A, the measured benchmark, runs QA instructions; then task B runs QB instructions; this repeats until A finishes. B is a different benchmark whose code sits in a separate address region (PC + 0x40000000). Each A is paired with two different B tasks (partners at offsets +1 and +7 in the benchmark list), giving 40 pairs. Quanta:
- RTOS round-robin: 10K/10K and 100K/100K
- ISR-like bursts: 10K/1K

What happens at each switch (context-switch policy):

| Policy | TAGE tables and history | Loop predictor (156 bits) |
|---|---|---|
| shared | shared, never flushed | shared |
| saveloop | shared | saved/restored per task |
| flushall | flushed at every switch | flushed |
| flushsave | flushed at every switch | saved/restored per task |
| flushkeep | flushed at every switch | retained but shared by both tasks (E7 without per-task save) |

flushall models an isolation barrier; flushsave and flushkeep model sleep or isolation at switches with some retained state. All numbers below are task A geomean conditional MPKI. The bias hints use each task's own profile from the same input, which is optimistic.

**All benchmarks, 1 KB TAGE + loop.** Solo references: warm 1.26, flushed every 10K 6.22, E7 retained 4.39.

| Quanta | shared | saveloop | flushall | flushsave | flushkeep |
|---|---:|---:|---:|---:|---:|
| RTOS 10K/10K | 1.80 | **1.52** | 6.22 | 4.40 | 5.73 |
| RTOS 100K/100K | 1.64 | **1.39** | 2.78 | 2.34 | 2.79 |
| ISR-like 10K/1K | 1.55 | **1.44** | 6.22 | 4.40 | 5.15 |

**64 B TAGE + loop.** Solo references: warm 4.56, flushed every 10K 8.04, E7 retained 6.43.

| Quanta | shared | saveloop | flushall | flushsave | flushkeep |
|---|---:|---:|---:|---:|---:|
| RTOS 10K/10K | 7.06 | **6.01** | 8.00 | 6.41 | 7.55 |
| RTOS 100K/100K | 5.67 | **5.16** | 5.70 | 5.24 | 5.73 |
| ISR-like 10K/1K | 6.15 | **5.49** | 8.00 | 6.41 | 7.09 |

**Seeded subset (honest profile), 1 KB TAGE + loop, RTOS 10K/10K.** Warm 1.08, E7 retained 1.49.

| Policy | MPKI |
|---|---:|
| shared | 1.49 |
| saveloop | **1.14** |
| flushall | 2.47 |
| flushsave | 1.51 |
| flushkeep | 2.10 |

**Loop-predictor coverage of A's conditionals** (1 KB, 10K/10K): shared 14.3%, saveloop 18.3%, flushall 13.5%, flushsave 17.2%, flushkeep 14.3%. Accuracy stays at 99.8–99.9% under every policy. The other task lowers coverage by evicting A's entries from the 4-entry table; it does not cause wrong predictions.

What this shows:
1. **Kept loop entries stay useful only if they are per task.**
   - flushsave reproduces E7: 4.40 vs 4.39, and 1.51 vs 1.49 on the seeded subset.
   - flushkeep, where the retained loop predictor is shared, keeps only 27% of E7's gain at 10K/10K ((6.22−5.73)/(6.22−4.39)) and none at 100K/100K (2.79 vs 2.78).
   - The exception is short ISR-like bursts, where it keeps 59%; B runs only 1K instructions and evicts less.
   - Per benchmark, the loop kernels show this most clearly. depthconv scores 0.05 per-task vs 0.81 shared-retained; matmult-int 0.08 vs 0.47.
2. **Pollution from another task is much milder than a flush.** At 1 KB, 10K/10K, shared state costs +43% over solo warm (1.80 vs 1.26). A flush costs +394%. If an embedded predictor does not have to be flushed for isolation, sharing it is clearly better.
3. **Saving the loop predictor per task is the best policy in every case tested.** saveloop is lowest for all quanta and both budgets.
   - At 1 KB it recovers 52% of the shared-state loss across all benchmarks ((1.80−1.52)/(1.80−1.26)) and 85% on the seeded subset ((1.49−1.14)/(1.49−1.08)).
   - The context is 156 bits, about 5 32-bit words. **[Estimate]** That is a few cycles per switch, small compared with a typical RTOS register save. Not modelled.
4. **At 64 B, another task's state can be worse than a clean start.** Under RTOS quanta, flushing TAGE while saving the loop (flushsave) beats sharing everything: 6.41 vs 7.06 at 10K, and 5.24 vs 5.67 at 100K. On the seeded subset it wins at every quantum (1.84 vs 2.53, 1.69 vs 2.09, 1.84 vs 2.12). So for the smallest predictors, isolation (flush at switch) costs almost nothing once the loop predictor is saved per task. That suits security-partitioned MCUs (TrustZone-M, separate tasks under an MPU).
5. **Bias hints add little once the loop is per task.** With saveloop at 1 KB, they move MPKI from 1.52 to 1.44 on all benchmarks and from 1.14 to 1.19 on the seeded subset. The effect is within noise or optimistic.

Caveats specific to E8:
- **Only two tasks.** Real RTOS systems have more tasks plus nested interrupts.
- **ISR modelled as a long benchmark.** The ISR-like B is a 1K-instruction slice of another long-running benchmark, not real handler code, which is usually short and repetitive and might train the predictor better.
- **Fixed quanta.** Switches occur at fixed instruction counts, not at blocking calls.
- **Arbitrary code placement.** The address offset between A and B is arbitrary, and real flash layouts alias differently.
- **Switch overhead not counted.** The cycles to save and restore the loop context are not included.

### 2.1d What else is worth keeping across a flush [Measured, E7b]

**Question.** E7 kept only the 156-bit loop predictor, and table-driven code (nsichneu, ud, md5sum, picojpeg) recovered nothing. Is a few more retained bits enough to fix that?

**Setup.** Same as E7: TAGE-lite plus a 4-entry loop predictor, all 20 benchmarks, flushed every 10K or 100K instructions except the retained parts. The options split the predictor into its pieces:
- **hist:** the global history register (16 bits at 1 KB)
- **base bimodal:** TAGE's untagged base table
- **tagged:** TAGE's tagged tables
- **seedN:** a new, separate N-entry 2-bit bimodal (2N bits, taken from the budget) that is kept powered, updated on every branch, and copied into the base table after each flush

**1 KB, all 20 benchmarks** (warm 1.26; nothing retained 6.22 at 10K, 2.79 at 100K). Recovery is the share of the flush loss won back.

| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |
|---|---:|---:|---:|---:|---:|
| loop (E7) | 156 | 4.39 | 37% | 2.34 | 29% |
| loop+hist | 188 | 4.37 | 37% | 2.35 | 29% |
| loop+seed16 | 188 | 4.79 | 29% | 2.41 | 25% |
| loop+seed64 | 284 | 5.54 | 14% | 2.57 | 14% |
| loop+seed256 | 668 | 5.21 | 21% | 2.47 | 21% |
| loop+base bimodal | 2164 | 3.17 | 62% | 1.94 | 55% |
| loop+tagged | 6136 | 1.79 | 89% | 1.50 | 84% |
| everything (check) | 8176 | 1.31 | 99% | 1.29 | 98% |

**Seeded subset (honest profile), 1 KB, flush 10K** (warm 1.08, nothing retained 2.46): loop 1.49 (70%), loop+hist 1.50, loop+seed64 2.17 (21%), loop+base bimodal 1.45 (73%), loop+tagged 1.15 (95%).

**64 B, all 20 benchmarks, flush 10K** (warm 4.56, nothing retained 8.04): loop 6.43 (46%), loop+seed16 6.34 (49%), loop+base bimodal (244 bits) 5.80 (64%), loop+tagged (402 bits) 5.06 (86%), everything (506 bits) 4.63 (98%). seed256 does not fit in 64 B.

What this shows:
1. **The history register is not the problem.** Keeping it changes nothing anywhere (4.37 vs 4.39). Earlier sections called these benchmarks "history-driven"; more precisely, they depend on learned table contents that take many branches to relearn.
2. **The seed bimodal is a negative result.** At 1 KB it is worse than loop alone at every size tested.
   - Likely cause (hypothesis): a small table is indexed by PC modulo N, so many branches share each counter. Copying those aliased counters into the 1024-entry base table replaces the neutral weakly-taken starting state with confidently wrong biases. crc32 goes from 0.08 to 0.28 and depthconv from 0.05 to 0.35.
   - It helps only where many static branches each need just a bias: nsichneu (45.0 → 25.5) and slre (15.1 → 13.8).
   - At 64 B, seed16 is roughly a tie with loop alone on all benchmarks (6.34 vs 6.43) but worse on the seeded subset (2.15 vs 1.85). Not recommended.
3. **nsichneu needs its per-branch biases, not history.** Keeping the base bimodal takes it from 45.0 to 5.0 MPKI. This fits its structure: a very large number of static branches, each executed rarely, so every flush forces the whole bias set to be relearned.
4. **ud, md5sum, aha-mont64 and picojpeg need the tagged tables.** Keeping them brings ud from 18.8 to 3.2 and aha-mont64 from 45.9 to 17.5 (warm 17.6). Keeping the base bimodal barely helps these.
5. **Retention cost rises steeply with recovery at 1 KB.** 156 bits gets 37%, 2164 bits 62%, and 6136 bits 89%. Past the loop predictor, it is a trade between retention leakage and relearning mispredictions, which needs a power model to settle. At 64 B there is no real trade: the whole predictor is 506 bits, about the size of a few registers, and keeping it all recovers 98%.
6. **Bias hints do not combine with the seed.** At 1 KB, flushed every 10K, bias+loop+seed64 scores 2.92 vs 2.69 for bias+loop.

Caveats specific to E7b:
- **The "everything" check is not bit-exact.** It reaches 98–99% rather than 100% at 1 KB and 83% at 64 B with a 100K flush (4.76 vs warm 4.56). The likely cause is that the random-number generator and the usefulness-reset counter restart at each flush. Treat a few percent as the noise floor.
- **Perfect retention, as in E7.** Retention leakage is not modelled.
- **One program only.** Under RTOS sharing (E8), large retained tables would also be polluted by the other task, unless they are saved per task, which costs thousands of bits.

### 2.2 Hints as storage that takes no area [Measured]

Hints mark 31% of dynamic conditional branches, and only 0.29% of hinted branches are predicted wrong. Their value depends on the predictor size:

| Budget | Effect of bias hints |
|---|---|
| 64 B | −29% to −34% |
| 1 KB (TAGE) | −1% |
| 8 KB (TAGE) | +3.5% (slightly worse) |

Hinted loop trip counts were worse than a hardware loop predictor: −22% to −35%, against −30% to −43%.

What is missing in practice: profile-guided hint bits exist in older ISAs and in the literature (e.g., adaptive branch bias measurement). RISC-V conditional branches have no hint field; static prediction is only the BTFN convention set by the offset sign. A hint encoding would need a custom extension or a side table. The case for one is strongest for cores below roughly 256 B of predictor, or cores that lose state often (§2.1).

### 2.3 Code-size optimisation [Measured]

Firmware is usually built with `-Os`. Predictor studies almost always use `-O2`/`-O3`.

| Predictor | -O2 | -Os |
|---|---:|---:|
| BTFN | 20.68 | 30.89 (+49%) |
| TAGE-lite, 1 KB | 2.20 | 2.22 |
| TAGE-lite + loop, 1 KB | 1.26 | 1.78 |

`-Os` removes the layout tuning that BTFN depends on, such as rotated loops and laid-out fall-through paths, and it erodes the loop predictor's advantage. A core with only static prediction pays most for size optimisation. This is a compiler/hardware co-design issue that predictor papers seldom report.

### 2.4 Loop structure dominates [Measured]

52% of dynamic conditionals are backward branches. A 156-bit loop predictor cuts MPKI by 30–43% at every budget, which makes it the best bit-for-bit addition we tested.

**[Hypothesis]** Cores with zero-overhead hardware loops (CORE-V on CV32E40P) take many of these branches out of the stream entirely. A predictor's measured gain on such cores is probably smaller, and a loop predictor may be redundant there. We have not traced code built with hardware loops.

### 2.5 Energy: bits read per prediction [Measured]

| Predictor | Bits read per prediction |
|---|---:|
| bimodal / gshare | 2 |
| TAGE-lite, 64–256 B | 24 |
| TAGE-lite, 1 KB | 38 |
| TAGE-lite, 8 KB | 54 |

Energy-aware prediction is an established topic, covering confidence-based pipeline gating and predictor power reduction. Even so, most proposals report MPKI against storage without access energy. On a single-issue MCU, a predictor lookup happens on almost every fetch. A 19× difference in bits read can cancel a modest MPKI gain. **[Hypothesis]** Gating the tagged tables off for branches that are hinted or confidently in a loop would save most of those reads. We count bits only and have no energy model.

### 2.6 Data-dependent residue, and why correctors did not help [Measured]

Six benchmarks stay at 12–28 MPKI even at 1 KB TAGE: aha-mont64, coremark, huffbench, qrduino, sglib, and xgboost. The hard-branch corrector (1,260 bits) gave mixed results:

| Base predictor | Budget | Corrector effect |
|---|---|---|
| TAGE-lite | 256 B | +14% (worse) |
| TAGE-lite | 1–8 KB | −4.2% to −0.5% |
| gshare | — | −12% to −16% |

On the server side, bias-free history and Whisper-style hints were within noise. 79% of server mispredictions depend on loads with no predictable stride.

**[Hypothesis]** For these branches, removing them helps more than predicting them better. Candidates are if-conversion using RISC-V Zicond (`czero.eqz/nez`) and branchless library kernels. This lies outside the predictor and is seldom considered together with it. It is untested here.

---

## 3. Factors from the literature that predictor papers usually omit

### 3.1 WCET analyzability [Literature]

A separate body of real-time research models predictors for worst-case timing analysis:
- Chronos/IPET-based ILP models of bimodal and gshare
- Burguière and Rochange's work on modelling dynamic predictors
- Schoeberl's fully associative, tagged predictor for Patmos, which allows scope-based analysis at up to about 64 entries

Without such a model, a WCET tool must assume every branch is mispredicted. That is why hard real-time parts often stick with static prediction. Mainstream accuracy-oriented proposals (TAGE variants, correctors) almost never report whether they can be analysed.

Our results point to a hint-heavy, history-light design as a natural compromise. Hinted branches are deterministic; a loop predictor's behaviour can be bounded from trip counts. **[Hypothesis]** We have not run a WCET tool.

### 3.2 Flash wait states and taken-branch bubbles [Literature + assumed model]

On flash-based MCUs, a mispredicted or taken branch restarts a non-sequential flash fetch. The penalty grows with wait states (see Arm's Cortex-M3 branch-target-forwarding documentation and vendor flash/prefetch notes).

Taken branches cost cycles even when predicted correctly:
- Ibex: 2 or more cycles
- CV32E40P: 3 cycles (4 if misaligned)

A direction predictor without a BTB does nothing about those bubbles. Our cycle model is assumed, not measured on silicon: BTFN loses 6.4%, 9.3% or 25.5% of cycles across the three core classes, against 1.6%, 2.4% or 7.5% for a 1 KB TAGE. The gap widens with penalty, so the right predictor size depends on the flash configuration, not just the core.

### 3.3 Penalty that changes with clock frequency [Hypothesis, not found in literature]

Flash wait states are set from clock frequency and voltage. When an MCU lowers its clock, wait states can drop to zero, and the mispredict penalty shrinks with them. A predictor could therefore be scaled down or gated off at low frequency, where it saves little time but still costs energy, and fully enabled at high frequency. We found no published work on this. It would need a cycle-and-energy model to test.

---

## 4. Suggested additions to the research plan (E6–E9)

| ID | Experiment | Status | Effort |
|---|---|---|---|
| E6 | State-loss sweep (flush) | **Done**: §2.1 | — |
| E7 | Partial retention: keep only loop predictor across flush | **Done**: §2.1b (2.69 MPKI at 1 KB/10K; 37–70% loss recovered) | — |
| E7b | Retain history, a seed bimodal, the base bimodal or the tagged tables too | **Done**: §2.1d (history worthless; seed bimodal negative; base bimodal 62%, tagged tables 89% at 1 KB) | — |
| E8 | Two tasks sharing one predictor (RTOS/ISR interleave) | **Done**: §2.1c (per-task loop save is best policy; a shared retained loop keeps only 27% of E7's gain) | — |
| E8b | More than two tasks, real ISR handler code, cost of the switch | Not run | ~1 day |
| E9 | Zicond if-conversion on the six residue benchmarks | Not run | 1–2 days (compiler flags, retrace) |
| — | WCET bound of hinted+loop design with an IPET tool | Not run | Multi-day |

E8 answered E7's open question: retained loop entries stay useful only when they are kept per task. E7b showed that recovering more than the loop predictor's share needs whole tables kept (thousands of bits at 1 KB), so retention is a power trade, not a free win. E9 is now the next step; it targets the large residue of data-dependent mispredictions that no retention policy touches.

---

## 5. Limits of this analysis

- **Simulation and traces.** All measurements come from a functional trace-driven simulator on RV64 user-mode QEMU traces of Embench-IoT and CoreMark. They are not bare-metal RV32, have no real interrupts, and no RTL or silicon was involved.
- **Approximate models.** Cycle and energy figures are assumed models or bit counts.
- **Optimistic hints.** In the main sweep and E6, the bias hints come from the same-input profile. The seeded subset is the honest estimate.
- **Search limits.** "Not found in literature" means not found in a targeted search, not proof that it is absent.
- **Uncommitted changes.** These are in the prototype repo but not yet committed:
  - the `flush` and `retain=loop` options, and the two-task mode (`--other`, `--other-profile`, `--mt QA,QB,CTX`)
  - the E7b options `retain=loop+hist+bim+tagged` and `rbim=N`
  - `scripts/exp_flush.py`, `scripts/exp_retain.py`, `scripts/exp_retain2.py`, `scripts/exp_mt.py`
  - `results/flush_*`, `results/retain_*`, `results/retain2_*`, `results/mt_*`

### Sources (literature claims)
1. Vuciniarski et al., context-switch effects on branch prediction, ICCD 2003 — https://ics.uci.edu/~alexvuci/Papers/iccd03.pdf
2. CSAF context-switch accuracy framework (2018) — https://arxiv.org/html/1805.00585
3. OPTS predictor table switching (2002) — https://www.sciencedirect.com/science/article/abs/pii/S0141933102000418
4. Schoeberl et al., time-predictable branch prediction (Patmos) — https://www.jopdesign.com/doc/branchpred.pdf
5. Burguière & Rochange, modelling dynamic predictors for WCET, RTNS 2011 — https://irit.fr/publis/TRACES/12716_rtns2011.pdf
6. Li, Mitra, Roychoudhury, WCET with branch prediction (Chronos) — https://comp.nus.edu.sg/~abhik/pdf/wcet02.pdf
7. Low-overhead confidence estimation for embedded pipeline gating, PATMOS 2005 — https://www.ece.uvic.ca/~amiralib/publications/PATMOS2005.pdf
8. Hicks, adaptive branch bias measurement (PhD thesis, 2010) — https://uhra.herts.ac.uk/id/eprint/16385/
9. Arm Cortex-M3 TRM, branch target forwarding — https://support.arm.com/documentation/ddi0337/e/Introduction/Branch-target-forwarding
10. Sub-KB predictor exploration on CVA6S+, NORCAS 2026 — https://doi.org/10.1109/norcas71164.2026.11791012
11. RISC-V unprivileged ISA (static prediction convention) — https://docs.riscv.org/reference/isa/v20260120/unpriv/rv32.html
