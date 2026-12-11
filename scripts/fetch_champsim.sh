#!/bin/bash
# Streams the first N instructions of public DPC-3 ChampSim traces (SPEC-derived SimPoint slices)
# and converts them to BPTRACE1. Only the prefix is downloaded (curl stops when the pipe closes).
set -u
cd "$(dirname "$0")/.."
N=${N:-30000000}
BASE=https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu
TRACES=${TRACES:-"400.perlbench-41B 401.bzip2-226B 403.gcc-16B 429.mcf-184B 445.gobmk-17B 456.hmmer-191B 458.sjeng-1088B 462.libquantum-714B 464.h264ref-30B 471.omnetpp-188B 473.astar-153B 483.xalancbmk-127B"}
mkdir -p traces/champsim
for t in $TRACES; do
  out=traces/champsim/$t.bpt
  [ -s "$out" ] && continue
  ( curl -s --max-time 1800 "$BASE/$t.champsimtrace.xz" | xz -dc 2>/dev/null | ./tools/champsim2bpt "$out" "$N" 2> "traces/champsim/$t.log" ) &
  while [ "$(jobs -r | wc -l)" -ge 4 ]; do sleep 2; done
done
wait
