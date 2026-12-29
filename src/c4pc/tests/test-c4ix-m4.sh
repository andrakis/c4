#!/bin/bash
# test-c4ix-m4.sh -- GNU m4 built inside C4IX (plan-buildtools.md T1: make
# m4-built, .c4pc/built/m4/ix32) against the host's m4 1.4.21, byte for
# byte, in 32-bit C4IX (c4pc-host --mmu). Run alone: make test-c4ix-m4.
#
# 1. What bison and flex give m4: the host's bison 3.8.2 and flex 2.6.4 are
#    run, through an M4 wrapper that keeps each call's arguments and input,
#    on the tree's own grammars and scanners -- OpenDoas's parse.y,
#    nsgenbind's parser and lexers, atc's grammar and lexer (games/bsdgames,
#    when it is checked out). Paths in the arguments and the input are made
#    relative, bison's data as data/. C4IX's m4 runs each call as the host's did; its
#    output must be the host m4's for the same call.
# 2. m4's own examples (ports/m4/examples), each as m4 -I examples FILE
#    (all but three whose output is the machine's).
# 3. A frozen state: -F of the examples' macros, then -R of it.
# Every line of output and its status are compared; m4 runs as "m4" on
# PATH on both sides, so its messages name it alike.
set -u
IMAGES=${M4_IMAGES:-src/c4bb/images}
ST=.c4pc/built/m4/ix32
W=.c4pc/test-m4
fail=0
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "  skip  m4 (no e2fsprogs)"; exit 0; }; done
v() { "$@" --version 2>/dev/null | head -1 | grep -o '[0-9][0-9.]*$'; }
if [ "$(v m4)" != 1.4.21 ] || [ "$(v bison)" != 3.8.2 ] || [ "$(v flex)" != 2.6.4 ]; then
  echo "  skip  m4 (the host's m4 $(v m4), bison $(v bison), flex $(v flex): the reference needs m4 1.4.21, bison 3.8.2, flex 2.6.4)"
  exit 0
fi
[ -x $ST/usr/bin/m4 ] || { echo "  FAIL  m4: no $ST/usr/bin/m4 (make m4-built)"; exit 1; }
[ -d ports/m4/examples ] || { echo "  FAIL  m4: no ports/m4/examples (ports/m4 checked out?)"; exit 1; }
rm -rf $W && mkdir -p $W/d/rec $W/d/m4root $W/want $W/work
M4REAL=$(command -v m4)
DATA=$(bison --print-datadir)
R=$PWD/$W/d/rec
cat > $W/m4w << EOF
#!/bin/bash
n=\$(ls $R | grep -c '\.args\$' || true)
printf '%s\n' "\$@" > $R/call\$n.args
tee $R/call\$n.in | $M4REAL "\$@"
EOF
chmod +x $W/m4w
# 1. the calls
y () { [ -f "$1" ] && (cd $W/work && M4=$PWD/../m4w bison -d -o out.c "$OLDPWD/$1" > /dev/null 2>&1); }
l () { [ -f "$1" ] && (cd $W/work && M4=$PWD/../m4w flex -o out.c "$OLDPWD/$1" > /dev/null 2>&1); }
y third_party/opendoas/parse.y
y ports/netsurf/libs/nsgenbind/src/nsgenbind-parser.y
y ports/netsurf/libs/libnslog/src/filter-parser.y
y games/bsdgames/atc/grammar.y
l ports/netsurf/libs/nsgenbind/src/nsgenbind-lexer.l
l ports/netsurf/libs/nsgenbind/src/webidl-lexer.l
l ports/netsurf/libs/libnslog/src/filter-lexer.l
l games/bsdgames/atc/lex.l
calls=$(ls $R | grep -c '\.args$' || true)
[ "$calls" -ge 2 ] || { echo "  FAIL  m4: bison and flex made $calls m4 calls"; exit 1; }
cp -r $DATA $W/d/data
# (bison's input names its skeletons by the data folder's whole path too)
for a in $R/*.args $R/*.in; do sed -i "s|$DATA|data|g" $a; done
# 2. the examples, and 3. the frozen state
cp -r ports/m4/examples $W/d/examples
cp -a $ST/. $W/d/m4root/
{
  echo 'cd /mnt/a || exit 1'
  echo 'mkdir -p out'
  for a in $R/*.args; do
    n=$(basename $a .args)
    echo "m4 $(tr '\n' ' ' < $a)< rec/$n.in > out/$n.out 2>&1; echo \"$n \$?\" >> out/status"
  done
  # (not esyscmd.m4, file.m4 and misc.m4, whose output is the machine's:
  # its hostname, its /etc/group, its shell's message)
  for e in $(cd ports/m4/examples && ls *.m4 | grep -v -x -e esyscmd.m4 -e file.m4 -e misc.m4); do
    echo "m4 -I examples examples/$e < /dev/null > out/ex-$e.out 2>&1; echo \"ex-$e \$?\" >> out/status"
  done
  echo 'm4 -F out/f.m4f defs.m4 < /dev/null > out/f1.out 2>&1; echo "freeze $?" >> out/status'
  echo 'm4 -R out/f.m4f use.m4 < /dev/null > out/f2.out 2>&1; echo "reload $?" >> out/status'
} > $W/d/t.sh
# what the frozen state holds: macros, one pushed over another, a
# diversion and changed quotes
cat > $W/d/defs.m4 << 'EOF'
define(`twice', `$1$1')dnl
define(`three', `$1$1$1')dnl
pushdef(`twice', `[$1]')dnl
divert(1)diverted before the freeze
divert(0)dnl
changequote(`[', `]')dnl
EOF
cat > $W/d/use.m4 << 'EOF'
twice([ab]) popdef([twice])twice([ab]) three([c]) len([abc])
undivert(1)dnl
EOF
# the host's answers, the same script in the same folder
cp -r $W/d $W/host
(cd $W/host && tail -n +2 t.sh > th.sh && bash th.sh > /dev/null 2>&1)     # (t.sh less its cd /mnt/a)
mke2fs -q -t ext2 -b 1024 -N 16384 -d $W/d $W/disk.img 128M
{
  echo 'mount hd0 /mnt/a'
  echo 'PATH=/mnt/a/m4root/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null; echo "T-EXIT $?"'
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
echo "  ---   m4: C4IX's GNU m4 against the host's ($secs s)"
if [ ! -f $W/got/out/status ]; then echo "  FAIL  m4: the session left no results ($W/session.txt)"; exit 1; fi
cmp -s $W/host/out/status $W/got/out/status || { echo "  FAIL  m4: statuses (<: host, >: C4IX)"; diff $W/host/out/status $W/got/out/status | head -10; fail=1; }
nc=0; bad=0
for f in $W/host/out/*; do
  b=$(basename $f)
  [ $b = status ] && continue
  if cmp -s $f $W/got/out/$b; then nc=$((nc + 1)); else bad=$((bad + 1)); echo "  FAIL  m4: $b differs"; diff $f $W/got/out/$b 2>&1 | head -6; fi
done
[ $bad = 0 ] || fail=1
big=$(ls -S $W/host/rec/*.in | head -1); bigs=$(wc -c < $big)
[ $bad = 0 ] && echo "  ok    m4: $calls bison and flex calls (the biggest $bigs bytes in), $(ls $W/host/out/ex-* | wc -l) examples and a frozen state: $nc outputs the host's, byte for byte"
[ $fail = 0 ] && rm -rf $W
exit $fail
