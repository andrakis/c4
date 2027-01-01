#!/bin/bash
# test-c4ix-shtools.sh -- plan-shtools' programs in C4IX, at 32 and 64 bits
# (make test-c4ix-shtools; test-c4pc.sh runs it too): pwd, kill and test as
# programs, the small text and file tools, the sums, and the archives and
# patch, each on fixed inputs (src/c4ix/tests/shtools.sh, run by /bin/ash).
# The script and its data (shtools.xz, shtools.zip: C4IX has nothing to
# make them) on an ext2 disk of their own, mounted at /mnt/a; the work in
# /tmp. The 32-bit kernel on the images' disk (c4pc-host), the 64-bit one on
# disk64 (c4pc-host64w).
#   SH_BITS=32   the 32-bit kernel alone, no 64-bit disk
set -u
cd "$(dirname "$0")/../../.."
I=${SH_IMAGES:-src/c4bb/images}
W=.c4pc/shtools
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
command -v mke2fs > /dev/null || { echo "test-c4ix-shtools: no mke2fs"; exit 1; }
NEED="c4pc-host $I/c4ix32.c4r $I/disk"
[ "${SH_BITS:-}" = 32 ] || NEED="$NEED c4pc-host64w c4ix.c4r .c4pc/disk64"
for f in $NEED; do [ -e $f ] || { echo "test-c4ix-shtools: $f is not built"; exit 1; }; done
rm -rf $W; mkdir -p $W/d
echo "  ---   pwd, kill, test, the small tools, the sums, the archives and patch"
cp src/c4ix/tests/shtools.sh src/c4ix/tests/shtools.xz src/c4ix/tests/shtools.zip $W/d/
mke2fs -q -t ext2 -b 4096 -d $W/d $W/data.img 8M || { echo "test-c4ix-shtools: mke2fs failed"; exit 1; }
run () {   # run NAME WHAT KERNEL HOST...: the script in a C4IX session; every check said ok
  local n=$1 what=$2 k=$3 off=$4; shift 4
  cp $W/data.img $W/$n.img
  printf '%s\n' 'wait 4' 'mount hd0 /mnt/a' "SHTOOLS_OFF='$off' ash /mnt/a/shtools.sh /tmp/shtools-w" 'umount /mnt/a' 'exit' > $W/$n.in
  timeout -k 5 600 "$@" --disk $W/$n.img $k < $W/$n.in 2>&1 | tr -d '\r' > $W/$n.out
  local s=$(grep -a '^shtools: ' $W/$n.out | tail -1)
  if [ -n "$s" ] && echo "$s" | grep -q ' 0 failed$' && ! grep -aq '^FAIL ' $W/$n.out; then ok "$what: ${s#shtools: }"
  else bad "$what: ${s:-no summary}"; grep -a '^FAIL ' $W/$n.out | head -12 | sed 's/^/        /'; fi
}
run k32 "32 bits" $I/c4ix32.c4r "" ./c4pc-host -s --mmu -m 64 -d $I/disk
if [ "${SH_BITS:-}" != 32 ]; then
  # the 64-bit disk's Busybox ILP64 (the default) or LP64 (PORTS_LP64=1, its
  # stamp .c4pc/d64-ports.id): ILP64's leaves out what is wrong there
  # (src/c4pc/busybox-ilp64-off.txt), which is checked to be absent
  if grep -qx 'PORTS_LP64=1' .c4pc/d64-ports.id 2> /dev/null; then m=LP64 off=
  else m=ILP64 off=$(grep -v '^#' src/c4pc/busybox-ilp64-off.txt | tr '\n' ' ' | sed 's/ *$//'); fi
  run k64 "64 bits ($m)" ./c4ix.c4r "$off" ./c4pc-host64w -s --mmu -m 128 -d .c4pc/disk64
fi
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
