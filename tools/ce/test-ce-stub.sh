#!/bin/bash
# test-ce-stub -- the calls c4rlink leaves out, in the code engine
# (docs/c4-explorer.md 2.7, docs/codeengine.md "refs"). c4rlink turns a call
# to a function that does nothing into ADJ 0 (or IMM k), and its image's
# STUB chunk says what was called there, so that the explorer says "call to
# empty I_StartFrame removed by c4rlink" where it showed an ADJ 0 with no
# call before it.
#
# tools/ce/stub-probe.c and stub-probe-b.c compiled -g -c and linked four
# ways: as c4rlink links by default, --no-gc, --no-stubs and -g0. The
# default image runs. tools/ce/ce-stub-check.mjs then reads the four with
# libjs/c4r.js, puts the default one in a store with the host importer
# (checked by ce-check.mjs), and asks ce-oracle.mjs (cedb's answers, which
# test-ce-db holds cedb to) and the page's ce-lib.js about main.
#
#   bash tools/ce/test-ce-stub.sh
set -u
cd "$(dirname "$0")/../.."
. tools/c4lc.sh
LC=$(lc 64)
W=.ce-stub
rm -rf $W; mkdir -p $W/img
fail=0
ok()  { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }

$LC -g -c tools/ce/stub-probe.c $W/a.c4o > $W/cc.out 2>&1 || { bad "stub-probe.c -g -c"; cat $W/cc.out; exit 1; }
$LC -g -c tools/ce/stub-probe-b.c $W/b.c4o >> $W/cc.out 2>&1 || { bad "stub-probe-b.c -g -c"; cat $W/cc.out; exit 1; }
for v in "p:" "nogc:--no-gc" "nostubs:--no-stubs" "g0:-g0"; do
  n=${v%%:*} o=${v#*:}
  ./c4rlink $o $W/a.c4o $W/b.c4o -o $W/$n.c4r > $W/link-$n.out 2>&1 || { bad "c4rlink $o"; cat $W/link-$n.out; }
done
out=$(./c4m load-c4r.c -- $W/p.c4r 2>&1)
[ "$out" = "1 2" ] && ok "the linked image runs (always_one's 1 is still its result)" || bad "the linked image printed '$out', not '1 2'"
cp $W/p.c4r $W/img/stub-probe.c4r
if node tools/ce/ce-import.mjs -q --images $W/img --db $W/db --id 1 > $W/import.out 2>&1; then
  ok "the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  bad "the store"; tail -5 $W/import.out
fi
node tools/ce/ce-check.mjs $W/db --images $W/img > $W/check.out 2>&1 && ok "ce-check: the store by its rules and beside c4r.js" \
  || { bad "ce-check:"; grep -v '^  ok' $W/check.out | head -8; }
node tools/ce/ce-stub-check.mjs $W $W/db || fail=1
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-stub: OK" || { echo "test-ce-stub: FAILED (kept $W)"; exit 1; }
