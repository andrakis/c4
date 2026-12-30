#!/bin/bash
# test-c4ix-packages.sh -- the desktop's Packages window (plan-pkggui P3):
# test-c4ix-packages.py at 32 bits (this tree's images) and at 64
# (.c4pc/disk64), at once. make test-c4ix-packages.
set -u
for t in mke2fs debugfs openssl python3; do command -v $t > /dev/null || { echo "  skip  the Packages window (no $t)"; exit 0; }; done
runs="32"
if [ -x ./c4pc-host64w ] && [ -f .c4pc/disk64/c4ix.c4r ]; then runs="32 64"; else echo "  skip  64-bit (no c4pc-host64w or .c4pc/disk64)"; fi
echo "  ---   the desktop's Packages window (plan-pkggui P3)"
for r in $runs; do
  timeout 1200 python3 -I src/c4pc/tests/test-c4ix-packages.py $r > .c4pc/packages-$r.res 2>&1 < /dev/null &
done
wait
fail=0
for r in $runs; do
  cat .c4pc/packages-$r.res
  grep -q "nothing faulted (root)" .c4pc/packages-$r.res && ! grep -q "FAIL\|Traceback" .c4pc/packages-$r.res || fail=1
done
# passed: the scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf .c4pc/packages-32 .c4pc/packages-64
[ $fail = 0 ] && echo "test-c4ix-packages: OK" || echo "test-c4ix-packages: FAILED"
exit $fail
