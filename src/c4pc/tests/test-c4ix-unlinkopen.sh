#!/bin/bash
# test-c4ix-unlinkopen.sh -- unlink of a file that is open, in RAM (/tmp) and
# on an ext2 disk, at 32 and 64 bits (make test-c4ix-unlinkopen; test-c4pc.sh
# runs it too): its name goes, and it stays for those that have it open till
# the last close, as POSIX has it (src/c4ix/tests/unlinkopen.c). It was
# EBUSY: PostgreSQL's postmaster, ending, could not unlink its pid file while
# pg_ctl had it open to look, and pg_ctl said "server does not shut down"
# though the server had gone (plan-cepg P5). The 32-bit program on the 32-bit
# kernel (c4pc-host, the images' c4ix32.c4r) and on the 64-bit one through
# compat32, the 64-bit program on the 64-bit kernel (c4pc-host64w); each
# disk checked by e2fsck after, its orphans' inodes given back.
#   UO_BITS=32   the 32-bit kernel alone, no 64-bit disk
set -u
cd "$(dirname "$0")/../../.."
I=${UO_IMAGES:-src/c4bb/images}
K32=${UO_K32:-$I/c4ix32.c4r}
W=.c4pc/unlinkopen
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
command -v mke2fs > /dev/null && command -v e2fsck > /dev/null || { echo "test-c4ix-unlinkopen: no mke2fs or e2fsck"; exit 1; }
NEED="c4pc-host c4sc-host32 c4rlink32 $K32 $I/disk/c4ix-libc.c4s"
[ "${UO_BITS:-}" = 32 ] || NEED="$NEED c4pc-host64w c4ix.c4r c4sc-host c4rlink .c4pc/disk64 .c4pc/d64/lib/libc.c4s"
for f in $NEED; do [ -e $f ] || { echo "test-c4ix-unlinkopen: $f is not built"; exit 1; }; done
rm -rf $W; mkdir -p $W/d $W/lib
echo "  ---   unlink of an open file"
# the 32-bit program against the images' libc by its name in the machine
# (/lib/libc.c4s); the 64-bit one as disk64.sh links its own
cp $I/disk/c4ix-libc.c4s $W/lib/libc.c4s
./c4sc-host32 compile -O -fno-builtin -c -I src/c4ix/libc/include src/c4ix/tests/unlinkopen.c $W/u32.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/u32.c4o -l $W/lib/libc.c4s -o $W/d/uo32.c4r >> $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4ix-unlinkopen: FAILED (no 32-bit program)"; exit 1; }
if [ "${UO_BITS:-}" != 32 ]; then
  ./c4sc-host compile -O -fno-builtin -c -I src/c4ix/libc/include src/c4ix/tests/unlinkopen.c $W/u64.c4o > $W/cc.txt 2>&1 &&
    ./c4rlink $W/u64.c4o -l .c4pc/d64/lib/libc.c4s -o $W/d/uo64.c4r >> $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4ix-unlinkopen: FAILED (no 64-bit program)"; exit 1; }
  # the 32-bit libc at /lib32 on the 64-bit disk, as lib32-32 puts it
  cp -rs "$(realpath .c4pc/disk64)" $W/root64
  mkdir -p $W/root64/lib32
  cp $I/disk/c4ix-libc.c4s $W/root64/lib32/libc.c4s
  cp $I/disk/c4ix-libc4ix.c4s $W/root64/lib32/libc4ix.c4s
fi
want () {   # want OUT DIR WHAT: every line for DIR
  local L=$1 d=$2
  if grep -q "^unlinkopen $d: unlink of an open file 0 (errno 0)$" $L &&
     grep -q "^unlinkopen $d: its name gone 1$" $L &&
     grep -q "^unlinkopen $d: read after 6 \[12345\]$" $L &&
     grep -q "^unlinkopen $d: written after, size 11$" $L &&
     grep -q "^unlinkopen $d: a new file by its name 1$" $L &&
     grep -q "^unlinkopen $d: the old one its own 1$" $L &&
     grep -q "^unlinkopen $d: the new one's bytes 1$" $L &&
     grep -q "^unlinkopen $d: 200 KB unlinked open, read back 1$" $L &&
     grep -q "^unlinkopen $d: unlinked while another task has it open 0 (errno 0), gone 1, its reader read it 1$" $L; then
    ok "$3, $d: its name gone, the file kept for those that have it open, a new one by its name; another task's"
  else
    bad "$3, $d:"; grep -a "^unlinkopen $d" $L | sed 's/^/        /'
  fi
}
run () {   # run NAME PROGRAM WHAT KERNEL HOST...: a disk of its own, the program on it, e2fsck after
  local n=$1 p=$2 what=$3 k=$4; shift 4
  mke2fs -q -t ext2 -b 4096 -d $W/d $W/$n.img 32M || { bad "$what: mke2fs"; return; }
  printf 'wait 4\nmount hd0 /mnt/a\n/mnt/a/%s /mnt/a\necho uo-status $?\nsync\nexit\n' $p > $W/$n.in
  timeout -k 5 300 "$@" --disk $W/$n.img $k < $W/$n.in 2>&1 | tr -d '\r' > $W/$n.out
  want $W/$n.out /tmp "$what"
  want $W/$n.out /mnt/a "$what"
  grep -q '^uo-status 0' $W/$n.out || bad "$what: the program's status: $(grep -a '^uo-status' $W/$n.out)"
  if e2fsck -fn $W/$n.img > $W/$n.fsck 2>&1; then ok "$what: e2fsck finds the disk clean (the unlinked files' inodes and blocks given back)"
  else bad "$what: e2fsck:"; sed -n '1,12p' $W/$n.fsck | sed 's/^/        /'; fi
}
run k32 uo32.c4r "32 bits" $K32 ./c4pc-host -s --mmu -m 64 -d $I/disk
if [ "${UO_BITS:-}" != 32 ]; then
  run k64c uo32.c4r "32 bits on the 64-bit kernel" ./c4ix.c4r ./c4pc-host64w -s --mmu -m 128 -d $W/root64
  run k64 uo64.c4r "64 bits" ./c4ix.c4r ./c4pc-host64w -s --mmu -m 128 -d $W/root64
fi
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
