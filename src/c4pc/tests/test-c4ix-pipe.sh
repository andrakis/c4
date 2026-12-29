#!/bin/bash
# test-c4ix-pipe.sh -- a pipe's bound (docs/c4ix-files.md, "Pipes"). Run by
# test-c4pc.sh, or alone (make test-c4ix-pipe; make test-c4ix-pipe32 for 32
# bits alone, no 64-bit disk; make test-c4ix-pipejs under libjs's cli.js).
#
# pipetest (src/c4ix/libc/tests/pipetest.c), line by line against
# pipetest.txt, which is what the same program prints under Linux: an empty
# pipe takes 64 KB and then says EAGAIN to a writer with O_NONBLOCK, poll's
# POLLOUT and FIONREAD agree, a write with no reader says EPIPE, a FIFO the
# same; and with fork, a writer far ahead of a slow reader waits with 64 KB
# in the pipe and every write whole, two writers' records of PIPE_BUF never
# mixed, a writer waiting told EPIPE when the reader goes, a poll for POLLOUT
# woken by the read that makes room. At 32 bits and at 64:
#   - without the MMU, where fork is ENOSYS: every line but the cases that
#     need a child (slow:, atomic:, wait:, sigdfl:);
#   - with it, on one processor and on two: every line.
# PIPE_JS=1: under libjs's cli.js instead, at 32 bits, with the MMU and
# without.
#   PIPE_BITS=32   that size alone
set -u
IMAGES=${PIPE_IMAGES:-src/c4bb/images}
D64=${PIPE_DISK64:-.c4pc/disk64}
K32=${PIPE_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/pipe${PIPE_JS:+js}      # (the libjs runs' apart: make -j may run both at once)
EXP=src/c4ix/libc/tests/pipetest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^pipetest: start/,/^pipetest: done/p'; }
same () {   # same OUT WANT WHAT
  if cut_out "$1" | cmp -s - "$2"; then ok "$3"
  else bad "$3"; cut_out "$1" | diff - "$2" | head -${PIPE_LINES:-12}; fi
}
rm -rf $W && mkdir -p $W
echo "  ---   pipes"
grep -v -E '^(slow|atomic|wait|sigdfl):' $EXP > $W/want-nofork.txt
printf '%s\n' 'wait 4' 'pipetest /tmp nofork' 'exit' > $W/in-nofork.txt
printf '%s\n' 'wait 4' 'pipetest /tmp' 'exit' > $W/in.txt
run () {   # run BITS IN OUT ARGS...: a session
  local bits=$1 in=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 8000000000 -d $D64 "$@" $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 8000000000 -d $IMAGES/disk "$@" $K32 < $in > $out 2>&1; fi
}
if [ -n "${PIPE_JS:-}" ]; then
  p=$IMAGES/disk/c4ix-pipetest.c4r
  [ -f $p ] || bad "no $p"
  timeout 1200 node libjs/cli.js --mmu -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in.txt > $W/js-mmu.out 2>&1
  same $W/js-mmu.out $EXP "libjs, the MMU: every case"
  timeout 1200 node libjs/cli.js -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in-nofork.txt > $W/js-nommu.out 2>&1
  same $W/js-nommu.out $W/want-nofork.txt "libjs, no MMU: no child"
  [ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
  [ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
  exit 0
fi
for bits in ${PIPE_BITS:-32 64}; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-pipetest.c4r; else p=$D64/c4ix-pipetest.c4r; fi
  if [ ! -f $p ]; then bad "$bits bits: no $p"; continue; fi
  run $bits $W/in-nofork.txt $W/s$bits-nommu.out --no-mmu
  same $W/s$bits-nommu.out $W/want-nofork.txt "$bits bits, no MMU: no child"
  for cpus in 1 2; do
    c=""; [ $cpus = 2 ] && c="--cpus 2 --parallel"
    run $bits $W/in.txt $W/s$bits-mmu$cpus.out --mmu $c
    same $W/s$bits-mmu$cpus.out $EXP "$bits bits, the MMU, $cpus processor$([ $cpus = 2 ] && echo s): every case"
  done
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
