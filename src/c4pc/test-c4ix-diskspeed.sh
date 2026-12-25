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
# at the boot, so each name its own vnode).
# Its 4 KB writes were five commands each (19,000 for 16 MB) until they
# were held back (D4) in runs of 128 KB, the metadata written at the close.
# The counts are /proc/diskstats's, the same on every machine and every run, so a limit on them is a fair test where a
# time would not be. Each copy is checked by its crc32 against the host's,
# and the disks by e2fsck afterwards. 32 and 64 bits; run by test-c4pc.sh,
# or alone (make test-c4ix-diskspeed).
#
# DS_IMAGES, DS_D64: other images than this tree's; DS_W: the work folder;
# DS_SECS: how long a run may take (600 s).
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
if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
rm -f $W/src/f $W/disk.img $W/disk2.img
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/run*.txt)"; exit 1; }
exit 0
