#!/usr/bin/env python3
"""Embedded branch-prediction study: sweep embsim configs over Embench-IoT + CoreMark RISC-V traces.

Outputs results/embedded_raw.csv, results/embedded_summary.md and results/embedded_*.png.
Cycle model (assumption, functional traces have no timing): CPI = CPI0 + cond_MPKI/1000 * penalty
per core class; taken-branch fetch bubbles and indirect/return prediction are NOT modelled.
"""
import csv, glob, json, math, os, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TR = os.path.join(ROOT, "traces/embedded")
RES = os.path.join(ROOT, "results")
SIM = os.path.join(ROOT, "bin/embsim")
BUDGETS = [512, 2048, 8192, 32768, 65536]          # bits: 64 B, 256 B, 1 KB, 4 KB, 8 KB
LABEL = {512: "64B", 2048: "256B", 8192: "1KB", 32768: "4KB", 65536: "8KB"}
# Benchmarks whose profile input (EMB_SEED=1) actually differs from the evaluation input.
SEEDED = {"crc32", "matmult-int", "tarfind", "wikisort", "coremark"}
# (name, pipeline depth note, CPI0 without mispredictions, mispredict penalty in cycles) -- assumptions.
CORES = [("MCU 2-3 stage (Ibex/E2-class)", 1.0, 2), ("4-5 stage in-order (CV32E40P/E31/M4-class)", 1.0, 3),
         ("superscalar in-order 8-9 stage (VeeR EH1/M7/M85-class)", 0.7, 7)]

def variants(B):
    v = [f"bimodal:B={B}", f"gshare:B={B}", f"tage:B={B}", f"gshare:B={B}:loop=4", f"tage:B={B}:loop=4",
         f"tage:B={B}:loop=4:loophint=1", f"gshare:B={B}:bias=0.99", f"tage:B={B}:bias=0.99",
         f"tage:B={B}:bias=0.99:loop=4:loophint=1", f"gshare:B={B}:corr=1:theta=12", f"tage:B={B}:corr=1:theta=12"]
    return v

def specs():
    s = ["nt", "btfn"]
    for B in BUDGETS: s += variants(B)
    return s

def run_one(job):
    kind, bench = job
    tr = os.path.join(TR, f"{kind}_{bench}.bpt")
    if kind == "eval":
        args = ["--profile", os.path.join(TR, f"prof_{bench}.bpt")]; sp = specs()
    else:  # -Os sensitivity: base families only, own trace as profile is meaningless -> no hints
        args = []; sp = ["nt", "btfn"] + [f"{f}:B={B}" for B in BUDGETS for f in ("bimodal", "gshare", "tage")] + \
                        [f"tage:B={B}:loop=4" for B in BUDGETS]
    cmd = [SIM] + args + sum((["--cfg", x] for x in sp), []) + [tr]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    rows = []
    for line in out.splitlines():
        d = json.loads(line)
        if "error" in d: continue
        d.update(kind=kind, bench=bench, mpki=1000.0 * d["miss"] / d["inst"]); rows.append(d)
    print(f"done {kind} {bench} ({len(rows)} rows)", file=sys.stderr, flush=True)
    return rows

def gmean(xs):
    xs = [max(x, 1e-3) for x in xs]
    return math.exp(sum(map(math.log, xs)) / len(xs))

def variant_name(spec):
    p = spec.split(":"); fam = p[0]; extras = [x for x in p[1:] if not x.startswith("B=") and not x.startswith("theta")]
    return fam + ("+" + "+".join(extras) if extras else "")

