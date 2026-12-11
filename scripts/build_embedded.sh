#!/bin/bash
# Cross-compile the embedded workloads (Embench-IoT 2.x + CoreMark) as static RISC-V Linux binaries
# for tracing under qemu-riscv64. Embench is built with Embench's native board-support stubs and a
# patched main/beebsc so that the input data seed can be changed at run time (EMB_SEED env var)
# WITHOUT changing the binary: profile and evaluation runs therefore share every static branch PC.
#   OPT=-O2 (default) or OPT=-Os; output in workloads/embedded/bin$SUFFIX/
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
W=$ROOT/workloads/embedded
OPT=${OPT:--O2}
SUFFIX=${SUFFIX:-}
CC=${CC:-riscv64-linux-gnu-gcc}
OUT=$W/bin$SUFFIX; GEN=$W/gen; mkdir -p "$OUT" "$GEN"
E=$W/embench-iot
CFLAGS="$OPT -static -fno-common -march=rv64gc -mabi=lp64d"

# ---- run-time seed hook (generated copies; upstream sources are left untouched)
cat > "$GEN/emb_seed.c" <<'EOF'
#include <stdlib.h>
unsigned int emb_seed = 0;
__attribute__((constructor)) static void emb_seed_init(void) { const char *s = getenv("EMB_SEED"); if (s) emb_seed = (unsigned)strtoul(s, 0, 0); }
EOF
sed 's/seed = (long int) new_seed;/{ extern unsigned int emb_seed; seed = (long int) (new_seed ^ (emb_seed * 2654435761u)) \& 0x7fffffffL; }/' \
    "$E/support/beebsc.c" > "$GEN/beebsc.c"
grep -q emb_seed "$GEN/beebsc.c"
sed 's/^  Seed = 0;/  { extern unsigned int emb_seed; Seed = (int) (emb_seed % 8095); }/' \
    "$E/src/matmult-int/matmult-int.c" > "$GEN/matmult-int.c"
grep -q emb_seed "$GEN/matmult-int.c"

SCALE=${SCALE:-1}
for d in "$E"/src/*/; do
    b=$(basename "$d")
    srcs=$(ls "$d"*.c)
    [ "$b" = matmult-int ] && srcs="$GEN/matmult-int.c"
    $CC $CFLAGS -DGLOBAL_SCALE_FACTOR=$SCALE -DWARMUP_HEAT=0 -DCPU_MHZ=1 -I"$E/support" -I"$d" -I"$E/examples/native/speed" \
        $srcs "$E/support/main.c" "$GEN/beebsc.c" "$GEN/emb_seed.c" "$E/examples/native/speed/boardsupport.c" \
        -o "$OUT/$b" -lm
done

C=$W/coremark
$CC $CFLAGS -I"$C/posix" -I"$C" -DFLAGS_STR="\"$OPT\"" -DPERFORMANCE_RUN=1 -DITERATIONS=0 \
    "$C"/core_list_join.c "$C"/core_main.c "$C"/core_matrix.c "$C"/core_state.c "$C"/core_util.c "$C/posix/core_portme.c" \
    -o "$OUT/coremark" -lrt
ls "$OUT"
