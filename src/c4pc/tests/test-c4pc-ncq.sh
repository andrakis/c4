#!/bin/bash
# test-c4pc-ncq.sh -- several commands in flight on a SATA disk (NCQ: src/c4pc/pc/ahci.c
# qstart/qpoll, dev.c bq_kick/bq_look; ~/gate/plans/plan-fastdisk.md "NCQ design"):
#   1. the queue's own test (c4pc-host --blk-selftest): a disk in memory that ends
#      the commands in flight in an order of its own and counts for itself any two
#      on a sector in flight together; reads and writes that meet, merge and fail.
#      None on a sector together, every read what the commands before it left,
#      the disk what they all left, the failed ones told and no other
#   2. in QEMU with KVM, -machine pc, three SATA disks (two written, one with the
#      files), 32 and 64 bits: two writers on each written disk at once, sync,
#      and the power cut as sync says it is done (QEMU killed). /proc/diskstats's
#      "ncq BESIDE MOST OVERLAPS ERRORS REDONE": commands started beside others,
#      more than one in flight at once, none on a sector together (ahci.c's own
#      look), no error; e2fsck finds both disks clean, the four files whole
#   3. --blk-fail-ncq 1: the first command started beside another brings a bad
#      one with it (a read past the disk's end, on a spare slot), the disk fails
#      it, the port is reset and every command in flight done again: one queue
#      error, what was in flight then done again, the power cut after sync, and both disks
#      clean and the four files whole all the same
#   4. the measure (64 bits): dbench's 32 MB of 1 MB writes on a SATA disk, one
#      command at a time (the default) and NCQ (--blk-ncq 8), NCQ_BOOTS (3) boots each in turn:
#      the KB/s, their median and spread, for the record
# NCQ_ONLY=measure: case 4 alone (a quiet host's measure)
# Needs c4pc-host, c4pc.elf, c4pcw64.elf, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar,
# .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make c4pc.iso), libc4ix.c4s at both
# words (dbench), QEMU with KVM (~/opt/pctools), python3 and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=${NCQ_W:-.c4pc/ncq}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host c4pc.elf c4pcw64.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar .c4pc/lib/libc4ix.c4s libc4ix.c4s; do
  [ -f $f ] || { echo "test-c4pc-ncq: $f is not built (make c4pc.iso c4pc-host)"; exit 1; }
done

ONLY=${NCQ_ONLY:-}
# 1: the queue's own test
[ "$ONLY" = measure ] || {
echo "  ---   the queue against a disk in memory that ends commands in its own order"
st=$(./c4pc-host --blk-selftest 2>&1 < /dev/null); r=$?
echo "$st" | sed 's/^/        /'
last=$(echo "$st" | tail -1)
[ $r = 0 ] && echo "$last" | grep -q ': ok$' && echo "$last" | grep -q ' 0 overlaps' && ok "1 the queue's own test ($last)" || bad "1 the queue's own test: $last"
set -- $(echo "$last" | sed -n 's/.* \([0-9]*\) started beside others, \([0-9]*\) most in flight.*/\1 \2/p')
[ "${1:-0}" -gt 0 ] && [ "${2:-0}" -ge 4 ] && ok "1 commands in flight together (${1:-?} beside others, ${2:-?} at once)" || bad "1 too few in flight together: '$last'"
}

. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then
  [ $fail = 0 ] && skip_all "NCQ in QEMU (no qemu-system-x86_64 with KVM)" || { echo "test-c4pc-ncq: FAILED"; exit 2; }
fi
command -v mke2fs > /dev/null && command -v e2fsck > /dev/null && command -v debugfs > /dev/null || skip_all "NCQ in QEMU (no e2fsprogs)"
rm -rf $W && mkdir -p $W/src
seq -f "line %.0f of the first file two writers copy" 1 500000 | head -c 8388608 > $W/src/f1
seq -f "line %.0f of the second file, written beside it" 1 500000 | head -c 8388608 > $W/src/f2
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
C1=$(crc $W/src/f1); C2=$(crc $W/src/f2)
./c4sc-host compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/dbench.c $W/db64.c4o > /dev/null &&
  ./c4rlink $W/db64.c4o -l .c4pc/disk64/c4ix-libc4ix.c4s -o $W/src/db64.c4r > /dev/null || bad "dbench did not build at 64 bits"
