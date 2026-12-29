#!/bin/bash
# test-c4ix-nonroot.sh -- what a user who is not root may do (plan-nonroot.md
# NR0): test-c4ix-nonroot.py at 32 bits (this tree's images) and at 64
# (.c4pc/disk64), at once; each one's report against test-c4ix-nonroot.txt,
# which says what a user is refused today (a line starting "32: " or "64: "
# is that width's alone). A step of plan-nonroot that
# changes what a user may do changes its lines there. Run by test-c4pc.sh,
# or alone (make test-c4ix-nonroot).
set -u
IMAGES=${NONROOT_IMAGES:-src/c4bb/images}
W=.c4pc/nonroot
T=src/c4pc/tests
rm -rf $W && mkdir -p $W
echo "  ---   a user who is not root (plan-nonroot NR0)"
runs="32"
if [ -x ./c4pc-host64w ] && [ -f .c4pc/disk64/c4ix.c4r ]; then runs="32 64"; else echo "  skip  64-bit (no c4pc-host64w or .c4pc/disk64)"; fi
for r in $runs; do
  NONROOT_IMAGES=$IMAGES timeout 900 python3 -I $T/test-c4ix-nonroot.py $r $W/$r.report > $W/$r.res 2>&1 < /dev/null &
done
wait
fail=0
for r in $runs; do
  cat $W/$r.res
  grep -q "the machine ended cleanly" $W/$r.res && ! grep -q "FAIL\|Traceback" $W/$r.res || fail=1
  if [ ! -f $W/$r.report ]; then echo "  FAIL  ($r) no report"; fail=1; continue; fi
  # the file's lines for this width: those with no "32: " or "64: " in
  # front, and this width's with it taken off
  sed -n -e '/^#/d' -e '/^[0-9][0-9]: /!p' -e "s/^$r: //p" $T/test-c4ix-nonroot.txt > $W/$r.want
  if diff -u $W/$r.want $W/$r.report > $W/$r.diff; then
    echo "  ok    ($r) what a user may do is test-c4ix-nonroot.txt's ($(wc -l < $W/$r.report) lines)"
  else
    echo "  FAIL  ($r) what a user may do changed (- the file, + this run):"
    grep '^[-+][^-+]' $W/$r.diff | sed 's/^/          /'
    fail=1
  fi
done
exit $fail
