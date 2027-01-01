#!/bin/bash
# test-c4pc-guestclock.sh -- c4pc-host's clock (host.c --clock; make
# test-c4pc-guestclock, about 3 minutes, no QEMU). C4IX's date, uptime,
# naps and timeouts follow the machine's TIME. Until 2027-01 that was
# always the cycle count at -hz 20 MHz, on an engine going 160-400 M
# instructions a second: the guest's clock ran 8-20 times fast (a compile
# it timed at 11,629 s took 563 s; files dated days ahead). Runs
# src/c4pc/tests/clock-test.py's program (clockrate) at a keyboard (-i):
#   - c4pc-host with no --clock and no C4PC_CLOCK: the real clock. The
#     machine's ms of a 3 s run within 5% of this host's, a 2 s sleep
#     1.8-2.6 s of this host's clock;
#   - --clock cycles, C4PC_CLOCK=cycles (what make's runs have) and -hz 200:
#     the cycle clock as before, checked by the machine's ms alone
#     (CLOCK_SIM=1, as test-c4pc-clock's default-clock run);
#   - this host's time for the guest's 3 s, on each clock, printed side by
#     side (the cycle clock's is the fast one);
#   - --clock with a bad word is refused.
# Needs c4pc-host, src/c4bb/images, c4sc-host32, c4rlink32 and
# .c4pc/lib/libc4ix.c4s.
#   CLOCK_KERNEL  the kernel (default src/c4bb/images/c4ix32.c4r)
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/guestclock
IMAGES=${IMAGES:-src/c4bb/images}
K=${CLOCK_KERNEL:-$IMAGES/c4ix32.c4r}
for f in c4sc-host32 c4rlink32 .c4pc/lib/libc4ix.c4s c4pc-host $K; do
  [ -f $f ] || { echo "test-c4pc-guestclock: $f is not built (make c4pc-host c4sc-host32 c4rlink32 c4bb-images)"; exit 1; }
done
rm -rf $W; mkdir -p $W/src
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4pc/tests/clockrate.c $W/clockrate.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/clockrate.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/clockrate >> $W/cc.txt 2>&1 ||
  { cat $W/cc.txt; echo "test-c4pc-guestclock: clockrate.c did not build"; exit 1; }
chmod 755 $W/src/clockrate
truncate -s 16M $W/hd.img; mke2fs -q -t ext2 -b 1024 -d $W/src $W/hd.img
fail=0
H="./c4pc-host -i --mmu -m 64 -d $IMAGES/disk --disk $W/hd.img"
echo "c4pc-host at its default clock (the real one):"
env -u C4PC_CLOCK python3 src/c4pc/tests/clock-test.py "exec:$H $K" $W/wall.txt 3000 > $W/wall.out || fail=1
cat $W/wall.out
echo "c4pc-host --clock cycles:"
env -u C4PC_CLOCK CLOCK_SIM=1 python3 src/c4pc/tests/clock-test.py "exec:$H --clock cycles $K" $W/cycles.txt 3000 > $W/cycles.out || fail=1
cat $W/cycles.out
echo "c4pc-host with C4PC_CLOCK=cycles (make's):"
C4PC_CLOCK=cycles CLOCK_SIM=1 python3 src/c4pc/tests/clock-test.py "exec:$H $K" $W/env.txt 3000 || fail=1
echo "c4pc-host -hz 200 (the cycle clock, at 200 MHz):"
env -u C4PC_CLOCK CLOCK_SIM=1 python3 src/c4pc/tests/clock-test.py "exec:$H -hz 200 $K" $W/hz200.txt 3000 || fail=1
# the same 3 s run, by this host's clock, under each: the guest's own ms are
# 3000 in both; what the host took tells the clocks apart
hw=$(sed -n 's/^host: \([0-9]*\) ms.*/\1/p' $W/wall.out); hc=$(sed -n 's/^host: \([0-9]*\) ms.*/\1/p' $W/cycles.out)
if [ -n "$hw" ] && [ -n "$hc" ] && [ "$hc" -gt 0 ]; then
  echo "  the guest's 3 s: $hw ms of this host's on the real clock, $hc on the cycle clock"
  [ $(( hw * 100 / 3000 )) -ge 95 ] && [ $(( hw * 100 / 3000 )) -le 105 ] || { echo "  FAIL  the real clock's 3 s not 2850-3150 ms of this host's"; fail=1; }
else
  echo "  FAIL  no host times to compare"; fail=1
fi
if ./c4pc-host --clock sundial $K < /dev/null > $W/bad.txt 2>&1; then
  echo "  FAIL  --clock sundial accepted"; fail=1
elif grep -q "not wall or cycles" $W/bad.txt; then echo "  ok     --clock sundial refused"
else echo "  FAIL  --clock sundial: $(head -1 $W/bad.txt)"; fail=1; fi
[ $fail = 0 ] && { rm -f $W/hd.img; echo "test-c4pc-guestclock: OK"; } || { echo "test-c4pc-guestclock: FAILED (consoles: $W)"; exit 1; }
