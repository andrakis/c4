#!/bin/bash
# test-c4ix-acceptfd.sh -- a connection waiting to be accepted when its
# server has no fd free is left on the queue, not taken and closed (which
# reset its client, its request sent). Run by test-c4pc.sh, or alone (make
# test-c4ix-acceptfd).
#
# nettest's lines for it (src/c4ix/libc/tests/nettest.c, nofds): every fd
# taken, accept says EMFILE, waiting or not, and the listener still has the
# connection; one fd closed, the accept has it, with what the client sent,
# and the client the answer. (The kernel before it took the connection and
# closed it.) Then httpd, which needs 4 fds and 2 a download of its 64, so
# takes about 30 at once, under hload with more connections than that: every
# request answered, none reset (it was: the kernel's) and none a 403 (its
# file not opened, httpd's last fd taken by its connection: httpd's, which
# now takes no more connections than it has fds for), at several request
# counts and connections at once, as each changes when the fds run out. At
# 32 bits and at 64, with the MMU, on one processor and on two.
#   ACCEPTFD_BITS=32   that size alone (no 64-bit disk)
set -u
IMAGES=${ACCEPTFD_IMAGES:-src/c4bb/images}
D64=${ACCEPTFD_DISK64:-.c4pc/disk64}
K32=${ACCEPTFD_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/acceptfd
EXP=src/c4ix/libc/tests/nettest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   accept with no fd free: the connection kept"
run () {   # run BITS CPUS IN OUT: a session
  local bits=$1 cpus=$2 in=$3 out=$4 c=""
  [ $cpus = 2 ] && c="--cpus 2 --parallel"
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 40000000000 --mmu $c -d $D64 $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 40000000000 --mmu $c -d $IMAGES/disk $K32 < $in > $out 2>&1; fi
}
want=$(sed -n '/^no fds: connect/,/^\.\.\. the client has it/p' $EXP)
# the runs of hload: requests, at once
LOADS="60:40 45:36 80:40 61:33 90:45"
t=0; for l in $LOADS; do t=$((t + ${l%:*})); done
# httpd -d returns before its copy listens: hload a second on (it was
# refused, on two processors, the copy not yet loaded)
{ echo 'wait 4'; echo 'nettest'; echo "httpd -d -q -n $t /bin"; echo "sleep 1"
  for l in $LOADS; do echo "hload -n ${l%:*} -c ${l#*:} -q http://localhost/hello"; done
  echo 'exit'; } > $W/in.txt
for bits in ${ACCEPTFD_BITS:-32 64}; do
  for cpus in 1 2; do
    n="$bits bits, $cpus processor$([ $cpus = 2 ] && echo s)"
    out=$W/s$bits-$cpus.out
    run $bits $cpus $W/in.txt $out
    got=$(tr -d '\r' < $out | sed -n '/^no fds: connect/,/^\.\.\. the client has it/p')
    [ -n "$want" ] && [ "$got" = "$want" ] && ok "$n: nettest: EMFILE, and the connection there after" ||
      { bad "$n: nettest's no-fds lines"; diff <(echo "$got") <(echo "$want") | head -12; }
    h=$(tr -d '\r' < $out | grep -a -E '^(Complete requests|Failed requests|Non-2xx responses):' | tr -s ' ' | tr '\n' '|')
    e=""; for l in $LOADS; do e="${e}Complete requests: ${l%:*}|Failed requests: 0|"; done
    [ "$h" = "$e" ] && ok "$n: httpd out of fds: every request answered ($LOADS)" || { bad "$n: httpd out of fds"; echo "  $h"; }
  done
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
