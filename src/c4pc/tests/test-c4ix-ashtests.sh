#!/bin/bash
# test-c4ix-ashtests.sh -- C4IX's sh through Busybox's own ash tests
# (plan-shell.md, M6). src/c4ix/tests/shcompat/ash has
# the tests of Busybox 1.37.0's shell/ash_test that ash itself passes on
# C4IX (294 of 356; GPL-2.0, as Busybox: README there). Each NAME.tests is
# run on C4IX (c4pc-host --mmu, 32 and 64 bits, three machines at once) by
# sh as ash_test's run-all runs it -- "$THIS_SH ./NAME.tests 2>&1", in its
# directory -- and what it printed must be NAME.right. The names are those
# found there: two are shorter than Busybox's (the README there; mkpkg
# refuses a name an old C4IX cannot take, and src-32 holds these).
#
#   ash-known.txt  the tests sh does not pass yet, each with why; one that
#                  passes is a failure too, until it is taken off the list
#
# Run by test-c4pc.sh, or alone (make test-c4ix-ashtests). As
# test-c4ix-shcompat: SHC_SH32/SHC_SH64, SHC_IMAGES, SHC_D64, SHC_HOST32,
# SHC_HOST64, SHC_BITS, SHC_PARTS, SHC_ONLY="GROUP/NAME ...", SHC_WORK.
set -u
D=src/c4ix/tests/shcompat
A=$D/ash
IMAGES=${SHC_IMAGES:-src/c4bb/images}
D64=${SHC_D64:-.c4pc/disk64}
HOST32=${SHC_HOST32:-./c4pc-host}
HOST64=${SHC_HOST64:-./c4pc-host64w}
W=${SHC_WORK:-.c4pc/ashtests}
PARTS=${SHC_PARTS:-3}
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  ash tests (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W
names=$(cd $A && ls */*.tests | sed 's/\.tests$//')
if [ -n "${SHC_ONLY:-}" ]; then names=$(for n in $names; do case " $SHC_ONLY " in *" $n "*) echo $n;; esac; done); fi
ntest=$(echo $names | wc -w)
[ $ntest -gt 0 ] || { echo "  FAIL  ash tests: none"; exit 1; }

# the driver, run by ash: each test by sh, its output whole; one watchdog
# for the machine (the image's sh, which has kill) ends a test after 20 s.
# In the foreground, an sh that notes its id and execs it: started with &,
# it would have SIGINT and SIGQUIT ignored (ash's & without job control),
# which C4IX keeps across spawn and exec (test-c4ix-shcompat.sh)
cat > $W/d.sh << 'EOF'
export PATH=/mnt/a/bin:/bin:/usr/bin:/usr/busybox/mmu/bin:/usr/busybox/bin
: > /tmp/shc_pid
/bin/sh /mnt/a/wd.sh < /dev/null > /dev/null 2>&1 &
cd /mnt/a/t
for g in *; do
  [ -d /mnt/a/t/$g ] || continue
  cd /mnt/a/t/$g
  for t in *.tests; do
    echo "@@T $g/${t%.tests}"
    THIS_SH=sh /bin/sh -c 'echo $$ > /tmp/shc_pid; exec sh "$0"' ./$t < /dev/null > /tmp/o 2>&1
    cat /tmp/o
    echo "@@E"
    cd /mnt/a/t/$g
  done
done
: > /tmp/shc_done
echo "@@ end"
EOF
cat > $W/wd.sh << 'EOF'
last=
n=0
while :; do
  /usr/busybox/mmu/bin/sleep 2
  [ -f /tmp/shc_done ] && exit 0
  p=$(cat /tmp/shc_pid)
  if [ "$p" = "$last" ]; then n=$((n + 1)); else n=0; last=$p; fi
  if [ -n "$p" ] && [ $n -ge 10 ]; then kill -9 $p; n=0; fi
done
EOF

listed () { grep -v '^#' $D/ash-known.txt 2>/dev/null | awk -v n="$1" '$1 == n { f = 1 } END { exit !f }'; }

run () {   # run BITS
  local bits=$1 host dir img sh n k i ok=0 gap=0 bad=0 fixed=0 B=$W/$1
  if [ $bits = 32 ]; then host=$HOST32 dir=$IMAGES/disk img=$IMAGES/c4ix32.c4r sh=${SHC_SH32:-}
  else host=$HOST64 dir=$D64 img=$D64/c4ix.c4r sh=${SHC_SH64:-}; fi
  if [ ! -x $host ] || [ ! -f $img ]; then echo "  skip  ($bits-bit) ash tests (no $host or $img)"; return; fi
  mkdir -p $B/res
  i=0
  for n in $names; do
    k=$((i % PARTS)); mkdir -p $B/src$k/t/${n%/*}; cp $A/$n.tests $B/src$k/t/$n.tests; i=$((i + 1))
  done
  for k in $(seq 0 $((PARTS - 1))); do
    [ -d $B/src$k ] || continue
    cp $W/d.sh $W/wd.sh $B/src$k/
    if [ -n "$sh" ]; then mkdir -p $B/src$k/bin; cp "$sh" $B/src$k/bin/sh; chmod 755 $B/src$k/bin/sh; fi
    mke2fs -q -t ext2 -b 1024 -d $B/src$k $B/disk$k.img 8M
    # shutdown, not exit: a test may leave a task running, which would keep the machine up
    printf 'mount hd0 /mnt/a\n/bin/ash /mnt/a/d.sh < /dev/null 2>&1\nshutdown\n' |
      timeout 1500 $host --mmu -m 256 -d $dir --disk $B/disk$k.img $img 2>&1 | tr -d '\r' > $B/out$k.txt &
  done
  wait
  for k in $(seq 0 $((PARTS - 1))); do
    [ -f $B/out$k.txt ] || continue
    awk -v d=$B/res '/^@@ end$/ { exit } /^@@T / { split($2, a, "/"); if (f) close(f); f = d "/" a[1] "#" a[2]; printf "" > f; next } /^@@E$/ { if (f) close(f); f = ""; next } f { print >> f }' $B/out$k.txt
  done
  for n in $names; do
    r=$B/res/${n%/*}#${n#*/}
    if [ ! -f $r ]; then echo "  FAIL  ($bits-bit) $n: no answer (the machine stopped before it: $B/out*.txt)"; bad=$((bad + 1)); continue; fi
    # as run-all: libc's quotes in "invalid option" set aside
    if sed -e "/: invalid option /s:'::g" $r | cmp -s - $A/$n.right; then
      if listed $n; then echo "  FAIL  ($bits-bit) $n passes now: take it off ash-known.txt"; fixed=$((fixed + 1)); else ok=$((ok + 1)); fi
    elif listed $n; then gap=$((gap + 1))
    else
      echo "  FAIL  ($bits-bit) $n: sh's output (>) is not $n.right (<)"
      diff $A/$n.right <(sed -e "/: invalid option /s:'::g" $r) | grep '^[<>]' | head -10 | sed 's/^/          /'
      bad=$((bad + 1))
    fi
  done
  if [ $bad = 0 ] && [ $fixed = 0 ]; then echo "  ok    ($bits-bit) ash tests: $ok pass, $gap known not to"
  else echo "  FAIL  ($bits-bit) ash tests: $ok pass, $gap known not to; $bad failed, $fixed known passing"; fail=1; fi
}

echo "  ---   C4IX's sh through Busybox's ash tests ($ntest)"
for b in ${SHC_BITS:-32 64}; do run $b; done
[ $fail = 0 ] || { echo "  (the machines' sessions: $W/32/out*.txt, $W/64/out*.txt; outputs $W/*/res)"; exit 1; }
rm -rf $W/32/src* $W/64/src* $W/32/disk*.img $W/64/disk*.img
exit 0
