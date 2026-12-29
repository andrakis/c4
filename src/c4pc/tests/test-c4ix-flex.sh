#!/bin/bash
# test-c4ix-flex.sh -- flex built inside C4IX (plan-buildtools.md T2: make
# flex-built, .c4pc/built/flex/ix32) against the host's flex 2.6.4, byte for
# byte, in 32-bit C4IX (c4pc-host --mmu), C4IX's own m4 (make m4-built) the
# m4 it runs. Run alone: make test-c4ix-flex.
#
# The tree's scanners -- flex's own (ports/flex/src/scan.l), nsgenbind's two
# and libnslog's (ports/netsurf), atc's (games/bsdgames) when checked out --
# each through flex as is, and flex's own again with the flags of a fast
# table (-CF), a backing-up report (-b) and a reentrant scanner with its
# header (--reentrant --header-file): every file each run writes (the
# scanner, lex.backup, the header), what it says on stderr, and its status,
# are the host's. flex runs as "flex" on PATH on both sides, from the same
# folder, so its #line paths are alike. The reference is flex 2.6.4 as
# released, built here by the host's gcc from the same tree (ports/flex), not
# the host's own flex: a distribution's may carry its own patches (Ubuntu's
# 2.6.4-8 numbers its #line directives one higher than the release does).
set -u
IMAGES=${FLEX_IMAGES:-src/c4bb/images}
ST=.c4pc/built/flex/ix32
M4ST=.c4pc/built/m4/ix32
W=.c4pc/test-flex
fail=0
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "  skip  flex (no e2fsprogs)"; exit 0; }; done
v() { "$@" --version 2>/dev/null | head -1 | grep -o '[0-9][0-9.]*$'; }
if [ "$(v m4)" != 1.4.21 ] || ! command -v gcc > /dev/null; then
  echo "  skip  flex (the host's m4 $(v m4), gcc $(command -v gcc): the reference needs m4 1.4.21 and gcc)"
  exit 0
fi
[ -x $ST/usr/bin/flex ] || { echo "  FAIL  flex: no $ST/usr/bin/flex (make flex-built)"; exit 1; }
[ -x $M4ST/usr/bin/m4 ] || { echo "  FAIL  flex: no $M4ST/usr/bin/m4 (make m4-built)"; exit 1; }
rm -rf $W && mkdir -p $W/d/root $W/d/in $W/ref
# the reference flex: the release's, by gcc, with the release's times
(cd ports/flex && git ls-files -z | tar --null -cf - -T -) | tar -xf - -C $W/ref || exit 1
python3 -I src/c4pc/buildtools/mtimes.py ports/flex $W/ref > /dev/null || exit 1
(cd $W/ref && ./configure -q --disable-nls > ../ref.log 2>&1 && make -s -C src flex >> ../ref.log 2>&1) || { echo "  FAIL  flex: gcc's build of the reference ($W/ref.log)"; tail -5 $W/ref.log; exit 1; }
[ "$(v $W/ref/src/flex)" = 2.6.4 ] || { echo "  FAIL  flex: the reference says $(v $W/ref/src/flex)"; exit 1; }
cp -a $ST/. $W/d/root/
cp -a $M4ST/. $W/d/root/
n=0
add () {   # add FILE FLAGS...: a case, if FILE is there
  [ -f "$1" ] || return 0
  cp "$1" $W/d/in/c$n.l
  shift
  printf '%s\n' "$*" > $W/d/in/c$n.flags
  n=$((n + 1))
}
add ports/flex/src/scan.l
add ports/flex/src/scan.l -CF
add ports/flex/src/scan.l -b
add ports/flex/src/scan.l --reentrant --header-file=out.h
add ports/netsurf/libs/nsgenbind/src/nsgenbind-lexer.l
add ports/netsurf/libs/nsgenbind/src/webidl-lexer.l
add ports/netsurf/libs/libnslog/src/filter-lexer.l
add games/bsdgames/atc/lex.l
[ $n -ge 4 ] || { echo "  FAIL  flex: only $n scanners found"; exit 1; }
{
  echo 'cd /mnt/a || exit 1'
  i=0
  while [ $i -lt $n ]; do
    echo "mkdir -p out/c$i; (cd out/c$i && flex $(cat $W/d/in/c$i.flags) -o out.c ../../in/c$i.l > stderr 2>&1); echo \"c$i \$?\" >> out/status"
    i=$((i + 1))
  done
} > $W/d/t.sh
# the host's answers: the same script in the same folder
cp -r $W/d $W/host
(cd $W/host && mkdir -p out && tail -n +2 t.sh > th.sh && PATH=$PWD/../ref/src:$PATH bash th.sh > /dev/null 2>&1)
mke2fs -q -t ext2 -b 1024 -d $W/d $W/disk.img 64M
{
  echo 'mount hd0 /mnt/a'
  echo 'mkdir -p /mnt/a/out'
  echo 'PATH=/mnt/a/root/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null; echo "T-EXIT $?"'
  echo 'cd /'
  echo 'umount /mnt/a'
  echo 'exit'
} > $W/in.txt
t0=$(date +%s)
timeout 1500 ./c4pc-host --mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $W/session.txt
secs=$(( $(date +%s) - t0 ))
rm -rf $W/got && mkdir -p $W/got
debugfs -R "rdump /out $W/got" $W/disk.img > /dev/null 2>&1
rm -f $W/disk.img
echo "  ---   flex: C4IX's flex against gcc's build of the release ($secs s)"
if [ ! -f $W/got/out/status ]; then echo "  FAIL  flex: the session left no results ($W/session.txt)"; exit 1; fi
cmp -s $W/host/out/status $W/got/out/status || { echo "  FAIL  flex: statuses (<: host, >: C4IX)"; diff $W/host/out/status $W/got/out/status | head -10; fail=1; }
nf=0; bad=0
for f in $(cd $W/host/out && find . -type f ! -name status | sort); do
  if cmp -s $W/host/out/$f $W/got/out/$f; then nf=$((nf + 1)); else bad=$((bad + 1)); echo "  FAIL  flex: $f differs"; diff $W/host/out/$f $W/got/out/$f 2>&1 | head -6; fi
done
[ $bad = 0 ] || fail=1
[ $fail = 0 ] && echo "  ok    flex: $n scanners and flag sets, $nf files (scanners, headers, reports, stderr) gcc's flex's, byte for byte"
[ $fail = 0 ] && rm -rf $W
exit $fail
