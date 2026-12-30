#!/bin/bash
# test-c4ix-bison.sh -- GNU Bison built inside C4IX (plan-buildtools.md T3:
# make bison-built, .c4pc/built/bison/ix32) against bison 3.8.2 as
# released, built here by the host's gcc from the same tree (ports/bison),
# byte for byte, in 32-bit C4IX (c4pc-host --mmu). C4IX's bison runs
# C4IX's m4 (make m4-built); gcc's runs the host's m4 1.4.21, which
# test-c4ix-m4 holds C4IX's to. Run alone: make test-c4ix-bison.
#
# The tree's grammars -- bison's own (ports/bison/src/parse-gram.y),
# OpenDoas's parse.y, nsgenbind's and libnslog's parsers (ports/netsurf),
# atc's (games/bsdgames) when checked out -- each through bison -d, and
# parse.y again as yacc -d and with --report=all: every file each run
# writes (the parser, its header, the report), what it says on stderr,
# and its status. Both run as "bison" on PATH from the same folder, their
# skeletons from data/ in that folder (BISON_PKGDATADIR), so their #line
# paths are alike.
set -u
IMAGES=${BISON_IMAGES:-src/c4bb/images}
ST=.c4pc/built/bison/ix32
M4ST=.c4pc/built/m4/ix32
W=.c4pc/test-bison
fail=0
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "  skip  bison (no e2fsprogs)"; exit 0; }; done
v() { "$@" --version 2>/dev/null | head -1 | grep -o '[0-9][0-9.]*$'; }
if [ "$(v m4)" != 1.4.21 ] || ! command -v gcc > /dev/null; then
  echo "  skip  bison (the host's m4 $(v m4), gcc $(command -v gcc): the reference needs m4 1.4.21 and gcc)"
  exit 0
fi
[ -x $ST/usr/bin/bison ] || { echo "  FAIL  bison: no $ST/usr/bin/bison (make bison-built)"; exit 1; }
[ -x $M4ST/usr/bin/m4 ] || { echo "  FAIL  bison: no $M4ST/usr/bin/m4 (make m4-built)"; exit 1; }
rm -rf $W && mkdir -p $W/d/root $W/d/in $W/ref
# the reference bison: the release's, by gcc, with the release's times
(cd ports/bison && git ls-files -z | tar --null -cf - -T -) | tar -xf - -C $W/ref || exit 1
python3 -I src/c4pc/buildtools/mtimes.py ports/bison $W/ref > /dev/null || exit 1
(cd $W/ref && ./configure -q --disable-nls > ../ref.log 2>&1 && make -s -j${ARGUS_CORES:-2} -f c4/built-sources.mk c4-built-sources >> ../ref.log 2>&1 && make -s -j${ARGUS_CORES:-2} src/bison >> ../ref.log 2>&1) || { echo "  FAIL  bison: gcc's build of the reference ($W/ref.log)"; tail -5 $W/ref.log; exit 1; }
[ "$(v $W/ref/src/bison)" = 3.8.2 ] || { echo "  FAIL  bison: the reference says $(v $W/ref/src/bison)"; exit 1; }
mkdir -p $W/rb && cp $W/ref/src/bison $W/rb/bison
cp -a $ST/. $W/d/root/
cp -a $M4ST/. $W/d/root/
# the skeletons, the release's: data/ on both sides
cp -r ports/bison/data $W/d/data
n=0
add () {   # add PROG FILE FLAGS...: a case, if FILE is there
  local p=$1; shift
  [ -f "$1" ] || return 0
  cp "$1" $W/d/in/c$n.y
  shift
  printf '%s %s\n' "$p" "$*" > $W/d/in/c$n.cmd
  n=$((n + 1))
}
add bison ports/bison/src/parse-gram.y -d
add bison third_party/opendoas/parse.y -d
add yacc-y third_party/opendoas/parse.y -d
add bison third_party/opendoas/parse.y -d --report=all
add bison ports/netsurf/libs/nsgenbind/src/nsgenbind-parser.y -d
add bison ports/netsurf/libs/libnslog/src/filter-parser.y -d
add bison games/bsdgames/atc/grammar.y -d
[ $n -ge 4 ] || { echo "  FAIL  bison: only $n grammars found"; exit 1; }
{
  echo 'cd /mnt/a || exit 1'
  echo 'mkdir -p out'
  i=0
  while [ $i -lt $n ]; do
    set -- $(cat $W/d/in/c$i.cmd); p=$1; shift
    # yacc -y: bison's POSIX Yacc mode (the yacc script is bison -y)
    [ $p = yacc-y ] && set -- -y "$@"
    echo "mkdir -p out/c$i; (cd out/c$i && BISON_PKGDATADIR=../../data bison $* -o out.c ../../in/c$i.y > stderr 2>&1); echo \"c$i \$?\" >> out/status"
    i=$((i + 1))
  done
} > $W/d/t.sh
# the host's answers: the same script in the same folder, gcc's bison on
# PATH, in the C locale (C4IX's only: its quotes are 'x', not UTF-8's)
cp -r $W/d $W/host
(cd $W/host && tail -n +2 t.sh > th.sh && LC_ALL=C PATH=$PWD/../rb:$PATH M4=$(command -v m4) bash th.sh > /dev/null 2>&1)
mke2fs -q -t ext2 -b 1024 -N 16384 -d $W/d $W/disk.img 96M
{
  echo 'mount hd0 /mnt/a'
  echo 'PATH=/mnt/a/root/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin:/bin M4=/mnt/a/root/usr/bin/m4 ash /mnt/a/t.sh < /dev/null; echo "T-EXIT $?"'
  echo 'cd /'
  echo 'umount /mnt/a'
  echo 'exit'
} > $W/in.txt
t0=$(date +%s)
timeout 2400 ./c4pc-host --mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $W/session.txt
secs=$(( $(date +%s) - t0 ))
rm -rf $W/got && mkdir -p $W/got
debugfs -R "rdump /out $W/got" $W/disk.img > /dev/null 2>&1
rm -f $W/disk.img
echo "  ---   bison: C4IX's bison against gcc's build of the release ($secs s)"
if [ ! -f $W/got/out/status ]; then echo "  FAIL  bison: the session left no results ($W/session.txt)"; exit 1; fi
cmp -s $W/host/out/status $W/got/out/status || { echo "  FAIL  bison: statuses (<: gcc's, >: C4IX's)"; diff $W/host/out/status $W/got/out/status | head -10; fail=1; }
nf=0; bad=0
for f in $(cd $W/host/out && find . -type f ! -name status | sort); do
  if cmp -s $W/host/out/$f $W/got/out/$f; then nf=$((nf + 1)); else bad=$((bad + 1)); echo "  FAIL  bison: $f differs"; diff $W/host/out/$f $W/got/out/$f 2>&1 | head -6; fi
done
[ $bad = 0 ] || fail=1
[ $fail = 0 ] && echo "  ok    bison: $n grammars and flag sets, $nf files (parsers, headers, reports, stderr) gcc's bison's, byte for byte"
[ $fail = 0 ] && rm -rf $W
exit $fail
