#!/bin/bash
# Generates branch traces (DEPS=1: also dependence-slice records; ONLY=regex: subset; TDIR: output dir)
# Generates branch traces of real open-source programs (Debian 12 x86-64 binaries) under
# qemu-x86_64 with the Capstone-based TCG plugin. Inputs are generated deterministically.
set -eu
cd "$(dirname "$0")/.."
PLUG=$PWD/tools/libqemu_branch.so
W=$PWD/workloads; T=${TDIR:-$PWD/traces/qemu}; mkdir -p "$W" "$T"
MAX=${MAX:-30000000}
/usr/bin/python3 scripts/make_inputs.py "$W"
run() {  # name skip cmd...
  local name=$1 skip=$2; shift 2
  [ -s "$T/$name.bpt" ] && return 0
  [ -n "${ONLY:-}" ] && ! [[ $name =~ $ONLY ]] && return 0
  local dep=""; [ -n "${DEPS:-}" ] && dep=",deps=$T/$name.dep"   # Experiment 3: dependence-slice records
  echo "== $name: $*"
  qemu-x86_64 -plugin "$PLUG,out=$T/$name.bpt,max=$MAX,skip=$skip$dep" "$@" > /dev/null 2> "$T/$name.log" < /dev/null || true
  tail -1 "$T/$name.log"
}
# ---- evaluation set ----
run gzip9_gccbin      2000000  /usr/bin/gzip -9 -c /usr/bin/gcc-12
run bzip2_text        2000000  /usr/bin/bzip2 -9 -c "$W/text_a.txt"
run xz6_gccbin        5000000  /usr/bin/xz -6 -c /usr/bin/gcc-12
run sort_lines        5000000  /usr/bin/sort --parallel=1 -S 64M "$W/lines_a.txt"
run sqlite_queries    5000000  /usr/bin/sqlite3 :memory: ".read $W/queries_a.sql"
run python_interp    20000000  /usr/bin/python3 -S "$W/pyprog_a.py"
run perl_regex        5000000  /usr/bin/perl "$W/regex_a.pl" "$W/text_a.txt"
# ---- tuning set (different inputs; used only to pick corrector thresholds) ----
run tune_gzip_text    2000000  /usr/bin/gzip -6 -c "$W/text_b.txt"
run tune_sort_lines   5000000  /usr/bin/sort --parallel=1 -S 64M -r "$W/lines_b.txt"
run tune_python      20000000  /usr/bin/python3 -S "$W/pyprog_b.py"
# ---- profile set (different inputs; used only to build offline hints, Experiment 2) ----
run prof_bzip2_text   2000000  /usr/bin/bzip2 -9 -c "$W/text_b.txt"
run prof_xz6_perlbin  5000000  /usr/bin/xz -6 -c /usr/bin/perl
run prof_sqlite       5000000  /usr/bin/sqlite3 :memory: ".read $W/queries_b.sql"
run prof_perl_regex   5000000  /usr/bin/perl "$W/regex_a.pl" "$W/text_b.txt"
