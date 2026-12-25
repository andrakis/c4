#!/bin/bash
# test-c4ix-e2bound.sh -- a disk's file is no longer than its blocks can map
# (ext2.c: E2_NDIR direct blocks, then one, two and three levels of indirect
# ones: 16 GB at 1 KB blocks, 4 TB at 4 KB). An ordinary user writes, at
# 32 bits (C4IX_LFS's 64-bit positions) and at 64:
#   - inside it, its last MB: written;
#   - just past it, and past where the block number leaves an int (3 TB at
#     1 KB, 9 TB at 4 KB): refused (EFBIG), and nothing else touched -- the
#     kernel answers after, and e2fsck finds both disks clean.
# The disks are made here (mke2fs -b 1024 of 64 MB, -b 4096 of 6 GB, sparse),
# the probe in them (lfsprobe, built here at both words).
set -u
W=.c4pc/e2bound
IMAGES=${LFS_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
K32=.c4pc/kernel/c4ix32.c4r
fail=0
if ! command -v mke2fs > /dev/null || ! command -v e2fsck > /dev/null; then
  echo "  skip  e2bound (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src/u
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/lfsprobe.c $W/p32.c4o > /dev/null &&
  ./c4rlink32 $W/p32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/p32.c4r > /dev/null ||
  { echo "  FAIL  e2bound: lfsprobe did not build at 32 bits"; exit 1; }
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/lfsprobe.c $W/p64.c4o > /dev/null &&
  ./c4rlink $W/p64.c4o -l libc4ix.c4s -o $W/src/p64.c4r > /dev/null ||
  { echo "  FAIL  e2bound: lfsprobe did not build at 64 bits"; exit 1; }
chmod 755 $W/src/p32.c4r $W/src/p64.c4r
chmod 1777 $W/src/u     # alice writes there (C4IX has no chown of its own)
mke2fs -q -t ext2 -b 1024 -d $W/src $W/k1.img 64M
mke2fs -q -t ext2 -b 4096 -d $W/src $W/k4.img 6G

# the MBs written at: the last one inside, the first past, and one where the
# block number leaves an int (2^31 blocks), for each block size
in1="16448"; out1="16449 3145728"      # 12 + 256 + 256^2 + 256^3 blocks of 1 KB: 16448.26 MB
in4="4198404"; out4="4198405 9437184"  # 12 + 1024 + 1024^2 + 1024^3 blocks of 4 KB: 4198404.05 MB
session () {   # session BITS IN OUT
  local p=/mnt/a/p$1.c4r f=/mnt/a/u/f
  echo "mount hd0 /mnt/a"
  echo "adduser -D alice"
  echo "su alice -c 'busybox-mmu head -c 2097152 /dev/zero > $f'"
  echo "su alice -c 'id -u'"
  for mb in 1 $2 $3; do echo "su alice -c '$p $f write $mb W$mb'"; done
  echo "echo alive-''ok"
  echo "umount /mnt/a"
  echo "exit"
}
run () {   # run NAME BITS IMAGE IN OUT
  local n=$1 bits=$2 o=$W/$1.txt
  cp --sparse=always $W/$3 $W/$n.img
  session $bits "$4" "$5" > $W/$n.in
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/$n.img $K32 < $W/$n.in > $o 2>&1
  else
    timeout 600 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/$n.img $D64/c4ix.c4r < $W/$n.in > $o 2>&1
  fi
  tr -d '\r' < $o > $W/$n.t
  local want got
  grep -qx "1000" $W/$n.t && ok_ "($bits-bit, $6) the probe runs as alice (uid 1000)" || bad "($bits-bit, $6) not alice: $(grep -A1 "id -u" $W/$n.t | tail -1)"
  for mb in 1 $4; do
    grep -q "^wrote $mb " $W/$n.t && ok_ "($bits-bit, $6) a write at $mb MB, inside: written" || bad "($bits-bit, $6) a write at $mb MB, inside: $(grep -E "^(wrote|refused).* $mb( |$)" $W/$n.t | head -1)"
  done
  for mb in $5; do
    grep -q "^refused write $mb (-27)" $W/$n.t && ! grep -q "^wrote $mb " $W/$n.t && ok_ "($bits-bit, $6) a write at $mb MB, past the end: refused, EFBIG" ||
      bad "($bits-bit, $6) a write at $mb MB, past the end: $(grep -E "^(wrote|refused).* $mb( |$)" $W/$n.t | head -1)"
  done
  grep -qx "alive-ok" $W/$n.t && ok_ "($bits-bit, $6) the kernel answers after" || bad "($bits-bit, $6) the session did not go on: $(tail -3 $W/$n.t | tr '\n' ' ')"
  if e2fsck -fn $W/$n.img > $W/$n.fsck 2>&1; then ok_ "($bits-bit, $6) e2fsck finds the disk clean"
  else bad "($bits-bit, $6) e2fsck: $(grep -vE '^(e2fsck|Pass )' $W/$n.fsck | head -3 | tr '\n' ' ')"; fi
  rm -f $W/$n.img
}
ok_ () { echo "  ok    e2bound: $*"; }
bad () { echo "  FAIL  e2bound: $*"; fail=1; }
run b32k1 32 k1.img "$in1" "$out1" "1 KB blocks"
run b32k4 32 k4.img "$in4" "$out4" "4 KB blocks"
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then
  run b64k1 64 k1.img "$in1" "$out1" "1 KB blocks"
  run b64k4 64 k4.img "$in4" "$out4" "4 KB blocks"
else echo "  skip  e2bound: 64-bit (no c4pc-host64w or $D64)"; fi
rm -f $W/k1.img $W/k4.img
[ $fail = 0 ] && echo "test-c4ix-e2bound: OK" || { echo "test-c4ix-e2bound: FAILED"; exit 1; }
