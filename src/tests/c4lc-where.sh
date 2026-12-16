#!/bin/sh
# c4lc-where.sh lc|fc: where the compilers' messages say an error is (E1 of
# the editors plan, C9 and C10; docs/c4lc-design.md, "The editors' gaps").
# c4lc_where.c includes c4lc_where.h, which includes c4lc_where2.h after a
# comment over two lines and a #define continued over three; -D picks the
# error.
#   lc: c4lc.lisp and c4sc-host32 name the file and its line -- a header's
#       two deep, the file's own, the function's for the generator's, the
#       directive's for the preprocessor's -- and so does a source gcc -E
#       has been through, from its markers (test-c4lc)
#   fc: c4fc's say where too, " at FILE:LINE", those that said nothing
#       of it before as well (test-c4fc)
set -u
T=src/tests
W=$T/c4lc_where.c
fail () { echo "c4lc-where: $*"; exit 1; }
# want WHAT TEXT CMD...: CMD fails, and its message has TEXT
want () {
  what=$1; text=$2; shift 2
  out=$("$@" 2>&1) && fail "$what: compiled"
  case $out in *"$text"*) ;; *) fail "$what: said '$(echo "$out" | tail -1)', not '$text'";; esac
}
case ${1:-} in
lc)
  for c in lisp host32; do
    if [ $c = lisp ]; then set -- ./c4sp src/c4sp/lisp/c4lc.lisp; else set -- ./c4sc-host32 -c 400000 compile; fi
    want "$c, a header two deep" "c4lc: $T/c4lc_where2.h:6: initializer" "$@" -P -D BAD $W .where.c4r
    want "$c, the file" "c4lc: $W:7: initializer" "$@" -P -D BADMAIN $W .where.c4r
    want "$c, the generator" "undefined identifier: nosuch (in function main, $W:9)" "$@" -P -D BADGEN $W .where.c4r
    want "$c, the preprocessor" "c4lc: preprocessor: $T/c4lc_where2.h:9: #error stop here" "$@" -P -D BADPP $W .where.c4r
    want "$c, no number" "c4lc: preprocessor: $W:19: not a number: 3des_tab" "$@" -P -D BADNUM $W .where.c4r
    want "$c, no number in #if" "c4lc: preprocessor: $W:22: #if: not a number: 3des" "$@" -P -D BADNUMIF $W .where.c4r
    gcc -E -D BAD $W > .where.i || fail "gcc -E"
    want "$c, after gcc -E" "c4lc: $T/c4lc_where2.h:6: initializer" "$@" .where.i .where.c4r
  done
  rm -f .where.c4r .where.i
  echo "c4lc-where: c4lc's messages name the file and its line" ;;
fc)
  FC="src/c4th/forth/core.f src/c4th/forth/ext.f src/c4th/forth/locals.f src/c4th/forth/dos.f src/c4fc/dsl.f src/c4fc/lex.f src/c4fc/pp.f src/c4fc/ast.f src/c4fc/types.f src/c4fc/emit.f src/c4fc/tree.f src/c4fc/inline.f src/c4fc/gen.f src/c4fc/parse.f src/c4fc/opt.f src/c4fc/c4fc.f"
  for d in BAD:"c4fc: $T/c4lc_where2.h:6: a constant was expected" \
           BADMEM:"c4fc: no such member: y at $W:14" \
           BADNUM:"c4fc: not a number: 3des_tab at $W:19" \
           BADNUMIF:"c4fc: #if: not a number: 3des at $W:22" \
           BADPP:"c4fc: #error at $T/c4lc_where2.h:9"; do
    want "c4fc, ${d%%:*}" "${d#*:}" sh -c "./c4th $FC -e ': GO C4FC-INIT -P S\" ${d%%:*}=1\" -D S\" $W\" C4FC ; GO' > .where.out 2>&1; cat .where.out; ! grep -aq c4fc: .where.out"
  done
  rm -f .where.out
  echo "c4lc-where: c4fc's messages say where" ;;
*) fail "lc or fc?" ;;
esac
