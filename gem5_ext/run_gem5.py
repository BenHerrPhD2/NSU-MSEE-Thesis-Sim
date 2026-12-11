# gem5 SE-mode config: X86O3CPU whose BPredUnit uses Plan1BP as the conditional predictor.
#   build/X86/gem5.opt -d OUTDIR gem5_ext/run_gem5.py --variant plan1 --budget-kb 32 BINARY [args]
# Memory system is deliberately minimal (SimpleMemory behind 32KB L1s); IPC from this script is
# only a sanity signal, not a calibrated performance result.
import argparse

import m5
from m5.objects import *

ap = argparse.ArgumentParser()
ap.add_argument("--variant", default="plan1", choices=["base", "plan1", "plan1_stock"])
ap.add_argument("--budget-kb", type=int, default=32)
ap.add_argument("--override-theta", type=int, default=80)
ap.add_argument("--max-tage-conf", type=int, default=1)
ap.add_argument("--helper-entries", type=int, default=8)
ap.add_argument("--max-insts", type=int, default=0)
ap.add_argument("cmd", nargs="+")
args = ap.parse_args()

system = System()
system.clk_domain = SrcClockDomain(clock="2GHz", voltage_domain=VoltageDomain())
system.mem_mode = "timing"
system.mem_ranges = [AddrRange("1GiB")]
system.cpu = X86O3CPU()
system.cpu.branchPred.conditionalBranchPred = Plan1BP(
    variant=args.variant, budgetKB=args.budget_kb, overrideTheta=args.override_theta,
    maxTageConf=args.max_tage_conf, helperEntries=args.helper_entries, admitMisses=6)
if args.max_insts:
    system.cpu.max_insts_any_thread = args.max_insts

system.membus = SystemXBar()
system.cpu.icache = Cache(size="32KiB", assoc=8, tag_latency=1, data_latency=1, response_latency=1,
                          mshrs=8, tgts_per_mshr=8)
system.cpu.dcache = Cache(size="32KiB", assoc=8, tag_latency=2, data_latency=2, response_latency=2,
                          mshrs=16, tgts_per_mshr=8)
system.cpu.icache_port = system.cpu.icache.cpu_side
system.cpu.dcache_port = system.cpu.dcache.cpu_side
system.cpu.icache.mem_side = system.membus.cpu_side_ports
system.cpu.dcache.mem_side = system.membus.cpu_side_ports
system.cpu.createInterruptController()
system.cpu.interrupts[0].pio = system.membus.mem_side_ports
system.cpu.interrupts[0].int_requestor = system.membus.cpu_side_ports
system.cpu.interrupts[0].int_responder = system.membus.mem_side_ports
system.mem_ctrl = SimpleMemory(range=system.mem_ranges[0], latency="40ns", bandwidth="16GiB/s")
system.mem_ctrl.port = system.membus.mem_side_ports
system.system_port = system.membus.cpu_side_ports

system.workload = SEWorkload.init_compatible(args.cmd[0])
process = Process(cmd=args.cmd)
system.cpu.workload = process
system.cpu.createThreads()

root = Root(full_system=False, system=system)
m5.instantiate()
ev = m5.simulate()
print(f"Exiting @ tick {m5.curTick()} because {ev.getCause()}")
