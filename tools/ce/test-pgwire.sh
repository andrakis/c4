#!/bin/bash
# test-pgwire -- pgwire.c, cedb's PostgreSQL client (plan-cepg P1), on this
# host: built with tools/ce/pgw-host.h (POSIX under C4IX's names) three ways
# (32-bit; 64-bit; 64-bit with int a word, as in 64-bit C4IX), each driver
# (tools/ce/pgw-test.c) against tools/ce/fake-pg.mjs, every line checked
# (tools/ce/pgwire-test.mjs). Then pgwire.c compiled for C4IX by c4lc at
# 64 and 32 bits, as cedb's units are.
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/pgwire
rm -rf $W; mkdir -p $W
fail=0
ok()  { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
CC=${NATIVE_CC:-gcc}
F="-O2 -fwrapv -w -D PGW_HOST -I tools/ce -I src/c4ix/ce"
bins=()
if $CC $F -o $W/pgw64 tools/ce/pgw-test.c 2> $W/cc64.log; then bins+=("64-bit=$W/pgw64"); else bad "built at 64 bits"; cat $W/cc64.log; fi
if $CC $F -D PGW_ILP64 -o $W/pgwil tools/ce/pgw-test.c 2> $W/ccil.log; then bins+=("int a word=$W/pgwil"); else bad "built with int a word"; cat $W/ccil.log; fi
if $CC -m32 $F -o $W/pgw32 tools/ce/pgw-test.c 2> $W/cc32.log; then bins+=("32-bit=$W/pgw32"); else bad "built at 32 bits (gcc -m32)"; head -5 $W/cc32.log; fi
[ ${#bins[@]} -gt 0 ] && { node tools/ce/pgwire-test.mjs "${bins[@]}" || fail=1; }
# for C4IX: c4lc's compiles of it, as disk64.sh and build-images.sh compile cedb's units
for w in 64 32; do
  lc=./c4sc-host; [ $w = 32 ] && lc=./c4sc-host32
  if [ ! -x $lc ]; then bad "no $lc (make $lc)"; continue; fi
  if $lc compile -O -g -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/ce/pgwire.c $W/pgwire$w.c4o > $W/lc$w.log 2>&1 < /dev/null && [ -s $W/pgwire$w.c4o ]; then
    ok "pgwire.c compiled by c4lc for $w-bit C4IX ($(stat -c %s $W/pgwire$w.c4o) bytes)"
  else
    bad "pgwire.c by c4lc at $w bits"; grep -v '^;;' $W/lc$w.log | tail -5
  fi
done
[ $fail = 0 ] && rm -rf $W && echo "test-pgwire: OK" || { echo "test-pgwire: FAILED"; exit 1; }
