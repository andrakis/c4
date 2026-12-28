#!/bin/bash
# test-c4ix-session.sh -- the desktop as a user (plan-nonroot.md NR3): the
# sessions of test-c4ix-session.py at 32 bits (this tree's images) and at 64
# (.c4pc/disk64), at once. Run by test-c4pc.sh, or alone (make test-c4ix-session).
set -u
for t in mke2fs debugfs; do command -v $t > /dev/null || { echo "  skip  session (no $t)"; exit 0; }; done
runs="32"
if [ -x ./c4pc-host64w ] && [ -f .c4pc/disk64/c4ix.c4r ]; then runs="32 64"; else echo "  skip  64-bit (no c4pc-host64w or .c4pc/disk64)"; fi
echo "  ---   the desktop as a user (plan-nonroot NR3)"
for r in $runs; do
  timeout 900 python3 -I src/c4pc/tests/test-c4ix-session.py $r > .c4pc/session-$r.res 2>&1 < /dev/null &
done
wait
fail=0
for r in $runs; do
  cat .c4pc/session-$r.res
  grep -q "the machine goes down" .c4pc/session-$r.res && ! grep -q "FAIL\|Traceback" .c4pc/session-$r.res || fail=1
done
exit $fail
