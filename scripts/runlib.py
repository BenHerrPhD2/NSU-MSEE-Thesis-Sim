"""Shared helpers: run bpsim jobs in parallel and collect JSON results."""
import json
import os
import subprocess
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BPSIM = os.path.join(ROOT, "bin", "bpsim")

TUNE_TRACES = ["traces/champsim/445.gobmk-30B.bpt", "traces/champsim/458.sjeng-283B.bpt",
               "traces/champsim/473.astar-42B.bpt", "traces/champsim/429.mcf-22B.bpt",
               "traces/qemu/tune_gzip_text.bpt", "traces/qemu/tune_sort_lines.bpt",
               "traces/qemu/tune_python.bpt", "traces/synthetic/tune_syn_longcorr.bpt"]

EVAL_CHAMPSIM = ["400.perlbench-41B", "401.bzip2-226B", "403.gcc-16B", "429.mcf-184B", "445.gobmk-17B",
                 "456.hmmer-191B", "458.sjeng-1088B", "462.libquantum-714B", "464.h264ref-30B",
                 "471.omnetpp-188B", "473.astar-153B", "483.xalancbmk-127B"]
EVAL_QEMU = ["gzip9_gccbin", "bzip2_text", "xz6_gccbin", "sort_lines", "sqlite_queries", "python_interp", "perl_regex"]
EVAL_SYN = ["syn_longcorr", "syn_xorcorr", "syn_noise"]
EVAL_TRACES = ([f"traces/champsim/{t}.bpt" for t in EVAL_CHAMPSIM] + [f"traces/qemu/{t}.bpt" for t in EVAL_QEMU] +
               [f"traces/synthetic/{t}.bpt" for t in EVAL_SYN])


def run_one(config, budget, traces, params=(), window=100000, warmup=5000000, extra=()):
    cmd = [BPSIM, "--config", config, "--budget-kb", str(budget), "--window", str(window), "--warmup", str(warmup)]
    cmd += list(extra)
    for p in params:
        cmd += ["--set", p]
    cmd += list(traces)
    out = subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True, text=True).stdout
    return json.loads(out)


def run_many(jobs, workers=None):
    """jobs: list of dicts with keys config, budget, traces, params. Returns results in order."""
    workers = workers or max(1, int(os.environ.get("BP_WORKERS", "6")))
    with ThreadPoolExecutor(workers) as ex:
        futs = [ex.submit(run_one, j["config"], j["budget"], j["traces"], j.get("params", ()), j.get("window", 100000),
                          j.get("warmup", 5000000), j.get("extra", ())) for j in jobs]
        return [f.result() for f in futs]


def name_of(path):
    return os.path.basename(path).replace(".bpt", "")


def mpki(seg):
    return 1000.0 * seg["miss"] / seg["inst"]


def tuned_plan1_params():
    """Plan 1 corrector parameters selected earlier on the tuning traces (top row of tuning_32kb.csv)."""
    import csv
    with open(os.path.join(ROOT, "results", "tuning_32kb.csv")) as f:
        return tuple(next(csv.DictReader(f))["params"].split())
