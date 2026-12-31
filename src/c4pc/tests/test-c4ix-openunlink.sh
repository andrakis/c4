#!/bin/bash
# test-c4ix-openunlink.sh -- a file open with no name (docs/c4ix-ext2.md,
# "A file open with no name"; plan-perl P5): its last name unlinked, or a
# rename made over it, while it is open. On a disk mke2fs makes, mounted
# in C4IX, and in the RAM; at 32 bits (c4pc-host, this tree's images) and
# at 64 (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-openunlink).
#
# 1. A 2 MB file opened (exec 3<), removed: its name gone, its blocks
#    still used (df), all of it read through the descriptor (wc -c), and
#    its space free at the close. A file opened, a new one renamed over
#    it (mv): the old bytes through the descriptor, the new by the name.
#    A file written after its name went. The same two in the RAM (/tmp).
#    The disk mounted again: e2fsck finds nothing wrong, and no orphans.
# 2. A machine stopped with a removed file open (the session killed after
#    sync): the disk has it on its list of orphans (dumpe2fs).
# 3. That disk mounted (not clean: the check frees it), with another whose
#    orphan list debugfs made (clean: the list freed): both disks' space
#    back, their lists empty, and e2fsck finding nothing wrong.
#
# The kernel and tools are this tree's (OPENUNLINK_IMAGES, default
# src/c4bb/images; .c4pc/disk64 at 64 bits), not test-c4pc's IMAGES.
set -u
IMAGES=${OPENUNLINK_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/openunlink
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null || ! command -v dumpe2fs > /dev/null; then
  echo "  skip  openunlink (no e2fsprogs)"
  exit 0
fi
# the line after the marker "== TAG" in OUT, the shell's prompts passed over
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }
# df's Used (KB) for /mnt/a, from the first such line after "== TAG"
dfused () { awk -v t="== $2" 'p && / \/mnt\/a$/ { print $(NF-3); exit } $0 == t { p = 1 }' "$1"; }
num () { echo "$1" | grep -o '[0-9][0-9]*' | head -1; }
free_blocks () { dumpe2fs -h "$1" 2> /dev/null | sed -n 's/^Free blocks: *//p'; }
first_orphan () { dumpe2fs -h "$1" 2> /dev/null | sed -n 's/^First orphan inode: *//p'; }

host () {   # host BITS IN OUT DISK...: a C4IX session
  local bits=$1 in=$2 out=$3; shift 3
  local d=()
  for i in "$@"; do d+=(--disk "$i"); done
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk "${d[@]}" $IMAGES/c4ix32.c4r < $in > $out 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 "${d[@]}" $D64/c4ix.c4r < $in > $out 2>&1
  fi
}

