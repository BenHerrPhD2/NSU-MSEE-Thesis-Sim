#!/usr/bin/env python3
"""E6: predictor state loss (power-gated sleep without retention / full eviction by another task).
Resets all dynamic predictor state every F instructions; static hints (in the encoding) survive."""
import json, math, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
BENCH = sorted(f[5:-4] for f in os.listdir("traces/embedded") if f.startswith("eval_") and f.endswith(".bpt"))
FL = [0, 1000000, 100000, 10000]
BASE = ["btfn", "bimodal:B=512", "tage:B=512", "bimodal:B=512:bias=0.99", "tage:B=512:bias=0.99:loop=4:loophint=1",
        "bimodal:B=8192", "gshare:B=8192", "tage:B=8192", "tage:B=8192:loop=4", "tage:B=8192:bias=0.99",
        "tage:B=8192:bias=0.99:loop=4:loophint=1"]
def specs(): return [s if f == 0 or s == "btfn" else f"{s}:flush={f}" for s in BASE for f in FL if not (s == "btfn" and f)]
def job(b):
    cmd = ["bin/embsim", "--profile", f"traces/embedded/prof_{b}.bpt"]
    for s in specs(): cmd += ["--cfg", s]
    out = subprocess.run(cmd + [f"traces/embedded/eval_{b}.bpt"], capture_output=True, text=True).stdout
    return b, [json.loads(l) for l in out.splitlines() if l.startswith("{")]
R = {}
with ThreadPoolExecutor(int(os.environ.get("JOBS", 8))) as ex:
    for b, rows in ex.map(job, BENCH):
        for r in rows: R[(b, r["spec"])] = r
def mpki(r): return 1000.0 * r["miss"] / r["inst"]
def gm(s): return math.exp(sum(math.log(max(mpki(R[(b, s)]), 1e-3)) for b in BENCH) / len(BENCH))
with open("results/flush_raw.csv", "w") as f:
    f.write("bench,spec,inst,miss,mpki,flushes\n")
    for (b, s), r in sorted(R.items()): f.write(f"{b},{s},{r['inst']},{r['miss']},{mpki(r):.4f},{r.get('flushes',0)}\n")
md = ["# E6 — predictor state loss (flush every F instructions)", "",
      "Geomean conditional MPKI over %d embedded benchmarks (-O2). Flush = all dynamic tables and history reset; "
      "static bias/trip hints live in the instruction encoding and survive. Bias hints use the same-input profile "
      "(optimistic; see seeded-subset caveat in embedded_summary.md)." % len(BENCH), "",
      "| Config | no flush | 1M | 100K | 10K | Δ at 10K |", "|---|---:|---:|---:|---:|---:|"]
md.append(f"| btfn (stateless) | {gm('btfn'):.2f} | — | — | — | 0% |")
for s in BASE[1:]:
    v = [gm(s if f == 0 else f"{s}:flush={f}") for f in FL]
    md.append(f"| {s} | " + " | ".join(f"{x:.2f}" for x in v) + f" | {100*(v[3]/v[0]-1):+.0f}% |")
open("results/flush_summary.md", "w").write("\n".join(md) + "\n"); print("\n".join(md))
