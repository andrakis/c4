#!/bin/bash
# w32op.sh -- LW LWU SW SXW (95-98, docs/c4-32bit-access.md) on every
# machine that runs a bare image (make test-c4lc). c4lc does not emit them
# yet: src/tests/c4lc_w32op.c marks each with __c4_opcode(M + op, ...) and
# tools/opsub.py puts the opcode in the call's place. At 64 bits on c4m,
# c4mpg, c4mp and c4pc-host64w (MMU on and off); at 32 on c4m32, c4pc-host
# (MMU on and off), libjs and the c4bb sim; each against gcc's lines (-m32
# for the 32-bit ones), c4lc plain and -O. The MMU's user mode, page edges,
# faults and c4pc-host64w's 32-bit engine (compat32):
# src/c4pc/tests/test-c4ix-w32op.sh. (oisc4 is left out: it does not run
# c4lc's images -- a void function's call, or main at code 0, ends the run
# silently, the new opcodes or not.)
#   W32OP_LC32   the 32-bit c4lc's command (the Makefile's $(call lc32,))
set -u
W=.c4lc_w32op
E64=src/c4sp/tests/expected/c4lc-w32op-64.txt
E32=src/c4sp/tests/expected/c4lc-w32op-32.txt
LC32=${W32OP_LC32:-./c4sc-host32 compile}
SITES=10        # the calls c4lc_w32op.c has outside its C4IX part
fail=0
rm -rf $W && mkdir -p $W
run () {   # run NAME GOLDEN COMMAND...: the program's lines against gcc's
  local n=$1 e=$2; shift 2
  if timeout 300 "$@" < /dev/null > $W/out.txt 2> $W/err.txt && cmp -s $W/out.txt $e; then
    echo "  w32op ok: $n"
  else
    echo "  w32op FAIL: $n (<: it, >: gcc)"; diff $W/out.txt $e | grep '^[<>]' | head -6; head -3 $W/err.txt; fail=1
  fi
}
for fl in "" "-O"; do
  ./c4sp src/c4sp/lisp/c4lc.lisp $fl -P src/tests/c4lc_w32op.c $W/a64.c4r > $W/lc64.log 2>&1 &&
    python3 -I tools/opsub.py -n $SITES $W/a64.c4r $W/w64.c4r > $W/sub64.log 2>&1 ||
    { echo "  w32op FAIL: the 64-bit image (c4lc $fl)"; tail -n 3 $W/lc64.log $W/sub64.log; exit 1; }
  $LC32 $fl -P src/tests/c4lc_w32op.c $W/a32.c4r > $W/lc32.log 2>&1 &&
    python3 -I tools/opsub.py -n $SITES $W/a32.c4r $W/w32.c4r > $W/sub32.log 2>&1 ||
    { echo "  w32op FAIL: the 32-bit image (c4lc $fl)"; tail -n 3 $W/lc32.log $W/sub32.log; exit 1; }
  run "c4m (c4lc $fl)" $E64 ./c4m load-c4r.c -- $W/w64.c4r
  run "c4mpg (c4lc $fl)" $E64 ./c4mpg load-c4r.c -- $W/w64.c4r
  run "c4mp (c4lc $fl)" $E64 ./c4mp $W/w64.c4r
  run "c4pc-host64w (c4lc $fl)" $E64 ./c4pc-host64w -m 32 $W/w64.c4r
  run "c4pc-host64w --mmu (c4lc $fl)" $E64 ./c4pc-host64w --mmu -m 32 $W/w64.c4r
  run "c4m32 (c4lc $fl)" $E32 ./c4m32 load-c4r.c -- $W/w32.c4r
  run "c4pc-host (c4lc $fl)" $E32 ./c4pc-host -m 32 $W/w32.c4r
  run "c4pc-host --mmu (c4lc $fl)" $E32 ./c4pc-host --mmu -m 32 $W/w32.c4r
  run "libjs (c4lc $fl)" $E32 node libjs/cli.js $W/w32.c4r
  run "c4bb sim (c4lc $fl)" $E32 node src/c4bb/sim/cli.js $W/w32.c4r
done
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "  w32op ok: LW LWU SW SXW, gcc's answers on every machine" || exit 1
