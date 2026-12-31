#!/bin/bash
# test-gcc-maps -- gcc's C4 target writes source maps (plan-cegcc C0, c4-gcc c4-maps):
# tools/ce/gccmap-probe.c compiled at -O0, -O2 and -Os with -g and -g0, as objects and
# linked images, read by libjs/c4r.js (tools/ce/gccmap-check.mjs): the map's files,
# functions and rows; every marked line with a row at -O0; an inlined static's line
# inside its callers; and -g changing nothing but the trailer. Then the -O2 image
# imported by the code engine's importer, which ce-check passes. Needs C4_GCC.
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/gccmaps
G=${C4_GCC:-$HOME/opt/c4-gcc/bin/c4-elf-gcc}
[ -x "$G" ] || { echo "test-gcc-maps: no c4-elf-gcc (C4_GCC, plan-gccpkg)"; exit 1; }
rm -rf $W; mkdir -p $W/img
fail=0
F="-w -isystem src/c4ix/libc/include"
for lv in O0 O2 Os; do
  $G -$lv -g $F -c tools/ce/gccmap-probe.c -o $W/$lv.g.c4o 2> $W/$lv.log && $G -$lv -g0 $F -c tools/ce/gccmap-probe.c -o $W/$lv.c4o 2>> $W/$lv.log &&
  $G -$lv -g $F tools/ce/gccmap-probe.c -o $W/$lv.g.c4r 2>> $W/$lv.log && $G -$lv $F tools/ce/gccmap-probe.c -o $W/$lv.c4r 2>> $W/$lv.log ||
    { echo "  FAIL  gcc -$lv: $(head -3 $W/$lv.log)"; fail=1; }
done
echo "  ---   $($G -dumpfullversion) at $(readlink -f "$(dirname "$G")/..")"
[ $fail = 0 ] && { node tools/ce/gccmap-check.mjs $W || fail=1; }
# the importer and its checker on gcc's -O2 image
cp $W/O2.g.c4r $W/img/probe.c4r
if node tools/ce/ce-import.mjs -q --images $W/img --db $W/db --id 1 --compiler "gcc $($G -dumpfullversion)" --cflags '-O2 -g' > $W/import.out 2>&1 &&
   node tools/ce/ce-check.mjs $W/db --images $W/img > $W/check.out 2>&1; then
  echo "  ok    the -O2 image imported ($(tail -1 $W/import.out | sed 's/.*: 1 images, //'))"
  echo "  ok    ce-check passes it, image and map against c4r.js"
else
  echo "  FAIL  the -O2 image imported and checked"; tail -3 $W/import.out; grep FAIL $W/check.out | head -5; fail=1
fi
[ $fail = 0 ] && rm -rf $W && echo "test-gcc-maps: OK" || { echo "test-gcc-maps: FAILED ($W)"; exit 1; }
