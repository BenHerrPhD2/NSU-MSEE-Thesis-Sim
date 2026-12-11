#!/usr/bin/env python3
"""E7: partial retention. Like E6 (all dynamic state reset every F instructions), but the 156-bit loop
predictor may be kept powered (retain=loop). Static bias hints live in the encoding and always survive."""
import json, math, os, subprocess
from concurrent.futures import ThreadPoolExecutor
BENCH = sorted(f[5:-4] for f in os.listdir("traces/embedded") if f.startswith("eval_") and f.endswith(".bpt"))
SEEDED = {"crc32", "matmult-int", "tarfind", "wikisort", "coremark"}  # profile input != eval input
FL = [0, 1000000, 100000, 10000]
BUDGETS = [512, 2048, 8192]
VARIANTS = [("TAGE", "tage:B={B}"), ("TAGE+loop", "tage:B={B}:loop=4"), ("TAGE+loop, loop retained", "tage:B={B}:loop=4|R"),
            ("TAGE+bias+loop", "tage:B={B}:bias=0.99:loop=4"), ("TAGE+bias+loop, loop retained", "tage:B={B}:bias=0.99:loop=4|R"),
            ("TAGE+bias+hinted loop", "tage:B={B}:bias=0.99:loop=4:loophint=1"), ("bimodal+bias", "bimodal:B={B}:bias=0.99")]
def spec(t, B, f):
    s, r = (t.format(B=B).split("|") + [""])[:2]
    if f == 0: return s  # retention is irrelevant without flushes
    return s + f":flush={f}" + (":retain=loop" if r else "")
def all_specs(): return sorted({"btfn"} | {spec(t, B, f) for _, t in VARIANTS for B in BUDGETS for f in FL})
def job(b):
    cmd = ["bin/embsim", "--profile", f"traces/embedded/prof_{b}.bpt"]
    for s in all_specs(): cmd += ["--cfg", s]
    out = subprocess.run(cmd + [f"traces/embedded/eval_{b}.bpt"], capture_output=True, text=True, check=True).stdout
    return b, [json.loads(l) for l in out.splitlines() if l.startswith("{")]
R = {}
with ThreadPoolExecutor(int(os.environ.get("JOBS", 8))) as ex:
    for b, rows in ex.map(job, BENCH):
        for r in rows: R[(b, r["spec"])] = r
missing = [(b, s) for b in BENCH for s in all_specs() if (b, s) not in R]
assert not missing, f"missing results: {missing[:5]}"
def mpki(r): return 1000.0 * r["miss"] / r["inst"]
def gm(s, bs=BENCH): return math.exp(sum(math.log(max(mpki(R[(b, s)]), 1e-3)) for b in bs) / len(bs))
with open("results/retain_raw.csv", "w") as f:
    f.write("bench,spec,inst,miss,mpki,flushes,bits\n")
    for (b, s), r in sorted(R.items()): f.write(f"{b},{s},{r['inst']},{r['miss']},{mpki(r):.4f},{r.get('flushes',0)},{r['bits']}\n")
def table(bs, title):
    md = [title, "", "| Budget | Config | no flush | 1M | 100K | 10K |", "|---|---|---:|---:|---:|---:|",
          f"| 0 | BTFN (stateless) | {gm('btfn', bs):.2f} | — | — | — |"]
    for B in BUDGETS:
        for name, t in VARIANTS:
            md.append(f"| {B//8} B | {name} | " + " | ".join(f"{gm(spec(t, B, f), bs):.2f}" for f in FL) + " |")
    return md + [""]
S = sorted(SEEDED & set(BENCH))
md = ["# E7 — partial retention (loop predictor kept powered across state loss)", "",
      f"Geomean conditional MPKI, {len(BENCH)} embedded benchmarks (-O2). Every F instructions all dynamic state is reset "
      "(TAGE/bimodal tables, global history, and the loop predictor unless 'loop retained'). Bias hints are in the "
      "instruction encoding and survive. Loop predictor = 156 bits, included in the budget.", ""]
md += table(BENCH, "## All benchmarks (bias hints from same-input profile: optimistic)")
md += table(S, f"## Seeded subset ({', '.join(S)}): honest profile transfer")
# per-benchmark retention effect at 1 KB, F=10K
md += ["## Per-benchmark effect of retaining the loop predictor (1 KB TAGE+loop, flush every 10K)", "",
       "| Benchmark | warm | flushed | flushed, loop retained | recovered |", "|---|---:|---:|---:|---:|"]
for b in BENCH:
    w, fl, rt = (mpki(R[(b, spec("tage:B={B}:loop=4" + x, 8192, f))]) for x, f in (("", 0), ("", 10000), ("|R", 10000)))
    rec = (fl - rt) / (fl - w) * 100 if fl - w > 1e-9 else float("nan")
    md.append(f"| {b}{'*' if b in SEEDED else ''} | {w:.2f} | {fl:.2f} | {rt:.2f} | {rec:.0f}% |")
open("results/retain_summary.md", "w").write("\n".join(md) + "\n"); print("\n".join(md))
