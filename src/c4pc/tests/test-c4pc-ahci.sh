#!/bin/bash
# test-c4pc-ahci.sh -- the PC's SATA disks (pc/ahci.c; ~/gate/plans/plan-fastdisk.md
# D2), in QEMU with KVM, driven over COM1 (qser.py):
#   1. 32-bit, -machine pc: two disks on an AHCI controller (ports 0 and 2),
#      the CD's system from -kernel: both are block devices, named by their
#      port; a 16 MB file copied from one to the other and within the first,
#      and read back: crc32 the source's, the disks' counts in /proc/diskstats,
#      e2fsck clean on both afterwards and the copies the same, read here
#   2. 64-bit, -machine q35 (its own ICH9 AHCI, no IDE at all): the same
#   3. c4si installs the 32-bit system onto an AHCI disk (the CD's system,
#      the disk on -machine pc's AHCI controller), and q35 boots that disk
#      alone, by its BIOS and GRUB: the root found by its uuid on the SATA
#      disk, a file written, synced and read back here after a shutdown
#   4. 1 MB commands (plan-fastdisk D5), 32 and 64 bits, -machine pc: 4 MB
#      written raw (SYS_BLKIO) to an IDE disk and a SATA disk in 2048-sector
#      calls by rawrun (src/c4ix/tests/rawrun.c, built here, on a third disk),
#      read back 2048 and 8 at a time and each sector checked; /proc/diskstats
#      counts 4 writes (a command each) on each, and the images, read here,
#      have every sector
# Needs c4pc.elf, c4pcw64.elf, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar,
# .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make c4pc.iso), libc4ix.c4s at
# both words (rawrun), QEMU with KVM
# (~/opt/pctools), python3 and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=${AHCI_W:-.c4pc/ahci}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pcw64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar; do
  [ -f $f ] || { echo "test-c4pc-ahci: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "SATA disks in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v mke2fs > /dev/null && command -v e2fsck > /dev/null && command -v debugfs > /dev/null || skip_all "SATA disks (no e2fsprogs)"
rm -rf $W && mkdir -p $W/src $W/src2
seq -f "line %.0f of a file copied between SATA disks" 1 500000 | head -c 16777216 > $W/src/f
CRC=$(python3 -c 'import zlib,sys; print("%08x" % zlib.crc32(open(sys.argv[1],"rb").read()))' $W/src/f)
SIZE=$(stat -c %s $W/src/f)
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }

