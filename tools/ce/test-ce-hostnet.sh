#!/bin/bash
# test-ce-hostnet -- the code engine on two machines (docs/codeengine.md,
# "ce"; plan-codeengine M2.3): db runs cedb alone (ce on --roles db), web
# runs httpd with the page and ceapi asking db's cedb over the cable (ce on
# --roles api,web --cedb vm2:7070), both 64-bit C4IX on c4pc-host64w, no
# hypervisor; asked from this host through web, then with db's cedb
# stopped and started again (tools/ce/ce-hostnet-test.py).
#
# The 64-bit disk's programs go into a CES1 store on the host
# (tools/ce/ce-import.mjs), db's hd0. A learning switch in the test joins
# a UDP cable to each machine and one to a QEMU with no machine (-M none),
# whose user network carries this host's TCP to web's port 80 (check.txt:
# needs=qemu, not kvm).
#   CE_KEEP=1    keep the store, the disk and the consoles (.c4pc/ce-hostnet)
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/ce-hostnet
fail=0
for t in python3 qemu-system-x86_64 mke2fs node; do
  command -v $t > /dev/null || { echo "test-ce-hostnet: no $t (QEMU, the hub between this host's TCP and the machines' cables: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/db --id 1 --skip-games > $W/import.out 2>&1; then
  echo "  ok    the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  the store"; tail -5 $W/import.out; exit 1
fi
python3 tools/ce/ce-hostnet-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m 7561 7560 $W/db || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-hostnet: OK" || { echo "test-ce-hostnet: FAILED (the machines' consoles: $W/m)"; exit 1; }
