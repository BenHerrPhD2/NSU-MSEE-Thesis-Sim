#!/bin/bash
# Trace the embedded RISC-V workloads under qemu-riscv64 with the branch plugin.
#   eval:    default input (EMB_SEED unset; CoreMark performance seeds 0,0,0x66)
#   profile: EMB_SEED=1 (CoreMark validation seeds 0x3415,0x3415,0x66) -- the same binary, so PCs match.
#            Only crc32, matmult-int, tarfind, wikisort and coremark actually change their data with the
#            seed; for the other benchmarks the profile run is identical to the evaluation run.
#   Os:      the -Os build, default input (code-size-optimised build; sensitivity check)
set -uo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
PLUG=$ROOT/tools/libqemu_branch.so
T=$ROOT/traces/embedded; mkdir -p "$T"
MAX=${MAX:-20000000}
run() {  # name bindir seedenv args...
  local name=$1 bin=$2 seed=$3; shift 3
  env $seed qemu-riscv64 -plugin "$PLUG,out=$T/$name.bpt,max=$MAX" "$bin" "$@" > /dev/null 2> "$T/$name.log" < /dev/null || true
}
for bdir in bin bin_Os; do
  for b in "$ROOT"/workloads/embedded/$bdir/*; do
    n=$(basename "$b")
    if [ $bdir = bin ]; then
      if [ $n = coremark ]; then
        run "eval_$n" "$b" "EMB_SEED=0" 0 0 0x66 60 &
        run "prof_$n" "$b" "EMB_SEED=1" 0x3415 0x3415 0x66 60 &
      else
        run "eval_$n" "$b" "EMB_SEED=0" &
        run "prof_$n" "$b" "EMB_SEED=1" &
      fi
    else
      if [ $n = coremark ]; then run "os_$n" "$b" "EMB_SEED=0" 0 0 0x66 60 &
      else run "os_$n" "$b" "EMB_SEED=0" & fi
    fi
    while [ $(jobs -r | wc -l) -ge 6 ]; do sleep 0.5; done
  done
done
wait
grep -H instructions "$T"/*.log
