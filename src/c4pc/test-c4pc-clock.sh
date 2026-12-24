#!/bin/bash
# test-c4pc-clock.sh -- C4IX's clock calibration on c4pc in QEMU/KVM
# (console.c klog_calibrate, plan-fastdisk Q5): the boot's cycles a
# millisecond against the rate a program flat out for 3 s ran at, cpustat's
# busy time over that run, and the machine's ms of it against this host's
# (src/c4pc/clock-test.py's checks; make test-c4pc-clock). The same
# program and checks run in VirtualBox and VMware (COM1 on TCP: clock-test.py
# HOST:PORT), where a read of the clock is a VM exit, and timed from reads
# alone the rate came out 0.16 and 3.7 MHz.
# Needs c4pc.elf, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar (make
# c4pc.iso), c4sc-host32, c4rlink32 and .c4pc/lib/libc4ix.c4s, and QEMU
# with KVM (~/opt/pctools: qemu-system-x86_64).
#   QEMU=path     the emulator
#   CLOCK_CPUS=N  the PC's processors (default 2; C4IX runs on one)
set -u
cd "$(dirname "$0")/../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/clock
for f in c4pc.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar c4sc-host32 c4rlink32 .c4pc/lib/libc4ix.c4s; do
  [ -f $f ] || { echo "test-c4pc-clock: $f is not built (make c4pc.iso c4sc-host32 c4rlink32)"; exit 1; }
done
. src/c4pc/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the clock in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -rf $W; mkdir -p $W/src
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4pc/clockrate.c $W/clockrate.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/clockrate.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/clockrate >> $W/cc.txt 2>&1 ||
  { cat $W/cc.txt; echo "test-c4pc-clock: clockrate.c did not build"; exit 1; }
chmod 755 $W/src/clockrate
truncate -s 16M $W/hd.img; mke2fs -q -t ext2 -b 1024 -d $W/src $W/hd.img
timeout 600 "$Q" -accel kvm -cpu host -smp ${CLOCK_CPUS:-2} -m 512 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -drive file=$W/hd.img,format=raw,if=ide,index=0 \
  -kernel c4pc.elf -append "--mmu --no-store -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
python3 src/c4pc/clock-test.py $W/ser.sock $W/console.txt 3000
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
[ $st = 0 ] && { rm -f $W/hd.img; echo "test-c4pc-clock: OK"; } || { echo "test-c4pc-clock: FAILED (console: $W/console.txt)"; exit 1; }
