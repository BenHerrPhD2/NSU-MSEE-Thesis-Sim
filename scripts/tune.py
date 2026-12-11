"""Selects corrector parameters on the TUNING traces only (never the evaluation traces).
Objective: mean over tuning traces of equal-budget (32KB) MPKI reduction vs. the baseline."""
import csv
import itertools
import os

from runlib import ROOT, TUNE_TRACES, name_of, run_many

GRID = {
    "entries": [8, 16, 32],
    "overrideTheta": [24, 48, 80],
    "maxTageConf": [0, 1],
    "admitMisses": [6, 12],
}
SHAPES = {  # helper entry shape: (denseBits, sparseSlots, localBits)
    "small": ("denseBits=16", "sparseSlots=8", "localBits=8"),
    "large": ("denseBits=24", "sparseSlots=12", "localBits=12"),
}


def main():
    jobs = [dict(config="base", budget=32, traces=[t]) for t in TUNE_TRACES]
    combos = []
    for shape, vals in itertools.product(SHAPES, itertools.product(*GRID.values())):
        params = tuple(f"{k}={v}" for k, v in zip(GRID, vals)) + SHAPES[shape]
        combos.append((shape, params))
        jobs += [dict(config="plan1", budget=32, traces=[t], params=params) for t in TUNE_TRACES]
    res = run_many(jobs)
    base = {name_of(t): r["segments"][0] for t, r in zip(TUNE_TRACES, res[:len(TUNE_TRACES)])}
    rows = []
    for i, (shape, params) in enumerate(combos):
        rr = res[len(TUNE_TRACES) * (i + 1): len(TUNE_TRACES) * (i + 2)]
        deltas = []
        for t, r in zip(TUNE_TRACES, rr):
            s, b = r["segments"][0], base[name_of(t)]
            deltas.append(1000 * (b["miss"] - s["miss"]) / s["inst"])
        rows.append(dict(shape=shape, params=" ".join(params), corrector_bits=rr[0]["storage"]["corrector"],
                         mean_mpki_reduction=sum(deltas) / len(deltas),
                         mean_mpki_reduction_real=sum(deltas[:-1]) / (len(deltas) - 1),
                         **{name_of(t): round(d, 4) for t, d in zip(TUNE_TRACES, deltas)}))
    rows.sort(key=lambda r: -r["mean_mpki_reduction_real"])
    os.makedirs(os.path.join(ROOT, "results"), exist_ok=True)
    with open(os.path.join(ROOT, "results", "tuning_32kb.csv"), "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader(); w.writerows(rows)
    for r in rows[:8]:
        print("%.4f %.4f %6d %s %s" % (r["mean_mpki_reduction_real"], r["mean_mpki_reduction"], r["corrector_bits"], r["shape"], r["params"]))


if __name__ == "__main__":
    main()
