#!/bin/bash
# test-c4pc-ce -- the code engine on c4pc's hypervisor, as it will run
# there (docs/codeengine.md; plan-codeengine M2.4): c4pcw64.elf --hv in
# QEMU with KVM, VM 0 the 64-bit C4IX, and two 64-bit guests, db and web,
# each installed onto a disk of its own (c4si -a: base and ce, ce on at
# boot) and booted from it; the store sent to db; db's cedb serving web's
# ceapi and page; asked from this host through vm forward; both stopped
# and started, the store and ce still there (tools/ce/c4pc-ce-test.py).
#
# The store is a few of the 64-bit disk's programs (CE_IMAGES, below) as
# build 1, and a game of the 32-bit disk's (CE_GAME, BSD pig) as build 2,
# imported with --games, both on the host (tools/ce/ce-import.mjs): small
# enough to cross the hypervisor's switch quickly, and the oracle's.
#   CE_KEEP=1    keep the scratch (.c4pc/ce-pc)
#   PORT=N       this host's port for the PC's 8080 (default 7570)
#   QEMU_MEM=MB  the PC's memory (default 1536)
set -u
cd "$(dirname "$0")/../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
W=.c4pc/ce-pc
fail=0
GAME=${CE_GAME:-src/c4bb/images/disk/c4ix-bsdgames-pig.c4r}
for f in c4pcw64.elf .c4pc/disk64.tar .c4pc/disk64/c4ix.c4r $GAME; do
  [ -f $f ] || { echo "test-c4pc-ce: $f is not built (make c4pcw64.elf .c4pc/disk64.tar c4bb-images)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if ! command -v qemu-system-x86_64 > /dev/null || [ ! -w /dev/kvm ]; then skip_all "the code engine on the hypervisor (no qemu-system-x86_64 with KVM)"; fi
for t in python3 mke2fs node; do command -v $t > /dev/null || { echo "test-c4pc-ce: no $t"; exit 1; }; done
rm -rf $W; mkdir -p $W/img $W/img2 $W/stage
for n in ${CE_IMAGES:-hello echo wc cat ls mkdir ping hostname date cedb ce hload}; do cp .c4pc/disk64/c4ix-$n.c4r $W/img/; done
if node tools/ce/ce-import.mjs -q --images $W/img --db $W/store --id 1 --skip-games > $W/import.out 2>&1; then
  echo "  ok    the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  the store"; tail -5 $W/import.out; exit 1
fi
cp $GAME $W/img2/
if node tools/ce/ce-import.mjs -q --images $W/img2 --db $W/store --id 2 --games > $W/import2.out 2>&1 && grep -qx 'games: yes' $W/store/snap/2/build.txt; then
  echo "  ok    build 2, a game (--games): $(tail -1 $W/import2.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  build 2, a game"; tail -5 $W/import2.out; exit 1
fi
tar --format=ustar -cf $W/stage/store.tar -C $W/store MANIFEST snap
cp .c4pc/disk64/c4ix.c4r $W/stage/c4ix64.c4r
cp .c4pc/disk64.tar $W/stage/disk64.tar
# the 64-bit C4KE and C4DOS vm create makes in step 0 (the ISO's boot/images)
cp c4ke.c4r $W/stage/c4ke64.c4r; cp c4dos-clock.c4r $W/stage/c4dos64.c4r
cp .c4pc/c4ke64.tar .c4pc/c4dos64.tar $W/stage/
cp tools/ce/hvprobe.c $W/stage/hvprobe.c     # what a guest may ask the hypervisor (c4pc-ce-test.py)
mb=$(( $(du -sm $W/stage | cut -f1) * 13 / 10 + 32 ))
mke2fs -q -F -t ext2 -b 4096 -d $W/stage $W/stage.img ${mb}M
python3 tools/ce/c4pc-ce-test.py $W/m $W/stage.img $W/store ${PORT:-7570} || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4pc-ce: OK" || { echo "test-c4pc-ce: FAILED (COM1: $W/m/com1.txt)"; exit 1; }
