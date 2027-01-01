#!/bin/bash
# test-c4pc-guestclock.sh -- c4pc-host's clock (host.c --clock; make
# test-c4pc-guestclock, under 2 minutes, no QEMU). C4IX's date, uptime,
# naps and timeouts follow the machine's TIME. Until 2027-01 that was
# always the cycle count at -hz 20 MHz, on an engine going 160-400 M
# instructions a second: the guest's clock ran 8-20 times fast (a compile
# it timed at 11,629 s took 563 s; files dated days ahead).
#
# A bare program (src/c4pc/tests/guestclock.c: a busy loop, then a 1 s
# nap, each timed by TIME, with the loop's cycles):
#   - --clock cycles: the loop's ms are its cycles / 20000 (the default
#     -hz), the nap 1000 ms, and a second run prints the same;
#   - C4PC_CLOCK=cycles (what make's runs have) with no flag: the same;
#   - -hz 200 with no C4PC_CLOCK: the cycle clock, cycles / 200000;
#   - with no flag and no C4PC_CLOCK: the real clock. The loop and the nap
#     within 5% (or 150 ms) of this host's time for the run, the nap
#     950-1100 ms (a nap is waited out whole: a bare program naps once);
#   - --net with C4PC_CLOCK=cycles: still the real clock (the loop's ms);
#   - --clock with a bad word is refused.
# Then C4IX, at a keyboard (-i) with no flag and no C4PC_CLOCK: clock-test.py's
# checks on the real clock (the machine's ms of a 3 s run within 5% of
# this host's, a 2 s sleep 1.8-2.6 s of it). test-c4pc-clock runs the same
# on the cycle clock.
# Needs c4pc-host, c4cc32, src/c4bb/images, c4sc-host32, c4rlink32 and
# .c4pc/lib/libc4ix.c4s.
#   CLOCK_KERNEL  the kernel (default src/c4bb/images/c4ix32.c4r)
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/guestclock
IMAGES=${IMAGES:-src/c4bb/images}
K=${CLOCK_KERNEL:-$IMAGES/c4ix32.c4r}
for f in c4cc32 c4sc-host32 c4rlink32 .c4pc/lib/libc4ix.c4s c4pc-host $K; do
  [ -f $f ] || { echo "test-c4pc-guestclock: $f is not built (make c4pc-host c4cc32 c4sc-host32 c4rlink32 c4bb-images)"; exit 1; }
