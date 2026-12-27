#!/bin/bash
# test-c4ix-shcompat.sh -- C4IX's sh held to Busybox's ash, case by case
# (helios ~/gate/plans/plan-shell.md, M0). Each case of
# src/c4ix/tests/shcompat/cases.txt is run on C4IX (c4pc-host --mmu) by its
# sh and by ash, at 32 and at 64 bits, the cases shared out among a few
# machines at once. A case's record is what it printed on stdout (its file's
# name made CASE), whether it printed anything on stderr, and its exit
# status: sh's must be ash's.
#
#   differ.txt  cases where sh is meant to differ from ash (ksh's last
#               pipeline stage, a builtin ash lacks): sh's record is held to
#               pins/NAME.txt instead
#   gaps.txt    cases sh does not pass yet, each with the milestone that
#               mends it; "NAME 32" or "NAME 64" for one width alone. A gap
#               that passes is a failure too, until it is taken off the list
#
# Run by test-c4pc.sh, or alone (make test-c4ix-shcompat). For working on
# the shell without rebuilding images:
#   SHC_SH32=FILE SHC_SH64=FILE  an sh to test in place of the images' /bin/sh
#                 (put first on PATH from the case disk)
#   SHC_IMAGES=DIR SHC_D64=DIR SHC_HOST32=EXE SHC_HOST64=EXE  another tree's
#   SHC_BITS="32 64"  SHC_PARTS=3  SHC_ONLY="NAME ..."  SHC_WORK=DIR
#   SHC_KEEP=1    the records of every case, not only the failures, in DIR
set -u
D=src/c4ix/tests/shcompat
IMAGES=${SHC_IMAGES:-src/c4bb/images}
D64=${SHC_D64:-.c4pc/disk64}
HOST32=${SHC_HOST32:-./c4pc-host}
HOST64=${SHC_HOST64:-./c4pc-host64w}
W=${SHC_WORK:-.c4pc/shcompat}
PARTS=${SHC_PARTS:-3}
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  shcompat (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/all

# the cases, a file each
awk -v d=$W/all '/^### /{ if (f) close(f); f=d "/" $2 ".sh"; next } f { print > f }' $D/cases.txt
if [ -n "${SHC_ONLY:-}" ]; then
  for f in $W/all/*.sh; do case " $SHC_ONLY " in *" $(basename $f .sh) "*) ;; *) rm $f;; esac; done
fi
names=$(cd $W/all && ls *.sh 2> /dev/null | sed 's/\.sh$//')
ncase=$(echo $names | wc -w)
[ $ncase -gt 0 ] || { echo "  FAIL  shcompat: no cases"; exit 1; }

# The driver, run by ash: each case under sh, then ash, its stdout and
# stderr apart. One watchdog for the machine (the image's own sh, which
# has kill): a case still running after about 100 s (45 rounds of 2 s and
# more) is killed, and says so. ash needs 67 for subst_1mb at 32 bits;
# until 2026-12-27 the limit was 30 s, and that case passed only because
# sh's run of it ran out of time too.
# Each case runs in the foreground, an sh that notes its id and execs it:
# a background one would start with SIGINT and SIGQUIT ignored (POSIX's
# & without job control, which ash does), and C4IX keeps an ignored
# signal across spawn and exec, so no case could trap them.
cat > $W/d.sh << 'EOF'
B=/usr/busybox/mmu/bin
export PATH=/mnt/a/bin:/bin:/usr/bin:$B:/usr/busybox/bin
: > /tmp/shc_pid
/bin/sh /mnt/a/wd.sh < /dev/null > /dev/null 2>&1 &
cd /mnt/a/p
for f in *.sh; do
  n=${f%.sh}
  for s in sh ash; do
    rm -f /tmp/shc_to
    echo "@@ $n $s"
    SH_T=$s /bin/sh -c 'echo $$ > /tmp/shc_pid; exec "$0" "$1"' $s $f < /dev/null > /tmp/o 2> /tmp/e
    rc=$?
    cat /tmp/o
    echo "@@stderr"
    cat /tmp/e
    [ -f /tmp/shc_to ] && echo "@@timeout"
    echo "@@rc $rc"
    cd /mnt/a/p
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
  if [ -n "$p" ] && [ $n -ge 45 ]; then : > /tmp/shc_to; kill -9 $p; n=0; fi
done
EOF

# a record: stdout, "@@stderr some|none", "@@timeout", "@@rc N"
record () {   # record FILE CASE
  awk -v c="$2" '
    /^@@stderr$/ { e = 1; next }
    /^@@timeout$/ { to = 1; next }
    /^@@rc / { rc = $0; next }
    !e { gsub(c "\\.sh", "CASE"); print; next }
    e { some = 1 }
    END { print "@@stderr " (some ? "some" : "none"); if (to) print "@@timeout"; print rc }' "$1"
}
listed () {   # listed FILE NAME BITS: NAME is on the list, for BITS or both
  grep -v '^#' "$1" 2>/dev/null | awk -v n="$2" -v b="$3" '$1 == n && ($2 == "" || $2 == b || $2 !~ /^(32|64)$/) { f = 1 } END { exit !f }'
}

run () {   # run BITS
  local bits=$1 k host img dir sh n ok=0 gap=0 meant=0 bad=0 fixed=0 want got
  if [ $bits = 32 ]; then host=$HOST32 dir=$IMAGES/disk img=$IMAGES/c4ix32.c4r sh=${SHC_SH32:-}
  else host=$HOST64 dir=$D64 img=$D64/c4ix.c4r sh=${SHC_SH64:-}; fi
  if [ ! -x $host ] || [ ! -f $img ] || [ ! -f $dir/c4ix-busybox-mmu.c4r ]; then
    echo "  skip  ($bits-bit) shcompat (no $host, $img or busybox-mmu)"; return
  fi
  local B=$W/$bits
  mkdir -p $B/res
  local i=0
  for n in $names; do
    k=$((i % PARTS)); mkdir -p $B/src$k/p; cp $W/all/$n.sh $B/src$k/p/; i=$((i + 1))
  done
  for k in $(seq 0 $((PARTS - 1))); do
    [ -d $B/src$k ] || continue
    cp $W/d.sh $W/wd.sh $B/src$k/
    if [ -n "$sh" ]; then mkdir -p $B/src$k/bin; cp "$sh" $B/src$k/bin/sh; chmod 755 $B/src$k/bin/sh; fi
    mke2fs -q -t ext2 -b 1024 -d $B/src$k $B/disk$k.img 8M
    printf 'mount hd0 /mnt/a\n/bin/ash /mnt/a/d.sh < /dev/null 2>&1\nexit\n' |
      timeout 1500 $host --mmu -m 256 -d $dir --disk $B/disk$k.img $img 2>&1 | tr -d '\r' > $B/out$k.txt &
  done
  wait
  for k in $(seq 0 $((PARTS - 1))); do
    [ -f $B/out$k.txt ] || continue
    awk -v d=$B/res '/^@@ end$/ { exit } /^@@ [^ ]+ (sh|ash)$/ { f = d "/" $2 "." $3; printf "" > f; next } f { print >> f }' $B/out$k.txt
  done
  for n in $names; do
    if [ ! -f $B/res/$n.sh ] || [ ! -f $B/res/$n.ash ]; then
      echo "  FAIL  ($bits-bit) $n: no answer (the machine stopped before it: $B/out*.txt)"; bad=$((bad + 1)); continue
    fi
    got=$(record $B/res/$n.sh $n)
    if listed $D/differ.txt $n $bits; then want=$(cat $D/pins/$n.txt 2>/dev/null); m=1; else want=$(record $B/res/$n.ash $n); m=0; fi
    if [ "$got" = "$want" ]; then
      if listed $D/gaps.txt $n $bits; then
        echo "  FAIL  ($bits-bit) $n passes now: take it off gaps.txt"; fixed=$((fixed + 1))
      elif [ $m = 1 ]; then meant=$((meant + 1)); else ok=$((ok + 1)); fi
    elif listed $D/gaps.txt $n $bits; then gap=$((gap + 1))
    else
      echo "  FAIL  ($bits-bit) $n: sh's record (<) is not $([ $m = 1 ] && echo "its pin" || echo "ash's") (>)"
      diff <(echo "$got") <(echo "$want") | grep '^[<>]' | head -12 | sed 's/^/          /'
      bad=$((bad + 1))
    fi
  done
  if [ $bad = 0 ] && [ $fixed = 0 ]; then
    echo "  ok    ($bits-bit) shcompat: $ok cases as ash, $meant as pinned, $gap known gaps"
  else
    echo "  FAIL  ($bits-bit) shcompat: $ok as ash, $meant as pinned, $gap known gaps; $bad failed, $fixed gaps passing"
    fail=1
  fi
}

echo "  ---   C4IX's sh against Busybox's ash ($ncase cases)"
for b in ${SHC_BITS:-32 64}; do run $b; done
[ $fail = 0 ] || { echo "  (the machines' sessions: $W/32/out*.txt, $W/64/out*.txt; records $W/*/res)"; exit 1; }
[ "${SHC_KEEP:-}" = 1 ] || rm -rf $W/32/src* $W/64/src* $W/32/disk*.img $W/64/disk*.img
exit 0
