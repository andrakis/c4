#!/bin/bash
# test-c4ix-lent.sh -- memory a program lent (SYS_MAPFROM) stays until the
# program is reaped, not only until it ends (task.c, task_shed): at 32 bits
# (c4pc-host, this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64),
# each with the MMU and without (where nothing is mapped, but what was
# lent is drawn from all the same: task_lend). Run by test-c4pc.sh, or
# alone (make test-c4ix-lent).
#
# The desktop draws a windowed program's frames from the program's own
# pages until it sees by the pipe that the program has gone; freeing them
# takes them out of the desktop's space too. Since 9b8fd7ec a zombie's
# memory goes as it ends; on 2026-12-27 a lent one's went before the
# desktop's last draw, and the desktop was killed for "a device's read of"
# it (test-desktop after net &). src/c4ix/tests/lenttest.c: a child fills
# a block of its own data (as a game's frames are) and says where it is, its parent maps it, waits until the child
# is a zombie and a while more, and reads the block back -- all of it, and
# nothing faulted -- before reaping it; then reads it once more, at once,
# as the display reads a blit queued before the reap (under the MMU the
# block stays the borrower's a second: mmu.c, mmu_lent_keep), and with the
# MMU checks that a second on it has been given back.
set -u
IMAGES=${LT_IMAGES:-src/c4bb/images}
D64=${LT_D64:-.c4pc/disk64}
W=.c4pc/lent
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  lent (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src32 $W/src64
build() {   # build BITS CC LINK LIBC4IX: lenttest.c4r for BITS on its disk's source folder
  "$2" compile -O -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/tests/lenttest.c $W/lent$1.c4o > $W/cc$1.log 2>&1 &&
    "$3" $W/lent$1.c4o -l "$4" -o $W/src$1/lenttest.c4r > $W/ld$1.log 2>&1 &&
    chmod 755 $W/src$1/lenttest.c4r
}
run () {   # run BITS MMU
  local bits=$1 mmu=$2 o=$W/out$1$2.txt how
  how=$([ -n "$mmu" ] && echo "with the MMU" || echo "no MMU")
  rm -f $W/disk$bits.img
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $W/disk$bits.img 4M
  printf '%s\n' 'wait 4 > /dev/null 2>&1' 'mount hd0 /mnt/a' 'echo "== t"' "/mnt/a/lenttest.c4r${mmu:+ mmu} < /dev/null 2>&1" 'echo "== end"' 'exit' > $W/in.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host -hz 200 $mmu -m 64 -d $IMAGES/disk --disk $W/disk$bits.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w -hz 200 $mmu -m 128 -d $D64 --disk $W/disk$bits.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  if grep -qx 'lent: ok' $o && ! grep -qE 'page fault|killed' $o; then
    echo "  ok    ($bits-bit, $how) a zombie's lent block is whole until it is reaped, and nothing faulted"
  else
    echo "  FAIL  ($bits-bit, $how) a zombie's lent block: $(grep -aE '^lent:|page fault|killed' $o | head -2 | tr '\n' ' ')"
    fail=1
  fi
}

echo "  ---   memory lent to another task stays until its owner is reaped"
if [ -f $IMAGES/c4ix32.c4r ] && [ -x ./c4sc-host32 ] && build 32 ./c4sc-host32 ./c4rlink32 $IMAGES/disk/c4ix-libc4ix.c4s; then run 32 --mmu; run 32 ""
else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4sc-host32, or lenttest.c did not build: $W/cc32.log)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -x ./c4sc-host ] && build 64 ./c4sc-host ./c4rlink $D64/c4ix-libc4ix.c4s; then run 64 --mmu; run 64 ""
else echo "  skip  64-bit (no c4pc-host64w or $D64, or lenttest.c did not build: $W/cc64.log)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
