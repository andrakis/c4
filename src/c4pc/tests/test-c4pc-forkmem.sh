#!/bin/bash
# test-c4pc-forkmem.sh -- a 64-bit C4IX's user window past 768 MB of memory
# (plan-bigva; make test-c4pc-forkmem; docs/c4pc.md "Two-page directories").
# Three levels of tables (MMU_LEVELS, plan-procspace P5) reach 512 GB, so
# each space goes from above memory to 512 GB, at any memory size (two-page
# directories let two levels reach 2 GB before). Busybox ash's $(...) forks:
#   - 64-bit, -m 1024: no layout message, 1024 MB, a window from 1 GB,
#     ash forks; forktest; two forkmem-hog.c of 400 MB at once over a 256 MB
#     file in /tmp, more than the memory: their words as written, and pages
#     out to swap (/proc/meminfo's swapouts); then a private map of a file a
#     quarter of the window read through twice (mmaptest bigpriv)
#   - 64-bit, -m 1536: from 1.5 GB, the same, the hogs 200 MB each and no
#     file under them
#   - 64-bit, -m 2048: past 1.75 GB, c4pc says it lays the machine out in
#     1792 MB: from 1.75 GB, ash forks
#   - 64-bit, -m 2048 --all-memory: all 2048 MB, a window from 2 GB (no 32-bit
#     programs there), ash forks (until P5, user addresses physical, fork
#     refused)
#   - 64-bit, -m 768: a window from 768 MB
#   - an older kernel (FORKMEM_OLD=its c4ix.c4r, one from before two-page
#     directories): -m 512 forks, -m 1024 physical, as it always was
#   - 32-bit, -m 1024: unchanged, ash forks
# Needs c4pc-host64w, c4ix.c4r and .c4pc/disk64 (make .c4pc/disk64.tar),
# c4pc-host with the images' 32-bit disk and kernel, and e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
I=${C4PC_IMAGES:-src/c4bb/images}
W=.c4pc/forkmem; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r .c4pc/disk64 c4pc-host $I/disk $I/c4ix32.c4r; do
  [ -e $f ] || { echo "test-c4pc-forkmem: $f is not built (make .c4pc/disk64.tar c4pc-host c4bb-images)"; exit 1; }
done
command -v mke2fs > /dev/null || { echo "test-c4pc-forkmem: no e2fsprogs"; exit 1; }
# the 64-bit disk with forkmem-hog.c, built against its C library
cp -rs "$(realpath .c4pc/disk64)" $W/d64
./c4sc-host compile -O -c -I src/c4ix/libc/include src/c4ix/tests/forkmem-hog.c $W/hog.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink $W/hog.c4o -l .c4pc/d64/lib/libc.c4s -o $W/d64/forkmem-hog.c4r > $W/ln.txt 2>&1 ||
  { cat $W/cc.txt $W/ln.txt; echo "test-c4pc-forkmem: FAILED (no forkmem-hog.c4r)"; exit 1; }
printf 'wait 3\nash -c "echo forked-\\$(echo yes)"\nexit\n' > $W/in.txt
run () {   # NAME ARGS...: a boot, its output in $W/NAME.txt
  local n=$1; shift
  timeout 900 "$@" < $W/in.txt > $W/$n.txt 2>&1
  tr -d '\r' < $W/$n.txt > $W/$n.t && mv $W/$n.t $W/$n.txt
}
has () { grep -qaF -- "$2" $W/$1.txt; }
show () { grep -a "uses 1792\|MB of memory\|^mmu: user\|^mmu: memory\|fork\|bigmap\|forktest" $W/$1.txt | grep -v "^ash -c\|^mmaptest\|^forktest$" | head -4 | tr '\n' ' '; }
# a disk with a file of MB of random bytes (none of it a hole, so that its
# copy in /tmp takes that much memory), for the fill and mmaptest bigpriv
big () {   # NAME MB: the disk $W/NAME.img
  rm -rf $W/bd; mkdir -p $W/bd
  head -c $2M /dev/urandom > $W/bd/big
  mke2fs -q -t ext2 -b 4096 -d $W/bd $W/$1.img $(( $2 + 32 ))M
  rm -rf $W/bd
}
H64="./c4pc-host64w -s -c 400000000000 --mmu"
hogmb () { [ $1 = 1024 ] && echo 400 || echo 200; }
for m in 1024 1536; do
  big big$m $(( (2048 - m) / 4 ))
  h=$(hogmb $m)
  fill=; unfill=; [ $m = 1024 ] && fill='cp /mnt/a/big /tmp/fill' && unfill='rm /tmp/fill'
  printf '%s\n' 'wait 3' 'ash -c "echo forked-$(echo yes)"' 'forktest' 'mount hd0 /mnt/a' "$fill" \
    "ash -c \"/forkmem-hog.c4r $h 1 & /forkmem-hog.c4r $h 2; wait\"" 'cat /proc/meminfo' "$unfill" \
    "mmaptest bigpriv /mnt/a/big" 'umount /mnt/a' 'exit' > $W/in$m.txt
  timeout 1800 $H64 -m $m --swap 1024 --disk $W/big$m.img -d $W/d64 c4ix.c4r < $W/in$m.txt > $W/m$m.txt 2>&1
  tr -d '\r' < $W/m$m.txt > $W/m$m.t && mv $W/m$m.t $W/m$m.txt
  rm -f $W/big$m.img
