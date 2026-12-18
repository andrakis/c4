#!/bin/bash
# test-c4ix-diskload.sh -- a disk's files, written by several programs at
# once on several processors in a machine short of memory, are what was
# written (make test-c4ix-diskload). What three fixes
# of December 2026 were about, together, as none of their own tests has them:
#   - a disk command taking the sector, count or address of another CPU's
#     (par.c, 1f10c1a6; test-par-posted looks at the registers alone)
#   - a file made since the boot losing its length when the cache drops it
#     (vfs.c, f9a27aa2; test-c4ix-dropped has one processor)
#   - a file that could not be read in taken as empty, and written back so
# Files are copied six at a time, joined, and added to, while the disk is
# read past what memory holds, so that every file is dropped and read again
# meanwhile; then debugfs says what is on the disk, and e2fsck that it is
# sound. Four processors, each a thread, at 32 bits (in 48 MB: in 32 the boot's
# own unpack pages in and out without end, 2026-12-18) and at 64, and one.
#
# LOAD_K32, LOAD_K64: another kernel than the images'; LOAD_ROUNDS=N (1).
# Six files at once and a reader: C4IX's sh keeps eight jobs at most.
set -u
IMAGES=${LOAD_IMAGES:-src/c4bb/images}
D64=${LOAD_D64:-.c4pc/disk64}
W=${LOAD_W:-.c4pc/diskload}
R=${LOAD_ROUNDS:-1}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  [ "${C4_NO_SKIP:-0}" = 1 ] && { bad "a disk written by many at once (no e2fsprogs)"; exit 1; }
  echo "  skip  a disk written by many at once (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src/in $W/src/fill
echo "  ---   a disk written by many at once, in little memory"
# six files, each its own bytes, a line numbered so that a sector out of its place shows
for f in 0 1 2 3 4 5; do seq -f "file $f line %.0f of its own" 1 $((9000 + f * 2500)) > $W/src/in/$f; done
for i in 0 1 2 3; do mkdir $W/src/fill/$i; for j in $(seq 0 11); do seq -f "fill $i $j %.0f" 1 40000 | head -c 400000 > $W/src/fill/$i/$j; done; done
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 64M || { bad "mke2fs"; exit 1; }
rm -rf $W/src/fill
{
  echo 'mount hd0 /mnt/a'; echo 'cd /mnt/a'
  for r in $(seq 1 $R); do
    echo "mkdir r$r"; echo "cd r$r"; echo 'mkdir one two'
    for f in 0 1 2 3 4 5; do echo "cp ../in/$f one/$f &"; done
    echo 'cat ../fill/0/* ../fill/1/* > /dev/null &'; echo wait
    # every copy copied from the copy, joined, and added to, while the cache is filled again
    for f in 0 1 2 3 4 5; do echo "cat one/$f > two/$f &"; done
    echo 'cat ../fill/2/* ../fill/3/* > /dev/null &'; echo wait
    echo 'cat one/0 one/1 one/2 one/3 one/4 one/5 > all &'; echo 'cat ../fill/0/* > /dev/null &'; echo wait
    for f in 0 1 2; do echo "cat two/$((f + 3)) >> two/$f &"; done
    echo 'cat ../fill/1/* ../fill/2/* > /dev/null &'; echo wait
    echo 'cd ..'
  done
  echo 'cat /proc/meminfo'; echo 'cd /'; echo 'umount /mnt/a'; echo 'echo == end'; echo exit
} > $W/in.txt
run () {   # run NAME PROGRAM...: the session on a copy of the disk, and what it left there
  local n="$1" img="$W/disk-${1%% *}-$(echo "$1" | tr -dc 0-9).img" bad_= r f; shift
  cp --sparse=always $W/disk.img "$img"
  timeout 900 "$@" --disk $img $K < $W/in.txt 2>&1 | tr -d '\r' > "$W/$n.txt"
  grep -qx "== end" "$W/$n.txt" || { bad "$n: the session did not come to its end"; tail -3 "$W/$n.txt"; return; }
  cmpf () { debugfs -R "cat /$1" $img 2> /dev/null | cmp -s - "$2" || bad_="$bad_ $1"; }
  for r in $(seq 1 $R); do
    for f in 0 1 2 3 4 5; do cmpf r$r/one/$f $W/src/in/$f; done
    for f in 3 4 5; do cmpf r$r/two/$f $W/src/in/$f; done
    for f in 0 1 2; do cat $W/src/in/$f $W/src/in/$((f + 3)) > $W/want; cmpf r$r/two/$f $W/want; done
    cat $W/src/in/? > $W/want; cmpf r$r/all $W/want
  done
  for f in 0 1 2 3 4 5; do cmpf in/$f $W/src/in/$f; done
  [ -z "$bad_" ] && ok "$n: $((R * 13 + 6)) files written, each what it should be" || bad "$n: not what was written:$bad_"
  e2fsck -fn $img > "$W/$n.fsck" 2>&1 && ok "$n: e2fsck finds nothing wrong" || { bad "$n: e2fsck"; tail -4 "$W/$n.fsck"; }
  [ -z "$bad_" ] && rm -f $img
}
K=${LOAD_K32:-$IMAGES/c4ix32.c4r}
run "32 bits, 4 processors, 48 MB" ./c4pc-host --mmu -m 48 --cpus 4 --parallel -d $IMAGES/disk
run "32 bits, 1 processor, 32 MB" ./c4pc-host --mmu -m 32 -d $IMAGES/disk
K=${LOAD_K64:-$D64/c4ix.c4r}
if [ -x ./c4pc-host64w ] && [ -f $K ]; then run "64 bits, 4 processors, 64 MB" ./c4pc-host64w --mmu -m 64 --cpus 4 --parallel -d $D64
else bad "64 bits: no c4pc-host64w or $K"; fi
rm -f $W/disk.img $W/want
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.txt)"; exit 1; }
exit 0
