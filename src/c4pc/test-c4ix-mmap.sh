#!/bin/bash
# test-c4ix-mmap.sh -- mmap, munmap, mprotect, msync and madvise (plan-mmap.md;
# docs/c4ix-mmu.md, "mmap"). Run by test-c4pc.sh, or alone (make
# test-c4ix-mmap; make test-c4ix-mmap32 for 32 bits alone, no 64-bit disk).
#
# mmaptest (src/c4ix/libc/tests/mmaptest.c), line by line against
# mmaptest.txt, which is what the same program prints under Linux: anonymous
# maps, partial munmaps, mprotect, private and shared maps of a file, msync,
# what write() and read() of a mapped file see, ftruncate, pread and pwrite,
# /dev/zero, MAP_FIXED, madvise, the errors, /proc/self/maps; and with fork,
# what a child's maps are. At 32 bits and at 64:
#   - without the MMU, where a map is made at the call and fork is ENOSYS:
#     every line but the cases that need a child (prot:, fork:, procs:), or
#     two maps of a file to share their pages (share:);
#   - with it, on one processor and on two: every line. Maps made a page at
#     a time as they are touched, PROT kept to, munmap's holes refused; a
#     shared map one object of its file's that every process maps, so a
#     fork's child and another program see each other's stores at once.
# A child killed for a fault, as mmaptest's are meant to be, has the kernel
# say so on the console: those lines are not mmaptest's.
# MMAP_JS=1 (make test-c4ix-mmapjs): the same under libjs's cli.js instead,
# the other host's MMU, at 32 bits: with the MMU every case, and without.
#   MMAP_BITS=32   that size alone
set -u
IMAGES=${MMAP_IMAGES:-src/c4bb/images}
D64=${MMAP_DISK64:-.c4pc/disk64}
K32=${MMAP_K32:-$IMAGES/c4ix32.c4r}
W=.c4pc/mmap${MMAP_JS:+js}      # (the libjs runs' apart: make -j may run both at once)
EXP=src/c4ix/libc/tests/mmaptest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^mmaptest: start/,/^mmaptest: done/p' | grep -v -E '^c4ix: task [0-9]+ \(.*\): .*; killed$'; }
same () {   # same OUT WANT WHAT
  if cut_out "$1" | cmp -s - "$2"; then ok "$3"
  else bad "$3"; cut_out "$1" | diff - "$2" | head -${MMAP_LINES:-12}; fi
}
rm -rf $W && mkdir -p $W
echo "  ---   mmap"
grep -v -E '^(prot|fork|procs|share):' $EXP > $W/want-nofork.txt
printf '%s\n' 'wait 4' 'mmaptest /tmp/mm nofork' 'exit' > $W/in-nofork.txt
printf '%s\n' 'wait 4' 'mmaptest /tmp/mm' 'exit' > $W/in.txt
run () {   # run BITS IN OUT ARGS...: a session
  local bits=$1 in=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 8000000000 -d $D64 "$@" $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 8000000000 -d $IMAGES/disk "$@" $K32 < $in > $out 2>&1; fi
}
if [ -n "${MMAP_JS:-}" ]; then
  p=$IMAGES/disk/c4ix-mmaptest.c4r
  [ -f $p ] || bad "no $p"
  timeout 1200 node libjs/cli.js --mmu -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in.txt > $W/js-mmu.out 2>&1
  same $W/js-mmu.out $EXP "libjs, the MMU: every case"
  timeout 1200 node libjs/cli.js -m 64 -c 8000000000 -d $IMAGES/disk $K32 < $W/in-nofork.txt > $W/js-nommu.out 2>&1
  same $W/js-nommu.out $W/want-nofork.txt "libjs, no MMU: made at the call"
  [ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
  [ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
  exit 0
fi
for bits in ${MMAP_BITS:-32 64}; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-mmaptest.c4r; else p=$D64/c4ix-mmaptest.c4r; fi
  if [ ! -f $p ]; then bad "$bits bits: no $p"; continue; fi
  run $bits $W/in-nofork.txt $W/s$bits-nommu.out --no-mmu
  same $W/s$bits-nommu.out $W/want-nofork.txt "$bits bits, no MMU: made at the call"
  for cpus in 1 2; do
    c=""; [ $cpus = 2 ] && c="--cpus 2 --parallel"
    run $bits $W/in.txt $W/s$bits-mmu$cpus.out --mmu $c
    same $W/s$bits-mmu$cpus.out $EXP "$bits bits, the MMU, $cpus processor$([ $cpus = 2 ] && echo s): every case"
  done
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