chmod 755 $W/src/*.c4r 2> /dev/null

# one boot: NAME BITS EXTRA (c4pc's options, before --), then qser's steps; the log $W/NAME.lf.
# SATA ports 0 and 1 the disks written (hd0, hd1), port 2 the files (hd2). qser's last
# step ends it: QEMU is killed then (the power cut, where nothing shut it down)
boot () {
  local n=$1 bits=$2 extra=$3 elf kern tar mem=${QEMU_MEM:-384}; shift 3
  # (32 bits: 768 MB, so c4pc has the 128 MB free that its 1 MB disk buffers want
  # beside the 330 MB root)
  if [ $bits = 32 ]; then elf=c4pc.elf kern=.c4pc/kernel/c4ix32.c4r tar=.c4pc/disk.tar mem=${QEMU_MEM:-768}
  else elf=c4pcw64.elf kern=.c4pc/disk64/c4ix.c4r tar=.c4pc/disk64.tar; fi
  rm -f $W/$n.sock $W/$n.qpid $W/$n.txt $W/$n-a.img $W/$n-b.img $W/$n-p.img
  mke2fs -q -t ext2 -b 4096 $W/$n-a.img 64M && mke2fs -q -t ext2 -b 4096 $W/$n-b.img 64M &&
    mke2fs -q -t ext2 -b 4096 -d $W/src $W/$n-p.img 32M || { bad "$n: mke2fs"; return 1; }
  timeout ${NCQ_SECS:-900} "$Q" -accel kvm -cpu host -smp 2 -m $mem -display none -no-reboot -pidfile $W/$n.qpid \
    -serial unix:$W/$n.sock,server=on,wait=off -machine pc,vmport=off -device ahci,id=sata \
    -drive if=none,id=a,file=$W/$n-a.img,format=raw -device ide-hd,drive=a,bus=sata.0 \
    -drive if=none,id=b,file=$W/$n-b.img,format=raw -device ide-hd,drive=b,bus=sata.1 \
    -drive if=none,id=p,file=$W/$n-p.img,format=raw -device ide-hd,drive=p,bus=sata.2 \
    -kernel $elf -append "--mmu --no-store $extra -- --no-top" -initrd "$kern,$tar drive" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "expect:c4ix-sh" "sleep:2" \
    "send:mkdir /mnt/a /mnt/b /mnt/p\\n" "sleep:1" "send:mount hd0 /mnt/a\\n" "sleep:1" \
    "send:mount hd1 /mnt/b\\n" "sleep:1" "send:mount hd2 /mnt/p\\n" "sleep:1" "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  # QEMU itself killed (the power cut): killing timeout alone left it running
  kill -9 $(cat $W/$n.qpid 2> /dev/null) $q 2> /dev/null; wait $q 2> /dev/null
  sleep 0.5; kill -0 $(cat $W/$n.qpid 2> /dev/null) 2> /dev/null && bad "$n: QEMU still running after the power cut"
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
# the session's last "ncq BESIDE MOST OVERLAPS ERRORS REDONE" (/proc/diskstats)
ncqline () { grep -aE '^ncq [0-9]+ [0-9]+ [0-9]+ [0-9]+ [0-9]+$' $1 | tail -1; }
steps_ok () { [ "$(cat $W/$1.st)" = 0 ] && ok "$2 every step's answer came" || bad "$2 a step's answer never came ($(tail -2 $W/$1-qser.out))"; }
nofault () { grep -aqiE 'page fault|killed by|panic' $W/$1.lf && bad "$2 a fault: '$(grep -aiE 'page fault|killed by|panic' $W/$1.lf | head -1)'"; return 0; }
# the disks clean and the four files whole after the cut
whole () {   # whole NAME LABEL
  local n=$1 b=$2 d x
  for d in a b; do
    e2fsck -fn $W/$n-$d.img > $W/$n-$d.fsck 2>&1 && ok "$b e2fsck: SATA disk $d clean after the cut" \
      || bad "$b e2fsck on SATA disk $d: $(tail -3 $W/$n-$d.fsck | tr '\n' ' ')"
    for x in x y; do
      rm -f $W/$n-$d$x; debugfs -R "dump /$x $W/$n-$d$x" $W/$n-$d.img 2> /dev/null
      local want=$C1; [ $x = y ] && want=$C2
      [ "$(crc $W/$n-$d$x 2>/dev/null)" = "$want" ] && ok "$b /$x on SATA disk $d whole after the cut" \
        || bad "$b /$x on SATA disk $d: $(crc $W/$n-$d$x 2>&1), want $want"
    done
  done
  rm -f $W/$n-*.img $W/$n-a? $W/$n-b?
}
# two writers a disk, sync, diskstats, the power cut (the marker made by the shell,
# so the typed line never matches it)
WRITERS="send:busybox-mmu hush -c '/bin/cat /mnt/p/f1 > /mnt/a/x & /bin/cat /mnt/p/f2 > /mnt/a/y & /bin/cat /mnt/p/f1 > /mnt/b/x & /bin/cat /mnt/p/f2 > /mnt/b/y & wait; sync; cat /proc/diskstats; echo == sy\${z}nced'\\n"

# 2: NCQ, two writers a disk, the power cut
echo "  ---   two writers on each SATA disk, several commands in flight, sync, the power cut"
cut () {   # cut BITS
  local n=cut$1 b="2 ($1-bit)"
  boot $n $1 "--blk-ncq 8" "$WRITERS" "expect:== synced" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(ncqline $W/$n.lf); set -- $m
  [ -n "$m" ] && [ "${2:-0}" -gt 0 ] && [ "${3:-0}" -ge 2 ] && ok "$b commands in flight together ($m)" || bad "$b /proc/diskstats's ncq line: '$m' (want some started beside others, 2 or more at once)"
  [ -n "$m" ] && [ "${4:-x}" = 0 ] && ok "$b none on a sector in flight together ($4)" || bad "$b on a sector in flight together: '$m'"
  [ -n "$m" ] && [ "${5:-x}" = 0 ] && ok "$b no queue error" || bad "$b queue errors: '$m'"
  whole $n "$b"
}
[ "$ONLY" = measure ] || { cut 32; cut 64; }

# 3: a queue error mid-queue: every command in flight done again
echo "  ---   a queue error mid-queue: every command in flight done again"
qerr () {   # qerr BITS
  local n=qerr$1 b="3 ($1-bit)"
  boot $n $1 "--blk-ncq 8 --blk-fail-ncq 1" "$WRITERS" "expect:== synced" || return
  steps_ok $n "$b"; nofault $n "$b"
  local m=$(ncqline $W/$n.lf); set -- $m
  [ -n "$m" ] && [ "${5:-0}" = 1 ] && [ "${6:-0}" -ge 1 ] && ok "$b one queue error, the $6 in flight then done again ($m)" || bad "$b /proc/diskstats's ncq line: '$m' (want 1 error, what was in flight done again)"
  [ -n "$m" ] && [ "${4:-x}" = 0 ] && ok "$b none on a sector in flight together ($4)" || bad "$b on a sector in flight together: '$m'"
  grep -aqiE 'i/o error|input/output error|cat: .*error' $W/$n.lf && bad "$b a writer saw an error: '$(grep -aiE 'i/o error|input/output error|cat: .*error' $W/$n.lf | head -1)'"
  whole $n "$b"
}
[ "$ONLY" = measure ] || { qerr 32; qerr 64; }

# 4: the measure, 64 bits
echo "  ---   1 MB writes, one command at a time and NCQ (for the record)"
measure () {   # measure NAME EXTRA
  local n=$1
  boot $n 64 "$2" \
    "send:/mnt/p/db64.c4r w /mnt/a/m 32 1048576\\n" "expect:DB write" "sleep:2" \
    "send:busybox-mmu hush -c 'cat /proc/diskstats; echo == mea\${z}sured'\\n" "expect:== measured" \
    "sleep:1" "send:shutdown\\n" "sleep:10" || return
  steps_ok $n "4 ($n)"; nofault $n "4 ($n)"
}
B=${NCQ_BOOTS:-3}
for r in $(seq 1 $B); do measure single$r ""; measure ncq$r "--blk-ncq 8"; done
# KB/s of each boot, the median and the spread (for the record: in QEMU the disk
# ends a command before the next comes, so NCQ has little to overlap; the number
# that matters is VirtualBox's SATA with its host I/O cache off)
for m in single ncq; do
  v=""; for r in $(seq 1 $B); do
    k=$(grep -aE '^DB write:' $W/$m$r.lf | sed -E 's/.* ([0-9]+) KB\/s.*/\1/' | tail -1)
    v="$v ${k:-0}"; echo "  ---   $m$r: SATA KB/s: ${k:-?} ; $(ncqline $W/$m$r.lf)"
  done
  set -- $(echo $v | tr ' ' '\n' | sort -n)
  med=$(echo $v | tr ' ' '\n' | sort -n | sed -n "$(( (B + 1) / 2 ))p")
  echo "  ---   $m: median ${med} KB/s, spread $1-${!#} ($B boots)"
done
set -- $(ncqline $W/single1.lf); [ "${3:-x}" -le 1 ] 2>/dev/null && ok "4: one in flight at a time by default ($*)" || bad "4: the default: '$*'"
rm -f $W/*.img

[ $fail = 0 ] && { rm -rf $W; echo "test-c4pc-ncq: passed"; } || echo "test-c4pc-ncq: FAILED (logs in $W)"
exit $fail
