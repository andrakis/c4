#!/bin/bash
# lp64link.sh -- c4rlink and the data model (plan-lp64 L3; make test-c4lc,
# or make test-lp64link). A version-4 object is c4lc -mlp64's, LP64; any
# other is ILP64 (ILP32 at 32 bits). c4rlink links objects of one model
# and writes the image in it, and refuses a mix -- of objects, of members
# (--start-lib), of -l libraries -- naming a file of each; an LP64
# program's -l libraries are /lib/lp64/'s at run time. Then
# src/tests/lp64_hello.c against its stub library, src/tests/lp64_stub.c,
# both -mlp64, linked and run on c4m, c4mpg, c4mp and c4pc-host64w (MMU on
# and off), plain and -O: gcc -m64 -fwrapv's lines,
# src/c4sp/tests/expected/lp64-hello.txt (held against gcc here when there
# is one). c4rdump says each image's model and names LW and SW. C4IX's
# loader: src/c4pc/tests/test-c4ix-lp64.sh.
#   LP64_LC64   the 64-bit c4lc's command (the Makefile's $(call lc64,))
#   LP64_LC32   the 32-bit one's
set -u
W=.lp64link
LC64=${LP64_LC64:-./c4sc-host compile}
LC32=${LP64_LC32:-./c4sc-host32 compile}
E=src/c4sp/tests/expected/lp64-hello.txt
H=src/tests/lp64_hello.c S=src/tests/lp64_stub.c
fail=0
ok () { echo "  lp64link ok: $*"; }
bad () { echo "  lp64link FAIL: $*"; fail=1; }
ver () { od -An -tu1 -j3 -N1 "$1" | tr -d ' '; }
rm -rf $W && mkdir -p $W/l3
lc () {   # lc COMPILER OUT ARGS...: an object, or the run stops
  local c=$1 o=$2; shift 2
  $c -P "$@" $W/$o > $W/$o.log 2>&1 || { bad "c4lc $* did not compile"; tail -n 3 $W/$o.log; exit 1; }
}
# link NAME ARGS...: c4rlink must link, the image in $W/NAME
link () {
  local n=$1; shift
  if ./c4rlink "$@" -o $W/$n > $W/$n.log 2>&1; then return 0; fi
  bad "c4rlink $* did not link"; tail -n 3 $W/$n.log; return 1
}
# refuse WHAT PATTERN ARGS...: c4rlink must refuse, saying PATTERN, and write nothing
refuse () {
  local w=$1 pat=$2; shift 2
  rm -f $W/x.c4r
  if ./c4rlink "$@" -o $W/x.c4r > $W/x.log 2>&1; then bad "$w: linked"; return; fi
  if grep -q -- "$pat" $W/x.log && [ ! -e $W/x.c4r ]; then ok "$w: refused ($(head -n 1 $W/x.log | sed 's/^[^:]*: //'))"
  else bad "$w: not the message ($pat)"; head -n 3 $W/x.log; fi
}

lc "$LC64" h4.c4o -mlp64 -c $H
lc "$LC64" s4.c4o -mlp64 -c $S
lc "$LC64" h3.c4o -c $H
lc "$LC64" s3.c4o -c $S
[ "$(ver $W/h4.c4o)$(ver $W/s4.c4o)$(ver $W/h3.c4o)$(ver $W/s3.c4o)" = 4433 ] && ok "c4lc's objects: version 4 with -mlp64, 3 without" ||
  bad "the objects' versions are $(ver $W/h4.c4o) $(ver $W/s4.c4o) $(ver $W/h3.c4o) $(ver $W/s3.c4o), not 4 4 3 3"

# ---- acceptance ----
link a4.c4r $W/h4.c4o $W/s4.c4o && { [ "$(ver $W/a4.c4r)" = 4 ] && ok "LP64 objects link, the image version 4" || bad "an LP64 link wrote version $(ver $W/a4.c4r)"; }
link a3.c4r $W/h3.c4o $W/s3.c4o && { [ "$(ver $W/a3.c4r)" = 3 ] && ok "ILP64 objects link, the image version 3" || bad "an ILP64 link wrote version $(ver $W/a3.c4r)"; }
link a4m.c4r $W/h4.c4o --start-lib $W/s4.c4o && { cmp -s $W/a4.c4r $W/a4m.c4r && ok "an LP64 member (--start-lib): the same image" || bad "an LP64 member's image is not the whole link's"; }
link libstub.c4s -r $W/s4.c4o && { [ "$(ver $W/libstub.c4s)" = 4 ] && ok "an LP64 library (-r) is version 4" || bad "an LP64 -r wrote version $(ver $W/libstub.c4s)"; }
link l3/libstub.c4s -r $W/s3.c4o && { [ "$(ver $W/l3/libstub.c4s)" = 3 ] && ok "an ILP64 library (-r) is version 3" || bad "an ILP64 -r wrote version $(ver $W/l3/libstub.c4s)"; }
if link d4.c4r $W/h4.c4o -l $W/libstub.c4s; then
  [ "$(ver $W/d4.c4r)" = 4 ] && ./c4rdump $W/d4.c4r | grep -q '^  Needs /lib/lp64/libstub.c4s$' &&
    ok "LP64 against an LP64 -l library: version 4, needs /lib/lp64/libstub.c4s" ||
    { bad "LP64 -l: not version 4 needing /lib/lp64/libstub.c4s"; ./c4rdump $W/d4.c4r | grep Needs; }
fi
if link d3.c4r $W/h3.c4o -l $W/l3/libstub.c4s; then
  [ "$(ver $W/d3.c4r)" = 3 ] && ./c4rdump $W/d3.c4r | grep -q '^  Needs /lib/libstub.c4s$' &&
    ok "ILP64 against an ILP64 -l library: version 3, needs /lib/libstub.c4s" ||
    { bad "ILP64 -l: not version 3 needing /lib/libstub.c4s"; ./c4rdump $W/d3.c4r | grep Needs; }
