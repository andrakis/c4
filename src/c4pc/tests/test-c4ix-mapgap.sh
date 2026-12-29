#!/bin/bash
# test-c4ix-mapgap.sh -- the window's room after a big map went (make
# test-c4ix-mapgap; src/c4ix/mmu.c mmu_valloc_top). A task's big map goes at
# the window's top, so that the programs started after it, at the bottom,
# leave the room it gave back in one piece. On a 64-bit C4IX:
#   - -m 512 (a 512 MB window): mmaptest bigpriv maps a 128 MB file and lets
#     it go; then, from ash, a 380 MB map (forkmem-hog.c, every word
#     written and read back), and two of 200 MB at once
#   - -m 1024 (a 1 GB window from 1 GB): the same with a 256 MB file and a
#     760 MB map
# Before, the 380 MB map was ENOMEM: ash, started after the 128 MB map,
# sat past it, and the window's room was in two pieces.
# Needs c4pc-host64w, c4ix.c4r, .c4pc/disk64 (make .c4pc/disk64.tar),
# c4sc-host and c4rlink, and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/mapgap; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r .c4pc/disk64 c4sc-host c4rlink .c4pc/d64/lib/libc.c4s; do
  [ -e $f ] || { echo "test-c4ix-mapgap: $f is not built (make .c4pc/disk64.tar)"; exit 1; }
done
command -v mke2fs > /dev/null || { echo "test-c4ix-mapgap: no e2fsprogs"; exit 1; }
cp -rs "$(realpath .c4pc/disk64)" $W/d64
./c4sc-host compile -O -c -I src/c4ix/libc/include src/c4ix/tests/forkmem-hog.c $W/hog.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink $W/hog.c4o -l .c4pc/d64/lib/libc.c4s -o $W/d64/forkmem-hog.c4r > $W/ln.txt 2>&1 ||
  { cat $W/cc.txt $W/ln.txt; echo "test-c4ix-mapgap: FAILED (no forkmem-hog.c4r)"; exit 1; }
for m in 512 1024; do
  if [ $m = 512 ]; then f=128; h=380; else f=256; h=760; fi
  rm -rf $W/bd; mkdir -p $W/bd; truncate -s ${f}M $W/bd/big
  mke2fs -q -t ext2 -b 4096 -d $W/bd $W/big.img 64M
  printf '%s\n' 'wait 3' 'mount hd0 /mnt/a' 'mmaptest bigpriv /mnt/a/big' 'umount /mnt/a' \
    "ash -c \"/forkmem-hog.c4r $h 1\"" "ash -c \"/forkmem-hog.c4r 200 2 & /forkmem-hog.c4r 200 3; wait\"" 'exit' > $W/in.txt
  timeout 900 ./c4pc-host64w -s -c 400000000000 --mmu -m $m --disk $W/big.img -d $W/d64 c4ix.c4r < $W/in.txt > $W/m$m.txt 2>&1
  tr -d '\r' < $W/m$m.txt > $W/m$m.t && mv $W/m$m.t $W/m$m.txt
  L=$W/m$m.txt
  grep -qaF "bigmap: a private map of $f MB: as read() has it, twice: yes" $L && ok "-m $m: a private map of $f MB, made and let go" || bad "-m $m: mmaptest bigpriv ($(grep -a "bigmap" $L | head -1))"
  grep -qaF "hog $h 1: ok" $L && ok "... then a map of $h MB, from ash: every word as written" || bad "-m $m: the $h MB map after it ($(grep -a "^hog $h" $L | head -1))"
  grep -qaF "hog 200 2: ok" $L && grep -qaF "hog 200 3: ok" $L && ok "... and two of 200 MB at once" || bad "-m $m: two of 200 MB ($(grep -a "^hog 200" $L | tr '\n' ' '))"
  rm -f $W/big.img
done
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/*.txt && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $W/*.txt | head -3; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4ix-mapgap: passed" || echo "test-c4ix-mapgap: FAILED (logs in $W)"
exit $fail
