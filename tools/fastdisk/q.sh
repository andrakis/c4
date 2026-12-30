#!/bin/bash
# q.sh WORD NAME STEPSFILE [IF]: c4pc in QEMU/KVM, the fs image as hd0 and
# the raw one as hd1 (IDE, PIIX3), the steps (qser.py's, one a line) from
# STEPSFILE, the log in $G/logs/NAME.txt. The kernels and disk archives are
# the tree's (T, default the tree this script is in: make c4pc.elf
# c4pcw64.elf first); dbench's .c4r files go in $G/src (build.sh).
# G is $FASTDISK_DIR, default ~/gate/fastdisk; sparse images, deleted after.
set -u
G=${FASTDISK_DIR:-$HOME/gate/fastdisk}
T=${FASTDISK_TREE:-$(cd "$(dirname "$0")/../.." && pwd)}
W=$1; N=$2; S=$(realpath "$3")
mkdir -p $G/logs
cd $T
Q=$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)
chmod 755 $G/src/*.c4r
rm -f $G/fs.img $G/raw.img
truncate -s 3G $G/fs.img; mke2fs -q -t ext2 -b 4096 -d $G/src $G/fs.img
truncate -s 1G $G/raw.img
if [ $W = 64 ]; then k=(-kernel $T/c4pcw64.elf -initrd "$T/.c4pc/disk64/c4ix.c4r,$T/.c4pc/disk64.tar drive")
else k=(-kernel $T/c4pc.elf -initrd "$T/.c4pc/c4ix32.c4r,$T/.c4pc/disk.tar drive"); fi
rm -f $G/$N.sock
echo "host $(hostname) qemu $($Q --version | head -1) load $(cut -d' ' -f1-3 /proc/loadavg)" > $G/logs/$N.host
timeout 7200 "$Q" -accel kvm -cpu host -smp 2 -m 1024 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$G/$N.sock,server=on,wait=off \
  -drive file=$G/fs.img,format=raw,if=ide,index=0,cache=writeback \
  -drive file=$G/raw.img,format=raw,if=ide,index=1,cache=writeback \
  "${k[@]}" -append "--mmu --no-store -- --no-top" 2> $G/logs/$N-qemu.err &
q=$!
mapfile -t steps < $S
QSER_T=3000 python3 src/c4pc/tests/qser.py $G/$N.sock $G/logs/$N.txt "${steps[@]}" > $G/logs/$N-qser.out
echo "qser exit $?" >> $G/logs/$N-qser.out
kill $q 2> /dev/null; wait $q 2> /dev/null
du -h --apparent-size $G/fs.img; du -h $G/fs.img $G/raw.img
rm -f $G/fs.img $G/raw.img $G/$N.sock
grep -a "^DB" $G/logs/$N.txt
echo BUILD-EXIT 0
