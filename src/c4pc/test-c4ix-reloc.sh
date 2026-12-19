#!/bin/bash
# test-c4ix-reloc.sh -- the loader's relocation pass made by the host
# (CX_RELOC, docs/accel.md 7) is the loader's C to the word, and what the
# loader keeps to load faster (a cached library's exports and data patches,
# the noted symbol patches, one walk of the symbols) loads programs as before
# (~/gate/plans/plan-noreloc.md).
#
# The kernel boots with --relocheck: each pass the op makes, the C makes too
# on a copy of what it started from, and the kernel says whether the two
# agree. In each session:
#   - ls, Busybox and vim load twice each (the second time from the cache of
#     libraries): every load must say "agree", none "differ", and each
#     program must do what it does;
#   - badls, ls with its last patch's place out of its code, must be
#     "damaged", by the op and by the C alike (the same patch);
#   - /lib/libc.c4s copied over itself: the next program reads it again
#     (a second pass over it), and runs.
# At 32 bits and at 64, with the MMU and without, on one processor and (with
# the MMU) on two; and once with the OS accelerators off (--no-osaccel),
# where the C runs alone.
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
# a disk of links to the images' own, and badls: ls with the place of its
# last patch made 0x7fffffff (out of its code and data, whatever its type)
mkdisk () {   # mkdisk SRC DST WORDBYTES
  local src=$1 dst=$2 wb=$3 t n d np off
  cp -rs "$(realpath $src)" $dst || return 1
  cp --remove-destination "$(realpath $src/c4ix-ls.c4r)" $dst/c4ix-badls.c4r && chmod u+w $dst/c4ix-badls.c4r
  t=d$wb
  n=$(od -An -t $t -j $((13 + wb)) -N $wb $dst/c4ix-badls.c4r | tr -d ' ')
  d=$(od -An -t $t -j $((13 + 2 * wb)) -N $wb $dst/c4ix-badls.c4r | tr -d ' ')
  np=$(od -An -t $t -j $((13 + 3 * wb)) -N $wb $dst/c4ix-badls.c4r | tr -d ' ')
  # header, code, 'D', data, 'P', the patches before the last, its type
  off=$((13 + 8 * wb + wb * n + wb + d + wb + 3 * wb * (np - 1) + wb))
  printf '\377\377\377\177' | dd of=$dst/c4ix-badls.c4r bs=1 seek=$off conv=notrunc 2> /dev/null
}
mkdisk $IMAGES/disk $W/disk32 4 || { bad "no scratch disk (32 bits)"; exit 1; }
[ "${RELOC_BITS:-32 64}" = 32 ] || mkdisk $D64 $W/disk64 8 || { bad "no scratch disk (64 bits)"; exit 1; }
{ echo 'wait 4'
  for i in 1 2; do
    echo 'ls / > /tmp/ls.txt; busybox wc -l < /tmp/ls.txt'
    echo 'busybox echo bb-ok'
    echo 'vim --version > /tmp/v.txt; busybox head -n 1 /tmp/v.txt'
  done
  echo 'badls /'
  echo 'busybox cp /lib/libc.c4s /tmp/libc.c4s'
  echo 'busybox cp /tmp/libc.c4s /lib/libc.c4s'
  echo 'busybox echo bb-new'
  echo 'vim --version > /tmp/v.txt; busybox head -n 1 /tmp/v.txt'
  echo 'exit'; } > $W/in.txt
run () {   # run BITS MMU CPUS OUT [HOSTFLAGS]: a session
  local bits=$1 mmu=$2 cpus=$3 out=$4 xf=${5:-} m="" c=""
  [ $mmu = 1 ] && m="--mmu"
  [ $cpus = 2 ] && c="--cpus 2 --parallel"
  if [ $bits = 64 ]; then timeout 900 $H64 -s -m 128 -c 40000000000 $m $c $xf -d $W/disk64 $K64 --relocheck < $W/in.txt > $out 2>&1
  else timeout 900 $H32 -s -m 64 -c 40000000000 $m $c $xf -d $W/disk32 $K32 --relocheck < $W/in.txt > $out 2>&1; fi
}
check () {   # check NAME OUT WANT: WANT is "agree" or "the C"
  local n=$1 out=$2 want=$3 t agree differ c vims bbs dmg libc
  t=$(tr -d '\r' < $out)
  agree=$(echo "$t" | grep -a -c "relocheck: .*: the op and the C agree")
  differ=$(echo "$t" | grep -a "relocheck: .*differ\|relocheck: .*not checked")
  c=$(echo "$t" | grep -a -c "relocheck: .*: no accelerator, the C")
  vims=$(echo "$t" | grep -a -c "^VIM - Vi IMproved")
  bbs=$(echo "$t" | grep -a -c "^bb-ok")
  dmg=$(echo "$t" | grep -a -c "loader: .*badls.* is damaged: a patch outside its code and data")
  [ "$want" = agree ] && libc=$(echo "$t" | grep -a -c "relocheck: /lib/libc.c4s: the op and the C agree") ||
    libc=$(echo "$t" | grep -a -c "relocheck: /lib/libc.c4s: no accelerator")
  [ -z "$differ" ] || { bad "$n: the op and the C differ"; echo "$differ" | head -5; return; }
  if [ "$want" = agree ]; then
    # vfsload, persist, sh, ls x2, busybox x2, vim x3, badls, and the
    # libraries (each one's first load, and each task's copy of its data)
    [ $agree -ge 12 ] && [ $c = 0 ] && ok "$n: $agree relocations, the op's and the C's the same" ||
      { bad "$n: $agree agreeing, $c by the C alone (want 12 or more, and 0)"; }
  else
    [ $c -ge 12 ] && [ $agree = 0 ] && ok "$n: $c relocations by the C, no accelerator" ||
      { bad "$n: $c by the C, $agree by the op (want 12 or more, and 0)"; }
  fi
  [ $vims = 3 ] && [ $bbs = 2 ] && ok "$n: vim and Busybox ran, from the cache too" || bad "$n: vim $vims of 3, Busybox $bbs of 2"
  [ $dmg = 1 ] && ok "$n: a patch out of its code: damaged" || bad "$n: badls said damaged $dmg times, not once"
  echo "$t" | grep -a -q "^bb-new" && [ $libc = 2 ] && ok "$n: libc copied over: read again, and runs" ||
    bad "$n: libc copied over: read $libc times, not 2; bb-new $(echo "$t" | grep -a -c '^bb-new')"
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
