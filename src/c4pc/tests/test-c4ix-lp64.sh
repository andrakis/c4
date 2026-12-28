#!/bin/bash
# test-c4ix-lp64.sh -- LP64 programs in C4IX (plan-lp64 L3).
# src/tests/lp64_hello.c built c4lc -mlp64 -DLP64_C4IX (its output by
# SYS_WRITE, no libc: there is no LP64 libc before L5), against its stub
# library src/tests/lp64_stub.c made a shared library, -fpic, at
# /lib/lp64/libstub.c4s, where c4rlink says an LP64 program's libraries
# are. On 64-bit C4IX (c4pc-host64w, the MMU, .c4pc/disk64):
#   - the LP64 hello against /lib/lp64/libstub.c4s, and linked whole: gcc
#     -m64 -fwrapv's lines (src/c4sp/tests/expected/lp64-hello.txt);
#   - the ILP64 build of both beside it, its library at /lib: int 8 bytes;
#   - an LP64 program whose /lib/lp64 library is an ILP64 one: refused by
#     the loader, saying so.
# On 32-bit C4IX (c4pc-host, the tree's images) the LP64 program is
# refused: it needs 64-bit C4IX. Run by test-c4pc.sh, or alone (make
# test-c4ix-lp64).
#   LP64_BITS=64   the 64-bit kernel alone
set -u
IMAGES=${LP64_IMAGES:-src/c4bb/images}
D64=${LP64_DISK64:-.c4pc/disk64}
W=.c4pc/lp64
E=src/c4sp/tests/expected/lp64-hello.txt
H=src/tests/lp64_hello.c S=src/tests/lp64_stub.c
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null; then echo "  skip  LP64 in C4IX (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src/lp64 $W/src/lib
lc () {   # lc ARGS...: c4lc for C4IX, or the run stops
  ./c4sc-host -c 4000000 compile -P -DLP64_C4IX "$@" > $W/cc.log 2>&1 ||
    { bad "c4lc $* did not compile"; tail -n 3 $W/cc.log; exit 1; }
}
ld () {   # ld ARGS...: c4rlink, or the run stops
  ./c4rlink "$@" > $W/ld.log 2>&1 || { bad "c4rlink $* did not link"; tail -n 3 $W/ld.log; exit 1; }
}
lc -mlp64 -c $H $W/h4.c4o
lc -mlp64 -c $S $W/s4.c4o
lc -mlp64 -fpic -c $S $W/s4p.c4o
lc -c $H $W/h3.c4o
lc -fpic -c $S $W/s3p.c4o
ld -r $W/s4p.c4o -o $W/src/lp64/libstub.c4s
ld -r $W/s3p.c4o -o $W/src/lib/libstub.c4s
ld $W/h4.c4o -l $W/src/lp64/libstub.c4s -o $W/src/hello4
ld $W/h4.c4o $W/s4.c4o -o $W/src/hello4s
ld $W/h3.c4o -l $W/src/lib/libstub.c4s -o $W/src/hello3
# linked against an LP64 libstubx.c4s; what /lib/lp64/libstubx.c4s holds
# at run time is the ILP64 one
cp $W/src/lp64/libstub.c4s $W/libstubx.c4s
ld $W/h4.c4o -l $W/libstubx.c4s -o $W/src/hellox
cp $W/src/lib/libstub.c4s $W/src/lp64/libstubx.c4s
chmod 755 $W/src/hello4 $W/src/hello4s $W/src/hello3 $W/src/hellox
mke2fs -q -t ext2 -b 4096 -d $W/src $W/disk.img 16M
# one part of a session: its lines, the prompts and the kernel's exit notes left out
part () { sed -n "/^== $1\$/,/^== /p" $2 | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited'; }
session () {   # session OUT PROGRAM...: each program from the disk, and its rc
  local o=$1 p; shift
  { echo 'mount hd0 /mnt/a'
    echo 'mkdir -p /lib/lp64; cp /mnt/a/lp64/libstub.c4s /lib/lp64/libstub.c4s; cp /mnt/a/lp64/libstubx.c4s /lib/lp64/libstubx.c4s; cp /mnt/a/lib/libstub.c4s /lib/libstub.c4s'
    for p in "$@"; do echo "echo \"== $p\""; echo "/mnt/a/$p"; echo 'echo "rc $?"'; done
    echo 'echo "== end"'; echo 'exit'; } > $o.in
}
BITS=${LP64_BITS:-32 64}
for k in $BITS; do
  o=$W/out$k.txt
  if [ $k = 64 ]; then
    session $o hello4 hello4s hello3 hellox
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $o.in 2>&1 | tr -d '\r' > $o
    for p in hello4 hello4s; do
      part $p $o > $W/got-$p.txt
      { cat $E; echo "rc 0"; } > $W/want.txt
      if cmp -s $W/want.txt $W/got-$p.txt; then
        ok "(64-bit kernel, MMU) $p: gcc -m64's lines$([ $p = hello4 ] && echo ', its library /lib/lp64/libstub.c4s' || echo ', linked whole')"
      else bad "(64-bit kernel) $p: not gcc -m64's lines (<: gcc, >: C4IX)"; diff $W/want.txt $W/got-$p.txt | grep '^[<>]' | head -6; fi
    done
    part hello3 $o > $W/got-hello3.txt
    grep -q '^sizeof(int) 8$' $W/got-hello3.txt && grep -q '^the library.s sizeof(struct pair) 24$' $W/got-hello3.txt &&
      grep -q '^rc 0$' $W/got-hello3.txt && ok "(64-bit kernel) the ILP64 build beside it, its library /lib/libstub.c4s: int 8 bytes" ||
      { bad "(64-bit kernel) the ILP64 build"; tail -n 4 $W/got-hello3.txt; }
    part hellox $o > $W/got-hellox.txt
    if grep -q 'needs /lib/lp64/libstubx.c4s, which is ILP64, and the program is LP64' $W/got-hellox.txt &&
       ! grep -q '^hello' $W/got-hellox.txt && ! grep -q '^rc 0$' $W/got-hellox.txt; then
      ok "(64-bit kernel) an LP64 program, an ILP64 library in /lib/lp64: refused ($(grep '^rc' $W/got-hellox.txt))"
    else bad "(64-bit kernel) an ILP64 library under an LP64 program was not refused"; tail -n 4 $W/got-hellox.txt; fi
  else
    session $o hello4s hello4
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $o.in 2>&1 | tr -d '\r' > $o
    for p in hello4s hello4; do
      part $p $o > $W/got32-$p.txt
      if grep -q 'is an LP64 program (c4lc -mlp64), which needs 64-bit C4IX' $W/got32-$p.txt &&
         ! grep -q '^hello' $W/got32-$p.txt && ! grep -q '^rc 0$' $W/got32-$p.txt; then
        ok "(32-bit kernel) $p: refused, it needs 64-bit C4IX ($(grep '^rc' $W/got32-$p.txt))"
      else bad "(32-bit kernel) $p was not refused as LP64"; tail -n 4 $W/got32-$p.txt; fi
    done
  fi
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
