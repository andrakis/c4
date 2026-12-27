#!/bin/bash
# test-c4pc-virtio.sh -- QEMU's virtio disks (pc/virtio.c; ~/gate/plans/plan-fastdisk.md
# D8, option I), in QEMU with KVM, driven over COM1 (qser.py):
#   1. 32-bit -machine pc and 64-bit -machine q35: two virtio disks (virtio-blk-pci,
#      legacy), the CD's system from -kernel: both block devices, named virtio
#      disk 0 and 1; a 16 MB file copied from one to the other and within the
#      first, crc32 the source's, /proc/diskstats counts them, e2fsck clean on both
#      and the copies the same, read here
#   2. 1 MB commands, 32 and 64 bits: 4 MB written raw (SYS_BLKIO) to a virtio disk
#      in 2048-sector calls by rawrun (src/c4ix/tests/rawrun.c, on a second one),
#      read back 2048 and 8 at a time and each sector checked; /proc/diskstats
#      counts 4 writes and 1028 reads, and the image, read here, has every sector
#   3. the power cut, 32 and 64 bits, --blk-ncq 8 (several in flight: qstart):
#      two writers on each of two virtio disks, sync, QEMU killed by its pidfile as
#      sync says it is done; commands were in flight together, none on a sector
#      together, no error; e2fsck clean on both, the four files whole
#   4. --blk-fail-ncq 1, 32 and 64 bits: a read past the disk's end brought in beside
#      the first command started beside another, the device fails it, it is set up
#      again and everything in flight done again; the writers see no error, the
#      power cut, both disks clean and the files whole
#   5. c4si installs the 32-bit system onto a virtio disk (the CD's system), and
#      -machine pc boots that disk alone by SeaBIOS and GRUB: the root found by its
#      uuid on the virtio disk, a file written, synced and read back here
#   6. (VIRTIO_ONLY=measure alone, for the record, 64 bits) dbench on AHCI, virtio
#      one at a time and virtio --blk-ncq 8, VIRTIO_BOOTS (3) boots each in turn:
#      32 MB of 1 MB writes, 8 MB of 4 KB writes, 4 MB raw in 4 KB commands written
#      and read; each one's KB/s, the median and spread
# VIRTIO_ONLY=measure: case 6 alone (a quiet host's measure); case 6 is not run otherwise.
# Needs c4pc.elf, c4pcw64.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar,
# .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make c4pc.iso), libc4ix.c4s at both
# words (rawrun, dbench), QEMU with KVM (~/opt/pctools), python3 and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=${VIRTIO_W:-.c4pc/virtio}
ONLY=${VIRTIO_ONLY:-}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pcw64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar .c4pc/lib/libc4ix.c4s libc4ix.c4s; do
  [ -f $f ] || { echo "test-c4pc-virtio: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "virtio disks in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v mke2fs > /dev/null && command -v e2fsck > /dev/null && command -v debugfs > /dev/null || skip_all "virtio disks (no e2fsprogs)"
rm -rf $W && mkdir -p $W/src $W/src2 $W/src4
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
VD () { echo "-drive if=none,id=$1,file=$2,format=raw -device virtio-blk-pci,drive=$1"; }

# one boot: NAME, QEMU's arguments up to "--", then qser's steps; the log $W/NAME.lf.
# QEMU is killed by its pidfile when qser's last step is done (the power cut, where
# nothing shut it down first); QEMU_MEM its memory (384)
boot () {
  local n=$1; shift
  local k=()
  while [ "$1" != -- ]; do k+=("$1"); shift; done; shift
  rm -f $W/$n.sock $W/$n.txt $W/$n.qpid
  timeout ${VIRTIO_SECS:-900} "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-384} -display none -no-reboot \
    -pidfile $W/$n.qpid -serial unix:$W/$n.sock,server=on,wait=off "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  kill -9 $(cat $W/$n.qpid 2> /dev/null) 2> /dev/null; kill $q 2> /dev/null; wait $q 2> /dev/null
  sleep 0.5; kill -0 $(cat $W/$n.qpid 2> /dev/null) 2> /dev/null && bad "$n: QEMU still running after it was killed"
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
steps_ok () { [ "$(cat $W/$1.st)" = 0 ] && ok "$2 every step's answer came" || bad "$2 a step's answer never came ($(tail -2 $W/$1-qser.out))"; }
nofault () { grep -aqiE 'page fault|killed by|panic' $W/$1.lf && bad "$2 a fault: '$(grep -aiE 'page fault|killed by|panic' $W/$1.lf | head -1)'"; return 0; }
K32=(-kernel c4pc.elf -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive")   # each word's kernel arguments
K64=(-kernel c4pcw64.elf -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive")
kk () { if [ $1 = 32 ]; then KK=("${K32[@]}"); else KK=("${K64[@]}"); fi; }
# the session's last "ncq BESIDE MOST OVERLAPS ERRORS REDONE" (/proc/diskstats)
ncqline () { grep -aE '^ncq [0-9]+ [0-9]+ [0-9]+ [0-9]+ [0-9]+$' $1 | tail -1; }

# the programs: rawrun and dbench at both words
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/rawrun.c $W/rr32.c4o > /dev/null &&
  ./c4rlink32 $W/rr32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src4/rr32.c4r > /dev/null || bad "rawrun did not build at 32 bits"
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/rawrun.c $W/rr64.c4o > /dev/null &&
  ./c4rlink $W/rr64.c4o -l libc4ix.c4s -o $W/src4/rr64.c4r > /dev/null || bad "rawrun did not build at 64 bits"
./c4sc-host compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/dbench.c $W/db64.c4o > /dev/null &&
  ./c4rlink $W/db64.c4o -l .c4pc/disk64/c4ix-libc4ix.c4s -o $W/src4/db64.c4r > /dev/null || bad "dbench did not build at 64 bits"
chmod 755 $W/src4/*.c4r 2> /dev/null

if [ "$ONLY" != measure ]; then
seq -f "line %.0f of a file copied between virtio disks" 1 500000 | head -c 16777216 > $W/src/f
CRC=$(crc $W/src/f | cut -d' ' -f1)
SIZE=$(stat -c %s $W/src/f)

# 1: two disks, a copy
echo "  ---   two virtio disks, a 16 MB file copied"
COPY=("expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/a /mnt/b\\n" "sleep:1"
  "send:mount hd0 /mnt/a\\n" "sleep:1" "send:mount hd1 /mnt/b\\n" "sleep:1"
  "send:cat /mnt/a/f > /mnt/b/g\\n" "sleep:1" "send:cp /mnt/a/f /mnt/a/h\\n" "sleep:1"
  "send:crc32 /mnt/a/f /mnt/b/g /mnt/a/h\\n" "sleep:1" "send:sync\\n" "sleep:1"
  "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == copied\\n" "expect:== copied" "sleep:1"
  "send:umount /mnt/a\\n" "sleep:1" "send:umount /mnt/b\\n" "sleep:1"
  "send:shutdown\\n" "sleep:10")
copy () {   # copy NAME BITS MACHINE
  local n=$1 bits=$2 mach=$3 b="1 ($2-bit, -machine $3)"
  kk $bits
  mke2fs -q -t ext2 -b 4096 -d $W/src $W/$n-a.img 64M && mke2fs -q -t ext2 -b 4096 -d $W/src2 $W/$n-b.img 32M || { bad "$b mke2fs"; return; }
  boot $n -machine $mach,vmport=off $(VD a $W/$n-a.img) $(VD b $W/$n-b.img) \
    "${KK[@]}" -append "--mmu --no-store -- --no-top" -- "${COPY[@]}"
  local L=$W/$n.lf
  steps_ok $n "$b"; nofault $n "$b"
  grep -aqE "^c4pc: block device 0: virtio disk 0 \([0-9a-f:.]+\), 64 MB" $L && grep -aqE "^c4pc: block device 1: virtio disk 1 \([0-9a-f:.]+\), 32 MB" $L \
    && ok "$b both disks block devices, virtio disk 0 and 1" || bad "$b the block devices: '$(grep -a 'block device\|virtio' $L | tr '\n' ' ')'"
  local c=$(grep -aE "^[0-9a-f]{8} +16777216 +/mnt/" $L | awk '{print $1}' | sort -u | tr '\n' ' ')
  [ "$c" = "$CRC " ] && [ "$(grep -acE "^$CRC +16777216 +/mnt/" $L)" = 3 ] && ok "$b the copies' crc32 the source's ($CRC)" \
    || bad "$b crc32 gave '$(grep -aE '/mnt/' $L | grep -av send | tr '\n' ' ')', the source's $CRC"
  grep -aqE '^hd0 [1-9][0-9]* [0-9]+ [1-9][0-9]* [0-9]+$' $L && grep -aqE '^hd1 [0-9]+ [0-9]+ [1-9][0-9]* [0-9]+$' $L \
    && ok "$b /proc/diskstats counts both disks' commands" || bad "$b /proc/diskstats: '$(grep -aE '^hd[01] ' $L | tr '\n' ' ')'"
  for d in a b; do
    e2fsck -fn $W/$n-$d.img > $W/$n-$d.fsck 2>&1 && ok "$b e2fsck: disk $d clean" || bad "$b e2fsck on disk $d: $(tail -3 $W/$n-$d.fsck | tr '\n' ' ')"
  done
  debugfs -R "dump /g $W/$n-g" $W/$n-b.img 2> /dev/null; debugfs -R "dump /h $W/$n-h" $W/$n-a.img 2> /dev/null
  [ "$(crc $W/$n-g 2>/dev/null)" = "$CRC $SIZE" ] && [ "$(crc $W/$n-h 2>/dev/null)" = "$CRC $SIZE" ] \
    && ok "$b the copies read back here, the same" || bad "$b read back here: g $(crc $W/$n-g 2>&1), h $(crc $W/$n-h 2>&1)"
  rm -f $W/$n-a.img $W/$n-b.img $W/$n-g $W/$n-h
}
copy pc32 32 pc
copy q35w64 64 q35

# 2: 1 MB commands
echo "  ---   1 MB commands on a virtio disk (raw, read back)"
rawcheck () {
  python3 -c '
import sys
d = open(sys.argv[1], "rb").read()
for s in range(2048, 2048 + 8192):
    p = d[s * 512:(s + 1) * 512]
    want = (s & 0xFFFFFFFF).to_bytes(4, "little") + bytes(((s * 31 + i) & 255) for i in range(4, 512))
    if p != want: print("sector %d" % s); sys.exit(0)
print("ok")' "$1"
}
raw () {   # raw BITS
  local bits=$1 b="2 ($1-bit)" n=raw$1
  kk $bits
  # (32 bits: 768 MB, the 128 MB free the 1 MB disk buffers want beside the 330 MB root)
  local QEMU_MEM=${QEMU_MEM:-384}; [ $bits = 32 ] && QEMU_MEM=768
  [ -f $W/src4/rr$bits.c4r ] || return
  truncate -s 32M $W/$n-v.img; rm -f $W/$n-p.img
  mke2fs -q -t ext2 -b 4096 -d $W/src4 $W/$n-p.img 8M || { bad "$b mke2fs"; return; }
  boot $n -machine pc,vmport=off $(VD v $W/$n-v.img) $(VD p $W/$n-p.img) \
    "${KK[@]}" -append "--mmu --no-store -- --no-top" -- \
    "expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/p\\n" "sleep:1" "send:mount hd1 /mnt/p\\n" "sleep:1" \
    "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == before\\n" "expect:== before" \
    "send:/mnt/p/rr$bits.c4r 0 2048 4 2048\\n" "expect:rawrun " "sleep:1" \
    "send:echo == after\\n" "expect:== after" "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == counted\\n" "expect:== counted" \
    "sleep:1" "send:umount /mnt/p\\n" "sleep:1" "send:shutdown\\n" "sleep:10"
  local L=$W/$n.lf
  steps_ok $n "$b"; nofault $n "$b"
  grep -aqE "^c4pc: block device 0: virtio disk 0 \([0-9a-f:.]+\), 32 MB" $L && ok "$b hd0 the virtio disk" || bad "$b the block devices: '$(grep -a 'block device' $L | tr '\n' ' ')'"
  [ "$(grep -ac '^rawrun ok 8192' $L)" = 1 ] && ok "$b 4 MB in 1 MB commands, read back 1 MB and 4 KB at a time, every sector right" \
    || bad "$b rawrun: '$(grep -a '^rawrun' $L | tr '\n' ' ')'"
  local c0 c1
  c0=$(sed -n '/^== before/q;p' $L | grep -aE "^hd0 " | tail -1); c1=$(sed -n '/^== after/,/^== counted/p' $L | grep -aE "^hd0 " | tail -1)
  set -- $c0; local r0=${2:-0} w0=${4:-0}; set -- $c1; local r1=${2:-0} w1=${4:-0}
  [ -n "$c0" ] && [ -n "$c1" ] && [ $((w1 - w0)) = 4 ] && [ $((r1 - r0)) = 1028 ] \
    && ok "$b hd0: 4 writes of 1 MB, 1028 reads (4 of 1 MB, 1024 of 4 KB)" || bad "$b hd0's counts: '$c0' then '$c1' (want 4 more writes, 1028 more reads)"
  [ "$(rawcheck $W/$n-v.img)" = ok ] && ok "$b the disk's image has every sector, read here" || bad "$b the image: $(rawcheck $W/$n-v.img) is not what was written"
  rm -f $W/$n-v.img $W/$n-p.img
}
raw 32
raw 64

# 3, 4: two writers on each of two disks, several in flight, the power cut
seq -f "line %.0f of the first file two writers copy" 1 500000 | head -c 8388608 > $W/src2/f1
seq -f "line %.0f of the second file, written beside it" 1 500000 | head -c 8388608 > $W/src2/f2
C1=$(crc $W/src2/f1); C2=$(crc $W/src2/f2)
WRITERS="send:busybox-mmu hush -c '/bin/cat /mnt/p/f1 > /mnt/a/x & /bin/cat /mnt/p/f2 > /mnt/a/y & /bin/cat /mnt/p/f1 > /mnt/b/x & /bin/cat /mnt/p/f2 > /mnt/b/y & wait; sync; cat /proc/diskstats; echo == sy\${z}nced'\\n"
cutboot () {   # cutboot NAME BITS EXTRA: hd0, hd1 written, hd2 the files; killed as sync is done
  local n=$1 bits=$2 extra=$3
  kk $bits
  local QEMU_MEM=${QEMU_MEM:-384}; [ $bits = 32 ] && QEMU_MEM=768
  rm -f $W/$n-*.img
  mke2fs -q -t ext2 -b 4096 $W/$n-a.img 64M && mke2fs -q -t ext2 -b 4096 $W/$n-b.img 64M &&
    mke2fs -q -t ext2 -b 4096 -d $W/src2 $W/$n-p.img 32M || { bad "$n: mke2fs"; return 1; }
  boot $n -machine pc,vmport=off $(VD a $W/$n-a.img) $(VD b $W/$n-b.img) $(VD p $W/$n-p.img) \
    "${KK[@]}" -append "--mmu --no-store $extra -- --no-top" -- \
    "expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/a /mnt/b /mnt/p\\n" "sleep:1" "send:mount hd0 /mnt/a\\n" "sleep:1" \
    "send:mount hd1 /mnt/b\\n" "sleep:1" "send:mount hd2 /mnt/p\\n" "sleep:1" "$WRITERS" "expect:== synced"
}
whole () {   # whole NAME LABEL
  local n=$1 b=$2 d x
  for d in a b; do
    e2fsck -fn $W/$n-$d.img > $W/$n-$d.fsck 2>&1 && ok "$b e2fsck: disk $d clean after the cut" \
      || bad "$b e2fsck on disk $d: $(tail -3 $W/$n-$d.fsck | tr '\n' ' ')"
    for x in x y; do
      rm -f $W/$n-$d$x; debugfs -R "dump /$x $W/$n-$d$x" $W/$n-$d.img 2> /dev/null
      local want=$C1; [ $x = y ] && want=$C2
      [ "$(crc $W/$n-$d$x 2>/dev/null)" = "$want" ] && ok "$b /$x on disk $d whole after the cut" \
        || bad "$b /$x on disk $d: $(crc $W/$n-$d$x 2>&1), want $want"
    done
  done
  rm -f $W/$n-*.img $W/$n-a? $W/$n-b?
}
echo "  ---   two writers on each virtio disk, several in flight, sync, the power cut"
cut () {   # cut BITS
  local n=cut$1 b="3 ($1-bit)"
  cutboot $n $1 "--blk-ncq 8" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(ncqline $W/$n.lf); set -- $m
  [ -n "$m" ] && [ "${2:-0}" -gt 0 ] && [ "${3:-0}" -ge 2 ] && ok "$b commands in flight together ($m)" || bad "$b /proc/diskstats's ncq line: '$m' (want some started beside others, 2 or more at once)"
  [ -n "$m" ] && [ "${4:-x}" = 0 ] && ok "$b none on a sector in flight together" || bad "$b on a sector in flight together: '$m'"
  [ -n "$m" ] && [ "${5:-x}" = 0 ] && ok "$b no device error" || bad "$b device errors: '$m'"
  whole $n "$b"
}
cut 32; cut 64
echo "  ---   a failed command mid-queue: the device set up again, everything in flight done again"
qerr () {   # qerr BITS
  local n=qerr$1 b="4 ($1-bit)"
  cutboot $n $1 "--blk-ncq 8 --blk-fail-ncq 1" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(ncqline $W/$n.lf); set -- $m
  [ -n "$m" ] && [ "${5:-0}" = 1 ] && [ "${6:-0}" -ge 1 ] && ok "$b one error, the $6 in flight then done again ($m)" || bad "$b /proc/diskstats's ncq line: '$m' (want 1 error, what was in flight done again)"
  grep -aqiE 'i/o error|input/output error|cat: .*error' $W/$n.lf && bad "$b a writer saw an error: '$(grep -aiE 'i/o error|input/output error|cat: .*error' $W/$n.lf | head -1)'"
  whole $n "$b"
}
qerr 32; qerr 64

# 5: installed onto a virtio disk, booted from it alone
echo "  ---   installed onto a virtio disk; SeaBIOS boots it"
D=$W/inst.img; rm -f $D; truncate -s 1G $D
ANS=("send:rm -f /tmp/a\\n" "sleep:1")
for l in mode=install disk=hd0 "components=ssh" "versions=text" default=text hostname=virtio1 swap=0 eject=0 source=copy; do
  ANS+=("send:echo $l >> /tmp/a\\n" "sleep:1")
done
boot inst -machine pc,vmport=off $(VD a $D) -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
  "${K32[@]}" -append "--mmu --no-store -- --no-top" -- \
  "expect:c4ix-sh" "sleep:2" "send:c4si --probe\\n" "expect:@version" "sleep:2" \
  "${ANS[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" "send:shutdown\\n" "sleep:15"
steps_ok inst "5: the install:"
grep -aqE "^@disk hd0 2097152 rw,parts=0 none virtio disk 0" $W/inst.lf && ok "5: --probe names it hd0, virtio disk 0" \
  || bad "5: --probe's hd0: '$(grep -a '^@disk' $W/inst.lf | head -2 | tr '\n' ' ')'"
grep -a "^@error" $W/inst.lf && bad "5: an @error"
boot virtio1 -machine pc,vmport=off $(VD a $D) -boot c -- \
  "expect:c4ix-sh" "sleep:5" "send:cat /etc/hostname\\n" "expect:virtio1" "sleep:1" \
  "send:cat /proc/mounts\\n" "expect:hd0p1 / ext2" "sleep:1" \
  "send:cp /bin/sh /root/sh.copy\\n" "sleep:1" "send:sync\\n" "sleep:2" "send:shutdown\\n" "sleep:15"
[ "$(cat $W/virtio1.st)" = 0 ] && ok "5: the virtio disk booted alone: its hostname, its root hd0p1" \
  || bad "5: the boot from the virtio disk: a step's answer never came ($(tail -2 $W/virtio1-qser.out); $(grep -a 'block device\|virtio' $W/virtio1.lf | head -3 | tr '\n' ' '))"
p1=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+8:446+12])[0])' $D)
dd if=$D of=$W/p1.img bs=512 skip=$p1 conv=sparse status=none
e2fsck -fn $W/p1.img > $W/inst.fsck 2>&1 && ok "5: e2fsck: the installed disk clean after its own shutdown" || bad "5: e2fsck: $(tail -3 $W/inst.fsck | tr '\n' ' ')"
debugfs -R "dump /root/sh.copy $W/sh.copy" $W/p1.img 2> /dev/null
debugfs -R "dump /bin/sh $W/sh.orig" $W/p1.img 2> /dev/null
[ -s $W/sh.copy ] && cmp -s $W/sh.copy $W/sh.orig && ok "5: the file it wrote is on the disk, whole" || bad "5: /root/sh.copy on the disk: $(ls -l $W/sh.copy 2>&1)"
rm -f $D $W/p1.img
fi

# 6: the measure
if [ "$ONLY" = measure ]; then
echo "  ---   dbench: AHCI, virtio one at a time, virtio --blk-ncq 8 (for the record)"
ST=("send:busybox-mmu hush -c 'cat /proc/diskstats; echo == mea\${z}sured'\\n" "expect:== measured")
measure () {   # measure NAME KIND EXTRA
  local n=$1 kind=$2 extra=$3 disks
  rm -f $W/$n-*.img
  mke2fs -q -t ext2 -b 4096 $W/$n-a.img 128M && truncate -s 64M $W/$n-r.img && mke2fs -q -t ext2 -b 4096 -d $W/src4 $W/$n-p.img 8M || { bad "$n: mke2fs"; return; }
  if [ $kind = ahci ]; then
    disks="-device ahci,id=sata -drive if=none,id=a,file=$W/$n-a.img,format=raw -device ide-hd,drive=a,bus=sata.0
      -drive if=none,id=r,file=$W/$n-r.img,format=raw -device ide-hd,drive=r,bus=sata.1
      -drive if=none,id=p,file=$W/$n-p.img,format=raw -device ide-hd,drive=p,bus=sata.2"
  else disks="$(VD a $W/$n-a.img) $(VD r $W/$n-r.img) $(VD p $W/$n-p.img)"; fi
  boot $n -machine pc,vmport=off $disks "${K64[@]}" -append "--mmu --no-store $extra -- --no-top" -- \
    "expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/a /mnt/p\\n" "sleep:1" "send:mount hd0 /mnt/a\\n" "sleep:1" "send:mount hd2 /mnt/p\\n" "sleep:1" \
    "send:/mnt/p/db64.c4r w /mnt/a/m 32 1048576\\n" "expect:DB write" "sleep:2" \
    "send:/mnt/p/db64.c4r w /mnt/a/k 8 4096\\n" "expect:DB write" "sleep:2" \
    "send:/mnt/p/db64.c4r rw 1 4 8\\n" "expect:DB raw" "sleep:2" \
    "send:/mnt/p/db64.c4r rr 1 4 8\\n" "expect:DB raw" "sleep:2" \
    "${ST[@]}" "sleep:1" "send:shutdown\\n" "sleep:10"
  steps_ok $n "6 ($n)"; nofault $n "6 ($n)"
  rm -f $W/$n-*.img
}
B=${VIRTIO_BOOTS:-3}
for r in $(seq 1 $B); do measure ahci$r ahci ""; measure vio$r virtio ""; measure vq$r virtio "--blk-ncq 8"; done
# each boot's four KB/s (the DB lines in order: 1 MB writes, 4 KB writes, raw 4 KB writes, raw 4 KB reads)
for m in ahci vio vq; do
  for k in 1 2 3 4; do
    v=""; for r in $(seq 1 $B); do
      x=$(grep -aE '^DB [a-z ]+:.* KB/s' $W/$m$r.lf | sed -n "${k}p" | sed -E 's/.* ([0-9]+) KB\/s.*/\1/')
      v="$v ${x:-0}"
    done
    s=$(echo $v | tr ' ' '\n' | sort -n | tr '\n' ' ')
    med=$(echo $v | tr ' ' '\n' | sort -n | sed -n "$(( (B + 1) / 2 ))p")
    echo "  ---   $m $(echo 'w1M w4K raw-w4K raw-r4K' | cut -d' ' -f$k): median $med KB/s ($s)"
  done
  echo "  ---   $m: $(ncqline $W/${m}1.lf)"
done
fi

[ $fail = 0 ] && { rm -rf $W; echo "test-c4pc-virtio: passed"; } || echo "test-c4pc-virtio: FAILED (logs in $W)"
exit $fail
