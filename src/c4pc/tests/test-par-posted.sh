#!/bin/bash
# test-par-posted.sh: test-posted.c on c4pc-host's threads (make test-par-posted)
set -u
W=.c4pc/par-posted; mkdir -p $W
truncate -s 1M $W/d.img
[ -x ./c4sc-host32 ] || make c4sc-host32 > $W/make.log 2>&1
rm -f $W/test-posted.c4r
./c4sc-host32 compile -O src/c4pc/tests/test-posted.c $W/test-posted.c4r > $W/cc.log 2>&1
out=$(timeout 120 ./c4pc-host --cpus 3 --parallel --disk $W/d.img $W/test-posted.c4r 2>&1)
if echo "$out" | grep -q "^test-posted: all [0-9]* had their own"; then echo "  ok    --parallel: ${out#test-posted: }"
else echo "  FAIL  --parallel: $out"; exit 1; fi
