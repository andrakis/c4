#!/bin/bash
# ce-corpus.sh -- one corpus of programs, compiled by each compiler
# configuration, into a code engine store as one build per configuration
# (plan-cegcc C1, docs/codeengine.md "Comparing compilers").
#
#   tools/ce/ce-corpus.sh --out DIR --db DB --id FIRST [--set NAME]
#                         [--progs "tests ..."] CONFIG...
#
# CONFIG is one of (all at 32 bits):
#   lc    c4lc -O -mfuse -g    (the ports' default; c4sp, c4sc and c4fc give the same code)
#   lcO   c4lc -O -g
#   lc0   c4lc -g
#   gO0   gcc -O0 -g           (C4_GCC, c4-gcc; gcc must write source maps, plan-cegcc C0)
#   gO2   gcc -O2 -g
#   gOs   gcc -Os -g
# Each configuration's images go to DIR/CONFIG/PROG/NAME.c4r, and are
# imported as build FIRST, FIRST+1, ... in the order given, with build.txt's
# compiler, cflags, set (default cmp-REV), label, and a skipped line for each
# image a compiler could not make (that image is left out of that build only).
# The programs (--progs, default "tests"):
#   tests  c4lc's differential battery (the Makefile's C4LC_DIFF), each file
#          a program of its own
# Exit 1 if a configuration made nothing, or an import or its check failed.
set -u
cd "$(dirname "$0")/../.."
OUT= DB= FIRST= SET= PROGS=tests
CONFIGS=()
while [ $# -gt 0 ]; do
  case $1 in
    --out) OUT=$2; shift 2 ;;
    --db) DB=$2; shift 2 ;;
    --id) FIRST=$2; shift 2 ;;
    --set) SET=$2; shift 2 ;;
    --progs) PROGS=$2; shift 2 ;;
    -*) echo "ce-corpus: unknown argument $1"; exit 1 ;;
    *) CONFIGS+=("$1"); shift ;;
  esac
done
[ -n "$OUT" ] && [ -n "$DB" ] && [ -n "$FIRST" ] && [ ${#CONFIGS[@]} -gt 0 ] || {
  echo "usage: ce-corpus.sh --out DIR --db DB --id FIRST [--set NAME] [--progs \"tests\"] CONFIG..."; exit 1; }
REV=$(git rev-parse --short=8 HEAD 2>/dev/null || echo unknown)
SET=${SET:-cmp-$REV}
LC=./c4sc-host32
C4_GCC=${C4_GCC:-$(ls "$HOME"/opt/c4-gcc/bin/c4-elf-gcc 2>/dev/null)}
TESTS="c4_jailbreak factorial hello puts reverse test_basic test_continue test_coop_switch test_globals
       test_malloc test-order test-ptrs test_static test_switch tests c4lc_l2"

# the flags and the compiler's name for a configuration
cflags() { case $1 in lc) echo "-O -mfuse -g" ;; lcO) echo "-O -g" ;; lc0) echo "-g" ;;
                      gO0) echo "-O0 -g" ;; gO2) echo "-O2 -g" ;; gOs) echo "-Os -g" ;; *) return 1 ;; esac; }
gccrev() { local t; t=$(readlink -f "$(dirname "$C4_GCC")/..") ; t=${t##*/}; echo "${t#c4-gcc-}"; }
compiler() {
  case $1 in
    lc*) echo "c4lc c4pc $REV" ;;
    g*) echo "gcc $("$C4_GCC" -dumpfullversion 2>/dev/null || echo '?') c4-gcc $(gccrev)" ;;
  esac
}
# does gcc write source maps? (plan-cegcc C0: until then -g says "does not support debug output")
gccmaps() {
  local t; t=$(mktemp -d)
  echo 'int f(int x) { return x + 1; }' > "$t/p.c"
  "$C4_GCC" -O2 -g -c "$t/p.c" -o "$t/p.c4o" > "$t/log" 2>&1
  local rc=$?
  grep -q "does not support debug output" "$t/log" && rc=1
  rm -rf "$t"; return $rc
}

# compile one source to an image: CONFIG SRC OUT (log beside OUT)
unit() {
  local c=$1 src=$2 out=$3 f
  f=$(cflags "$c")
  case $c in
    lc*) $LC compile $f "$src" "$out" > "$out.log" 2>&1 < /dev/null ;;
    # gcc: C4IX's libc headers, as the gcc-built ports have them (ports/sqlite/c4.mk), and the
    # c4lc tests' undeclared calls (c4's builtins) taken as gcc 16 takes them with -fpermissive
    g*) "$C4_GCC" $f -w -fpermissive -isystem src/c4ix/libc/include "$src" -o "$out" > "$out.log" 2>&1 < /dev/null ;;
  esac
}

fail=0 id=$FIRST
for c in "${CONFIGS[@]}"; do
  flags=$(cflags "$c") || { echo "ce-corpus: no configuration $c (lc lcO lc0 gO0 gO2 gOs)"; exit 1; }
  if [ "${c#g}" != "$c" ]; then
    [ -x "$C4_GCC" ] || { echo "ce-corpus: $c: no c4-elf-gcc (C4_GCC, plan-gccpkg)"; exit 1; }
    gccmaps || { echo "ce-corpus: $c: $C4_GCC writes no source maps (plan-cegcc C0)"; exit 1; }
  fi
  d=$OUT/$c
  rm -rf "$d"; mkdir -p "$d"
  skipped=()
  made=0
  for p in $PROGS; do
    case $p in
      tests)
        mkdir -p "$d/tests"
        for t in $TESTS; do
          if unit "$c" "src/tests/$t.c" "$d/tests/$t.c4r" && [ -s "$d/tests/$t.c4r" ]; then made=$((made + 1))
          else rm -f "$d/tests/$t.c4r"; skipped+=("tests/$t.c4r: $( { grep -m1 -i 'error' "$d/tests/$t.c4r.log" || grep -v '^;;' "$d/tests/$t.c4r.log" | grep -m1 .; } | tr -d ';' | cut -c1-150)"); fi
          [ -f "$d/tests/$t.c4r" ] && rm -f "$d/tests/$t.c4r.log"
        done ;;
      *) echo "ce-corpus: no program set $p (tests)"; exit 1 ;;
    esac
  done
  echo "ce-corpus: $c ($flags): $made images, ${#skipped[@]} left out"
  for s in "${skipped[@]}"; do echo "    left out: $s"; done
  [ $made -gt 0 ] || { echo "ce-corpus: $c made nothing"; fail=1; continue; }
  sk=(); for s in "${skipped[@]}"; do sk+=(--skipped "$s"); done
  # the logs of what failed stay in DIR/CONFIG; only images are imported
  if node tools/ce/ce-import.mjs -q --images "$d" --db "$DB" --id $id --compiler "$(compiler "$c")" --cflags "$flags" \
       --set "$SET" --label "$(compiler "$c" | cut -d' ' -f1) $flags (32-bit), corpus" "${sk[@]}" > "$d.import" 2>&1; then
    echo "ce-corpus: build $id: $(tail -1 "$d.import" | sed 's/^ce-import: //')"
  else
    echo "ce-corpus: build $id: the import failed"; tail -5 "$d.import"; fail=1
  fi
  id=$((id + 1))
done
node tools/ce/ce-check.mjs "$DB" > "$OUT/check.out" 2>&1 || { echo "ce-corpus: ce-check failed"; grep FAIL "$OUT/check.out" | head; fail=1; }
[ $fail = 0 ] && echo "ce-corpus: OK, set $SET in $DB" || exit 1
