#!/bin/bash
# test-codeengine -- the code engine whole (docs/codeengine.md, plan-
# codeengine M1.6, M2.2) in 64-bit C4IX, asked from this host: ce on, ce
# import of a second build, the page, every endpoint through httpd for both
# builds, memory over 3,000 requests, hload, a boot that starts it from
# /etc/rc, and ce off (tools/ce/codeengine-test.py).
#
# Build 1, the 64-bit disk's programs, goes into a CES1 store on the host
# (tools/ce/ce-import.mjs), which the machine mounts from hd0 (ce on --disk
# hd0). Build 2, the 32-bit disk's programs (src/c4bb/images/disk, no
# private game's), and the sources the host's import of it read, go beside
# it in b2/, for ce import in the machine. The oracle's store is build 1 and
# the host's import of build 2.
# QEMU runs with no guest (-M none), as the NAT between this host's TCP and
# the machine's --net udp (check.txt: needs=qemu, not kvm).
#   CE_KEEP=1    keep the stores, the disk and the consoles (.c4pc/codeengine)
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/codeengine
fail=0
for t in python3 qemu-system-x86_64 mke2fs node; do
  command -v $t > /dev/null || { echo "test-codeengine: no $t (QEMU, whose user network carries this host's TCP to the machine: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W/tree/b2/img $W/tree/b2/src
REV=test-codeengine MADE=2026-01-01T00:00:00Z IMGG=test
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/tree --id 1 --skip-games > $W/import.out 2>&1; then
  echo "  ok    the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  the store"; tail -5 $W/import.out; exit 1
fi
# build 2's images, none a private game's (ceimport would skip them; they are never copied)
for f in src/c4bb/images/disk/*.c4[rsl]; do
  case "$(basename "$f" | tr A-Z a-z)" in *bloodreg*|*rottreg*) continue ;; esac
  cp "$f" $W/tree/b2/img/
done
cp -r $W/tree $W/db && rm -rf $W/db/b2
if node tools/ce/ce-import.mjs -q --images $W/tree/b2/img --db $W/db --id 2 --skip-games --rev $REV --made $MADE --img-g $IMGG > $W/import2.out 2>&1; then
  echo "  ok    build 2 on the host, the oracle's: $(tail -1 $W/import2.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  build 2 on the host"; tail -5 $W/import2.out; exit 1
fi
node -e 'import(process.cwd() + "/tools/ce/ces1.mjs").then(({ readSnapshot }) => {
  const s = readSnapshot(process.argv[1]);
  for (const f of s.tables.files) if (f.flags & 9) console.log(s.str(f.path));
})' $W/db/snap/2 > $W/srcs2.txt
while read -r f; do mkdir -p "$W/tree/b2/src/$(dirname "$f")"; cp "$f" "$W/tree/b2/src/$f"; done < $W/srcs2.txt
echo "  ---   build 2 staged for ce import: $(ls $W/tree/b2/img | wc -l) images, $(wc -l < $W/srcs2.txt) source files"
python3 tools/ce/codeengine-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m 7493 7492 $W/db $W/tree $REV $MADE $IMGG || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-codeengine: OK" || { echo "test-codeengine: FAILED (the machine's console: $W/m)"; exit 1; }