# one boot: NAME, QEMU's arguments up to "--", then qser's steps; the log $W/NAME.lf
boot () {
  local n=$1; shift
  local k=()
  while [ "$1" != -- ]; do k+=("$1"); shift; done; shift
  rm -f $W/$n.sock $W/$n.txt
  timeout ${AHCI_SECS:-900} "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-384} -display none -no-reboot \
    -serial unix:$W/$n.sock,server=on,wait=off "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
COPY=("expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/a /mnt/b\\n" "sleep:1"
  "send:mount hd0 /mnt/a\\n" "sleep:1" "send:mount hd1 /mnt/b\\n" "sleep:1"
  "send:cat /mnt/a/f > /mnt/b/g\\n" "sleep:1" "send:cp /mnt/a/f /mnt/a/h\\n" "sleep:1"
  "send:crc32 /mnt/a/f /mnt/b/g /mnt/a/h\\n" "sleep:1" "send:sync\\n" "sleep:1"
  "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == copied\\n" "expect:== copied" "sleep:1"
  "send:umount /mnt/a\\n" "sleep:1" "send:umount /mnt/b\\n" "sleep:1"
  "send:shutdown\\n" "sleep:10")

# 1, 2: two disks, a copy
copy () {   # copy NAME BITS MACHINE
  local n=$1 bits=$2 mach=$3 b="$1 ($2-bit, -machine $3)" bus0 bus1 elf kern tar
  mke2fs -q -t ext2 -b 4096 -d $W/src $W/$n-a.img 64M || { bad "$b mke2fs"; return; }
  mke2fs -q -t ext2 -b 4096 -d $W/src2 $W/$n-b.img 32M || { bad "$b mke2fs"; return; }
  if [ $mach = q35 ]; then bus0=ide.0; bus1=ide.2; set -- -machine q35,vmport=off
  else bus0=sata.0; bus1=sata.2; set -- -machine pc,vmport=off -device ahci,id=sata; fi
  if [ $bits = 32 ]; then elf=c4pc.elf kern=.c4pc/kernel/c4ix32.c4r tar=.c4pc/disk.tar
  else elf=c4pcw64.elf kern=.c4pc/disk64/c4ix.c4r tar=.c4pc/disk64.tar; fi
  boot $n "$@" -drive if=none,id=a,file=$W/$n-a.img,format=raw -device ide-hd,drive=a,bus=$bus0 \
    -drive if=none,id=b,file=$W/$n-b.img,format=raw -device ide-hd,drive=b,bus=$bus1 \
    -kernel $elf -append "--mmu --no-store -- --no-top" -initrd "$kern,$tar drive" -- "${COPY[@]}"
  local L=$W/$n.lf
  [ "$(cat $W/$n.st)" = 0 ] && ok "$b every step's answer came" || bad "$b a step's answer never came ($(tail -2 $W/$n-qser.out))"
  grep -aq "^c4pc: an AHCI controller, 8086:2922, its disks by DMA" $L && ok "$b the AHCI controller found" \
    || bad "$b the controller: '$(grep -a 'AHCI' $L | head -1)'"
  grep -aq "^c4pc: block device 0: SATA port 0, QEMU HARDDISK, 64 MB" $L && grep -aq "^c4pc: block device 1: SATA port 2, QEMU HARDDISK, 32 MB" $L \
    && ok "$b both disks block devices, by their ports" || bad "$b the block devices: '$(grep -a 'block device' $L | tr '\n' ' ')'"
  local c=$(grep -aE "^[0-9a-f]{8} +16777216 +/mnt/" $L | awk '{print $1}' | sort -u | tr '\n' ' ')
  [ "$c" = "$CRC " ] && [ "$(grep -acE "^$CRC +16777216 +/mnt/" $L)" = 3 ] && ok "$b the copies' crc32 the source's ($CRC)" \
    || bad "$b crc32 gave '$(grep -aE '/mnt/' $L | grep -av send | tr '\n' ' ')', the source's $CRC"
  grep -aqE '^hd0 [1-9][0-9]* [0-9]+ [1-9][0-9]* [0-9]+$' $L && grep -aqE '^hd1 [0-9]+ [0-9]+ [1-9][0-9]* [0-9]+$' $L \
    && ok "$b /proc/diskstats counts both disks' commands" || bad "$b /proc/diskstats: '$(grep -aE '^hd[01] ' $L | tr '\n' ' ')'"
  grep -aqiE 'page fault|killed by|panic' $L && bad "$b a fault: '$(grep -aiE 'page fault|killed by|panic' $L | head -1)'"
  for d in a b; do
    e2fsck -fn $W/$n-$d.img > $W/$n-$d.fsck 2>&1 && ok "$b e2fsck: disk $d clean" || bad "$b e2fsck on disk $d: $(tail -3 $W/$n-$d.fsck | tr '\n' ' ')"
  done
  debugfs -R "dump /g $W/$n-g" $W/$n-b.img 2> /dev/null; debugfs -R "dump /h $W/$n-h" $W/$n-a.img 2> /dev/null
  [ "$(crc $W/$n-g 2>/dev/null)" = "$CRC $SIZE" ] && [ "$(crc $W/$n-h 2>/dev/null)" = "$CRC $SIZE" ] \
    && ok "$b the copies read back here, the same" || bad "$b read back here: g $(crc $W/$n-g 2>&1), h $(crc $W/$n-h 2>&1)"
  rm -f $W/$n-a.img $W/$n-b.img $W/$n-g $W/$n-h
}
echo "  ---   two SATA disks, a 16 MB file copied"
copy pc32 32 pc
copy q35w64 64 q35

# 3: installed onto a SATA disk, booted from it alone on q35
echo "  ---   installed onto a SATA disk; q35 boots it"
D=$W/inst.img; rm -f $D; truncate -s 1G $D
ANS=("send:rm -f /tmp/a\\n" "sleep:1")
for l in mode=install disk=hd0 "components=ssh" "versions=text" default=text hostname=sata1 swap=0 eject=0 source=copy; do
  ANS+=("send:echo $l >> /tmp/a\\n" "sleep:1")
done
boot inst -machine pc,vmport=off -device ahci,id=sata -drive if=none,id=a,file=$D,format=raw -device ide-hd,drive=a,bus=sata.1 \
  -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf \
  -append "--mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" -- \
  "expect:c4ix-sh" "sleep:2" "send:c4si --probe\\n" "expect:@version" "sleep:2" \
  "${ANS[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" "send:shutdown\\n" "sleep:15"
[ "$(cat $W/inst.st)" = 0 ] && ok "3: c4si installed onto the SATA disk" || bad "3: the install: a step's answer never came ($(tail -2 $W/inst-qser.out))"
grep -aqE "^@disk hd0 2097152 rw,parts=0 none SATA port 1, QEMU HARDDISK" $W/inst.lf && ok "3: --probe names it hd0, SATA port 1" \
  || bad "3: --probe's hd0: '$(grep -a '^@disk' $W/inst.lf | head -2 | tr '\n' ' ')'"
grep -a "^@error" $W/inst.lf && bad "3: an @error"
boot sata1 -machine q35,vmport=off -drive if=none,id=a,file=$D,format=raw -device ide-hd,drive=a,bus=ide.0 -boot c -- \
  "expect:c4ix-sh" "sleep:5" "send:cat /etc/hostname\\n" "expect:sata1" "sleep:1" \
  "send:cat /proc/mounts\\n" "expect:hd0p1 / ext2" "sleep:1" \
  "send:cp /bin/sh /root/sh.copy\\n" "sleep:1" "send:sync\\n" "sleep:2" "send:shutdown\\n" "sleep:15"
[ "$(cat $W/sata1.st)" = 0 ] && ok "3: q35 booted the SATA disk alone: its hostname, its root hd0p1" \
  || bad "3: the boot from the SATA disk: a step's answer never came ($(tail -2 $W/sata1-qser.out); $(grep -a 'block device\|AHCI' $W/sata1.lf | head -3 | tr '\n' ' '))"
p1=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+8:446+12])[0])' $D)
dd if=$D of=$W/p1.img bs=512 skip=$p1 conv=sparse status=none
e2fsck -fn $W/p1.img > $W/inst.fsck 2>&1 && ok "3: e2fsck: the installed disk clean after its own shutdown" || bad "3: e2fsck: $(tail -3 $W/inst.fsck | tr '\n' ' ')"
debugfs -R "dump /root/sh.copy $W/sh.copy" $W/p1.img 2> /dev/null
debugfs -R "dump /bin/sh $W/sh.orig" $W/p1.img 2> /dev/null
[ -s $W/sh.copy ] && cmp -s $W/sh.copy $W/sh.orig && ok "3: the file it wrote is on the disk, whole" || bad "3: /root/sh.copy on the disk: $(ls -l $W/sh.copy 2>&1)"
rm -f $D $W/p1.img

