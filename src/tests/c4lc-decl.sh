#!/bin/sh
# c4lc-decl.sh: declarators c4lc takes as C does. A typedef's name in
# parentheses (NetSurf's utils/log.h) is the name: c4lc_typedef_paren.c
# with -DPAREN, `typedef int (adder_t)(int, int);`, makes the image that
# -DPLAIN, `typedef int adder_t(int, int);`, makes, in c4lc.lisp and in
# c4sc-host, and it runs. test-c4fc runs it.
set -e
T=src/tests/c4lc_typedef_paren.c
fail () { echo "c4lc-decl: $*"; exit 1; }
./c4sp src/c4sp/lisp/c4lc.lisp -DPAREN $T .decl_a.c4r > /dev/null || fail "c4lc.lisp: (NAME) refused"
./c4sp src/c4sp/lisp/c4lc.lisp -DPLAIN $T .decl_b.c4r > /dev/null || fail "c4lc.lisp: NAME refused"
cmp -s .decl_a.c4r .decl_b.c4r || fail "c4lc.lisp: (NAME) and NAME make different images"
if [ -x ./c4sc-host ]; then
  ./c4sc-host compile -DPAREN $T .decl_c.c4r > /dev/null || fail "c4sc-host: (NAME) refused"
  cmp -s .decl_a.c4r .decl_c.c4r || fail "c4sc-host's image is not c4lc.lisp's"
fi
out=$(./c4m load-c4r.c -- .decl_a.c4r 2>&1) || fail "it ran and failed: $out"
[ "$out" = "typedef (name): 5" ] || fail "it said: $out"
rm -f .decl_a.c4r .decl_b.c4r .decl_c.c4r
echo "c4lc-decl: a typedef's name in parentheses is the name"
