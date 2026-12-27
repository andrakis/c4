#!/bin/bash
# test-c4pc-clock.sh -- C4IX's clock calibration on c4pc in QEMU/KVM
# (console.c klog_calibrate, plan-fastdisk Q5): the boot's cycles a
# millisecond against the rate a program flat out for 3 s ran at, cpustat's
# busy time over that run, and the machine's ms of it against this host's
# (src/c4pc/tests/clock-test.py's checks; make test-c4pc-clock). The same
# program and checks run in VirtualBox and VMware (COM1 on TCP: clock-test.py
# HOST:PORT), where a read of the clock is a VM exit, and timed from reads
# alone the rate came out 0.16 and 3.7 MHz. Then the same on c4pc-host
# at a keyboard (-i, on a pty), the Pi's engine: at -hz 200 and at its
# default (simulated clocks, which need not keep this host's pace, so
# their run and sleep are timed by the machine's clock alone), and on
# the real clock, as the Pi runs it (--net makes the clock the real one;
# udp to ports no one answers, where the Pi has lan).
# Needs c4pc.elf, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar (make
# c4pc.iso), c4pc-host and src/c4bb/images, c4sc-host32, c4rlink32 and
# .c4pc/lib/libc4ix.c4s, and QEMU with KVM (~/opt/pctools:
# qemu-system-x86_64).
#   QEMU=path     the emulator
#   CLOCK_CPUS=N  the PC's processors (default 2; C4IX runs on one)
#   CLOCK_KERNEL  c4pc-host's kernel (default src/c4bb/images/c4ix32.c4r)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/clock
IMAGES=${IMAGES:-src/c4bb/images}
K=${CLOCK_KERNEL:-$IMAGES/c4ix32.c4r}
for f in c4pc.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar c4sc-host32 c4rlink32 .c4pc/lib/libc4ix.c4s c4pc-host $K; do
  [ -f $f ] || { echo "test-c4pc-clock: $f is not built (make c4pc.iso c4pc-host c4sc-host32 c4rlink32)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the clock in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -rf $W; mkdir -p $W/src
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4pc/tests/clockrate.c $W/clockrate.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/clockrate.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/clockrate >> $W/cc.txt 2>&1 ||
  { cat $W/cc.txt; echo "test-c4pc-clock: clockrate.c did not build"; exit 1; }
chmod 755 $W/src/clockrate
truncate -s 16M $W/hd.img; mke2fs -q -t ext2 -b 1024 -d $W/src $W/hd.img
timeout 600 "$Q" -accel kvm -cpu host -smp ${CLOCK_CPUS:-2} -m 512 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -drive file=$W/hd.img,format=raw,if=ide,index=0 \
  -kernel c4pc.elf -append "--mmu --no-store -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
fail=0
echo "c4pc.elf in QEMU/KVM:"
python3 src/c4pc/tests/clock-test.py $W/ser.sock $W/console.txt 3000 || fail=1
kill $q 2> /dev/null; wait $q 2> /dev/null
H="./c4pc-host -i --mmu -m 64 -d $IMAGES/disk --disk $W/hd.img"
echo "c4pc-host -hz 200:"
CLOCK_SIM=1 python3 src/c4pc/tests/clock-test.py "exec:$H -hz 200 $K" $W/host200.txt 3000 || fail=1
echo "c4pc-host at its default clock:"
CLOCK_SIM=1 python3 src/c4pc/tests/clock-test.py "exec:$H $K" $W/hostdef.txt 3000 || fail=1
echo "c4pc-host on the real clock (--net, as the Pi runs it):"
python3 src/c4pc/tests/clock-test.py "exec:$H --net udp:17495:17494 $K" $W/hostwall.txt 3000 || fail=1
[ $fail = 0 ] && { rm -f $W/hd.img; echo "test-c4pc-clock: OK"; } || { echo "test-c4pc-clock: FAILED (consoles: $W)"; exit 1; }
