#!/usr/bin/env python3
"""E8: two tasks time-share one predictor (RTOS round-robin / ISR-like interference).
Task A = measured benchmark, task B = a different benchmark placed in a separate code region.
Does a loop predictor (shared, or saved/restored per task) stay useful under switching?"""
import json, math, os, subprocess
from concurrent.futures import ThreadPoolExecutor
T = "traces/embedded"
BENCH = sorted(f[5:-4] for f in os.listdir(T) if f.startswith("eval_") and f.endswith(".bpt"))
SEEDED = {"crc32", "matmult-int", "tarfind", "wikisort", "coremark"}
OFFS = [1, 7]  # partner = BENCH[(i+k) % n]: two deterministic pairings per benchmark
QUANTA = [("RTOS 10K/10K", 10000, 10000), ("RTOS 100K/100K", 100000, 100000), ("ISR-like 10K/1K", 10000, 1000)]
CFGS = ["tage:B=8192", "tage:B=8192:loop=4", "tage:B=512:loop=4", "tage:B=8192:bias=0.99:loop=4"]
CTXS = ["shared", "saveloop", "flushall", "flushsave", "flushkeep"]
def ctxs_for(c): return CTXS if "loop=" in c else ["shared", "flushall"]

def solo(b):  # single-task references: warm, and E7-style flush every 10K with loop retained
    specs = CFGS + [c + ":flush=10000" for c in CFGS] + [c + ":flush=10000:retain=loop" for c in CFGS if "loop=" in c]
    cmd = ["bin/embsim", "--profile", f"{T}/prof_{b}.bpt"] + sum((["--cfg", s] for s in specs), []) + [f"{T}/eval_{b}.bpt"]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    return {(b, d["spec"]): 1000 * d["miss"] / d["inst"] for d in map(json.loads, out.splitlines())}

def pair(args):
    b, o = args
    cmd = ["bin/embsim", "--profile", f"{T}/prof_{b}.bpt", "--other", f"{T}/eval_{o}.bpt", "--other-profile", f"{T}/prof_{o}.bpt"]
    for _, qa, qb in QUANTA:
        for x in CTXS: cmd += ["--mt", f"{qa},{qb},{x}"]
    for c in CFGS: cmd += ["--cfg", c]
    out = subprocess.run(cmd + [f"{T}/eval_{b}.bpt"], capture_output=True, text=True, check=True).stdout
    return [d for d in map(json.loads, out.splitlines())]

pairs = [(b, BENCH[(i + k) % len(BENCH)]) for i, b in enumerate(BENCH) for k in OFFS]
S, M = {}, {}
with ThreadPoolExecutor(int(os.environ.get("JOBS", 6))) as ex:
    for r in ex.map(solo, BENCH): S.update(r)
    for (b, o), rows in zip(pairs, ex.map(pair, pairs)):
        for d in rows:
            M[(b, o, d["spec"], d["qa"], d["qb"], d["ctx"])] = d
def ampki(d): return 1000 * d["a_miss"] / d["a_inst"]
with open("results/mt_raw.csv", "w") as f:
    f.write("bench_a,bench_b,spec,qa,qb,ctx,a_inst,a_miss,a_mpki,b_inst,b_miss,a_loop_used,a_loop_miss,switches,b_wraps,bits,ctx_bits\n")
    for k, d in sorted(M.items()):
        f.write(",".join(map(str, k)) + f",{d['a_inst']},{d['a_miss']},{ampki(d):.4f},{d['b_inst']},{d['b_miss']},"
                f"{d['a_loop_used']},{d['a_loop_miss']},{d['switches']},{d['b_wraps']},{d['bits']},{d['ctx_bits']}\n")
def gmean(xs): return math.exp(sum(math.log(max(x, 1e-3)) for x in xs) / len(xs))
def gm_mt(c, qa, qb, x, bs): return gmean([ampki(M[(b, o, c, qa, qb, x)]) for b, o in pairs if b in bs])
def gm_solo(s, bs): return gmean([S[(b, s)] for b in bs])

def table(bs, title):
    md = [title, "", "Task A geomean conditional MPKI (each A paired with 2 different B tasks; %d pairs)." % sum(b in bs for b, _ in pairs), "",
          "| Config | Solo warm | Solo flush 10K | Solo flush 10K, loop retained (E7) | Quanta | shared | saveloop | flushall | flushsave | flushkeep |",
          "|---|---:|---:|---:|---|---:|---:|---:|---:|---:|"]
    for c in CFGS:
        loop = "loop=" in c
        sw, sf = gm_solo(c, bs), gm_solo(c + ":flush=10000", bs)
        sr = f"{gm_solo(c + ':flush=10000:retain=loop', bs):.2f}" if loop else "—"
        for qi, (qn, qa, qb) in enumerate(QUANTA):
            cells = [f"{gm_mt(c, qa, qb, x, bs):.2f}" if x in ctxs_for(c) else "—" for x in CTXS]
            lead = f"| {c} | {sw:.2f} | {sf:.2f} | {sr} |" if qi == 0 else "| | | | |"
            md.append(f"{lead} {qn} | " + " | ".join(cells) + " |")
    return md + [""]

md = ["# E8 — two tasks time-sharing one predictor", "",
      "Task A (measured) runs QA instructions, then task B (another benchmark, code placed in a separate address region) "
      "runs QB instructions, repeating until A finishes. Context-switch policies: **shared** = all state shared; "
      "**saveloop** = TAGE shared, loop predictor (156 bits) saved/restored per task; **flushall** = all dynamic state "
      "flushed at every switch; **flushsave** = TAGE flushed, loop predictor saved/restored per task; **flushkeep** = "
      "TAGE flushed, one loop predictor retained but shared by both tasks (E7 retention without per-task save). "
      "Bias hints (bias=0.99) use each task's own profile (same-input: optimistic).", ""]
md += table(BENCH, "## All benchmarks")
md += table(sorted(SEEDED & set(BENCH)), "## Seeded subset (honest profile transfer)")
# Loop-predictor usefulness: fraction of A's conditionals covered by the loop predictor and its accuracy
c, qa, qb = "tage:B=8192:loop=4", 10000, 10000
md += ["## Loop-predictor coverage for task A (1 KB TAGE+loop, RTOS 10K/10K, summed over pairs)", "",
       "| Policy | A conds predicted by loop | loop accuracy |", "|---|---:|---:|"]
for x in CTXS:
    ds = [M[(b, o, c, qa, qb, x)] for b, o in pairs]
    used, miss, cond = sum(d["a_loop_used"] for d in ds), sum(d["a_loop_miss"] for d in ds), sum(d["a_cond"] for d in ds)
    md.append(f"| {x} | {100*used/cond:.1f}% | {100*(1-miss/max(used,1)):.2f}% |")
md += ["", "## Per-benchmark (1 KB TAGE+loop, RTOS 10K/10K, mean over the 2 partners)", "",
       "| Task A | solo warm | shared | saveloop | flushall | flushsave | flushkeep | E7 retained |", "|---|---:|---:|---:|---:|---:|---:|---:|"]
for b in BENCH:
    v = [sum(ampki(M[(b, o, c, qa, qb, x)]) for bb, o in pairs if bb == b) / len(OFFS) for x in CTXS]
    md.append(f"| {b}{'*' if b in SEEDED else ''} | {S[(b, c)]:.2f} | " + " | ".join(f"{x:.2f}" for x in v) +
              f" | {S[(b, c + ':flush=10000:retain=loop')]:.2f} |")
open("results/mt_summary.md", "w").write("\n".join(md) + "\n"); print("\n".join(md))
