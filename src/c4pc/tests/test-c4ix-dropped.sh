#!/bin/bash
# test-c4ix-dropped.sh -- a disk's files made or changed since the boot, once
# the cache has let their bytes go (vfs.c, vn_drop), at 32 bits (c4pc-host,
# this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64). Run by
# test-c4pc.sh, or alone (make test-c4ix-dropped).
#
# A file written is the RAM's until its last writer closes it, then the
# disk's and a cache. Files are made, grown, made shorter and emptied on a
# disk mke2fs makes; then more is read from it than the machine has memory,
# so that the cache drops them all (/proc/meminfo: none of them left). Each
# is then what was written: its size, its bytes, a copy of it, and a program
# runs. What is added to one (>>) goes after its end. The size kept for a
# dropped file was the one it had when the disk was first listed, 0 for a
# new one (until 2026-12-16): it read as empty, a program was "not a .c4r",
# and >> wrote over its start on the disk. debugfs reads them all back, and
# e2fsck finds nothing wrong.
#
# And a file with a block past the disk's end (debugfs, on a second disk),
# which cannot be read: cat fails, the loader says that the program cannot be
# read, and the file keeps its size and the rest of its bytes when something
# is added to it (it was taken as read and empty, and written back as such).
#
# DROP_K32, DROP_K64: another kernel than the images' own; DROP_W: the work folder.
set -u
IMAGES=${DROP_IMAGES:-src/c4bb/images}
D64=${DROP_D64:-.c4pc/disk64}
W=${DROP_W:-.c4pc/dropped}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  files dropped from the cache (no e2fsprogs)"
  exit 0
fi
# what followed the line "== NAME" in a log, to the next "== "
part () { awk -v t="== $2" '/^== / { p = 0 } p && !/^c4ix@[^ ]*\$ ?$/ { print } $0 == t { p = 1 }' "$1"; }