# 4: 1 MB commands, an IDE disk and a SATA disk
echo "  ---   1 MB commands on an IDE and a SATA disk (raw, read back)"
mkdir -p $W/src4
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/rawrun.c $W/rr32.c4o > /dev/null &&
  ./c4rlink32 $W/rr32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src4/rr32.c4r > /dev/null || bad "4: rawrun did not build at 32 bits"
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/rawrun.c $W/rr64.c4o > /dev/null &&
  ./c4rlink $W/rr64.c4o -l libc4ix.c4s -o $W/src4/rr64.c4r > /dev/null || bad "4: rawrun did not build at 64 bits"
chmod 755 $W/src4/*.c4r 2> /dev/null
# every sector of the 4 MB from sector 2048 what rawrun wrote: "ok", or the first that is not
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
  local bits=$1 b="4 ($1-bit)" elf kern tar n=raw$1
  # (32 bits: 768 MB, the 128 MB free the 1 MB disk buffers want beside the 330 MB
  # root; at 384 the disks keep 128 KB commands and a 1 MB one is refused)
  local QEMU_MEM=${QEMU_MEM:-384}; [ $bits = 32 ] && QEMU_MEM=768
  [ -f $W/src4/rr$bits.c4r ] || return
  truncate -s 32M $W/$n-i.img $W/$n-s.img; rm -f $W/$n-p.img
  mke2fs -q -t ext2 -b 4096 -d $W/src4 $W/$n-p.img 8M || { bad "$b mke2fs"; return; }
  if [ $bits = 32 ]; then elf=c4pc.elf kern=.c4pc/kernel/c4ix32.c4r tar=.c4pc/disk.tar
  else elf=c4pcw64.elf kern=.c4pc/disk64/c4ix.c4r tar=.c4pc/disk64.tar; fi
  boot $n -machine pc,vmport=off -device ahci,id=sata \
    -drive if=none,id=i,file=$W/$n-i.img,format=raw -device ide-hd,drive=i,bus=ide.0,unit=0 \
    -drive if=none,id=s,file=$W/$n-s.img,format=raw -device ide-hd,drive=s,bus=sata.0 \
    -drive if=none,id=p,file=$W/$n-p.img,format=raw -device ide-hd,drive=p,bus=sata.2 \
    -kernel $elf -append "--mmu --no-store -- --no-top" -initrd "$kern,$tar drive" -- \
    "expect:c4ix-sh" "sleep:2" "send:mkdir /mnt/p\\n" "sleep:1" "send:mount hd2 /mnt/p\\n" "sleep:1" \
    "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == before\\n" "expect:== before" \
    "send:/mnt/p/rr$bits.c4r 0 2048 4 2048\\n" "expect:rawrun " "sleep:1" \
    "send:/mnt/p/rr$bits.c4r 1 2048 4 2048\\n" "expect:rawrun " "sleep:1" \
    "send:echo == after\\n" "expect:== after" "send:cat /proc/diskstats\\n" "sleep:1" "send:echo == counted\\n" "expect:== counted" \
    "sleep:1" "send:umount /mnt/p\\n" "sleep:1" "send:shutdown\\n" "sleep:10"
  local L=$W/$n.lf
  [ "$(cat $W/$n.st)" = 0 ] && ok "$b every step's answer came" || bad "$b a step's answer never came ($(tail -2 $W/$n-qser.out))"
  grep -aq "^c4pc: block device 0: primary master, QEMU HARDDISK, 32 MB" $L && grep -aq "^c4pc: block device 1: SATA port 0, QEMU HARDDISK, 32 MB" $L \
    && ok "$b hd0 the IDE disk, hd1 the SATA one" || bad "$b the block devices: '$(grep -a 'block device' $L | tr '\n' ' ')'"
  [ "$(grep -ac '^rawrun ok 8192' $L)" = 2 ] && ok "$b both disks: 4 MB in 1 MB commands, read back 1 MB and 4 KB at a time, every sector right" \
    || bad "$b rawrun: '$(grep -a '^rawrun' $L | tr '\n' ' ')'"
  # each disk's writes and reads between the two looks: 4 writes (1 MB a command), 4 + 1024 reads
  local d c0 c1
  for d in 0 1; do
    c0=$(sed -n '/^== before/q;p' $L | grep -aE "^hd$d " | tail -1); c1=$(sed -n '/^== after/,/^== counted/p' $L | grep -aE "^hd$d " | tail -1)
    set -- $c0; local r0=${2:-0} w0=${4:-0}; set -- $c1; local r1=${2:-0} w1=${4:-0}
    [ -n "$c0" ] && [ -n "$c1" ] && [ $((w1 - w0)) = 4 ] && [ $((r1 - r0)) = 1028 ] \
      && ok "$b hd$d: 4 writes of 1 MB, 1028 reads (4 of 1 MB, 1024 of 4 KB)" || bad "$b hd$d's counts: '$c0' then '$c1' (want 4 more writes, 1028 more reads)"
  done
  grep -aqiE 'page fault|killed by|panic' $L && bad "$b a fault: '$(grep -aiE 'page fault|killed by|panic' $L | head -1)'"
  local x
  for x in i s; do
    [ "$(rawcheck $W/$n-$x.img)" = ok ] && ok "$b the $([ $x = i ] && echo IDE || echo SATA) disk's image has every sector, read here" \
      || bad "$b the $([ $x = i ] && echo IDE || echo SATA) disk's image: $(rawcheck $W/$n-$x.img) is not what was written"
  done
  rm -f $W/$n-i.img $W/$n-s.img $W/$n-p.img
}
raw 32
raw 64

[ $fail = 0 ] && { rm -rf $W; echo "test-c4pc-ahci: passed"; } || echo "test-c4pc-ahci: FAILED (logs in $W)"
exit $fail