done
run m2048 $H64 -m 2048 -d $W/d64 c4ix.c4r
run all $H64 -m 2048 --all-memory -d $W/d64 c4ix.c4r
run m768 $H64 -m 768 -d $W/d64 c4ix.c4r
run k32 ./c4pc-host --mmu -m 1024 -d $I/disk $I/c4ix32.c4r
# (each window to 512 GB: its MB from a base of B MB)
win () { echo $(( 524288 - $1 )); }
for m in 1024 1536; do
  w=$(win $m)
  ! has m$m "uses 1792 MB" && has m$m "c4ix: $m MB of memory" && ok "64-bit, -m $m: all $m MB, no layout message" || bad "64-bit, -m $m: $(show m$m)"
  has m$m "mmu: user addresses are $w MB from 0x$(printf %08x $(( m * 1048576 )))" && has m$m "mmu: three levels of tables, a space to 512 GB" && ok "... three levels, a $w MB window from $m MB" || bad "64-bit, -m $m: the window ($(grep -a "^mmu: user\|^mmu: memory" $W/m$m.txt))"
  has m$m "forked-yes" && ! has m$m "can't fork" && ok "... ash forks" || bad "64-bit, -m $m: ash's fork ($(grep -a fork $W/m$m.txt | head -2 | tr '\n' ' '))"
  f=$(( (2048 - m) / 4 )); h=$(hogmb $m)
  has m$m "bigmap: a private map of $f MB: as read() has it, twice: yes" && ok "... a private map of $f MB, as read() has it" || bad "64-bit, -m $m: mmaptest bigpriv ($(grep -a "bigmap\|mmaptest:" $W/m$m.txt | head -2 | tr '\n' ' '))"
  has m$m "hog $h 1: ok" && has m$m "hog $h 2: ok" && ok "... two hogs of $h MB at once: every word as written" || bad "64-bit, -m $m: the hogs ($(grep -a "^hog\|no map" $W/m$m.txt | head -2 | tr '\n' ' '))"
  if [ $m = 1024 ]; then
    so=$(grep -a "^swapouts " $W/m$m.txt | tail -1 | awk '{print $2}')
    [ "${so:-0}" -gt 0 ] && ok "... pages out to swap and back, every word as written ($so out)" || bad "64-bit, -m $m: no swap (swapouts '${so:-}')"
  fi
  has m$m "forktest: done" && has m$m "200 forks: failed 0, the heap's use flat 1" && ! has m$m "without the MMU" && ok "... forktest: 200 forks, none failed" || bad "64-bit, -m $m: forktest ($(grep -a "forks:\|forktest\|MMU" $W/m$m.txt | tail -3 | tr '\n' ' '))"
done
has m2048 "uses 1792 MB of this machine's 2048 MB" && has m2048 "c4ix: 1792 MB of memory" && ok "64-bit, -m 2048: laid out in 1792 MB, and says so" || bad "64-bit, -m 2048: $(show m2048)"
has m2048 "mmu: user addresses are $(win 1792) MB from 0x70000000" && has m2048 "forked-yes" && ok "... a window from 1.75 GB, ash forks" || bad "64-bit, -m 2048: $(show m2048)"
has all "c4ix: 2048 MB of memory" && has all "mmu: user addresses are $(win 2048) MB from 0x80000000" && has all "no 32-bit programs" && has all "forked-yes" && ! has all "can't fork" &&
  ok "--all-memory, -m 2048: all of it, a window from 2 GB (no 32-bit programs), ash forks" || bad "--all-memory: $(show all)"
! has m768 "uses 1792" && has m768 "mmu: user addresses are $(win 768) MB from 0x30000000" && has m768 "forked-yes" && ok "64-bit, -m 768: the window from 768 MB, ash forks" || bad "64-bit, -m 768: $(show m768)"
has k32 "c4ix: 1024 MB of memory" && has k32 "forked-yes" && ! has k32 "uses 1792" && ok "32-bit, -m 1024: unchanged, ash forks" || bad "32-bit, -m 1024: $(show k32)"
if [ -n "${FORKMEM_OLD:-}" ]; then
  run old512 $H64 -m 512 -d .c4pc/disk64 $FORKMEM_OLD
  run old1024 $H64 -m 1024 -d .c4pc/disk64 $FORKMEM_OLD
  has old512 "forked-yes" && has old512 "mmu: user addresses are 512 MB from 0x20000000" && ok "an older kernel, -m 512: its window, ash forks" || bad "older kernel, -m 512: $(show old512)"
  has old1024 "memory reaches past 0x30000000: user addresses are physical" && has old1024 "c4ix-sh" && ok "an older kernel, -m 1024: physical, as it always was" || bad "older kernel, -m 1024: $(show old1024)"
fi
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/*.txt && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $W/*.txt | head -3; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4pc-forkmem: passed" || echo "test-c4pc-forkmem: FAILED (logs in $W)"
exit $fail
