#!/bin/bash
# test-ce-lisp -- c4sp for the code engine (docs/codeengine.md, M1.3-4), on
# this host: tools/ce/probe-ce.lisp run by the native c4sp, its input
# probe-ce.in and tools/ce/fake-cedb.mjs as the server it talks CE1 to,
# printing exactly tools/ce/probe-ce.txt: every string escape the reader
# translates, and io:, net: and json:. Then the probe as c4sp writes it
# (-p): written again the same, and run from there, the same output, so
# written strings read back to the same bytes. test-ce-db runs the probe
# with /bin/c4sp in C4IX against cedb, to the same probe-ce.txt.
# Then ceapi (src/c4ix/ce/api.lisp, M1.4) by the native c4sp: each request
# of tools/ce/api-cases.txt to fake-cedb --echo, the request it made of
# cedb or the status it answered itself, and 502 with no cedb
# (tools/ce/ce-apitest.mjs cases). test-ce-db runs it on a store's
# requests against cedb, natively and with /bin/c4sp in C4IX. Then the
# page (src/c4ix/ce/www, M1.6): its HTML from answers shaped as cedb's,
# and ce.js against ce-lib.js and index.html (tools/ce/ce-page.mjs).
set -u
cd "$(dirname "$0")/../.."
W=.ce-lisp
fail=0
ok() { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
rm -rf $W; mkdir -p $W
node tools/ce/fake-cedb.mjs > $W/fake.out 2>&1 &
fake=$!
k=0
while [ $k -lt 50 ] && ! grep -q '^fake-cedb: [0-9]' $W/fake.out; do sleep 0.1; k=$((k + 1)); done
port=$(sed -n 's/^fake-cedb: //p' $W/fake.out)
[ -n "$port" ] || { bad "fake-cedb did not start: $(cat $W/fake.out)"; kill $fake; exit 1; }
run() { C4SP_PROBE=yes ./c4sp "$1" $port < tools/ce/probe-ce.in > "$2" 2>&1; }
run tools/ce/probe-ce.lisp $W/out.txt
if cmp -s $W/out.txt tools/ce/probe-ce.txt; then ok "the probe, native c4sp: probe-ce.txt ($(wc -l < $W/out.txt) lines)"
else bad "the probe, native c4sp:"; diff tools/ce/probe-ce.txt $W/out.txt | head -20; fi
./c4sp -p tools/ce/probe-ce.lisp > $W/w1.lisp && ./c4sp -p $W/w1.lisp > $W/w2.lisp
cmp -s $W/w1.lisp $W/w2.lisp && ok "written (-p), then written again: the same" || bad "-p is not a fixed point: $(diff $W/w1.lisp $W/w2.lisp | head -5)"
grep -q '"a\\nb"' $W/w1.lisp && grep -q '"a\\0b"' $W/w1.lisp && grep -q '"Az\\0\\x1b"' $W/w1.lisp \
  && ok 'written strings escaped ("a\nb", "a\0b", "Az\0\x1b")' || bad "written strings: $(grep -o '"[^"]*\\[^"]*"' $W/w1.lisp | head -8 | tr '\n' ' ')"
run $W/w1.lisp $W/out2.txt
cmp -s $W/out2.txt tools/ce/probe-ce.txt && ok "the probe run from its written form: the same output" || { bad "run from -p:"; diff tools/ce/probe-ce.txt $W/out2.txt | head -10; }
kill $fake 2> /dev/null
wait $fake 2> /dev/null
node tools/ce/ce-apitest.mjs cases tools/ce/api-cases.txt || fail=1
node tools/ce/ce-page.mjs || fail=1
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-lisp: OK" || { echo "test-ce-lisp: FAILED ($W)"; exit 1; }
