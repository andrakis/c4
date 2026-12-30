#!/bin/bash
# test-c4ix-diskspeed.sh -- how many disk commands C4IX's tools take to
# copy and read a 16 MB file on an ext2 disk (plan-fastdisk D1, D3, D4), at 32 and 64 bits
# in c4pc-host with this tree's images.
#
# Each read() or write() of a disk's file is disk commands of its own: a
# write past the file's first MB about five (the data, then its inode,
# bitmap, group descriptor and indirect block). cat read and wrote 256
# bytes a call, so its 16 MB copy was 257,000 commands, and wc's 128-byte
# reads were one a call. busybox's cat reads 4 KB a call, one command each
# until the read-ahead (D3) read 128 KB at once and served the next 31 from
# it; a file rewritten after a read is read anew, not from the window, and
# so is one rewritten by another of its names (a hard link the disk had
# at the boot).
# Its 4 KB writes were five commands each (19,000 for 16 MB) until they
# were held back (D4) in runs of 128 KB, the metadata written at the close.
#
# Two names, one file: three files have two names on the disk before the
# boot (debugfs ln), m and n in one directory and two pairs across two
# directories. src/c4pc/tests/diskspeed-links.hush (busybox's hush, in C4IX)
# grows, cuts short and rewrites (past E2_SPILL) each file by one name,
# with and without its writer still open, and reads it by the other: by a
# descriptor opened before, and by a new open. It unlinks one name while
# the other is open, and one while it is itself open with its other name
# in a directory not yet looked in. Each name read what its own vnode
# held, until C4IX made one vnode an inode (2026-12-25): the other's size
# stayed as it was, and a writer's bytes in RAM were the other's disk's
# old ones. stat's link counts are the disk's, the disk is e2fsck clean
# after, and what it has of each file is the last write's.
# The counts are /proc/diskstats's, the same on every machine and every run, so a limit on them is a fair test where a
# time would not be. Each copy is checked by its crc32 against the host's,
# and the disks by e2fsck afterwards. 32 and 64 bits; run by test-c4pc.sh,
# or alone (make test-c4ix-diskspeed).
#
# DS_IMAGES, DS_D64: other images than this tree's; DS_W: the work folder;
# DS_SECS: how long a run may take (600 s); DS_ONLY=links: only the two-names case;
# DS_LINKS: its hush script, another than this tree's.
set -u
IMAGES=${DS_IMAGES:-src/c4bb/images}
D64=${DS_D64:-.c4pc/disk64}
W=${DS_W:-.c4pc/diskspeed}
T=${DS_SECS:-600}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v e2fsck > /dev/null; then
  echo "  skip  disk commands of cat, cp, wc and mv (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src $W/src2
echo "  ---   disk commands of cat, cp, wc and mv on a 16 MB file"
# 16 MB of numbered lines
seq -f "line %.0f of a file the disk tools copy" 1 500000 | head -c 16777216 > $W/src/f
# another, as big, that a copy puts over one already read (the read-ahead's windows)
seq -f "other %.0f, not the first file" 1 600000 | head -c 16777216 > $W/src/e
FHEAD=$(head -c 20 $W/src/f); EHEAD=$(head -c 20 $W/src/e)   # each inside its first line
# a 512 KB file that will have a second name (n), and another of its size
seq -f "linked %.0f, the file m and n name" 1 20000 | head -c 524288 > $W/src/m
seq -f "other %.0f, put over it by its name n" 1 20000 | head -c 524288 > $W/src/o
MHEAD=$(head -c 20 $W/src/m); OHEAD=$(head -c 20 $W/src/o)
SIZE=$(stat -c %s $W/src/f)
LINES=$(wc -l < $W/src/f)
CRC=$(python3 -c 'import zlib,sys; print("%08x" % zlib.crc32(open(sys.argv[1],"rb").read()))' $W/src/f)
# each step between two "== NAME" lines, each followed by the disks' counts
printf '%s\n' "mkdir /mnt/b" "mount hd0 /mnt/a" "mount hd1 /mnt/b" \
  "busybox-mmu head -c 20 /mnt/a/m" "echo" "cp /mnt/a/o /mnt/a/n" "busybox-mmu head -c 20 /mnt/a/m" "echo" "echo == link" \
  "echo == start" "cat /proc/diskstats" \
  "cat /mnt/a/f > /mnt/a/g" "echo == cat" "cat /proc/diskstats" \
  "cp /mnt/a/f /mnt/a/h" "echo == cp" "cat /proc/diskstats" \
  "wc < /mnt/a/f" "echo == wc" "cat /proc/diskstats" \
  "mv /mnt/a/h /mnt/b/h" "echo == mv" "cat /proc/diskstats" \
  "crc32 /mnt/a/g /mnt/b/h" "echo == crc" "cat /proc/diskstats" \
  "busybox-mmu cat /mnt/a/f > /dev/null" "echo == bbcat" "cat /proc/diskstats" \
  "busybox-mmu cat /mnt/a/f > /mnt/a/k" "echo == bbcp" "cat /proc/diskstats" "crc32 /mnt/a/k" \
  "busybox-mmu head -c 20 /mnt/a/g" "echo" "cp /mnt/a/e /mnt/a/g" "busybox-mmu head -c 20 /mnt/a/g" "echo" "echo == coh" \
  "umount /mnt/a" "umount /mnt/b" "echo == end" "exit" > $W/in.txt