run () {   # run BITS: the sessions, then the checks
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img img2=$W/crash$1.img img3=$W/list$1.img
  local b="($bits-bit)" s=$W/src$bits u0 u1 u2 n f0 f3 ino pid k
  rm -rf $s && mkdir -p $s
  head -c 2097152 /dev/urandom > $s/big.bin
  echo "old text" > $s/old.txt
  mke2fs -q -t ext2 -b 1024 -d $s $img 8M
  # 1: removed and renamed over while open, on the disk and in the RAM
  printf '%s\n' 'mount hd0 /mnt/a' 'cd /mnt/a' \
    'echo == df0' 'df' 'exec 3< big.bin' 'rm big.bin' 'echo == df1' 'df' \
    'echo == read' 'wc -c <&3' 'exec 3>&-' 'echo == df2' 'df' \
    'exec 4< old.txt' 'echo new text > new.txt' 'mv new.txt old.txt' \
    'echo == renopen' 'cat <&4' 'exec 4>&-' 'echo == rennew' 'cat old.txt' \
    'exec 5> out.bin' 'rm out.bin' 'echo written >&5' 'exec 5>&-' 'echo == wrote' 'echo alive' \
    'echo ram text > /tmp/r.txt' 'exec 6< /tmp/r.txt' 'rm /tmp/r.txt' 'echo == ram' 'cat <&6' 'exec 6>&-' \
    'echo ram old > /tmp/ro.txt' 'echo ram new > /tmp/rn.txt' 'exec 7< /tmp/ro.txt' 'mv /tmp/rn.txt /tmp/ro.txt' \
    'echo == ramren' 'cat <&7' 'exec 7>&-' 'echo == ramrenname' 'cat /tmp/ro.txt' \
    'cd /' 'umount /mnt/a' 'exit' > $W/in$bits.txt
  host $bits $W/in$bits.txt $o $img
  u0=$(dfused $o df0); u1=$(dfused $o df1); u2=$(dfused $o df2)
  n=$(num "$(after $o read)")
  [ -n "$u0" ] && [ -n "$u1" ] && [ "$u1" -ge $((u0 - 64)) ] && ok "$b a removed file open: its blocks still used (df $u0 -> $u1 KB)" || bad "$b df while the removed file is open: $u0 -> $u1"
  [ "$n" = 2097152 ] && ok "$b ... all of it read through the descriptor ($n bytes)" || bad "$b reading the removed file: $(after $o read)"
  [ -n "$u2" ] && [ -n "$u0" ] && [ "$u2" -le $((u0 - 1900)) ] && ok "$b ... and its space free at the close (df $u2 KB)" || bad "$b space after the close: $u0 -> $u2"
  [ "$(after $o renopen)" = "old text" ] && [ "$(after $o rennew)" = "new text" ] && ok "$b mv over an open file: the old bytes through the descriptor, the new by the name" || bad "$b mv over an open file: $(after $o renopen) / $(after $o rennew)"
  [ "$(after $o wrote)" = alive ] && ok "$b a file written after its name went" || bad "$b writing a removed file"
  [ "$(after $o ram)" = "ram text" ] && ok "$b in the RAM: a removed file read through its descriptor" || bad "$b a removed file in the RAM: $(after $o ram)"
  [ "$(after $o ramren)" = "ram old" ] && [ "$(after $o ramrenname)" = "ram new" ] && ok "$b in the RAM: mv over an open file" || bad "$b mv over an open file in the RAM"
  ! debugfs -R "stat /big.bin" $img 2> /dev/null | grep -q Inode && ! debugfs -R "stat /out.bin" $img 2> /dev/null | grep -q Inode &&
    [ "$(debugfs -R 'cat /old.txt' $img 2> /dev/null)" = "new text" ] && ok "$b the disk's entries: the removed gone, the renamed in place" || bad "$b the disk's entries"
  [ -z "$(first_orphan $img)" ] && ok "$b no orphans left on the disk" || bad "$b orphans left: $(first_orphan $img)"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }

  # 2: stopped with a removed file open
  rm -rf $s && mkdir -p $s
  head -c 2097152 /dev/urandom > $s/big2.bin
  mke2fs -q -t ext2 -b 1024 -d $s $img2 8M
  f0=$(free_blocks $img2)
  printf '%s\n' 'mount hd0 /mnt/a' 'exec 3< /mnt/a/big2.bin' 'rm /mnt/a/big2.bin' 'sync' \
    'echo == crashnow' > $W/crash$bits.in
  # the host itself in the background (no timeout between), its input a
  # FIFO held open so that the session never sees its end and exits;
  # stopped at once, as a machine is, once the marker is out (300 s at most)
  rm -f $W/crash.fifo && mkfifo $W/crash.fifo
  if [ $bits = 32 ]; then
    ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img2 $IMAGES/c4ix32.c4r < $W/crash.fifo > $W/crash$bits.txt 2>&1 &
  else
    ./c4pc-host64w -m 64 -d $D64 --disk $img2 $D64/c4ix.c4r < $W/crash.fifo > $W/crash$bits.txt 2>&1 &
  fi
  pid=$!
  exec 9> $W/crash.fifo
  cat $W/crash$bits.in >&9
  k=0
  while [ $k -lt 300 ] && kill -0 $pid 2> /dev/null && ! grep -qx '== crashnow' $W/crash$bits.txt 2> /dev/null; do sleep 1; k=$((k + 1)); done
  sleep 2
  kill -KILL $pid 2> /dev/null; wait $pid 2> /dev/null
  exec 9>&-
  rm -f $W/crash.fifo
  [ -n "$(first_orphan $img2)" ] && ok "$b stopped with it open: the removed file on the disk's orphan list (inode $(first_orphan $img2))" || bad "$b no orphan on the disk after the stop ($(grep -c 'crashnow' $W/crash$bits.txt) markers)"

  # 3: the stopped disk mounted (checked), and one with a list debugfs made (clean)
  rm -rf $s && mkdir -p $s
  head -c 1048576 /dev/urandom > $s/victim.bin
  echo keep > $s/keep.txt
  mke2fs -q -t ext2 -b 1024 -d $s $img3 8M
  ino=$(debugfs -R "ls -l /" $img3 2> /dev/null | awk '/victim\.bin/ { print $1; exit }')
  debugfs -w -R "unlink /victim.bin" $img3 > /dev/null 2>&1
  debugfs -w -R "sif <$ino> links_count 0" $img3 > /dev/null 2>&1
  debugfs -w -R "ssv last_orphan $ino" $img3 > /dev/null 2>&1
  f3=$(free_blocks $img3)
  printf '%s\n' 'mount hd0 /mnt/a' 'mount hd1 /mnt/b' 'echo == keep' 'cat /mnt/b/keep.txt' \
    'umount /mnt/a' 'umount /mnt/b' 'exit' > $W/mount$bits.in
  host $bits $W/mount$bits.in $W/mount$bits.txt $img2 $img3
  [ "$(after $W/mount$bits.txt keep)" = keep ] && ok "$b both disks mounted after" || bad "$b mounting the disks after: $(after $W/mount$bits.txt keep)"
  [ -z "$(first_orphan $img2)" ] && [ "$(free_blocks $img2)" -ge $((f0 + 2000)) ] && ok "$b the stopped disk checked: its orphan freed (free blocks $f0 -> $(free_blocks $img2))" || bad "$b the stopped disk: orphan $(first_orphan $img2), free blocks $f0 -> $(free_blocks $img2)"
  e2fsck -fn $img2 > $W/fsck2-$bits.txt 2>&1 && ok "$b ... e2fsck finds nothing wrong" || { bad "$b e2fsck of the stopped disk"; tail -8 $W/fsck2-$bits.txt; }
  [ -n "$ino" ] && [ -z "$(first_orphan $img3)" ] && [ "$(free_blocks $img3)" -ge $((f3 + 1000)) ] && ok "$b a clean disk's orphan list freed at its mount (free blocks $f3 -> $(free_blocks $img3))" || bad "$b the orphan list (inode $ino): orphan $(first_orphan $img3), free blocks $f3 -> $(free_blocks $img3)"
  e2fsck -fn $img3 > $W/fsck3-$bits.txt 2>&1 && ok "$b ... e2fsck finds nothing wrong" || { bad "$b e2fsck of the listed disk"; tail -8 $W/fsck3-$bits.txt; }
}

rm -rf $W && mkdir -p $W
echo "  ---   files open with no name: unlink and rename over them, on a disk and in the RAM"
if [ -f $IMAGES/c4ix32.c4r ] && [ -x ./c4pc-host ]; then run 32; else echo "  skip  32-bit (no c4pc-host or $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64/c4ix.c4r)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt, $W/crash*.txt, $W/mount*.txt)"; exit 1; }
exit 0
