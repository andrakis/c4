#!/bin/bash
# test-c4ix-mmapswap.sh -- maps of files bigger than the memory, under the
# MMU (plan-mmap.md M4; docs/c4ix-mmu.md, "mmap"). Run by test-c4pc.sh, or
# alone (make test-c4ix-mmapswap).
#
# A disk (mke2fs -d) with a file bigger than the machine's memory, and one
# half its size, mounted, and mmaptest's big modes on them
# (src/c4ix/libc/tests/mmaptest.c), each a line:
#   bigpriv     the big file mapped private, read through twice: as read()
#               has it (its pages out to swap and back, as a task's are)
#   bigshared   ... mapped shared: its object's pages out and back too
#   bigreaders  two processes reading one shared map of it while a third
#               fills memory
#   bigwrite    the half-size file mapped shared and written whole, msync,
#               and read() has it
#   bigviews    stores through one process's view of it, its pages put out
#               while memory fills, msync from another process's view, and
#               the file has the stores
# Then e2fsck finds nothing wrong with the disk. At 32 bits on a 32 MB
# machine with a 48 MB file, and at 64 on a 64 MB one with 80 MB, each on
# one processor and on two (--parallel).
#
# Then the same machines with a small swap (c4pc-host --swap), too small for
# the big file and the memory together, so that a shared map's clean pages
# must be given back and read from the file again (mmap.c mm_shed):
#   bigshared, bigreaders  as above
#   bigrace     the kernel copying the whole map to a pipe, twice, while its
#               pages go -- what a second process reads as read() has it
# and /proc/meminfo's mapdrops says pages were dropped.
#   MMAP_BITS=32   that size alone
set -u
IMAGES=${MMAP_IMAGES:-src/c4bb/images}
D64=${MMAP_DISK64:-.c4pc/disk64}
K32=${MMAP_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/mmapswap
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   maps bigger than the memory"
printf '%s\n' 'wait 4' 'mount hd0 /mnt/a' 'mmaptest bigpriv /mnt/a/big' 'mmaptest bigshared /mnt/a/big' \
  'mmaptest bigreaders /mnt/a/big' 'mmaptest bigwrite /mnt/a/wr' 'mmaptest bigviews /mnt/a/wr' 'umount /mnt/a' 'exit' > $W/in.txt
run () {   # run BITS IMG OUT ARGS...: a session
  local bits=$1 img=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 64 -c 60000000000 --mmu "$@" --disk $img -d $D64 $D64/c4ix.c4r < $W/in.txt > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 32 -c 60000000000 --mmu "$@" --disk $img -d $IMAGES/disk $K32 < $W/in.txt > $out 2>&1; fi
}
if ! command -v mke2fs > /dev/null || ! command -v e2fsck > /dev/null; then bad "no e2fsprogs"; exit 1; fi
for bits in ${MMAP_BITS:-32 64}; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-mmaptest.c4r; mb=48; mem=32; else p=$D64/c4ix-mmaptest.c4r; mb=80; mem=64; fi
  if [ ! -f $p ]; then bad "$bits bits: no $p"; continue; fi
  half=$((mb / 2))
  want="bigmap: a private map of $mb MB: as read() has it, twice: yes
bigmap: a shared map of $mb MB: as read() has it, twice: yes
bigmap: two readers of a shared map of $mb MB while memory fills: exit 0, exit 0
bigmap: a shared map of $half MB written whole, msync: yes, read() has it: yes
bigmap: stores through one view, out while memory fills, msync from another: exit 0, the file has them: yes"
  for cpus in 1 2; do
    c=""; [ $cpus = 2 ] && c="--cpus 2 --parallel"
    n="$bits bits, $mem MB, $cpus processor$([ $cpus = 2 ] && echo s)"
    rm -rf $W/src && mkdir -p $W/src
    head -c $((mb * 1048576)) /dev/urandom > $W/src/big
    head -c $((half * 1048576)) /dev/zero > $W/src/wr
    chmod 666 $W/src/big $W/src/wr
    img=$W/disk$bits-$cpus.img
    mke2fs -q -t ext2 -b 4096 -E root_owner=0:0 -d $W/src $img $((mb + half + 16))M
    rm -rf $W/src
    s=$(date +%s)
    run $bits $img $W/s$bits-$cpus.out $c
    got=$(tr -d '\r' < $W/s$bits-$cpus.out | grep -a '^bigmap: ')
    t=$(( $(date +%s) - s ))
    if [ "$got" = "$want" ]; then ok "$n: private, shared, two readers, written, a view's stores out and synced from another ($t s)"
    else bad "$n ($t s)"; diff <(echo "$got") <(echo "$want") | head -12; tr -d '\r' < $W/s$bits-$cpus.out | grep -a -iE 'killed|panic|halt|no memory' | head -5; fi
    e2fsck -fn $img > $W/fsck$bits-$cpus.txt 2>&1 && ok "$n: e2fsck finds nothing wrong" || { bad "$n: e2fsck"; tail -5 $W/fsck$bits-$cpus.txt; }
    rm -f $img
  done
done
printf '%s\n' 'wait 4' 'mount hd0 /mnt/a' 'mmaptest bigshared /mnt/a/big' 'mmaptest bigreaders /mnt/a/big' \
  'mmaptest bigrace /mnt/a/big' 'cat /proc/meminfo' 'umount /mnt/a' 'exit' > $W/in-drop.txt
for bits in ${MMAP_BITS:-32 64}; do
  if [ $bits = 32 ]; then mb=48; mem=32; sw=16; else mb=80; mem=64; sw=24; fi
  want="bigmap: a shared map of $mb MB: as read() has it, twice: yes
bigmap: two readers of a shared map of $mb MB while memory fills: exit 0, exit 0
bigmap: write() from a shared map of $mb MB to a pipe, twice: as read() has it: yes"
  for cpus in 1 2; do
    c=""; [ $cpus = 2 ] && c="--cpus 2 --parallel"
    n="$bits bits, $mem MB, $sw MB of swap, $cpus processor$([ $cpus = 2 ] && echo s)"
    rm -rf $W/src && mkdir -p $W/src
    head -c $((mb * 1048576)) /dev/urandom > $W/src/big
    chmod 666 $W/src/big
    img=$W/drop$bits-$cpus.img
    mke2fs -q -t ext2 -b 4096 -E root_owner=0:0 -d $W/src $img $((mb + 16))M
    rm -rf $W/src
    s=$(date +%s)
    out=$W/d$bits-$cpus.out
    if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m $mem -c 60000000000 --mmu --swap $sw $c --disk $img -d $D64 $D64/c4ix.c4r < $W/in-drop.txt > $out 2>&1
    else timeout 900 ./c4pc-host -s -m $mem -c 60000000000 --mmu --swap $sw $c --disk $img -d $IMAGES/disk $K32 < $W/in-drop.txt > $out 2>&1; fi
    t=$(( $(date +%s) - s ))
    got=$(tr -d '\r' < $out | grep -a '^bigmap: ')
    drops=$(tr -d '\r' < $out | grep -a '^mapdrops ' | tail -1 | cut -d' ' -f2)
    if [ "$got" = "$want" ]; then ok "$n: shared, two readers, write() from the map while its clean pages are dropped ($t s)"
    else bad "$n ($t s)"; diff <(echo "$got") <(echo "$want") | head -12; tr -d '\r' < $out | grep -a -iE 'killed|panic|halt|no memory|nothing is at' | head -5; fi
    [ "${drops:-0}" -gt 0 ] && ok "$n: $drops clean pages dropped and read again" || bad "$n: no pages dropped (mapdrops ${drops:-none})"
    rm -f $img
  done
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
