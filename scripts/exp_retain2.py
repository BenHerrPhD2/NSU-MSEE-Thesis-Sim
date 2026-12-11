#!/usr/bin/env python3
"""E7b: which parts of a TAGE+loop predictor are worth keeping across a state flush?
Decomposes the flush loss into loop / global history / TAGE base bimodal / tagged tables, and tests a
small separately retained 'seed' bimodal (rbim=N, 2N bits charged to the budget) that re-seeds the base
table after each flush."""
import json, math, os, subprocess
from concurrent.futures import ThreadPoolExecutor
T = "traces/embedded"
BENCH = sorted(f[5:-4] for f in os.listdir(T) if f.startswith("eval_") and f.endswith(".bpt"))
SEEDED = {"crc32", "matmult-int", "tarfind", "wikisort", "coremark"}
BUDGETS = [("1 KB", 8192), ("64 B", 512)]
FLUSHES = [10000, 100000]
RET = [("none", ""), ("loop (E7)", ":retain=loop"), ("loop+hist", ":retain=loop+hist"),
       ("loop+seed16", ":retain=loop:rbim=16"), ("loop+seed64", ":retain=loop:rbim=64"),
       ("loop+seed256", ":retain=loop:rbim=256"), ("loop+hist+seed64", ":retain=loop+hist:rbim=64"),
       ("loop+base bimodal", ":retain=loop+bim"), ("loop+tagged", ":retain=loop+tagged"),
       ("loop+hist+bim", ":retain=loop+hist+bim"), ("everything (check)", ":retain=loop+hist+bim+tagged")]
EXTRA = [("bias+loop+seed64", "tage:B=8192:bias=0.99:loop=4:flush=10000:retain=loop:rbim=64"),
         ("bias+loop (E7)", "tage:B=8192:bias=0.99:loop=4:flush=10000:retain=loop")]

def specs():
    out = []
    for _, B in BUDGETS:
        out.append(f"tage:B={B}:loop=4")
        for f in FLUSHES:
            out += [f"tage:B={B}:loop=4:flush={f}{r}" for _, r in RET]
    return out + [s for _, s in EXTRA]

def run(b):
    cmd = ["bin/embsim", "--profile", f"{T}/prof_{b}.bpt"] + sum((["--cfg", s] for s in specs()), []) + [f"{T}/eval_{b}.bpt"]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    return [json.loads(l) for l in out.splitlines()]

R = {}
with ThreadPoolExecutor(int(os.environ.get("JOBS", 6))) as ex:
    for b, rows in zip(BENCH, ex.map(run, BENCH)):
        for d in rows:
            if "error" not in d: R[(b, d["spec"])] = d
def mpki(b, s): d = R[(b, s)]; return 1000 * d["miss"] / d["inst"]
def gm(s, bs): return math.exp(sum(math.log(max(mpki(b, s), 1e-3)) for b in bs) / len(bs))
with open("results/retain2_raw.csv", "w") as f:
    f.write("bench,spec,bits,retained_bits,inst,miss,mpki,loop_used,flushes\n")
    for (b, s), d in sorted(R.items()):
        f.write(f"{b},{s},{d['bits']},{d['retained_bits']},{d['inst']},{d['miss']},{mpki(b, s):.4f},{d['loop_used']},{d['flushes']}\n")

md = ["# E7b — what to retain across a predictor flush", "",
      "TAGE-lite + 4-entry loop predictor; dynamic state flushed every N instructions except the retained parts. "
      "`seedN` = separate N-entry 2-bit bimodal kept powered (2N bits, taken from the budget) that shadows every "
      "update and re-seeds the TAGE base table after each flush. `retained bits` = state that must survive the flush. "
      "Recovery = share of the flush loss (flushed − warm) won back.", ""]
for bn, B in BUDGETS:
    for bs_name, bs in [("all 20", BENCH), ("seeded 5", sorted(SEEDED))]:
        warm = gm(f"tage:B={B}:loop=4", bs)
        md += [f"## {bn}, {bs_name} benchmarks (warm {warm:.2f} MPKI)", "",
               "| Retained | retained bits | flush 10K | recovery | flush 100K | recovery |", "|---|---:|---:|---:|---:|---:|"]
        for name, r in RET:
            if (BENCH[0], f"tage:B={B}:loop=4:flush=10000{r}") not in R:
                md.append(f"| {name} | — | over budget | | | |"); continue
            cells = []
            for f in FLUSHES:
                none, v = gm(f"tage:B={B}:loop=4:flush={f}", bs), gm(f"tage:B={B}:loop=4:flush={f}{r}", bs)
                cells += [f"{v:.2f}", f"{100 * (none - v) / (none - warm):.0f}%" if none > warm else "—"]
            rb = R[(BENCH[0], f"tage:B={B}:loop=4:flush=10000{r}")]["retained_bits"]
            md.append(f"| {name} | {rb} | " + " | ".join(cells) + " |")
        md.append("")
md += ["## With bias hints (1 KB, flush 10K)", "", "| Config | all 20 | seeded 5 |", "|---|---:|---:|"]
for name, s in EXTRA:
    md.append(f"| {name} | {gm(s, BENCH):.2f} | {gm(s, sorted(SEEDED)):.2f} |")
md += ["", "## Per benchmark (1 KB, flush 10K, MPKI)", "",
       "| Bench | warm | none | loop | loop+hist | loop+seed64 | loop+seed256 | loop+base bim | loop+tagged |",
       "|---|---:|---:|---:|---:|---:|---:|---:|---:|"]
cols = ["", ":retain=loop", ":retain=loop+hist", ":retain=loop:rbim=64", ":retain=loop:rbim=256", ":retain=loop+bim", ":retain=loop+tagged"]
for b in BENCH:
    md.append(f"| {b}{'*' if b in SEEDED else ''} | {mpki(b, 'tage:B=8192:loop=4'):.2f} | " +
              " | ".join(f"{mpki(b, 'tage:B=8192:loop=4:flush=10000' + c):.2f}" for c in cols) + " |")
open("results/retain2_summary.md", "w").write("\n".join(md) + "\n"); print("\n".join(md))
