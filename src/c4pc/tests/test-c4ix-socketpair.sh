#!/bin/bash
# test-c4ix-socketpair.sh -- socketpair (plan-socketpair; vfs.c, "a
# socketpair"). Run by test-c4pc.sh, or alone (make test-c4ix-socketpair;
# make test-c4ix-socketpair32 for 32 bits alone, no 64-bit disk; make
# test-c4ix-socketpairjs under libjs's cli.js).
#
# sptest (src/c4ix/libc/tests/sptest.c), line by line against sptest.txt,
# which is what the same program prints under Linux: a pair's two ends,
# each the other's peer, both ways; poll and FIONREAD; SOCK_NONBLOCK's
# EAGAIN and MSG_DONTWAIT's; shutdown(SHUT_WR), the peer's end of file and
# the shut end's EPIPE; the peer's close; the errors; and with fork, a child
# echoing, a read woken by the child's write, the pair kept through exec and
# SOCK_CLOEXEC's closed. At 32 bits and at 64:
#   - without the MMU, where fork is ENOSYS: every line but the fork: and
#     exec: cases;
#   - with it, on one processor and on two: every line.
# SP_JS=1: under libjs's cli.js instead, at 32 bits, with the MMU and
# without.
#   SP_BITS=32   that size alone
set -u
IMAGES=${SP_IMAGES:-src/c4bb/images}
D64=${SP_DISK64:-.c4pc/disk64}
K32=${SP_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/sp${SP_JS:+js}      # (the libjs runs' apart: make -j may run both at once)
EXP=src/c4ix/libc/tests/sptest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^sptest: start/,/^sptest: done/p'; }
same () {   # same OUT WANT WHAT
  if cut_out "$1" | cmp -s - "$2"; then ok "$3"
  else bad "$3"; cut_out "$1" | diff - "$2" | head -${SP_LINES:-12}; fi
}
rm -rf $W && mkdir -p $W
echo "  ---   socketpair"
grep -v -E '^(fork|exec):' $EXP > $W/want-nofork.txt
printf '%s\n' 'wait 4' 'sptest nofork' 'exit' > $W/in-nofork.txt
printf '%s\n' 'wait 4' 'sptest' 'exit' > $W/in.txt
run () {   # run BITS IN OUT ARGS...: a session
  local bits=$1 in=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 8000000000 -d $D64 "$@" $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 8000000000 -d $IMAGES/disk "$@" $K32 < $in > $out 2>&1; fi
}
if [ -n "${SP_JS:-}" ]; then
  p=$IMAGES/disk/c4ix-sptest.c4r
  [ -f $p ] || bad "no $p"
  timeout 1200 node libjs/cli.js --mmu -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in.txt > $W/js-mmu.out 2>&1
  same $W/js-mmu.out $EXP "libjs, the MMU: every case"
  timeout 1200 node libjs/cli.js -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in-nofork.txt > $W/js-nommu.out 2>&1
  same $W/js-nommu.out $W/want-nofork.txt "libjs, no MMU: no child"
  [ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
  [ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
  exit 0
fi
for bits in ${SP_BITS:-32 64}; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-sptest.c4r; else p=$D64/c4ix-sptest.c4r; fi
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
