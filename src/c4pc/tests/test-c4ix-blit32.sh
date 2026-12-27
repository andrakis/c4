#!/bin/bash
# test-c4ix-blit32.sh -- GUI_BLIT32, 32-bit pixels drawn from a program's
# memory (plan-native-windows N1; make test-c4ix-blit32). src/c4ix/tests/
# blit32test.c draws one surface five ways (as it is, scaled, a part of it,
# clipped at the corner, and refused from an address that is no whole pixel)
# and the display's picture (c4pc-host --shot) must hold exactly those
# pixels: at 32 bits (c4pc-host, this tree's images, with the MMU and
# without), at 64 (c4pc-host64w, .c4pc/disk64), and the 32-bit program on the
# 64-bit kernel (compat32: its libc4ix at /lib32).
set -u
IMAGES=${BT_IMAGES:-src/c4bb/images}
D64=${BT_D64:-.c4pc/disk64}
W=.c4pc/blit32
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  blit32 (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src32 $W/src64 $W/srcc/lib32
build() {   # build OUT CC LINK LIBC4IX
  "$2" -c 400000 compile -O -c -I src/c4ix/include -I . src/c4ix/tests/blit32test.c $W/$(basename $1).c4o > $W/cc-$(basename $1).log 2>&1 &&
    "$3" $W/$(basename $1).c4o -l "$4" -o $1 > $W/ld-$(basename $1).log 2>&1 && chmod 755 $1
}
run() {   # run NAME HOST KERNEL DISKDIR MEM MMU [PRE]
  local name=$1 host=$2 kern=$3 dir=$4 mem=$5 mmu=$6 pre=${7:-} o
  o=$W/$(echo "$name" | tr -cs "a-z0-9" "-")
  rm -f $o.img
  mke2fs -q -t ext2 -b 1024 -d $W/src$8 $o.img 4M
  printf '%s\n' 'wait 4 > /dev/null 2>&1' 'mount hd0 /mnt/a' ${pre:+"$pre"} '/mnt/a/blit32test.c4r' 'exit' > $o.in
  printf '%s\n' '0 wait BLIT32-READY' '0 wait BLIT32-READY' '100 shot '$o.png '200 quit' > $o.ev
  timeout 600 $host -hz 200 $mmu -m $mem --gui 640x480 --events $o.ev -d $dir --disk $o.img $kern < $o.in > $o.out 2> $o.err
  if r=$(python3 -I src/c4pc/tests/blit32check.py $o.png 2>&1); then echo "  ok    ($name) $r"
  else echo "  FAIL  ($name) $r ($o.out)"; fail=1; fi
}

echo "  ---   BLIT32: 32-bit pixels from a program's memory"
if [ -f $IMAGES/c4ix32.c4r ] && [ -x ./c4pc-host ] && build $W/src32/blit32test.c4r ./c4sc-host32 ./c4rlink32 $IMAGES/disk/c4ix-libc4ix.c4s; then
  run "32-bit, MMU" ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 64 --mmu "" 32
  run "32-bit, no MMU" ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 64 "" "" 32
  cp $W/src32/blit32test.c4r $W/srcc/blit32test.c4r
  cp $IMAGES/disk/c4ix-libc4ix.c4s $W/srcc/lib32/libc4ix.c4s
else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4pc-host, or blit32test.c did not build: $W/cc-*.log)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && build $W/src64/blit32test.c4r ./c4sc-host ./c4rlink $D64/c4ix-libc4ix.c4s; then
  run "64-bit, MMU" ./c4pc-host64w $D64/c4ix.c4r $D64 128 --mmu "" 64
  if [ -f $W/srcc/blit32test.c4r ]; then
    run "32-bit program on the 64-bit kernel" ./c4pc-host64w $D64/c4ix.c4r $D64 128 --mmu "mkdir -p /lib32; cp /mnt/a/lib32/libc4ix.c4s /lib32/libc4ix.c4s; cp /mnt/a/lib32/libc4ix.c4s /lib32/c4ix-libc4ix.c4s" c
  fi
else echo "  skip  64-bit (no c4pc-host64w or $D64, or blit32test.c did not build: $W/cc-*.log)"; fi
[ $fail = 0 ] && rm -rf $W
exit $fail
