#!/bin/bash
# test-c4ix-w32op.sh -- LW LWU SW SXW (95-98, docs/c4-32bit-access.md) in a
# C4IX program, where the MMU translates every access (mmu-loop.h, mmu.c):
# src/tests/c4lc_w32op.c built for C4IX (-DW32OP_C4IX), the opcodes put in
# by tools/opsub.py, run at 32 bits (c4pc-host, the tree's images) and at 64
# (c4pc-host64w, .c4pc/disk64). Its lines must be gcc's (the goldens
# src/tests/w32op.sh uses, which hold values across a page edge too); then
# a load in an unmapped page, a load across the edge into one and a store
# across it must each be a fault: the program stops there, killed. And the
# 32-bit program on the 64-bit kernel (compat32). Run by
# test-c4pc.sh, or alone (make test-c4ix-w32op).
#   W32OP_BITS=64   that size alone
set -u
IMAGES=${W32OP_IMAGES:-src/c4bb/images}
D64=${W32OP_DISK64:-.c4pc/disk64}
W=.c4pc/w32op
SITES=13        # the calls c4lc_w32op.c has, its C4IX part's three with them
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null; then echo "  skip  w32op in C4IX (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src $W/l64
cp $D64/c4ix-libc.c4s $W/l64/libc.c4s
build () {   # build BITS CC LINK LIBC
  local b=$1
  $2 -c 4000000 compile -P -fno-builtin -c -DW32OP_C4IX -I src/c4ix/libc/include src/tests/c4lc_w32op.c $W/w$b.c4o > $W/cc$b.log 2>&1 &&
    $3 $W/w$b.c4o -l $4 -o $W/a$b > $W/ld$b.log 2>&1 &&
    python3 -I tools/opsub.py -n $SITES $W/a$b $W/src/w32op$b > $W/sub$b.log 2>&1 && chmod 755 $W/src/w32op$b ||
    { bad "c4lc_w32op.c did not build at $b bits"; tail -n 3 $W/cc$b.log $W/ld$b.log $W/sub$b.log; return 1; }
}
BITS=${W32OP_BITS:-32 64}
for b in $BITS; do
  if [ $b = 32 ]; then build 32 ./c4sc-host32 ./c4rlink32 $IMAGES/build/lib/libc.c4s
  else build 64 ./c4sc-host ./c4rlink $W/l64/libc.c4s; fi
done
# the 32-bit program on the 64-bit kernel (compat32, c4pc-host64w's 32-bit
# engine) finds its libc at /lib32
[ -f $W/src/w32op32 ] && mkdir -p $W/src/lib32 && cp $IMAGES/build/lib/libc.c4s $W/src/lib32/libc.c4s
mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 16M
FAULTS="lw lwx swx"
run () {   # run KERNEL-BITS PROGRAM-BITS...: each program, then each fault, from the disk
  local k=$1 o=$W/out$1.txt f p n; shift
  { echo 'mount hd0 /mnt/a'
    [ $k = 64 ] && echo 'mkdir -p /lib32; cp /mnt/a/lib32/libc.c4s /lib32/libc.c4s; cp /mnt/a/lib32/libc.c4s /lib32/c4ix-libc.c4s'
    for p in "$@"; do
      echo "echo \"== all$p\""; echo "/mnt/a/w32op$p"; echo 'echo "rc $?"'
      for f in $FAULTS; do echo "echo \"== $f$p\""; echo "/mnt/a/w32op$p $f"; echo 'echo "rc $?"'; done
    done
    echo 'echo "== end"'; echo 'exit'; } > $W/in$k.txt
  if [ $k = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in$k.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in$k.txt 2>&1 | tr -d '\r' > $o
  fi
  # one part of the session: its lines, the prompts and the kernel's notes left out
  part () { sed -n "/^== $1\$/,/^== /p" $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited'; }
  for p in "$@"; do
    n="$p-bit program, $k-bit kernel, MMU"
    part all$p > $W/got$k-$p-all.txt
    { cat src/c4sp/tests/expected/c4lc-w32op-$p.txt; echo "rc 0"; } > $W/want$p-all.txt
    if cmp -s $W/want$p-all.txt $W/got$k-$p-all.txt; then ok "($n) LW LWU SW SXW: gcc's lines, page edges among them"
    else bad "($n) not gcc's lines (<: gcc, >: C4IX)"; diff $W/want$p-all.txt $W/got$k-$p-all.txt | grep '^[<>]' | head -6; fi
    for f in $FAULTS; do
      part $f$p > $W/got$k-$p-$f.txt
      if grep -q "^fault $f: before\$" $W/got$k-$p-$f.txt && ! grep -q "^fault $f: after" $W/got$k-$p-$f.txt &&
         ! grep -q '^rc [02]$' $W/got$k-$p-$f.txt && grep -q '^rc [0-9]' $W/got$k-$p-$f.txt; then
        ok "($n) $f: a fault where nothing is mapped ($(grep '^rc' $W/got$k-$p-$f.txt))"
      else bad "($n) $f: not a fault"; grep -v '^[a-z]* [+-]' $W/got$k-$p-$f.txt | tail -n 4; fi
    done
  done
}
for k in $BITS; do
  if [ $k = 32 ]; then [ -f $W/src/w32op32 ] && run 32 32
  else [ -f $W/src/w32op64 ] && run 64 64 $([ -f $W/src/w32op32 ] && echo 32); fi
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
