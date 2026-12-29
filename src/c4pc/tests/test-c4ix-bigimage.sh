#!/bin/bash
# test-c4ix-bigimage.sh -- a program past the old 32 MB image limit
# (loader.c C4R_BUF_MAX, 256 MB now: PostgreSQL's postgres is 41 MB at 32
# bits). bigimage.c (40 MB of initialised data) is built here at 32 and 64
# bits, each image checked to be past 32 MB, and run from a disk: at 32
# bits on c4pc-host --mmu (this tree's images), at 64 on c4pc-host64w
# (.c4pc/disk64). Run by test-c4pc.sh, or alone (make test-c4ix-bigimage).
set -u
IMAGES=${BI_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/bigimage
SRC=src/c4ix/libc/tests/bigimage.c
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  big images (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src $W/l64
# the 64-bit disk's libc, by the name the loader looks for
cp $D64/c4ix-libc.c4s $W/l64/libc.c4s
./c4sc-host32 -c 4000000 compile -O -fno-builtin -c -I src/c4ix/libc/include $SRC $W/big32.c4o > $W/cc32.log 2>&1 &&
  ./c4rlink32 $W/big32.c4o -l $IMAGES/build/lib/libc.c4s -o $W/src/big32 > $W/ld32.log 2>&1 ||
  { echo "  FAIL  bigimage.c did not build at 32 bits"; tail -3 $W/cc32.log $W/ld32.log; exit 1; }
./c4sc-host -c 4000000 compile -O -fno-builtin -c -I src/c4ix/libc/include $SRC $W/big64.c4o > $W/cc64.log 2>&1 &&
  ./c4rlink $W/big64.c4o -l $W/l64/libc.c4s -o $W/src/big64 > $W/ld64.log 2>&1 ||
  { echo "  FAIL  bigimage.c did not build at 64 bits"; tail -3 $W/cc64.log $W/ld64.log; exit 1; }
for b in 32 64; do
  n=$(stat -c %s $W/src/big$b)
  if [ $n -gt 33554432 ]; then echo "  ok    ($b-bit) the image is $n bytes, past 32 MB"
  else echo "  FAIL  ($b-bit) the image is $n bytes: not past 32 MB, so it tests nothing"; fail=1; fi
done
chmod 755 $W/src/big32 $W/src/big64
mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 128M
run () {   # run BITS: big<BITS> from the disk, its lines against what they must be
  local b=$1 o=$W/out$1.txt
  printf '%s\n' 'mount hd0 /mnt/a' 'echo "== b"' "/mnt/a/big$b" 'echo "rc $?"' 'echo "== end"' 'exit' > $W/in$b.txt
  if [ $b = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 256 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in$b.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 256 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in$b.txt 2>&1 | tr -d '\r' > $o
  fi
  sed -n '/^== b$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' \
    -e '^c4ix: task [0-9]* exited' > $W/got$b.txt
  printf '%s\n' "big image: 1 2 3 4" "rc 0" > $W/want.txt
  if cmp -s $W/want.txt $W/got$b.txt; then
    echo "  ok    ($b-bit) a 40 MB image loads and runs from a disk"
  else
    echo "  FAIL  ($b-bit) a 40 MB image: not the lines wanted (<: wanted, >: C4IX)"
    diff $W/want.txt $W/got$b.txt | grep '^[<>]' | head -6
    grep 'c4ix: loader' $o | head -3
    fail=1
  fi
}
run 32
run 64
exit $fail
