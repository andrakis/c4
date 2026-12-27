#!/bin/bash
# test-c4ix-fifo.sh -- FIFOs (docs/c4ix-files.md, plan-basics F6): on a disk
# mke2fs makes and in the RAM, at 32 bits (c4pc-host, this tree's images) and
# at 64 (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-fifo).
#
# mkfifo makes one (ls -l: p, and the umask's mode); a reader started in the
# background waits for a writer, which the shell's > is, and gets its line;
# then the same through Busybox's mkfifo and cat; a FIFO on the disk too,
# which survives a new mount as a FIFO (debugfs: its type), and e2fsck finds
# nothing wrong; rm takes it.
set -u
IMAGES=${FIFO_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/fifo
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  FIFOs (no e2fsprogs)"
  exit 0
fi
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }

run () {
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img
  rm -rf $W/src$bits && mkdir -p $W/src$bits
  echo x > $W/src$bits/x.txt
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $img 4M
  printf '%s\n' 'mkfifo /tmp/f' 'echo == ls' 'ls -l /tmp/f' \
    'cat /tmp/f > /tmp/got &' 'echo through the ram > /tmp/f' 'wait' 'echo == ram' 'cat /tmp/got' \
    'mount hd0 /mnt/a' 'mkfifo -m 600 /mnt/a/f' 'echo == lsdisk' 'ls -l /mnt/a/f' \
    'cat /mnt/a/f > /tmp/got2 &' 'echo through the disk > /mnt/a/f' 'wait' 'echo == disk' 'cat /tmp/got2' \
    'busybox mkfifo /mnt/a/bf' 'busybox cat /mnt/a/bf > /tmp/got3 &' 'echo busybox too > /mnt/a/bf' 'wait' 'echo == bb' 'cat /tmp/got3' 'echo == bbls' 'ls -l /mnt/a/bf' \
    'mkfifo /mnt/a/gone' 'rm /mnt/a/gone' \
    'cd /' 'umount /mnt/a' 'mount hd0 /mnt/a' 'echo == again' 'ls -l /mnt/a/f' 'umount /mnt/a' 'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $img $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  dbg () { debugfs -R "$1" $img 2> /dev/null; }
  b="($bits-bit)"
  after $o ls | grep -qE '^prw-r--r-- .* /tmp/f$' && ok "$b mkfifo: a FIFO, 644 under umask 022" || bad "$b mkfifo: $(after $o ls)"
  [ "$(after $o ram)" = "through the ram" ] && ok "$b a reader waits for the writer, and gets its line (RAM)" || bad "$b through a FIFO in the RAM: $(after $o ram)"
  after $o lsdisk | grep -qE '^prw------- ' && [ "$(after $o disk)" = "through the disk" ] && ok "$b ... on a disk, mkfifo -m 600" || bad "$b on a disk: $(after $o lsdisk) / $(after $o disk)"
  [ "$(after $o bb)" = "busybox too" ] && after $o bbls | grep -qE '^p' && ok "$b Busybox's mkfifo and cat" || bad "$b Busybox's: $(after $o bb)"
  after $o again | grep -qE '^prw------- ' && dbg "stat /f" | grep -q "Type: FIFO" && ! dbg "stat /gone" | grep -q "Inode:" && ok "$b after a new mount still a FIFO (debugfs), and rm took one" || bad "$b the disk's FIFO: $(after $o again)"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong (file type 5)" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }
}

rm -rf $W && mkdir -p $W
echo "  ---   FIFOs"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-mkfifo.c4r ]; then run 32; else echo "  skip  32-bit (no c4ix-mkfifo.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix-mkfifo.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with mkfifo)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
