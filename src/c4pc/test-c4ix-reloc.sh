#!/bin/bash
# test-c4ix-reloc.sh -- the loader's relocation pass made by the host
# (CX_RELOC, docs/accel.md 7) is the loader's C to the word (plan-noreloc).
# The kernel boots with --relocheck: each pass the op makes, the C makes too
# on a copy of what it started from, and the kernel says whether the two
# agree. ls, Busybox and vim load twice each (the second from the cache of
# libraries): every load must say "agree", none "differ", and each program
# must do what it does. At 32 bits and at 64, with the MMU and without, on
# one processor and (with the MMU) on two; and once with the OS
# accelerators off (--no-osaccel), where the C runs alone.
#   RELOC_BITS=32   that size alone (no 64-bit disk)
#   RELOC_IMAGES, RELOC_DISK64, RELOC_K32, RELOC_K64, RELOC_HOST32,
#   RELOC_HOST64: another tree's disks, kernels and hosts
set -u
IMAGES=${RELOC_IMAGES:-src/c4bb/images}
D64=${RELOC_DISK64:-.c4pc/disk64}
K32=${RELOC_K32:-.c4pc/kernel/c4ix32.c4r}
K64=${RELOC_K64:-c4ix.c4r}
H32=${RELOC_HOST32:-./c4pc-host}
H64=${RELOC_HOST64:-./c4pc-host64w}
W=${RELOC_SCRATCH:-.c4pc/reloc}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   the loader's relocation: the host's op against the C"
{ echo 'wait 4'
  for i in 1 2; do
    echo 'ls / > /tmp/ls.txt; busybox wc -l < /tmp/ls.txt'
    echo 'busybox echo bb-ok'
    echo 'vim --version > /tmp/v.txt; busybox head -n 1 /tmp/v.txt'
  done
  echo 'exit'; } > $W/in.txt
run () {   # run BITS MMU CPUS OUT [HOSTFLAGS]: a session
  local bits=$1 mmu=$2 cpus=$3 out=$4 xf=${5:-} m="" c=""
  [ $mmu = 1 ] && m="--mmu"
  [ $cpus = 2 ] && c="--cpus 2 --parallel"
  if [ $bits = 64 ]; then timeout 900 $H64 -s -m 128 -c 40000000000 $m $c $xf -d $D64 $K64 --relocheck < $W/in.txt > $out 2>&1
  else timeout 900 $H32 -s -m 64 -c 40000000000 $m $c $xf -d $IMAGES/disk $K32 --relocheck < $W/in.txt > $out 2>&1; fi
}
check () {   # check NAME OUT WANT: WANT is "agree" or "the C"
  local n=$1 out=$2 want=$3 t agree differ c vims bbs
  t=$(tr -d '\r' < $out)
  agree=$(echo "$t" | grep -a -c "relocheck: .*: the op and the C agree")
  differ=$(echo "$t" | grep -a "relocheck: .*differ\|relocheck: .*not checked")
  c=$(echo "$t" | grep -a -c "relocheck: .*: no accelerator, the C")
  vims=$(echo "$t" | grep -a -c "^VIM - Vi IMproved")
  bbs=$(echo "$t" | grep -a -c "^bb-ok")
  [ -z "$differ" ] || { bad "$n: the op and the C differ"; echo "$differ" | head -5; return; }
  if [ "$want" = agree ]; then
    # vfsload, persist, sh, ls x2, busybox x2, vim x2, and the libraries
    # (each library's first load, and each task's copy of its data)
    [ $agree -ge 12 ] && [ $c = 0 ] && ok "$n: $agree relocations, the op's and the C's the same" ||
      { bad "$n: $agree agreeing, $c by the C alone (want 12 or more, and 0)"; }
  else
    [ $c -ge 12 ] && [ $agree = 0 ] && ok "$n: $c relocations by the C, no accelerator" ||
      { bad "$n: $c by the C, $agree by the op (want 12 or more, and 0)"; }
  fi
  [ $vims = 2 ] && [ $bbs = 2 ] && ok "$n: vim and Busybox ran, twice each" || bad "$n: vim $vims, Busybox $bbs of 2"
}
for bits in ${RELOC_BITS:-32 64}; do
  for cfg in "1 1" "0 1" "1 2"; do
    set -- $cfg
    n="$bits bits, $([ $1 = 1 ] && echo MMU || echo no MMU), $2 processor$([ $2 = 2 ] && echo s)"
    out=$W/s$bits-m$1-c$2.out
    run $bits $1 $2 $out
    check "$n" $out agree
  done
done
out=$W/s32-noaccel.out
run 32 1 1 $out --no-osaccel
check "32 bits, MMU, --no-osaccel" $out "the C"
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
