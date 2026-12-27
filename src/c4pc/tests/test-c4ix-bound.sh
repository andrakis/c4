#!/bin/bash
# test-c4ix-bound.sh -- the kernel's boundary (docs/c4ix-users.md, "The
# boundary"): what a program hands the kernel is the program's own, or the
# call is refused. Run by test-c4pc.sh, or alone (make test-c4ix-bound).
#
# boundtest (src/c4ix/libc/tests/boundtest.c), line by line against
# boundtest.txt, at 32 bits and at 64, with the MMU, which is what there is a
# boundary with, plain and with the accelerators: alice gives every call that
# takes a pointer, the system's and C4KE's, addresses of the kernel's, of
# nobody's and of her own code; lengths below zero and ones that wrap; printf
# a precision longer than its buffer and strings that are not hers; the
# loader damaged programs; a signal and vfork registers pointing elsewhere;
# and waits for root's child, and opens root's terminal. The machine goes on,
# and nothing of root's has changed. On two processors, alice's second thread
# changes the ids she hands setresuid while it runs, and she is not root by
# it. Then httpd, started by root, which serves nothing of root's alone.
#   BOUND_BITS=32   that size alone (make test-c4ix-bound32, which wants no
#                   64-bit disk)
set -u
IMAGES=${BOUND_IMAGES:-src/c4bb/images}
D64=${BOUND_DISK64:-.c4pc/disk64}
K32=${BOUND_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/bound
EXP=src/c4ix/libc/tests/boundtest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   the kernel's boundary: what a program hands it"
run () {   # run BITS IN OUT ARGS...: a session
  local bits=$1 in=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 60000000000 --mmu "$@" -d $D64 $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 60000000000 --mmu "$@" -d $IMAGES/disk $K32 < $in > $out 2>&1; fi
}
# the program's own lines, between the kernel's on the console
own () { tr -d '\r' < "$1" | grep -a '^boundtest: \|^root: \|^alice: \|^race: '; }
printf '%s\n' 'wait 4' 'boundtest /tmp/b' 'exit' > $W/in.txt
printf '%s\n' 'wait 4' 'boundtest race 300' 'exit' > $W/race.txt
# as root: a file of root's alone and one for anyone, asked for over loopback
printf '%s\n' 'wait 4' 'mkdir -p /tmp/www' 'echo for-anyone > /tmp/www/open' 'echo for-root > /tmp/www/shut' 'chmod 600 /tmp/www/shut' \
  'httpd -d -q -n 3 /tmp/www' 'sleep 1' \
  'echo "GET /open HTTP/1.0" | nc -w 5 localhost 80' 'echo "GET /shut HTTP/1.0" | nc -w 5 localhost 80' \
  'ps' 'echo "GET /open HTTP/1.0" | nc -w 5 localhost 80' 'httpd -q -n 1' 'exit' > $W/www.txt
RACE="race: the ids changed under setresuid: they were
race: ... root by it: no"
for bits in ${BOUND_BITS:-32 64}; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-boundtest.c4r; else p=$D64/c4ix-boundtest.c4r; fi
  if [ ! -f $p ]; then bad "$bits bits: no $p"; continue; fi
  for f in plain accel; do
    if [ $f = plain ]; then a="--no-accel --no-osaccel"; n=""; else a=""; n=", with the accelerators"; fi
    run $bits $W/in.txt $W/$f$bits.out $a
    if own $W/$f$bits.out | cmp -s - $EXP; then ok "$bits bits$n: $(grep -c '^alice: ' $EXP) things alice tries, all as they should be"
    else bad "$bits bits$n"; own $W/$f$bits.out | diff - $EXP | head -${BOUND_LINES:-12}; tail -4 $W/$f$bits.out; fi
  done
  run $bits $W/race.txt $W/race$bits.out --cpus 2 --parallel
  [ "$(own $W/race$bits.out)" = "$RACE" ] && ok "$bits bits: ids changed by another thread while setresuid runs do not make root" ||
    { bad "$bits bits: ids changed by another thread"; own $W/race$bits.out | head -4; tail -3 $W/race$bits.out; }
  run $bits $W/www.txt $W/www$bits.out --no-accel --no-osaccel
  o=$(tr -d '\r' < $W/www$bits.out)
  [ "$(grep -c '^for-anyone' <<< "$o")" = 2 ] && grep -q '403 Forbidden' <<< "$o" && ! grep -q '^for-root' <<< "$o" &&
    ok "$bits bits: httpd started by root serves what anyone may read, and no more" || { bad "$bits bits: httpd"; grep -a "HTTP/1.0\|^for-\|httpd" <<< "$o" | head; }
  grep -q 'nobody.*httpd' <<< "$o" && ok "$bits bits: ... as nobody" || { bad "$bits bits: httpd's user"; grep -a "httpd" <<< "$o" | head -5; }
  grep -q 'httpd: /var/www is not a directory' <<< "$o" && ok "$bits bits: ... /var/www, where it is given nothing, not /" || bad "$bits bits: httpd with no directory given"
done
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