fi
# at 32 bits -mlp64 changes nothing: ILP32, version 3
lc "$LC32" h32.c4o -mlp64 -c $H
lc "$LC32" s32.c4o -mlp64 -c $S
if ./c4rlink32 $W/h32.c4o $W/s32.c4o -o $W/a32.c4r > $W/a32.log 2>&1 && [ "$(ver $W/a32.c4r)" = 3 ] &&
   ./c4m32 load-c4r.c -- $W/a32.c4r < /dev/null > $W/a32.txt 2>&1 && grep -q '^sizeof(int) 4$' $W/a32.txt && grep -q '^sizeof(long) 4$' $W/a32.txt
then ok "at 32 bits -mlp64 is ILP32: c4rlink32 links it, version 3, and it runs"
else bad "the 32-bit -mlp64 link"; tail -n 3 $W/a32.log $W/a32.txt; fi

# ---- refusal: one model to a program ----
refuse "an LP64 object, then an ILP64 one" "h4.c4o is LP64 (-mlp64) and $W/s3.c4o is ILP64" $W/h4.c4o $W/s3.c4o
refuse "an ILP64 object, then an LP64 one" "h3.c4o is ILP64 and $W/s4.c4o is LP64 (-mlp64)" $W/h3.c4o $W/s4.c4o
refuse "an LP64 program, an ILP64 member" "h4.c4o is LP64 (-mlp64) and $W/s3.c4o is ILP64" $W/h4.c4o --start-lib $W/s3.c4o
refuse "an LP64 program, an ILP64 -l library" "h4.c4o is LP64 (-mlp64) and $W/l3/libstub.c4s is ILP64" $W/h4.c4o -l $W/l3/libstub.c4s
refuse "an ILP64 program, an LP64 -l library" "h3.c4o is ILP64 and $W/libstub.c4s is LP64 (-mlp64)" $W/h3.c4o -l $W/libstub.c4s
refuse "an ILP64 -r of an LP64 object" "s3.c4o is ILP64 and $W/s4.c4o is LP64" -r $W/s3.c4o $W/s4.c4o

# ---- c4rdump: the model, and the 4-byte opcodes' names ----
[ -f $W/a4.c4r ] && ./c4rdump $W/a4.c4r | grep -q '^  Model LP64 (c4lc -mlp64)' && ./c4rdump $W/a3.c4r | grep -q '^  Model ILP64:' &&
  ok "c4rdump says LP64 and ILP64" || bad "c4rdump does not say the model"
[ -f $W/a4.c4r ] && ./c4rdump -c $W/a4.c4r > $W/a4.dis && grep -q ' LW *$' $W/a4.dis && grep -q ' SW *$' $W/a4.dis &&
  ok "c4rdump -c names LW and SW in the LP64 image" || bad "c4rdump -c has no LW or SW in the LP64 image"

# ---- the LP64 hello, run: gcc -m64's lines ----
if command -v gcc > /dev/null && gcc -m64 -fwrapv -w -o $W/hello-gcc $H $S 2> /dev/null; then
  $W/hello-gcc > $W/gcc.txt && cmp -s $W/gcc.txt $E && ok "gcc -m64 -fwrapv's lines are the golden" ||
    { bad "gcc -m64's lines are not $E"; diff $W/gcc.txt $E | head -6; }
fi
run () {   # run NAME COMMAND...: the program's lines against gcc's
  local n=$1; shift
  if timeout 300 "$@" < /dev/null > $W/out.txt 2> $W/err.txt && cmp -s $W/out.txt $E; then ok "LP64 hello: $n"
  else bad "LP64 hello: $n (<: it, >: gcc)"; diff $W/out.txt $E | grep '^[<>]' | head -6; head -3 $W/err.txt; fi
}
for fl in "" -O; do
  lc "$LC64" ho.c4o -mlp64 $fl -c $H
  lc "$LC64" so.c4o -mlp64 $fl -c $S
  link r.c4r $W/ho.c4o $W/so.c4o || continue
  run "c4m (c4lc $fl)" ./c4m load-c4r.c -- $W/r.c4r
  run "c4mpg (c4lc $fl)" ./c4mpg load-c4r.c -- $W/r.c4r
  run "c4mp (c4lc $fl)" ./c4mp $W/r.c4r
  run "c4pc-host64w (c4lc $fl)" ./c4pc-host64w -m 32 $W/r.c4r
  run "c4pc-host64w --mmu (c4lc $fl)" ./c4pc-host64w --mmu -m 32 $W/r.c4r
done
# the ILP64 build of the same two runs as well, int a word there
[ -f $W/a3.c4r ] && ./c4m load-c4r.c -- $W/a3.c4r < /dev/null > $W/a3.txt 2>&1 && grep -q '^sizeof(int) 8$' $W/a3.txt &&
  grep -q '^the library.s sizeof(struct pair) 24$' $W/a3.txt && ok "the ILP64 build runs: int 8 bytes, the pair 24" ||
  { bad "the ILP64 build"; tail -n 3 $W/a3.txt; }
# a 32-bit machine refuses the LP64 image, saying why
./c4pc-host -m 32 $W/a4.c4r < /dev/null > $W/h32.txt 2>&1
grep -q 'an LP64 image (c4lc -mlp64): it needs the 64-bit machine' $W/h32.txt && ok "c4pc-host (32-bit) refuses the LP64 image, saying so" ||
  { bad "c4pc-host does not say why it refuses the LP64 image"; head -n 3 $W/h32.txt; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "  lp64link ok: one model to a program, and the LP64 hello on every 64-bit machine" || exit 1