run () {   # run BITS
  local bits=$1 o=$W/run$1.txt b="($1-bit)" prev now d f
  mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 128M || { bad "$b mke2fs"; return; }
  # m's second name, n: on the disk before the boot
  debugfs -w -R "ln /m /n" $W/disk.img > /dev/null 2>&1 && debugfs -w -R "sif /m links_count 2" $W/disk.img > /dev/null 2>&1 ||
    { bad "$b debugfs: the link"; return; }
  mke2fs -q -t ext2 -b 4096 -d $W/src2 $W/disk2.img 32M || { bad "$b mke2fs"; return; }
  if [ $bits = 32 ]; then
    timeout $T ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img --disk $W/disk2.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout $T ./c4pc-host64w -m 64 -d $D64 --disk $W/disk.img --disk $W/disk2.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  if ! grep -qx "== end" $o; then bad "$b the session did not come to its end in $T s"; tail -5 $o; return; fi
  # the commands (reads + writes, both disks) by the step named, from the
  # diskstats lines after its "== NAME"
  cmds () { sed -n "/^== $1\$/,/^== /p" $o | awk '/^hd[0-9] [0-9]+ [0-9]+ [0-9]+ [0-9]+$/ { n += $2 + $4 } END { print n + 0 }'; }
  # no counts at all is /proc/diskstats not read, not a fast tool
  if ! sed -n "/^== start\$/,/^== /p" $o | grep -Eq '^hd0 [0-9]+ [0-9]+ [0-9]+ [0-9]+$'; then
    bad "$b /proc/diskstats gave no counts for hd0"; return
  fi
  prev=$(cmds start)
  step () {   # step NAME LIMIT WAS: its commands at most LIMIT (WAS before D1)
    now=$(cmds $1); d=$(( now - prev )); prev=$now
    [ $d -le $2 ] && ok "$b $1: $d disk commands for 16 MB (at most $2; $3 before)" ||
      bad "$b $1: $d disk commands for 16 MB, more than $2 ($3 before)"
  }
  # limits: 1 MB a call is 8 commands' reads and about 13 writes (eight
  # 128 KB steps, one commit); 128 KB a read, one command or two
  step cat 600 "257,000"
  step cp 600 "about 2,400"
  step wc 300 "131,000"
  step mv 600 "about 12,000"
  prev=$(cmds crc)   # after crc32, which reads too
  step bbcat 300 "4,096"
  step bbcp 400 "about 23,000"
  grep -qx "$CRC $SIZE /mnt/a/k" $o && ok "$b /mnt/a/k (busybox's copy): its crc32 and size the original's" ||
    { bad "$b /mnt/a/k: not the original (want $CRC $SIZE)"; grep " /mnt/a/k\$" $o; }
  local coh=$(sed -n '/^== crc$/,/^== coh$/p' $o | grep -aoF -e "$FHEAD" -e "$EHEAD" | tr '\n' '|')
  [ "$coh" = "$FHEAD|$EHEAD|" ] && ok "$b a file copied over after a read: read anew, not from the read-ahead" ||
    bad "$b after cp over /mnt/a/g, head gave '$coh' (want '$FHEAD|$EHEAD|')"
  local lk=$(sed -n '1,/^== link$/p' $o | grep -aoF -e "$MHEAD" -e "$OHEAD" | tr '\n' '|')
  [ "$lk" = "$MHEAD|$OHEAD|" ] && ok "$b a file rewritten by its other name: read anew by this one" ||
    bad "$b m after cp over its other name n, head gave '$lk' (want '$MHEAD|$OHEAD|')"
  for f in /mnt/a/g /mnt/b/h; do
    grep -qx "$CRC $SIZE $f" $o && ok "$b $f: its crc32 and size the original's" ||
      { bad "$b $f: not the original (want $CRC $SIZE)"; grep " $f\$" $o; }
  done
  grep -qx "$SIZE bytes $LINES lines" $o && ok "$b wc: $SIZE bytes $LINES lines" ||
    { bad "$b wc: want $SIZE bytes $LINES lines"; grep "bytes.*lines" $o; }
  for f in disk disk2; do
    e2fsck -fn $W/$f.img > $W/$f$bits.fsck 2>&1 && ok "$b $f: e2fsck clean" || { bad "$b $f: e2fsck"; tail -5 $W/$f$bits.fsck; }
  done
  rm -f $W/disk.img $W/disk2.img
}
# ---- two names, one file (see the top) ----
L=$W/lsrc
mkdir -p $L/r $L/d1 $L/d2 $L/d3 $L/d4
cp ${DS_LINKS:-src/c4pc/tests/diskspeed-links.hush} $L/lk.hush
seq -f "linked %.0f, the file m and n name" 1 20000 | head -c 524288 > $L/m
seq -f "p %.0f, named d1/p and d2/q" 1 4000 | head -c 65536 > $L/d1/p
seq -f "s %.0f, named d3/s and d4/u" 1 4000 | head -c 65536 > $L/d3/s
seq -f "added %.0f by the other name" 1 400 | head -c 4096 > $L/r/add1
seq -f "held %.0f by the other name's writer" 1 400 | head -c 4096 > $L/r/add2
cat $L/m $L/r/add1 > $L/r/g; cat $L/r/g $L/r/add2 > $L/r/g2
seq -f "cut %.0f" 1 200 | head -c 1000 > $L/r/t
seq -f "rewritten %.0f past E2_SPILL by n" 1 60000 | head -c 1572864 > $L/r/big
head -c 600000 $L/r/big > $L/r/biga; tail -c +600001 $L/r/big > $L/r/bigb
cat $L/d1/p $L/r/add1 > $L/r/pa; cat $L/d3/s $L/r/add1 > $L/r/sa
printf '%s\n' "mount hd0 /mnt/a" "busybox-mmu hush /mnt/a/lk.hush" "umount /mnt/a" "echo == end" "exit" > $W/lin.txt
printf '%s\n' "ln /m /n" "sif /m links_count 2" "ln /d1/p /d2/q" "sif /d1/p links_count 2" "ln /d3/s /d4/u" "sif /d3/s links_count 2" > $W/ln.txt
links () {   # links BITS
  local bits=$1 o=$W/links$1.txt b="($1-bit, two names)" c got want
  rm -f $W/ldisk.img
  mke2fs -q -t ext2 -b 4096 -d $L $W/ldisk.img 32M && debugfs -w -f $W/ln.txt $W/ldisk.img > /dev/null 2>&1 ||
    { bad "$b mke2fs, debugfs"; return; }
  # (hush forks: the MMU at both words)
  if [ $bits = 32 ]; then
    timeout $T ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/ldisk.img $IMAGES/c4ix32.c4r < $W/lin.txt 2>&1 | tr -d '\r' > $o
  else
    timeout $T ./c4pc-host64w --mmu -m 64 -d $D64 --disk $W/ldisk.img $D64/c4ix.c4r < $W/lin.txt 2>&1 | tr -d '\r' > $o
  fi
  if ! grep -qx "links done" $o || ! grep -qx "== end" $o; then bad "$b the session did not come to its end in $T s"; tail -5 $o; return; fi
  for c in ino grow-open grow-new held-new held-closed trunc-new trunc-open trunc-closed rw-part rw-held rw-open rw-new \
           rm-n rm-open rm-new rm-p nameless-open nameless-new rm-s nameless-closed; do
    grep -qx "ck $c ok" $o && ok "$b $c" || { bad "$b $c: $(grep "^ck $c " $o || echo 'no word')"; }
  done
  for want in "nl-start 2 2" "size-grow $(stat -c %s $L/r/g)" "size-trunc 1000" "size-rw 1572864 1572864" "nl-m 1" "nl-p 2" "nl-q 1" "nl-u 1"; do
    grep -qx "$want" $o && ok "$b stat: $want" || bad "$b stat: want '$want', got '$(grep "^${want%% *} " $o)'"
  done
  e2fsck -fn $W/ldisk.img > $W/ldisk$bits.fsck 2>&1 && ok "$b e2fsck clean" || { bad "$b e2fsck"; tail -5 $W/ldisk$bits.fsck; }
  # what the disk has of each file now
  for c in m:r/big d2/q:r/pa d4/u:r/sa; do
    rm -f $W/dumped
    debugfs -R "dump /${c%%:*} $W/dumped" $W/ldisk.img > /dev/null 2>&1
    cmp -s $W/dumped $L/${c#*:} && ok "$b the disk's /${c%%:*}: the last write's" || bad "$b the disk's /${c%%:*} is not $L/${c#*:}"
  done
  rm -f $W/ldisk.img $W/dumped
}
if [ "${DS_ONLY:-}" != links ]; then
  if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
  if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
fi
echo "  ---   one file, two names: grown, cut short, rewritten and unlinked by one, read by the other"
if [ -f $IMAGES/c4ix32.c4r ]; then links 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then links 64; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
rm -rf $L
rm -f $W/src/f $W/disk.img $W/disk2.img
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/run*.txt, $W/links*.txt)"; exit 1; }
exit 0
