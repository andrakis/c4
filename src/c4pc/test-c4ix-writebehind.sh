#!/bin/bash
# test-c4ix-writebehind.sh -- the write-behind's promises (plan-fastdisk D4),
# in c4pc-host at 32 and 64 bits with this tree's images: a disk's file's
# small writes are held back, but never longer than 5 s, nor past the last
# writer's close. Each case has busybox's cat (4 KB writes) copy a 4 MB file
# on an ext2 disk, and the machine is then cut off as a power cut would,
# kill -9 of c4pc-host, with nothing unmounted or synced:
#
#   idle   the writer keeps the file open and sleeps; cut 9 s later: the
#          5 s are up, so all of it is on the disk (the idle loop's look)
#   close  the writer ends (its last close); cut at once, well inside 5 s:
#          all of it is on the disk (the close writes it, and its metadata)
#
# The copy is read back from the disk image (debugfs) and its crc32 is the
# original's. Run by test-c4pc.sh, or alone (make test-c4ix-writebehind).
#
# WB_IMAGES, WB_D64: other images than this tree's; WB_W: the work folder.
set -u
IMAGES=${WB_IMAGES:-src/c4bb/images}
D64=${WB_D64:-.c4pc/disk64}
W=${WB_W:-.c4pc/writebehind}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  the write-behind's power cuts (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
echo "  ---   held-back writes on the disk after a power cut (5 s, a close)"
seq -f "line %.0f of what busybox writes 4 KB at a time" 1 100000 | head -c 4194304 > $W/src/f
# the writer that keeps its file open: its stdout, which hush holds and sleep inherits
printf '%s\n' "busybox-mmu cat /mnt/a/f" "busybox-mmu sleep 600" > $W/src/keep.sh
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
WANT=$(crc $W/src/f)

cut () {   # cut BITS CASE: the session, the power cut, the file read back
  local bits=$1 c=$2 b="($1-bit, $2)" o=$W/$1-$2.txt pid i name mark
  rm -f $W/disk.img $W/in
  mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 32M || { bad "$b mke2fs"; return; }
  mkfifo $W/in
  if [ $bits = 32 ]; then
    ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in > $o 2>&1 &
  else
    ./c4pc-host64w -m 64 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in > $o 2>&1 &
  fi
  pid=$!
  exec 3> $W/in
  if [ $c = idle ]; then
    name=x mark="== waited"
    printf '%s\n' "mount hd0 /mnt/a" "busybox-mmu hush /mnt/a/keep.sh > /mnt/a/x &" "busybox-mmu sleep 9" "echo == waited" >&3
  else
    name=y mark="== closed"
    printf '%s\n' "mount hd0 /mnt/a" "busybox-mmu cat /mnt/a/f > /mnt/a/y" "echo == closed" >&3
  fi
  for i in $(seq 1 240); do grep -aq "^$mark" $o && break; kill -0 $pid 2> /dev/null || break; sleep 0.5; done
  kill -9 $pid 2> /dev/null; wait $pid 2> /dev/null
  exec 3>&-
  rm -f $W/in
  if ! grep -aq "^$mark" $o; then bad "$b the session never said '$mark'"; tail -5 $o; return; fi
  rm -f $W/$name
  debugfs -R "dump /$name $W/$name" $W/disk.img > /dev/null 2>&1
  [ -f $W/$name ] && [ "$(crc $W/$name)" = "$WANT" ] && ok "$b /$name whole on the disk after the cut ($WANT)" ||
    bad "$b /$name after the cut: $( [ -f $W/$name ] && crc $W/$name || echo none), want $WANT"
  rm -f $W/disk.img $W/$name
}
for c in idle close; do
  if [ -f $IMAGES/c4ix32.c4r ]; then cut 32 $c; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
  if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then cut 64 $c; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
done
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.txt)"; exit 1; }
rm -rf $W
exit 0