run () {
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img img2=$W/two$1.img s=$W/src i f
  cp --sparse=always $W/disk.img $img; cp $W/two.img $img2
  {
    echo 'mount hd0 /mnt/a'; echo 'cd /mnt/a'
    # made, grown, shorter, emptied; a program copied, as pkg writes one
    echo 'echo first line > new.txt'; echo 'cat part.txt > made.txt'; echo 'cat part.txt >> grown.txt'
    echo 'echo short > shorter.txt'; echo 'echo > emptied.txt'
    # ... two only added to afterwards, and one past VFS_KEEP, which is read a
    # range at a time, where a small one is read in whole again
    echo 'echo first line > log.txt'; echo 'cat part.txt > log2.txt'; echo 'cat part.txt part.txt part.txt part.txt > big.txt'
    echo 'cp /bin/hello prog'; echo 'chmod 755 prog'
    echo 'echo == before'; echo 'ls -l new.txt made.txt grown.txt shorter.txt emptied.txt big.txt'
    echo 'cat /proc/meminfo'
    for i in 0 1 2 3 4 5 6 7 8 9; do echo "cat fill/$i/* > /dev/null"; done
    echo 'echo == filled'; echo 'cat /proc/meminfo'
    echo 'echo == new'; echo 'cat new.txt'
    echo 'echo == after'; echo 'ls -l new.txt made.txt grown.txt shorter.txt emptied.txt big.txt'
    echo 'cp made.txt made2.txt'; echo 'cp grown.txt grown2.txt'; echo 'cp big.txt big2.txt'
    echo 'echo == prog'; echo './prog'
    echo 'echo second line >> new.txt'; echo 'echo added >> made.txt'
    echo 'echo second line >> log.txt'; echo 'echo added >> log2.txt'; echo 'echo added >> big.txt'
    echo 'echo added >> shorter.txt'; echo 'echo added >> emptied.txt'
    echo 'echo == added'; echo 'cat new.txt log.txt shorter.txt'
    echo 'echo == two'
    echo 'mount hd1 /mnt/b'
    echo 'echo == badcat'; echo 'cat /mnt/b/bad.txt | wc -c'
    echo 'echo == badls'; echo 'ls -l /mnt/b/bad.txt'
    echo 'echo added >> /mnt/b/bad.txt'
    echo 'echo == badrun'; echo '/mnt/b/badprog'
    echo 'echo == end'
    echo 'cd /'; echo 'umount /mnt/b'; echo 'umount /mnt/a'; echo exit
  } > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img --disk $img2 ${DROP_K32:-$IMAGES/c4ix32.c4r} < $W/in$bits.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $img --disk $img2 ${DROP_K64:-$D64/c4ix.c4r} < $W/in$bits.txt 2>&1 | tr -d '\r' > $o
  fi
  dbg () { debugfs -R "$1" $img 2> /dev/null | tr -d '\0'; }
  size () { debugfs -R "stat /$1" ${2:-$img} 2> /dev/null | sed -n 's/.* Size: \([0-9]*\)$/\1 bytes/p' | head -1; }
  # FILE on the disk is the bytes of WANT
  same () { debugfs -R "cat /$1" $img 2> /dev/null | cmp -s - "$2"; }
  local b="($bits-bit)"
  grep -qx "== end" $o || { bad "$b the session did not come to its end"; return; }
  [ "$(part $o new)" = "first line" ] && ok "$b a file made since the boot, dropped from the cache: its bytes" || bad "$b a new file read after the cache dropped it: '$(part $o new | head -2)'"
  [ -n "$(part $o after)" ] && [ "$(part $o before | grep 'txt$' | awk '{print $(NF-4), $5, $NF}')" = "$(part $o after | awk '{print $(NF-4), $5, $NF}')" ] && ok "$b ls -l: every size as before" || bad "$b sizes: $(part $o after)"
  part $o prog | grep -qi "hello" && ok "$b a program written and dropped runs" || bad "$b a program written and dropped: $(part $o prog | head -2)"
  same made2.txt $s/part.txt && ok "$b a copy of a new file is whole" || bad "$b a copy of a new file: $(size made2.txt)"
  cat $s/grown.txt $s/part.txt > $W/want; same grown2.txt $W/want && ok "$b a copy of a file that grew is whole" || bad "$b a copy of a file that grew: $(size grown2.txt), want $(stat -c %s $W/want)"
  cat $s/part.txt $s/part.txt $s/part.txt $s/part.txt > $W/want; same big2.txt $W/want && ok "$b ... and of one of 120 KB" || bad "$b a copy of a new file of 120 KB: $(size big2.txt)"
  echo added >> $W/want; same big.txt $W/want && ok "$b >> that one: after its end, on the disk" || bad "$b >> a new file of 120 KB: $(size big.txt), starts '$(dbg 'cat /big.txt' | head -c 20 | tr '\n' '|')'"
  printf 'first line\nsecond line\n' > $W/want; same log.txt $W/want && same new.txt $W/want && ok "$b >> a small new file" || bad "$b >> a small new file: the disk has '$(dbg 'cat /log.txt' | head -c 60 | tr '\n' '|')'"
  { cat $s/part.txt; echo added; } > $W/want; same made.txt $W/want && same log2.txt $W/want && ok "$b ... and one of 30 KB" || bad "$b >> a new file of 30 KB: $(size log2.txt), starts '$(dbg 'cat /log2.txt' | head -c 20 | tr '\n' '|')'"
  printf 'short\nadded\n' > $W/want; same shorter.txt $W/want && ok "$b >> a file made shorter: after its new end" || bad "$b >> a file made shorter: $(size shorter.txt)"
  printf '\nadded\n' > $W/want; same emptied.txt $W/want && ok "$b ... and one emptied" || bad "$b >> a file emptied: $(size emptied.txt)"
  [ "$(part $o added | tr -d '\0' | tr '\n' '|')" = "first line|second line|first line|second line|short|added|" ] && ok "$b and C4IX reads them so" || bad "$b read back: $(part $o added | tr -d '\0' | tr '\n' '|')"
  # the one that cannot be read
  part $o badls | grep -q " 3000 " && ok "$b a file the disk cannot read keeps its size" || bad "$b an unreadable file: $(part $o badls)"
  [ "$(size bad.txt $img2)" = "3006 bytes" ] && ok "$b ... and >> adds to it, the rest of it kept" || bad "$b >> an unreadable file: $(size bad.txt $img2)"
  part $o badrun | grep -q "cannot read /mnt/b/badprog" && ! part $o badrun | grep -q "not a .c4r" && ok "$b a program the disk cannot read: the loader says so" || bad "$b an unreadable program: $(part $o badrun | head -2)"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }
  [ $fail = 0 ] && rm -f $img $img2
}

rm -rf $W && mkdir -p $W/src $W/src2
echo "  ---   a disk's files, changed and then dropped from the cache"
yes "a line of the file" | head -c 30000 > $W/src/part.txt
yes "what was there before" | head -c 9000 | tee $W/src/grown.txt $W/src/shorter.txt > $W/src/emptied.txt
for i in 0 1 2 3 4 5 6 7 8 9; do
  mkdir -p $W/src/fill/$i
  for j in 0 1 2 3 4 5 6 7 8 9; do for k in 0 1 2 3 4 5 6 7 8 9; do yes "$i$j$k" | head -c 60000 > $W/src/fill/$i/$j$k; done; done
done
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 72M
rm -rf $W/src/fill
yes bad | head -c 3000 | tee $W/src2/bad.txt > $W/src2/badprog; chmod 755 $W/src2/badprog
mke2fs -q -t ext2 -b 1024 -d $W/src2 $W/two.img 1M
for f in bad.txt badprog; do debugfs -w -R "set_inode_field /$f block[0] 900000" $W/two.img > /dev/null 2>&1; done
if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
rm -f $W/disk.img $W/two.img
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
