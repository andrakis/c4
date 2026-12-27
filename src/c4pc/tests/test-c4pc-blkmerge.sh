#!/bin/bash
# test-c4pc-blkmerge.sh -- the PC's disks' merged writes (src/c4pc/dev.c, bq_kick;
# ~/gate/plans/plan-fastdisk.md D5): a write's 128 KB steps, eight of a task's
# in flight, made one command of up to 1 MB where they go on from each other.
# In QEMU with KVM, -machine pc, an IDE disk (hd0), a SATA disk (hd1) and a
# SATA disk with the files (hd2), driven over COM1 (qser.py), 32 and 64 bits:
#   1. two writers on each disk at once (two 8 MB files each, C4IX's cat under
#      busybox's hush), writes held 20 ms for more to join (--blk-plug 20: in
#      QEMU the disk is done before the next comes, and none would merge),
#      then sync, and the power cut as sync says it is done
#      (QEMU killed): e2fsck finds both disks clean, and the four files are
#      their sources, read here
#   2. --blk-plug 20 --blk-fail-merge 1: the first merged command fails. Every write in it
#      is told (/proc/diskstats's "merged C W F": F of them), the cat whose
#      writes they were says so, the next cat's file is whole, and the disk is
#      e2fsck clean after its shutdown
#   3. the measure (32 bits): dbench's 32 MB of 1 MB writes on each disk, with
#      none merged (--blk-merge 0), merged as they come (--blk-plug 0), held
#      5 ms to be (the default) and 20 ms (--blk-plug 20): the KB/s for the
#      record, the merged commands counted, none where it is off and some
#      where they are held
# Needs c4pc.elf, c4pcw64.elf, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar,
# .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make c4pc.iso), libc4ix.c4s at
# both words (dbench), QEMU with KVM (~/opt/pctools), python3 and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=${BLKMERGE_W:-.c4pc/blkmerge}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pcw64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar .c4pc/lib/libc4ix.c4s libc4ix.c4s; do
  [ -f $f ] || { echo "test-c4pc-blkmerge: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "merged writes in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v mke2fs > /dev/null && command -v e2fsck > /dev/null && command -v debugfs > /dev/null || skip_all "merged writes (no e2fsprogs)"
rm -rf $W && mkdir -p $W/src
seq -f "line %.0f of the first file two writers copy" 1 500000 | head -c 8388608 > $W/src/f1
seq -f "line %.0f of the second file, written beside it" 1 500000 | head -c 8388608 > $W/src/f2
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
C1=$(crc $W/src/f1); C2=$(crc $W/src/f2)
./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/dbench.c $W/db32.c4o > /dev/null &&
  ./c4rlink32 $W/db32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/db32.c4r > /dev/null || bad "dbench did not build at 32 bits"
./c4sc-host compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/dbench.c $W/db64.c4o > /dev/null &&
  ./c4rlink $W/db64.c4o -l .c4pc/disk64/c4ix-libc4ix.c4s -o $W/src/db64.c4r > /dev/null || bad "dbench did not build at 64 bits"
chmod 755 $W/src/*.c4r 2> /dev/null

# one boot: NAME BITS EXTRA (c4pc's options, before --), then qser's steps; the log $W/NAME.lf.
# qser's last step ends it: QEMU is killed then (the power cut, where nothing shut it down)
boot () {
  local n=$1 bits=$2 extra=$3 elf kern tar mem=${QEMU_MEM:-384}; shift 3
  # (32 bits: 768 MB, so c4pc has the 128 MB free that its 1 MB disk buffers want
  # beside the 330 MB root; at 384 it keeps 128 KB ones, and nothing merges)
  if [ $bits = 32 ]; then elf=c4pc.elf kern=.c4pc/kernel/c4ix32.c4r tar=.c4pc/disk.tar mem=${QEMU_MEM:-768}
  else elf=c4pcw64.elf kern=.c4pc/disk64/c4ix.c4r tar=.c4pc/disk64.tar; fi
  rm -f $W/$n.sock $W/$n.qpid $W/$n.txt $W/$n-i.img $W/$n-s.img $W/$n-p.img
  mke2fs -q -t ext2 -b 4096 $W/$n-i.img 64M && mke2fs -q -t ext2 -b 4096 $W/$n-s.img 64M &&
    mke2fs -q -t ext2 -b 4096 -d $W/src $W/$n-p.img 32M || { bad "$n: mke2fs"; return 1; }
  timeout ${BLKMERGE_SECS:-900} "$Q" -accel kvm -cpu host -smp 2 -m $mem -display none -no-reboot -pidfile $W/$n.qpid \
    -serial unix:$W/$n.sock,server=on,wait=off -machine pc,vmport=off -device ahci,id=sata \
    -drive if=none,id=i,file=$W/$n-i.img,format=raw -device ide-hd,drive=i,bus=ide.0,unit=0 \
    -drive if=none,id=s,file=$W/$n-s.img,format=raw -device ide-hd,drive=s,bus=sata.0 \
    -drive if=none,id=p,file=$W/$n-p.img,format=raw -device ide-hd,drive=p,bus=sata.2 \
    -kernel $elf -append "--mmu --no-store $extra -- --no-top" -initrd "$kern,$tar drive" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "expect:c4ix-sh" "sleep:2" \
    "send:mkdir /mnt/i /mnt/s /mnt/p\\n" "sleep:1" "send:mount hd0 /mnt/i\\n" "sleep:1" \
    "send:mount hd1 /mnt/s\\n" "sleep:1" "send:mount hd2 /mnt/p\\n" "sleep:1" "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  # QEMU itself killed (the power cut): killing timeout alone left it running
  kill -9 $(cat $W/$n.qpid 2> /dev/null) $q 2> /dev/null; wait $q 2> /dev/null
  sleep 0.5; kill -0 $(cat $W/$n.qpid 2> /dev/null) 2> /dev/null && bad "$n: QEMU still running after the power cut"
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
# the session's last "merged C W F" (/proc/diskstats)
merged () { grep -aE '^merged [0-9]+ [0-9]+ [0-9]+$' $1 | tail -1; }
steps_ok () { [ "$(cat $W/$1.st)" = 0 ] && ok "$2 every step's answer came" || bad "$2 a step's answer never came ($(tail -2 $W/$1-qser.out))"; }
nofault () { grep -aqiE 'page fault|killed by|panic' $W/$1.lf && bad "$2 a fault: '$(grep -aiE 'page fault|killed by|panic' $W/$1.lf | head -1)'"; return 0; }

# 1: two writers a disk, sync, the power cut
echo "  ---   two writers on each disk, sync, the power cut"
cut () {   # cut BITS
  local n=cut$1 b="1 ($1-bit)"
  # (the marker made by the shell, so the typed line never matches it)
  boot $n $1 "--blk-plug 20" \
    "send:busybox-mmu hush -c '/bin/cat /mnt/p/f1 > /mnt/i/x & /bin/cat /mnt/p/f2 > /mnt/i/y & /bin/cat /mnt/p/f1 > /mnt/s/x & /bin/cat /mnt/p/f2 > /mnt/s/y & wait; sync; cat /proc/diskstats; echo == sy\${z}nced'\\n" \
    "expect:== synced" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(merged $W/$n.lf); set -- $m
  [ -n "$m" ] && [ "${2:-0}" -gt 0 ] && [ "${4:-x}" = 0 ] && ok "$b writes merged, none failed ($m)" || bad "$b /proc/diskstats's merged line: '$m' (want some merged, none failed)"
  local x d
  for d in i s; do
    e2fsck -fn $W/$n-$d.img > $W/$n-$d.fsck 2>&1 && ok "$b e2fsck: the $([ $d = i ] && echo IDE || echo SATA) disk clean after the cut" \
      || bad "$b e2fsck on the $([ $d = i ] && echo IDE || echo SATA) disk: $(tail -3 $W/$n-$d.fsck | tr '\n' ' ')"
    for x in x y; do
      rm -f $W/$n-$d$x; debugfs -R "dump /$x $W/$n-$d$x" $W/$n-$d.img 2> /dev/null
      local want=$C1; [ $x = y ] && want=$C2
      [ "$(crc $W/$n-$d$x 2>/dev/null)" = "$want" ] && ok "$b /$x on the $([ $d = i ] && echo IDE || echo SATA) disk whole after the cut" \
        || bad "$b /$x on the $([ $d = i ] && echo IDE || echo SATA) disk: $(crc $W/$n-$d$x 2>&1), want $want"
    done
  done
  rm -f $W/$n-*.img $W/$n-i? $W/$n-s?
}
cut 32
cut 64

# 2: a merged command that fails
echo "  ---   a merged command that fails: every write in it told"
failed () {   # failed BITS
  local n=fail$1 b="2 ($1-bit)"
  boot $n $1 "--blk-plug 20 --blk-fail-merge 1" \
    "send:busybox-mmu hush -c '/bin/cat /mnt/p/f1 > /mnt/i/z; echo cat1 \$?; /bin/cat /mnt/p/f2 > /mnt/i/w; echo cat2 \$?; sync; cat /proc/diskstats; echo == fa\${z}iled'\\n" \
    "expect:== failed" "sleep:1" "send:umount /mnt/i\\n" "sleep:2" "send:shutdown\\n" "sleep:10" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(merged $W/$n.lf) c1=$(grep -aE '^cat1 [0-9]+$' $W/$n.lf | tail -1) c2=$(grep -aE '^cat2 [0-9]+$' $W/$n.lf | tail -1)
  set -- $m
  [ -n "$m" ] && [ "${4:-0}" -ge 2 ] && ok "$b the failed merged command's writes each failed ($m: $4 of them)" || bad "$b /proc/diskstats's merged line: '$m' (want 2 or more failed)"
  [ "$c1" != "cat1 0" ] && [ -n "$c1" ] && ok "$b the cat whose writes failed says so ($c1)" || bad "$b the first cat: '$c1' (want a failure)"
  [ "$c2" = "cat2 0" ] && ok "$b the next cat's writes go on ($c2)" || bad "$b the second cat: '$c2'"
  e2fsck -fn $W/$n-i.img > $W/$n.fsck 2>&1 && ok "$b e2fsck: the disk clean after its shutdown" || bad "$b e2fsck: $(tail -3 $W/$n.fsck | tr '\n' ' ')"
  rm -f $W/$n-w; debugfs -R "dump /w $W/$n-w" $W/$n-i.img 2> /dev/null
  [ "$(crc $W/$n-w 2>/dev/null)" = "$C2" ] && ok "$b /w whole" || bad "$b /w: $(crc $W/$n-w 2>&1), want $C2"
  rm -f $W/$n-*.img $W/$n-w
}
failed 32
failed 64

# 3: the measure, 32 bits
echo "  ---   1 MB writes, merged and not (for the record)"
measure () {   # measure NAME EXTRA
  local n=$1
  boot $n 32 "$2" \
    "send:/mnt/p/db32.c4r w /mnt/i/m 32 1048576\\n" "expect:DB write" "sleep:2" \
    "send:/mnt/p/db32.c4r w /mnt/s/m 32 1048576\\n" "expect:DB write" "sleep:2" \
    "send:busybox-mmu hush -c 'cat /proc/diskstats; echo == mea\${z}sured'\\n" "expect:== measured" \
    "sleep:1" "send:shutdown\\n" "sleep:10" || return
  steps_ok $n "3 ($n)"; nofault $n "3 ($n)"
}
measure single "--blk-merge 0"
measure merged "--blk-plug 0"
measure plug5 ""
measure held "--blk-plug 20"
for n in single merged plug5 held; do
  k=$(grep -aE '^DB write:' $W/$n.lf | sed -E 's/.* ([0-9]+) KB\/s.*/\1/' | tr '\n' ' ')
  echo "  ---   $n: IDE, SATA KB/s: $k; $(merged $W/$n.lf)"
done
set -- $(merged $W/held.lf); [ "${2:-0}" -gt 0 ] && ok "3: writes held 20 ms merged ($*)" || bad "3: none merged held 20 ms: '$*'"
set -- $(merged $W/plug5.lf); [ "${2:-0}" -gt 0 ] && ok "3: writes held 5 ms, the default, merged ($*)" || bad "3: none merged by default (5 ms): '$*'"
set -- $(merged $W/merged.lf); [ -n "${1:-}" ] && ok "3: merged as they come (--blk-plug 0): $*" || bad "3: no merged line with --blk-plug 0"
set -- $(merged $W/single.lf); [ "${2:-x}" = 0 ] && ok "3: --blk-merge 0 merges none ($*)" || bad "3: --blk-merge 0: '$*'"
rm -f $W/*.img

[ $fail = 0 ] && { rm -rf $W; echo "test-c4pc-blkmerge: passed"; } || echo "test-c4pc-blkmerge: FAILED (logs in $W)"
exit $fail
