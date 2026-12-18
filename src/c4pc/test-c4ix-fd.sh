#!/bin/bash
# test-c4ix-fd.sh -- what a descriptor was opened for is what it does
# (docs/c4ix-users.md, "Descriptors"). Run by test-c4pc.sh, or alone (make
# test-c4ix-fd).
#
# fdtest (src/c4ix/libc/tests/fdtest.c), line by line against fdtest.txt, at
# 32 bits and at 64: every way to write through a descriptor open to read,
# and to read through one open to write, as alice, as a setuid program of
# root's and as root, on files, pipes, FIFOs, terminals, a socket and the
# devices, and each opened again by /dev/fd/N; after it the files are as
# they were. In the RAM, with the MMU and without, and with the
# accelerators; on a disk; on a disk's files not read yet, which go a step
# at a time (fdtest steps), and debugfs's word that they did not change.
# Then the console's own descriptors.
set -u
IMAGES=${FD_IMAGES:-src/c4bb/images}
D64=${FD_DISK64:-.c4pc/disk64}
W=.c4pc/fd
EXP=src/c4ix/libc/tests/fdtest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^fdtest: start/,/^fdtest: done/p'; }
same () {   # same OUT WHAT
  if cut_out "$1" | cmp -s - $EXP; then ok "$2"
  else bad "$2"; cut_out "$1" | diff - $EXP | head -${FD_LINES:-12}; fi
}
rm -rf $W && mkdir -p $W
echo "  ---   descriptors: what each was opened for"
run () {   # run BITS IN OUT ARGS...: a session
  local bits=$1 in=$2 out=$3; shift 3
  if [ $bits = 64 ]; then timeout 900 ./c4pc-host64w -s -m 128 -c 8000000000 -d $D64 "$@" $D64/c4ix.c4r < $in > $out 2>&1
  else timeout 900 ./c4pc-host -s -m 64 -c 8000000000 -d $IMAGES/disk "$@" $IMAGES/c4ix32.c4r < $in > $out 2>&1; fi
}
printf '%s\n' 'wait 4' 'fdtest /tmp/fd' 'fdtest console' 'exit' > $W/ram-in.txt
STEPS="steps: a disk's big file, open to read: write: EBADF
steps: ... read: 200000
steps: ... what it read: 1
steps: ... write: EBADF
steps: open to write: read: EBADF
steps: ... write: 200000
steps: ... read: EBADF"
CONSOLE="console: F_GETFL's access: 2
console: F_GETFL's access: 2
console: F_GETFL's access: 2
fd0
console: a write to fd 0: 4
console: /dev/stdout again to write: ok"
for bits in 32 64; do
  if [ $bits = 32 ]; then p=$IMAGES/disk/c4ix-fdtest.c4r; else p=$D64/c4ix-fdtest.c4r; fi
  if [ ! -f $p ]; then bad "$bits bits: no $p"; continue; fi
  for f in --mmu --no-mmu --osaccel; do
    case $f in --osaccel) a="--mmu"; n="with the accelerators" ;; *) a="$f --no-accel --no-osaccel"; n=$f ;; esac
    run $bits $W/ram-in.txt $W/ram$bits$f.out $a
    same $W/ram$bits$f.out "$bits bits, in the RAM, $n"
  done
  c=$(tr -d '\r' < $W/ram$bits--mmu.out | sed -n '/^console: F_GETFL/,$p' | sed 's/^c4ix@[^$]*\$ //' | head -6)
  [ "$c" = "$CONSOLE" ] && ok "$bits bits: the console's descriptors are for both" || bad "$bits bits: the console's: $c"
  if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then bad "no e2fsprogs: no disk"; continue; fi
  img=$W/disk$bits.img
  rm -rf $W/src && mkdir -p $W/src/st
  head -c 900000 /dev/zero | tr '\0' A > $W/src/st/big
  head -c 900000 /dev/zero | tr '\0' B > $W/src/st/bigdrop
  chmod 644 $W/src/st/big; chmod 622 $W/src/st/bigdrop
  mke2fs -q -t ext2 -b 1024 -E root_owner=0:0 -d $W/src $img 16M
  printf 'sif %s uid 0\nsif %s gid 0\n' /st /st /st/big /st/big /st/bigdrop /st/bigdrop | debugfs -w -f - $img > /dev/null 2>&1
  printf '%s\n' 'wait 4' 'mount -o suid hd0 /mnt/a' 'fdtest steps /mnt/a/st' 'fdtest /mnt/a/fd' 'umount /mnt/a' 'exit' > $W/disk-in.txt
  run $bits $W/disk-in.txt $W/disk$bits.out --mmu --no-accel --no-osaccel --disk $img
  same $W/disk$bits.out "$bits bits, on a disk (mount -o suid)"
  s=$(tr -d '\r' < $W/disk$bits.out | grep -o 'steps: .*')
  [ "$s" = "$STEPS" ] && ok "$bits bits: a disk's big files, a step at a time" || { bad "$bits bits: a disk's big files"; diff <(echo "$s") <(echo "$STEPS") | head -${FD_LINES:-12}; }
  debugfs -R "dump /st/big $W/big$bits" $img 2> /dev/null; debugfs -R "dump /st/bigdrop $W/bigdrop$bits" $img 2> /dev/null
  cmp -s $W/big$bits $W/src/st/big && [ "$(head -c 200000 $W/bigdrop$bits | tr -d A | wc -c)" = 0 ] && [ "$(tail -c +200001 $W/bigdrop$bits | tr -d B | wc -c)" = 0 ] &&
    ok "$bits bits: the disk has the one as it was, and the other as written" || bad "$bits bits: the disk's big files are not what they should be"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$bits bits: e2fsck finds nothing wrong" || { bad "$bits bits: e2fsck"; tail -5 $W/fsck$bits.txt; }
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
