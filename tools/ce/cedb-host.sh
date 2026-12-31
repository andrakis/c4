#!/bin/bash
# cedb-host.sh -- cedb (src/c4ix/ce) built on this host, for working on it in
# seconds rather than in a machine (tools/ce/ce-host.h: POSIX under C4IX's
# names). It serves on 127.0.0.1 only (CE_HOST_ANY=1: every address), and is asked
# as the machine's is:
#   tools/ce/cedb-host.sh [OUT]          build it (.c4pc/cedb-host/cedb)
#   OUT -f -p 7091 -D DB                 serve a CES1 store
#   OUT -f -p 7091 -b pg -P 127.0.0.1:PORT -U USER -B DATABASE    PostgreSQL's
#   OUT load N -D DB -P ... ; OUT drop N -P ...
#   node tools/ce/ce-dbtest.mjs 127.0.0.1 7091 DB    every answer the oracle's
# NATIVE_CC (gcc; a cross compiler for another machine's cedb); CE_M32=1 a 32-bit
# build (gcc -m32); CE_ILP64=1 int a word, as in 64-bit C4IX; CE_HOST_ANY=1 serving
# on every address, not 127.0.0.1 only (a guest's cedb, asked from its host).
set -eu
cd "$(dirname "$0")/../.."
OUT=${1:-.c4pc/cedb-host/cedb}
mkdir -p "$(dirname "$OUT")"
CC=${NATIVE_CC:-gcc}
M=; [ "${CE_M32:-}" = 1 ] && M=-m32
[ "${CE_ILP64:-}" = 1 ] && M=-DCE_ILP64
[ "${CE_HOST_ANY:-}" = 1 ] && M="$M -DCE_HOST_ANY"
F="-O2 -g -fwrapv -w -D CE_HOST -D PGW_HOST -I tools/ce -I src/c4ix/ce"
$CC $M $F -o "$OUT" src/c4ix/ce/cedb.c src/c4ix/ce/ce_ces1.c src/c4ix/ce/c4rx.c src/c4ix/ce/pgwire.c src/c4ix/ce/cepg.c
echo "cedb-host: $OUT"
