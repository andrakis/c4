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
#   link   a file with two names on the disk at the boot (m and n, so two
#          vnodes): a writer puts 1 MB + 64 KB over it by n and keeps n
#          open. The first 1 MB is RAM's until the write past it (E2_SPILL)
#          puts it on the disk; the 64 KB after are held back. A read of
#          m's end by m, at once, gets the new bytes, not the disk's old
#          ones (the runs are the inode's, not the vnode's). No cut.
#   hole   4 KB written into a hole of a disk's file and held back, the
#          file still open: SYS_FHOLE says the block is there, not a
#          hole, and SYS_FALLOC of it and the next finds both (wbhole,
#          built here at both words; plan-2gb A5's calls). No cut.
#   full   the disk filled by a file written 64 KB at a time (held back
#          while there is room), then 4 KB into the hole of /s, inside its
#          size: the write needs blocks the disk has not got, so write()
#          says no (-1: libc's ENOSPC), where it was held and its bytes
#          dropped at the write-out; and no held write fails later. No cut.
#
# For idle and close the copy is read back from the disk image (debugfs)
# and its crc32 is the original's. Run by test-c4pc.sh, or alone (make test-c4ix-writebehind).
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
# the hole case's probe, at both words (as test-c4ix-e2bound builds lfsprobe)
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/wbhole.c $W/h32.c4o > /dev/null &&
  ./c4rlink32 $W/h32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/h32.c4r > /dev/null ||
  { echo "  FAIL  wbhole did not build at 32 bits"; exit 1; }
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/wbhole.c $W/h64.c4o > /dev/null &&
  ./c4rlink $W/h64.c4o -l libc4ix.c4s -o $W/src/h64.c4r > /dev/null ||
  { echo "  FAIL  wbhole did not build at 64 bits"; exit 1; }
chmod 755 $W/src/h32.c4r $W/src/h64.c4r
# a 4 MB file of holes only (mke2fs -d keeps them)
truncate -s 4194304 $W/src/s
echo "  ---   held-back writes on the disk after a power cut (5 s, a close)"
seq -f "line %.0f of what busybox writes 4 KB at a time" 1 100000 | head -c 4194304 > $W/src/f
# the writer that keeps its file open: its stdout, which hush holds and sleep inherits
# (hush forks: both hosts run with the MMU)
printf '%s\n' "busybox-mmu cat /mnt/a/f" "busybox-mmu sleep 600" > $W/src/keep.sh
# m, its second name n made on the disk image, and what the writer puts over
# it by n: each 1 MB + 64 KB, its last 32 bytes a line of its own
MEND=$(printf '%-31.31s' "the end of m, as the disk had it"); OEND=$(printf '%-31.31s' "the end of o, which n wrote")
{ seq -f "linked %.0f, the file m and n name" 1 40000 | head -c 1114080; printf '%s\n' "$MEND"; } > $W/src/m
{ seq -f "other %.0f, put over it by its name n" 1 40000 | head -c 1114080; printf '%s\n' "$OEND"; } > $W/src/o
printf '%s\n' "busybox-mmu cat /mnt/a/o" "busybox-mmu tail -c 32 /mnt/a/m > /tmp/h" "busybox-mmu sleep 600" > $W/src/keepn.sh
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
WANT=$(crc $W/src/f)

cut () {   # cut BITS CASE: the session, the power cut, the file read back
  local bits=$1 c=$2 b="($1-bit, $2)" o=$W/$1-$2.txt pid i name mark
  rm -f $W/disk.img $W/in
  mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 32M || { bad "$b mke2fs"; return; }
  debugfs -w -R "ln /m /n" $W/disk.img > /dev/null 2>&1 && debugfs -w -R "sif /m links_count 2" $W/disk.img > /dev/null 2>&1 ||
    { bad "$b debugfs: the link"; return; }
  mkfifo $W/in
  if [ $bits = 32 ]; then
    ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in > $o 2>&1 &
  else
    ./c4pc-host64w --mmu -m 64 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in > $o 2>&1 &
  fi
  pid=$!
  exec 3> $W/in
  if [ $c = full ]; then
    name= mark="== fulled"
    printf '%s\n' "mount hd0 /mnt/a" "/mnt/a/h$bits.c4r fill /mnt/a/full" "/mnt/a/h$bits.c4r /mnt/a/s 512 w" "sync" "echo == fulled" >&3
  elif [ $c = hole ]; then
    name= mark="== holed"
    printf '%s\n' "mount hd0 /mnt/a" "/mnt/a/h$bits.c4r /mnt/a/s 512" "echo == holed" >&3
  elif [ $c = link ]; then
    name= mark="== linked"
    printf '%s\n' "mount hd0 /mnt/a" "busybox-mmu hush /mnt/a/keepn.sh > /mnt/a/n &" \
      "busybox-mmu hush -c 'until test -s /tmp/h; do busybox-mmu sleep 1; done'" "cat /tmp/h" "echo == linked" >&3
  elif [ $c = idle ]; then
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
  if [ $c = full ]; then
    local fb=$(sed -n "1,/^$mark\$/p" $o | tr -d '\r' | grep -aE '^(filled|fill end|write|close) ' | tr '\n' '|')
    if grep -aq "delayed write failed" $o; then bad "$b a held write was dropped: '$(grep -a "delayed write failed" $o | head -1)'"
    else case "$fb" in
      filled\ [1-9]*\|fill\ end\ -1\|close\ 0\|write\ -1\|close\ 0\|) ok "$b a full disk: the write into a hole says no, nothing held is dropped ($fb)" ;;
      *) bad "$b wbhole on a full disk gave '$fb' (want filled N|fill end -1|close 0|write -1|close 0|)" ;;
    esac; fi
    rm -f $W/disk.img; return
  fi
  if [ $c = hole ]; then
    local hb=$(sed -n "1,/^$mark\$/p" $o | tr -d '\r' | grep -aE '^(before|after|falloc) ' | tr '\n' '|')
    case "$hb" in
      before\ 0\|*) bad "$b block 512 of /s was no hole at the boot ('$hb'): mke2fs filled it" ;;
      before\ [0-9]*\|after\ 0\|falloc\ 2\|) ok "$b held-back bytes in a hole: SYS_FHOLE finds the block, SYS_FALLOC both ($hb)" ;;
      *) bad "$b wbhole gave '$hb' (want before N|after 0|falloc 2|)" ;;
    esac
    rm -f $W/disk.img; return
  fi
  if [ $c = link ]; then
    local lk=$(sed -n "1,/^$mark\$/p" $o | grep -aoF -e "$MEND" -e "$OEND" | tr '\n' '|')
    [ "$lk" = "$OEND|" ] && ok "$b m read while n's writer holds its bytes back: the new ones" ||
      bad "$b m read by its other name gave '$lk' (want '$OEND|')"
    rm -f $W/disk.img; return
  fi
  rm -f $W/$name
  debugfs -R "dump /$name $W/$name" $W/disk.img > /dev/null 2>&1
  [ -f $W/$name ] && [ "$(crc $W/$name)" = "$WANT" ] && ok "$b /$name whole on the disk after the cut ($WANT)" ||
    bad "$b /$name after the cut: $( [ -f $W/$name ] && crc $W/$name || echo none), want $WANT"
  rm -f $W/disk.img $W/$name
}
for c in idle close link hole full; do
  if [ -f $IMAGES/c4ix32.c4r ]; then cut 32 $c; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
  if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then cut 64 $c; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
done
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.txt)"; exit 1; }
rm -rf $W
exit 0
