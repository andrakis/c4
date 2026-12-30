#!/bin/bash
# test-c4pc-printf.sh -- c4pc's PRTF (src/c4pc/fmt.c) on widths, precisions
# and flags, on both words: src/c4pc/tests/printf-widths.c, compiled at 32 bits
# (c4cc32) for c4pc-host and at 64 (c4cc) for c4pc-host64w, each line
# checked against what C prints for it (make test-c4pc-printf; seconds).
set -u
W=.c4pc/printf; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cat > $W/want.txt <<'END'
A[   42|  7|005|x|     6344|3%]
B[    1    2 ]
C[ K   0 12% 34%]
D[ab    |    cd|ef|9   ]
F[+5|ff|0000beef|       007]
E[   1|2   |abc]
END
./c4cc32 -o $W/pf32.c4r include/u0.h src/c4pc/tests/printf-widths.c > /dev/null || bad "c4cc32 compiles printf-widths.c"
./c4cc -o $W/pf64.c4r include/u0.h src/c4pc/tests/printf-widths.c > /dev/null || bad "c4cc compiles printf-widths.c"
for e in "c4pc-host pf32 32" "c4pc-host64w pf64 64"; do
  set -- $e
  timeout 60 ./$1 -m 32 $W/$2.c4r < /dev/null 2> /dev/null | grep -a '^[A-F]\[' > $W/$2.txt
  if cmp -s $W/want.txt $W/$2.txt; then ok "$1 ($3 bits): widths, precisions and flags as C prints them"
  else bad "$1 ($3 bits) prints them otherwise:"; diff $W/want.txt $W/$2.txt | head -12; fi
done
[ $fail = 0 ] && echo "test-c4pc-printf: OK" || { echo "test-c4pc-printf: FAILED"; exit 1; }
