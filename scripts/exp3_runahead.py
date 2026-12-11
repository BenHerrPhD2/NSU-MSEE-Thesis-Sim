"""Experiment 3: branch-runahead feasibility on the 7 real programs (trace-level analysis, no timing).

Inputs: traces/qemu_dep/<prog>.{bpt,dep}, produced together by the extended QEMU plugin
(`DEPS=1 TDIR=traces/qemu_dep scripts/gen_qemu_traces.sh`), so the k-th DepRec belongs to the k-th
conditional branch of the trace. The 32 KB baseline is replayed with `bpsim --dump-miss` to mark which
conditional branches it mispredicts. For those mispredictions we ask whether the branch's dependence
chain looks like something a runahead / precomputation engine could execute ahead of the core:
  bounded   : the slice ends at the previous instance of the same branch (one iteration) and is not capped
  short     : <= 32 dynamic instructions in that slice
  repeatable: the slice's static-PC signature equals that branch's most common signature
  inputs    : A = no loads in the slice; B = loads, all stride-predictable addresses;
              C = at least one load whose address the stride predictor misses (pointer/data dependent)
  'feasible' = bounded & short & repeatable & (A or B). C with the unpredictable load >= 100
  instructions before the branch is reported separately ('C, early load').
Writes results/exp3_per_program.csv and results/exp3_runahead.md.
"""
import csv
import os
import subprocess

import numpy as np

from runlib import BPSIM, ROOT

PROGS = ["gzip9_gccbin", "bzip2_text", "xz6_gccbin", "sort_lines", "sqlite_queries", "python_interp", "perl_regex"]
D = os.path.join(ROOT, "traces", "qemu_dep")
DEP = np.dtype([("size", "<u2"), ("depth", "u1"), ("loads", "u1"), ("unpred", "u1"), ("flags", "u1"), ("udist", "<u2"),
                ("ldist", "<u2"), ("span", "<u2"), ("sig", "<u4"), ("iter", "<u2")])
REC = np.dtype([("pc", "<u8"), ("target", "<u8"), ("ninst", "<u4"), ("type", "u1"), ("taken", "u1"), ("pad", "<u2")])
SHORT, EARLY = 32, 100


def analyse(p):
    tr = np.fromfile(os.path.join(D, p + ".bpt"), dtype=REC, offset=8)
    dep = np.fromfile(os.path.join(D, p + ".dep"), dtype=DEP)
    pcs = tr["pc"][tr["type"] == 0]
    mf = os.path.join(D, p + ".miss")
    out = subprocess.run([BPSIM, "--config", "base", "--budget-kb", "32", "--dump-miss", mf, os.path.join(D, p + ".bpt")],
                         check=True, capture_output=True, text=True).stdout
    import json
    seg = json.loads(out)["segments"][0]
    mb = np.fromfile(mf, dtype=np.uint8)
    n = min(len(pcs), len(dep), len(mb))
    assert abs(len(pcs) - len(dep)) <= 1 and len(mb) == len(pcs), (p, len(pcs), len(dep), len(mb))
    pcs, dep, miss = pcs[:n], dep[:n], (mb[:n] & 1).astype(bool)

    # dominant slice signature per static branch
    order = np.lexsort((dep["sig"], pcs))
    sp, ss = pcs[order], dep["sig"][order]
    brk = np.r_[True, (sp[1:] != sp[:-1]) | (ss[1:] != ss[:-1])]
    gid = np.cumsum(brk) - 1
    cnt = np.bincount(gid)
    gpc, gsig = sp[brk], ss[brk]
    dom = {}
    for pc, sig, c in zip(gpc.tolist(), gsig.tolist(), cnt.tolist()):
        if pc not in dom or c > dom[pc][1]:
            dom[pc] = (sig, c)
    domsig = np.array([dom[x][0] for x in pcs.tolist()], dtype=np.uint32)
    repeat = dep["sig"] == domsig

    bounded = ((dep["flags"] & 8) != 0) & ((dep["flags"] & 2) == 0)
    short = dep["size"] <= SHORT
    catA = dep["loads"] == 0
    catB = (dep["loads"] > 0) & (dep["unpred"] == 0)
    catC = dep["unpred"] > 0
    early = catC & (dep["udist"] != 0xFFFF) & (dep["udist"] >= EARLY)
    feas = bounded & short & repeat & (catA | catB)
    feasC = bounded & short & repeat & early

    m = miss
    nm = max(1, m.sum())
    # concentration: top 16 static branches by misses
    upc, inv = np.unique(pcs[m], return_inverse=True)
    per = np.bincount(inv)
    top = upc[np.argsort(-per)[:16]]
    intop = np.isin(pcs, top) & m
    r = dict(program=p, cond=int(n), base_misses=int(m.sum()), base_mpki=round(1000 * seg["miss"] / seg["inst"], 4),
             top16_miss_share=round(intop.sum() / nm, 3),
             slice_size_median=float(np.median(dep["size"][m])) if m.any() else 0,
             slice_size_p90=float(np.percentile(dep["size"][m], 90)) if m.any() else 0,
             depth_median=float(np.median(dep["depth"][m])) if m.any() else 0,
             iter_median=float(np.median(dep["iter"][m & ((dep["flags"] & 8) != 0)])) if (m & ((dep["flags"] & 8) != 0)).any() else 0,
             bounded=round((m & bounded).sum() / nm, 3), short=round((m & short).sum() / nm, 3),
             repeatable=round((m & repeat).sum() / nm, 3),
             A_no_loads=round((m & catA).sum() / nm, 3), B_predictable_loads=round((m & catB).sum() / nm, 3),
             C_unpredictable_load=round((m & catC).sum() / nm, 3), C_early_load=round((m & early).sum() / nm, 3),
             store_to_load_in_slice=round((m & ((dep["flags"] & 4) != 0)).sum() / nm, 3),
             feasible=round((m & feas).sum() / nm, 3), feasible_with_early_C=round((m & (feas | feasC)).sum() / nm, 3),
             feasible_top16=round((intop & feas).sum() / max(1, intop.sum()), 3),
             all_cond_C=round(catC.mean(), 3), all_cond_feasible=round(feas.mean(), 3))
    os.remove(mf)
    return r


