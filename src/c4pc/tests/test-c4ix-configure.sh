#!/bin/bash
# test-c4ix-configure.sh -- configure step 4
# (configure-investigation.md): C4IX's name for itself, as
# config.guess and config.sub take it, and c4configure, at 32 bits
# (c4pc-host --mmu, this tree's images) and at 64 (c4pc-host64w,
# .c4pc/disk64). Run by test-c4pc.sh, or alone (make test-c4ix-configure).
#
# - uname -s, -m and -o: C4IX, c4m32 or c4m64 (the VM's word size: C4IX's
#   programs are the C4 VM's on every host), C4IX;
# - /usr/share/misc/config.guess under ash: c4m32-unknown-c4ix or
#   c4m64-unknown-c4ix, and config.sub taking c4mNN-c4ix to it;
# - c4configure in a package whose build-aux/config.guess and config.sub
#   know no C4IX: both made /usr/share/misc's, then ./configure run by ash
#   with CONFIG_SHELL and SHELL /bin/ash, CC c99, Busybox's tools first on
#   PATH and the arguments given, its status c4configure's; and with a
#   stack a big configure needs: one that recurses 1000 deep (ash's 256 KB
#   default gives out near 600);
# - ulimit -s 4096 (RLIMIT_STACK, K9): read back by ash and by a child,
#   and the child's stack is that: it recurses 2500 deep.
#
# The tools are this tree's (CFG_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits).
set -u
IMAGES=${CFG_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/cfg
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  configure (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src/pk/build-aux
# a package's configure, as autoconf's uses config.guess and config.sub
cat > $W/src/pk/configure << 'EOF'
# (automake's have --disable-dependency-tracking: c4configure gives it)
echo "shell $CONFIG_SHELL $SHELL"
echo "cc $CC"
g=$($SHELL build-aux/config.guess)
echo "guess $g"
echo "sub $($SHELL build-aux/config.sub $g)"
echo "sed $(command -v sed)"
echo "args $*"
# /usr/share/misc/config.site (plan-buildtools.md T1): given, and what it says
echo "site $CONFIG_SITE"
. "$CONFIG_SITE"
echo "fcntl $ac_cv_func_fcntl lseek $ac_cv_func_lseek"
deep() { [ $1 -gt 0 ] && deep $(($1 - 1)); return 0; }
deep 1000 && echo "deep 1000"
exit 3
EOF
printf 'echo old-guess\n' > $W/src/pk/build-aux/config.guess
printf 'echo old-sub\n' > $W/src/pk/build-aux/config.sub
cat > $W/src/t.sh << 'EOF'
echo "uname $(uname -s) $(uname -m) $(uname -o)"
g=$(ash /usr/share/misc/config.guess)
echo "guess $g"
echo "sub $(ash /usr/share/misc/config.sub $(uname -m)-c4ix)"
cp -r /mnt/a/pk /tmp/pk && cd /tmp/pk
c4configure --prefix=/usr/local a b
echo "rc $?"
grep -c 'C4IX:\*' build-aux/config.guess
ulimit -s 4096
echo "ulimit $(ulimit -s) $(ash -c 'ulimit -s')"
ash -c 'deep() { [ $1 -gt 0 ] && deep $(($1 - 1)); return 0; }; deep 2500 && echo "deep 2500"'
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
{
  echo 'mount hd0 /mnt/a'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null > /tmp/o 2>&1'
  echo 'cat /tmp/o'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt

run () {   # run BITS: the session, then its lines against what they must be
  local bits=$1 o=$W/out$1.txt m=c4m$1 n
  printf '%s\n' "uname C4IX $m C4IX" "guess $m-unknown-c4ix" "sub $m-unknown-c4ix" \
    "c4configure: build-aux/config.guess: C4IX's" "c4configure: build-aux/config.sub: C4IX's" \
    "shell /bin/ash /bin/ash" "cc c99" "guess $m-unknown-c4ix" "sub $m-unknown-c4ix" \
    "sed /usr/busybox/mmu/bin/sed" "args --disable-dependency-tracking --prefix=/usr/local a b" \
    "site /usr/share/misc/config.site" "fcntl yes lseek yes" "deep 1000" "rc 3" "1" "ulimit 4096 4096" "deep 2500" > $W/want$bits.txt
  if [ $bits = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts (the console
  # does not echo the commands, which come on stdin)
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' > $W/got$bits.txt
  n=$(wc -l < $W/want$bits.txt)
  if cmp -s $W/want$bits.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) configure: uname, config.guess, config.sub and c4configure, $n lines"
  else
    echo "  FAIL  ($bits-bit) configure: not the lines wanted (<: wanted, >: C4IX)"
    diff $W/want$bits.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   uname, config.guess, config.sub and c4configure"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