def main():
    benches = sorted(os.path.basename(f)[5:-4] for f in glob.glob(os.path.join(TR, "eval_*.bpt")))
    jobs = [("eval", b) for b in benches] + [("os", b) for b in benches if os.path.exists(os.path.join(TR, f"os_{b}.bpt"))]
    with ThreadPoolExecutor(max_workers=int(os.environ.get("JOBS", "6"))) as ex:
        rows = [r for rs in ex.map(run_one, jobs) for r in rs]
    keys = ["kind", "bench", "spec", "family", "budget_bits", "bits", "base_bits", "loop_bits", "corr_bits", "read_bits", "desc",
            "inst", "cond", "cond_back", "miss", "miss_back", "miss_fwd", "mpki", "hint_cond", "hint_miss", "loop_used",
            "loop_miss", "overrides", "good_overrides", "bad_overrides", "hinted_static", "loop_hints", "profile_static_cond"]
    with open(os.path.join(RES, "embedded_raw.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, keys, extrasaction="ignore"); w.writeheader(); w.writerows(rows)

    E = {(r["bench"], r["spec"]): r for r in rows if r["kind"] == "eval"}
    O = {(r["bench"], r["spec"]): r for r in rows if r["kind"] == "os"}
    def gm(D, spec, bs=benches): return gmean([D[(b, spec)]["mpki"] for b in bs if (b, spec) in D])
    def am(D, spec, bs=benches): v = [D[(b, spec)]["mpki"] for b in bs if (b, spec) in D]; return sum(v) / len(v)
    md = ["# Embedded branch-prediction study (Embench-IoT 2.x + CoreMark, RV64GC, -O2)", "",
          f"{len(benches)} benchmarks, traces capped at 20M instructions, conditional-direction MPKI only.",
          "All storage (tables, tags, histories, loop and corrector state) is charged inside the budget.",
          "Profile input differs from the evaluation input only for: " + ", ".join(sorted(SEEDED)) +
          "; for the rest the profile is the evaluation run itself (an upper bound for hints).", "",
          "## 1. Geomean / arithmetic-mean MPKI vs budget", "",
          "| Variant | " + " | ".join(LABEL[B] for B in BUDGETS) + " |", "|---|" + "---|" * len(BUDGETS)]
    vnames = [variant_name(s) for s in variants(512)]
    for i, vn in enumerate(vnames):
        cells = []
        for B in BUDGETS:
            s = variants(B)[i]
            cells.append(f"{gm(E, s):.2f} / {am(E, s):.2f}" if any((b, s) in E for b in benches) else "n/a")
        md.append(f"| {vn} | " + " | ".join(cells) + " |")
    md += ["", f"Static baselines: not-taken {gm(E,'nt'):.2f} / {am(E,'nt'):.2f}; BTFN {gm(E,'btfn'):.2f} / {am(E,'btfn'):.2f} (geo / arith).", ""]

    md += ["## 2. Per-benchmark MPKI at 1 KB (8192 bits)", "",
           "| Benchmark | cond/KI | BTFN | bimodal | gshare | TAGE-lite | TAGE+loop | TAGE+loop+hint | TAGE+bias | TAGE+corr |",
           "|---|---|---|---|---|---|---|---|---|---|"]
    sel = ["btfn", "bimodal:B=8192", "gshare:B=8192", "tage:B=8192", "tage:B=8192:loop=4", "tage:B=8192:loop=4:loophint=1",
           "tage:B=8192:bias=0.99", "tage:B=8192:corr=1:theta=12"]
    for b in benches:
        r0 = E[(b, "btfn")]
        md.append(f"| {b}{'*' if b in SEEDED else ''} | {1000*r0['cond']/r0['inst']:.0f} | " +
                  " | ".join(f"{E[(b,s)]['mpki']:.2f}" if (b, s) in E else "n/a" for s in sel) + " |")
    md += ["", "`*` = profile input differs from evaluation input.", ""]

    md += ["## 3. Effect of each add-on (geomean MPKI change vs the same base at the same budget)", "",
           "| Add-on | " + " | ".join(LABEL[B] for B in BUDGETS) + " |", "|---|" + "---|" * len(BUDGETS)]
    pairs = [("gshare+loop", "gshare:B={B}:loop=4", "gshare:B={B}"), ("tage+loop", "tage:B={B}:loop=4", "tage:B={B}"),
             ("tage+loop+hint", "tage:B={B}:loop=4:loophint=1", "tage:B={B}"), ("gshare+bias", "gshare:B={B}:bias=0.99", "gshare:B={B}"),
             ("tage+bias", "tage:B={B}:bias=0.99", "tage:B={B}"), ("gshare+corr", "gshare:B={B}:corr=1:theta=12", "gshare:B={B}"),
             ("tage+corr", "tage:B={B}:corr=1:theta=12", "tage:B={B}")]
    for name, a, base in pairs:
        cells = []
        for B in BUDGETS:
            sa, sb = a.format(B=B), base.format(B=B)
            bs = [b for b in benches if (b, sa) in E and (b, sb) in E]
            if not bs: cells.append("n/a (does not fit)"); continue
            ga, gb = gm(E, sa, bs), gm(E, sb, bs); better = sum(E[(b, sa)]["miss"] < E[(b, sb)]["miss"] for b in bs)
            cells.append(f"{100*(ga-gb)/gb:+.1f}% ({better}/{len(bs)} better)")
        md.append(f"| {name} | " + " | ".join(cells) + " |")
    md.append("")

    md += ["## 4. Seeded-input subset only (honest profile transfer)", "",
           "| Variant @1KB | geomean MPKI (crc32, matmult-int, tarfind, wikisort, coremark) |", "|---|---|"]
    S = sorted(SEEDED & set(benches))
    for s in ["tage:B=8192", "tage:B=8192:loop=4", "tage:B=8192:loop=4:loophint=1", "tage:B=8192:bias=0.99", "tage:B=8192:bias=0.99:loop=4:loophint=1"]:
        md.append(f"| {variant_name(s)} | {gm(E, s, S):.2f} |")
    md.append("")

    md += ["## 5. Cycle model (assumed CPI0 and penalty per core class; arithmetic-mean MPKI)", "",
           "CPI = CPI0 + MPKI/1000 x penalty. Shown: % cycles lost to conditional mispredictions.", "",
           "| Core class (CPI0, penalty) | BTFN | bimodal 256B | gshare 1KB | TAGE 1KB | TAGE+loop+hint 1KB | TAGE 8KB |", "|---|---|---|---|---|---|---|"]
    cs = ["btfn", "bimodal:B=2048", "gshare:B=8192", "tage:B=8192", "tage:B=8192:loop=4:loophint=1", "tage:B=65536"]
    for name, cpi0, pen in CORES:
        cells = []
        for s in cs:
            m = am(E, s); cpi = cpi0 + m / 1000 * pen; cells.append(f"{100*(cpi-cpi0)/cpi:.1f}%")
        md.append(f"| {name} ({cpi0}, {pen}) | " + " | ".join(cells) + " |")
    md.append("")

    if O:
        md += ["## 6. Compiler sensitivity: -Os vs -O2 (geomean MPKI, base families)", "", "| Variant | -O2 | -Os |", "|---|---|---|"]
        for s in ["btfn", "bimodal:B=2048", "gshare:B=8192", "tage:B=8192", "tage:B=8192:loop=4", "tage:B=65536"]:
            md.append(f"| {variant_name(s)}@{s.split('B=')[-1].split(':')[0] if 'B=' in s else '-'} | {gm(E, s):.2f} | {gm(O, s):.2f} |")
        md.append("")
    md += ["## 7. Storage actually used (bits) for the 1 KB TAGE-lite configuration", "",
           f"`{E[(benches[0], 'tage:B=8192')]['desc']}` = {E[(benches[0], 'tage:B=8192')]['bits']} bits; "
           f"with loop=4: base {E[(benches[0], 'tage:B=8192:loop=4')]['base_bits']} + loop {E[(benches[0], 'tage:B=8192:loop=4')]['loop_bits']} bits.", ""]
    with open(os.path.join(RES, "embedded_summary.md"), "w") as f: f.write("\n".join(md))

    try:
        import matplotlib; matplotlib.use("Agg"); import matplotlib.pyplot as plt
        fig, ax = plt.subplots(figsize=(7, 4.2))
        for i, vn in enumerate(vnames):
            if vn not in ("bimodal", "gshare", "tage", "gshare+loop=4", "tage+loop=4", "tage+bias=0.99", "tage+bias=0.99+loop=4+loophint=1", "tage+corr=1"): continue
            xs, ys = [], []
            for B in BUDGETS:
                s = variants(B)[i]
                if all((b, s) in E for b in benches): xs.append(B / 8); ys.append(gm(E, s))
            ax.plot(xs, ys, marker="o", label=vn)
        ax.axhline(gm(E, "btfn"), ls="--", c="gray", label="BTFN (static)")
        ax.set_xscale("log", base=2); ax.set_xlabel("Direction-predictor storage (bytes)"); ax.set_ylabel("Geomean conditional MPKI")
        ax.set_title("Embench-IoT + CoreMark (RV64GC -O2)"); ax.grid(alpha=.3); ax.legend(fontsize=8)
        fig.tight_layout(); fig.savefig(os.path.join(RES, "embedded_mpki_vs_budget.png"), dpi=130)
        fig, ax = plt.subplots(figsize=(9, 4.2)); w = 0.2
        for j, (s, lab) in enumerate([("btfn", "BTFN"), ("gshare:B=8192", "gshare 1KB"), ("tage:B=8192", "TAGE-lite 1KB"),
                                      ("tage:B=8192:loop=4", "TAGE-lite+loop 1KB")]):
            ax.bar([k + (j - 1.5) * w for k in range(len(benches))], [E[(b, s)]["mpki"] for b in benches], w, label=lab)
        ax.set_xticks(range(len(benches))); ax.set_xticklabels(benches, rotation=60, ha="right", fontsize=8)
        ax.set_ylabel("Conditional MPKI"); ax.set_yscale("symlog", linthresh=1); ax.legend(fontsize=8, ncol=4, loc="upper center", bbox_to_anchor=(0.5, 1.12)); ax.grid(axis="y", alpha=.3)
        fig.tight_layout(); fig.savefig(os.path.join(RES, "embedded_per_bench_1kb.png"), dpi=130)
    except ImportError:
        print("matplotlib missing; plots skipped", file=sys.stderr)

if __name__ == "__main__":
    main()
