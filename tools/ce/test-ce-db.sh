#!/bin/bash
# test-ce-db -- cedb, the code engine's database server (docs/codeengine.md,
# plan-codeengine M1.2), in 64-bit C4IX, asked from this host.
#
# The 64-bit disk's programs go into a CES1 store (tools/ce/ce-import.mjs,
# as test-ce-import does), and tools/ce/ce-db-test.py boots C4IX on
# c4pc-host64w with the store on an ext2 disk at /var/ce/db and cedb
# serving it. tools/ce/ce-dbtest.mjs sends cedb its requests and compares
# every answer with tools/ce/ce-oracle.mjs's, worked out from the same
# store in JavaScript with libjs/c4r.js: images, files, functions in every
# order, 2,000 functions decoded (every one with CE_ALL=1) and the largest,
# source, lines, offsets, references, names and counts, and the requests
# that must fail. ceapi (src/c4ix/ce/api.lisp) on the same machine's
# cedb: run by this host's c4sp, every answer the oracle's; run by
# /bin/c4sp in C4IX, the same bytes; and its cost per request in the
# machine's cycles. Booted again: cedb on, the quick comparison, cedb off.
# First, src/c4ix/ce/ce_ops.h against the machine's opcodes.
#   CE_ALL=1     every function decoded and compared
#   CE_KEEP=1    keep the store, the disk and the consoles (.c4pc/cedb)
#   CE_CEDB=IMG  run this cedb image from the store's disk (working on cedb)
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/cedb
fail=0
ok() { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
[ -x ./c4sp ] || { echo "test-ce-db: no ./c4sp (make c4sp)"; exit 1; }
for t in python3 qemu-system-x86_64 mke2fs node; do
  command -v $t > /dev/null || { echo "test-ce-db: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
node tools/ce/ce-ops.mjs --check src/c4ix/ce/ce_ops.h && ok "src/c4ix/ce/ce_ops.h: the machine's opcodes" || bad "src/c4ix/ce/ce_ops.h: not the machine's opcodes"
rm -rf $W; mkdir -p $W
# plan-cegcc C2: c4lc's tests compiled two ways, builds 1 and 2 of one set, for
# MATCH, CMP and OPS (ce-requests.mjs's cmpRequests); the disk is build 3, the
# newest, which every other request asks of
if bash tools/ce/ce-corpus.sh --out $W/corpus --db $W/db --id 1 --set cmp-test lc lcO > $W/corpus.out 2>&1; then
  ok "the compare set: $(grep -c '^ce-corpus: build' $W/corpus.out) builds of c4lc's tests (ce-corpus.sh lc lcO)"
else
  bad "the compare set"; tail -5 $W/corpus.out; exit 1
fi
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/db --id 3 --skip-games > $W/import.out 2>&1; then
  ok "the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  bad "the store"; tail -5 $W/import.out; exit 1
fi
python3 tools/ce/ce-db-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m 7491 7490 $W/db ${CE_CEDB:-} || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-db: OK" || { echo "test-ce-db: FAILED (the machine's console: $W/m)"; exit 1; }