done
rm -rf $W; mkdir -p $W/src
./c4cc32 -o $W/gc.c4r src/c4pc/tests/guestclock.c > $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4pc-guestclock: guestclock.c did not build"; exit 1; }
fail=0
check() {   # OK WHAT
  if [ "$1" = 1 ]; then echo "  ok     $2"; else echo "  FAIL   $2"; fail=1; fi
}
now_ms() { echo $(( $(date +%s%N) / 1000000 )); }
# run NAME [ENV...] -- [FLAGS]: the bare program, its lines in $W/NAME.txt,
# this host's ms for it in $W/NAME.ms; sets RUN CYC SLEPT
run() {
  local n=$1; shift
  local envs=()
  while [ "$1" != -- ]; do envs+=("$1"); shift; done; shift
  local t0=$(now_ms)
  env -u C4PC_CLOCK "${envs[@]}" ./c4pc-host "$@" $W/gc.c4r < /dev/null > $W/$n.txt 2>&1
  echo $(( $(now_ms) - t0 )) > $W/$n.ms
  RUN=$(sed -n 's/^GC run ms \([0-9]*\) cycles.*/\1/p' $W/$n.txt); CYC=$(sed -n 's/^GC run ms [0-9]* cycles \([0-9]*\)/\1/p' $W/$n.txt)
  SLEPT=$(sed -n 's/^GC slept ms \([0-9]*\)/\1/p' $W/$n.txt)
  RUN=${RUN:--1}; CYC=${CYC:-0}; SLEPT=${SLEPT:--1}
  echo "$n: loop $RUN ms, $CYC cycles, nap $SLEPT ms; this host's $(cat $W/$n.ms) ms"
}
near() { [ $(( $1 - $2 )) -le 1 ] && [ $(( $2 - $1 )) -le 1 ] && echo 1 || echo 0; }   # A B: within 1
run cycles -- --clock cycles
check $(near $RUN $(( CYC / 20000 ))) "--clock cycles: the loop's $RUN ms are its cycles / 20000 ($(( CYC / 20000 )))"
check $([ "$SLEPT" = 1000 ] && echo 1 || echo 0) "--clock cycles: the nap $SLEPT ms of the machine's (1000)"
run cycles2 -- --clock cycles
check $(cmp -s $W/cycles.txt $W/cycles2.txt && echo 1 || echo 0) "--clock cycles: a second run prints the same"
run env C4PC_CLOCK=cycles --
check $(cmp -s $W/cycles.txt $W/env.txt && echo 1 || echo 0) "C4PC_CLOCK=cycles: what --clock cycles printed"
run hz200 -- -hz 200
check $(near $RUN $(( CYC / 200000 ))) "-hz 200: the cycle clock, the loop's $RUN ms its cycles / 200000 ($(( CYC / 200000 )))"
run wall --
H=$(cat $W/wall.ms); G=$(( RUN + SLEPT )); D=$(( H > G ? H - G : G - H ))
check $([ $RUN -ge 0 ] && [ $SLEPT -ge 0 ] && { [ $(( D * 20 )) -le $H ] || [ $D -le 150 ]; } && echo 1 || echo 0) \
  "no flag: the loop and the nap, $G ms of the machine's, within 5% or 150 ms of this host's $H"
check $([ $SLEPT -ge 950 ] && [ $SLEPT -le 1100 ] && echo 1 || echo 0) "no flag: the nap $SLEPT ms (950-1100)"
check $([ $RUN -ge 0 ] && [ $(( RUN * 3 )) -lt $(( CYC / 20000 )) ] && echo 1 || echo 0) \
  "no flag: not the cycle clock (the loop's $RUN ms against $(( CYC / 20000 )) at 20 MHz)"
run net C4PC_CLOCK=cycles -- --net udp:17593:17592
# (its nap is not checked: --net waits 100 ms of a nap at a time, enough for
# C4IX, which naps again, not for a bare program)
check $([ $RUN -ge 0 ] && [ $(( RUN * 3 )) -lt $(( CYC / 20000 )) ] && echo 1 || echo 0) \
  "--net with C4PC_CLOCK=cycles: the real clock (the loop's $RUN ms)"
if ./c4pc-host --clock sundial $W/gc.c4r < /dev/null > $W/bad.txt 2>&1; then check 0 "--clock sundial accepted"
else check $(grep -q "not wall or cycles" $W/bad.txt && echo 1 || echo 0) "--clock sundial refused"; fi
# C4IX on the real clock, at a keyboard
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4pc/tests/clockrate.c $W/clockrate.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/clockrate.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/clockrate >> $W/cc.txt 2>&1 ||
  { cat $W/cc.txt; echo "test-c4pc-guestclock: clockrate.c did not build"; exit 1; }
chmod 755 $W/src/clockrate
truncate -s 16M $W/hd.img; mke2fs -q -t ext2 -b 1024 -d $W/src $W/hd.img
echo "C4IX on c4pc-host with no flag and no C4PC_CLOCK (the real clock):"
env -u C4PC_CLOCK python3 src/c4pc/tests/clock-test.py "exec:./c4pc-host -i --mmu -m 64 -d $IMAGES/disk --disk $W/hd.img $K" $W/c4ix.txt 3000 || fail=1
[ $fail = 0 ] && { rm -f $W/hd.img; echo "test-c4pc-guestclock: OK"; } || { echo "test-c4pc-guestclock: FAILED ($W)"; exit 1; }
