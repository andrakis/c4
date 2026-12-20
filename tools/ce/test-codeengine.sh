#!/bin/bash
# test-codeengine -- the code engine whole (docs/codeengine.md, plan-
# codeengine M1.6) in 64-bit C4IX, asked from this host: ce on, the page,
# every endpoint through httpd, memory over 3,000 requests, hload, a boot
# that starts it from /etc/rc, and ce off (tools/ce/codeengine-test.py).
#
# The 64-bit disk's programs go into a CES1 store (tools/ce/ce-import.mjs,
# as test-ce-db does), which the machine mounts from hd0 (ce on --disk hd0).
# QEMU runs with no guest (-M none), as the NAT between this host's TCP and
# the machine's --net udp (check.txt: needs=qemu, not kvm).
#   CE_KEEP=1    keep the store, the disk and the consoles (.c4pc/codeengine)
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/codeengine
fail=0
for t in python3 qemu-system-x86_64 mke2fs node; do
  command -v $t > /dev/null || { echo "test-codeengine: no $t (QEMU, whose user network carries this host's TCP to the machine: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/db --id 1 --skip-games > $W/import.out 2>&1; then
  echo "  ok    the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  the store"; tail -5 $W/import.out; exit 1
fi
python3 tools/ce/codeengine-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m 7493 7492 $W/db || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-codeengine: OK" || { echo "test-codeengine: FAILED (the machine's console: $W/m)"; exit 1; }