def main():
    rows = [analyse(p) for p in PROGS]
    with open(os.path.join(ROOT, "results", "exp3_per_program.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys())); w.writeheader(); w.writerows(rows)
    L = ["# Experiment 3: branch-runahead feasibility on 7 real programs (32 KB baseline mispredictions)", "",
         "All shares are fractions of the baseline's conditional mispredictions in each 30M-instruction trace.",
         f"'Feasible' = slice bounded by the previous instance of the branch, <= {SHORT} instructions, repeatable "
         "(dominant static signature), and no load with a stride-unpredictable address. Trace analysis only: no timing.", "",
         "| Program | Base MPKI | Misses | Top-16 PCs share | Slice size med / p90 | Iter. length med | Bounded | Short | Repeatable | A: no loads | B: predictable loads | C: unpredictable load | C, load >= 100 instr early | Feasible | Feasible incl. early C |",
         "|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in rows:
        L.append(f"| {r['program']} | {r['base_mpki']:.3f} | {r['base_misses']} | {r['top16_miss_share']:.0%} | "
                 f"{r['slice_size_median']:.0f} / {r['slice_size_p90']:.0f} | {r['iter_median']:.0f} | {r['bounded']:.0%} | {r['short']:.0%} | "
                 f"{r['repeatable']:.0%} | {r['A_no_loads']:.0%} | {r['B_predictable_loads']:.0%} | {r['C_unpredictable_load']:.0%} | "
                 f"{r['C_early_load']:.0%} | {r['feasible']:.0%} | {r['feasible_with_early_C']:.0%} |")
    tm = sum(r["base_misses"] for r in rows)
    wavg = lambda k: sum(r[k] * r["base_misses"] for r in rows) / tm
    L += ["", f"Miss-weighted over all 7 programs ({tm} mispredictions): feasible {wavg('feasible'):.0%}, "
          f"feasible incl. early C {wavg('feasible_with_early_C'):.0%}, C (unpredictable-address load in chain) "
          f"{wavg('C_unpredictable_load'):.0%}, A {wavg('A_no_loads'):.0%}, B {wavg('B_predictable_loads'):.0%}.", ""]
    open(os.path.join(ROOT, "results", "exp3_runahead.md"), "w").write("\n".join(L))
    print("\n".join(L))


if __name__ == "__main__":
    main()
