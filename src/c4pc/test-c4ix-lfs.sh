#!/bin/bash
# test-c4ix-lfs.sh -- a disk's files past 2 and 4 GB (docs/c4ix-lfs.md,
# plan-2gb A2), in c4pc-host with an ext2 image of the host's: c4pc's
# 32-bit kernel (.c4pc/kernel/c4ix32.c4r, built with C4IX_LFS since A2),
# the 64-bit one (.c4pc/disk64, LFS free at that word), and libjs's 32-bit
# one (the images', without it) as the control that must refuse.
# Run by test-c4pc.sh, or alone (make test-c4ix-lfs).
#
# LFS_RUNS picks some of the three runs (k32 k64 c32); LFS_K64 and LFS_C32
# name other kernels for the 64-bit run and the control.
#
# The image: ext2 of 4 KB blocks, 6 GB and sparse (a few MB of the host's
# disk), holding a sparse file of 5 GB: START at 0, MARK3G at 3 GB, LAST at
# 5119 MB. lfsprobe (src/c4ix/tests/lfsprobe.c, built here at both words)
# reads it at those places with SYS_LSEEK64, seeks back across 2 GB and
# 4 GB, writes into its holes at 2500 MB and at 4300 MB (past what double
# indirect blocks reach at 4 KB: a triple indirect one), and past its end
# at 5200 MB; the disk mounted again, all of it read back; then the
# host's e2fsck finds the disk clean and debugfs gives the size C4IX said.
# Busybox (plan-2gb A4: libc's off_t 64 bits at either word, CONFIG_LFS)
# says the same: ls -l and stat -c %s the size, head -c and tail -c (a seek
# from the end) its first and last bytes. And a program built against
# the headers from before (oldabi.c, against 9acaecfc's: an off_t of a
# word) does not link with today's libc, C4IX's or the bare one (C4DOS's,
# the games'), rather than read struct stat's fields from the wrong
# places; built against today's it says the file's size by stat and lseek.
# First each session reads /proc/disks, which must list the disk: a /proc
# file is made when it is read from its start, a test of an open file's
# position as c4ix.h's C4OFF_* read it (at 64 bits without C4IX_WORD8 they
# read past it, and c4si found no disk to install onto).
set -u
W=.c4pc/lfs
IMAGES=${LFS_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
K32=.c4pc/kernel/c4ix32.c4r
fail=0
if ! command -v mke2fs > /dev/null || ! command -v e2fsck > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  lfs (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/lfsprobe.c $W/p32.c4o > /dev/null &&
  ./c4rlink32 $W/p32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/p32.c4r > /dev/null ||
  { echo "  FAIL  lfs: lfsprobe did not build at 32 bits"; exit 1; }
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/lfsprobe.c $W/p64.c4o > /dev/null &&
  ./c4rlink $W/p64.c4o -l libc4ix.c4s -o $W/src/p64.c4r > /dev/null ||
  { echo "  FAIL  lfs: lfsprobe did not build at 64 bits"; exit 1; }
# oldabi: against today's headers (in the image), and against 9acaecfc's
mkdir -p $W/old
git archive 9acaecfc src/c4ix/libc/include | tar -x -C $W/old
for h in new old; do
  inc=src/c4ix/libc/include; [ $h = old ] && inc=$W/old/src/c4ix/libc/include
  # -fno-builtin, as libc's programs are: else printf is c4m's PRTF, whose formatter
  # (c4ix_fmt.h) reads %lld as one word at 32 bits, and says abi 1 1073741824
  ./c4sc-host32 -c 400000 compile -O -fno-builtin -c -I $inc -I src/c4ix/libc src/c4ix/tests/oldabi.c $W/abi-$h.c4o > /dev/null ||
    { echo "  FAIL  lfs: oldabi.c did not compile against the $h headers"; exit 1; }
done
./c4rlink32 $W/abi-new.c4o -l .c4pc/lib/libc.c4s -o $W/src/abi.c4r > /dev/null ||
  { echo "  FAIL  lfs: oldabi.c against today's headers did not link"; exit 1; }
if ./c4rlink32 $W/abi-old.c4o -l .c4pc/lib/libc.c4s -o $W/abi-old.c4r > $W/abi-old.log 2>&1; then
  echo "  FAIL  lfs: a program built against the old headers linked with today's libc (it would read struct stat wrong)"; fail=1
else
  echo "  ok    lfs: a program built against the old headers is refused by today's libc ($(grep -aoE 'lseek|stat' $W/abi-old.log | sort -u | tr '\n' ' '| sed 's/ $//'))"
fi
if ./c4rlink32 $W/abi-old.c4o --start-lib .libc-bare/libc-*.c4o -o $W/abi-oldb.c4r > $W/abi-oldb.log 2>&1; then
  echo "  FAIL  lfs: a program built against the old headers linked with the bare libc (C4DOS's, the games')"; fail=1
else
  echo "  ok    lfs: ... and by the bare libc (C4DOS's, the games')"
fi
if ./c4rlink32 $W/abi-new.c4o --start-lib .libc-bare/libc-*.c4o -o $W/abi-newb.c4r > $W/abi-newb.log 2>&1; then
  echo "  ok    lfs: against today's headers it links with the bare libc too"
else
  echo "  FAIL  lfs: against today's headers it did not link with the bare libc: $(tail -2 $W/abi-newb.log)"; fail=1
fi
python3 -I -c '
import sys
f = open(sys.argv[1], "wb")
f.write(b"START")
f.seek(3072 << 20); f.write(b"MARK3G")
f.seek(5119 << 20); f.write(b"LAST")
f.seek((5120 << 20) - 4); f.write(b"END4")
' $W/src/big
mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk0.img 6G

# a session: mount, the probe's answers, the disk again, its answers; KIND lfs or none
session () {
  local bits=$1 kind=$2 p=/mnt/a/p$1.c4r f=/mnt/a/big
  {
    echo "cat /proc/disks"
    echo "mount hd0 /mnt/a"
    echo "$p $f size"
    echo "$p $f read 0 5"
    echo "$p $f read 3072 6"
    echo "$p $f read 5119 4"
    echo "$p $f back 2048 1"
    echo "$p $f back 4096 1"
    if [ $kind = lfs ]; then
      local bb=/usr/busybox/bin
      echo "echo == busybox"
      echo "$bb/ls -l $f"
      echo "$bb/stat -c 'stat %s' $f"
      [ $bits = 32 ] && echo "/mnt/a/abi.c4r $f"
      echo "$bb/hush -c 'echo head \$($bb/head -c 5 $f); echo tail \$($bb/tail -c 4 $f)'"
      echo "$p $f write 2500 W2500"
      echo "$p $f write 4300 W4300"
      echo "$p $f write 5200 PAST"
      echo "sync"
      echo "umount /mnt/a"
      echo "mount hd0 /mnt/a"
      echo "echo == again"
      echo "$p $f size"
      echo "$p $f read 2500 5"
      echo "$p $f read 4300 5"
      echo "$p $f read 5200 4"
      echo "$p $f read 3072 6"
      echo "$p $f read 4299 4"
    fi
    echo "umount /mnt/a"
    echo "exit"
  }
}
run () {   # run NAME BITS KIND KERNEL
  local n=$1 bits=$2 kind=$3 k=$4 o=$W/$1.txt
  cp --sparse=always $W/disk0.img $W/$n.img
  session $bits $kind > $W/$n.in
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/$n.img $k < $W/$n.in > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $W/$n.img $k < $W/$n.in > $o 2>&1
  fi
  grep -aE '^(size|read|wrote|at|refused|== again)' $o | tr -d '\r' > $W/$n.got
  # Busybox's lines: ls -l's size, stat's, head's and tail's
  awk '/== busybox/ { b = 1; next } b && $NF == "/mnt/a/big" && NF >= 9 { print "ls", $5 } b && /^(stat|head|tail|abi) / { print; if ($1 == "tail") b = 0 }' $o | tr -d '\r' > $W/$n.bb
}
want_lfs () {
  printf '%s\n' "size 1 40000000" "read 0 START" "read 3072 MARK3G" "read 5119 LAST" \
    "at 0 7fffffff" "at 0 ffffffff" "wrote 2500 5" "wrote 4300 5" "wrote 5200 4" "== again" \
    "size 1 45000004" "read 2500 W2500" "read 4300 W4300" "read 5200 PAST" "read 3072 MARK3G" "read 4299 ...."
}
check () {   # check NAME BITS: the answers, then the host's look at the disk
  local n=$1 bits=$2
  if tr -d '\r' < $W/$n.txt | grep -qx "hd0 $(( 6 << 21 )) rw"; then
    echo "  ok    ($bits-bit) lfs: /proc/disks lists the disk, hd0 $(( 6 << 21 )) rw"
  else
    echo "  FAIL  ($bits-bit) lfs: /proc/disks does not list hd0 (a /proc file never made: c4ix.h's C4OFF_* at this word?)"
    fail=1
  fi
  if want_lfs | cmp -s - $W/$n.got; then
    echo "  ok    ($bits-bit) lfs: a 5 GB file read past 2 and 4 GB, written into its holes there and past its end, read back"
  else
    echo "  FAIL  ($bits-bit) lfs: not the answers wanted (<: wanted, >: C4IX's)"
    want_lfs | diff - $W/$n.got | grep '^[<>]' | head -12
    fail=1
  fi
  if e2fsck -fn $W/$n.img > $W/$n.fsck 2>&1; then
    echo "  ok    ($bits-bit) lfs: e2fsck finds the disk clean after"
  else
    echo "  FAIL  ($bits-bit) lfs: e2fsck: $(grep -vE '^(e2fsck|Pass )' $W/$n.fsck | head -3 | tr '\n' ' ')"
    fail=1
  fi
  local abi=""
  [ $bits = 32 ] && abi="abi 5368709120 5368709120"
  if printf '%s\n' "ls 5368709120" "stat 5368709120" "$abi" "head START" "tail END4" | grep -v '^$' | cmp -s - $W/$n.bb; then
    echo "  ok    ($bits-bit) lfs: Busybox's ls -l, stat, head -c and tail -c see the 5 GB file whole"
  else
    echo "  FAIL  ($bits-bit) lfs: Busybox's view of the 5 GB file (ls, stat, head, tail): $(tr '\n' ' ' < $W/$n.bb)"
    fail=1
  fi
  local sz
  sz=$(debugfs -R "stat /big" $W/$n.img 2> /dev/null | sed -n 's/.*Size: \([0-9]*\).*/\1/p' | head -1)
  if [ "$sz" = $(( (5200 << 20) + 4 )) ]; then
    echo "  ok    ($bits-bit) lfs: Linux's debugfs reads the same size, $sz bytes (i_size_high)"
  else
    echo "  FAIL  ($bits-bit) lfs: debugfs says the file has '$sz' bytes, not $(( (5200 << 20) + 4 ))"
    fail=1
  fi
}

# LFS_RUNS: which of the three (k32 k64 c32), all if not said
has () { case " ${LFS_RUNS:-k32 k64 c32} " in *" $1 "*) return 0 ;; esac; return 1; }
if has k32; then run k32 32 lfs $K32; check k32 32; fi
if has k64; then run k64 64 lfs ${LFS_K64:-$D64/c4ix.c4r}; check k64 64; fi
if has c32; then
# the control: libjs's kernel, no 64-bit positions, says 2 GB less a byte and refuses past it
run c32 32 none ${LFS_C32:-$IMAGES/c4ix32.c4r}
printf '%s\n' "size 0 7fffffff" "read 0 START" "refused seek 3072" "refused seek 5119" "refused seek 2048" "refused seek 4096" > $W/c32.want
if cmp -s $W/c32.want $W/c32.got; then
  echo "  ok    (32-bit) lfs: a kernel without C4IX_LFS (libjs's) stops at 2 GB less a byte, as before"
else
  echo "  FAIL  (32-bit) lfs: libjs's kernel did not stop at 2 GB (<: wanted, >: C4IX's)"
  diff $W/c32.want $W/c32.got | grep '^[<>]' | head -8
  fail=1
fi
fi
[ $fail = 0 ] && rm -rf $W
exit $fail
