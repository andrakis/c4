#!/bin/bash
# src/tests/picfp/picfp.sh -- calls through global function pointers in
# a -fpic library (docs/busybox-port.md section 9, O1): lib_a.c and
# lib_b.c built -fpic into libpicfp.c4s, main.c linked
# against it and libc, run in C4IX under libjs.
#
#   src/tests/picfp/picfp.sh [--mmu]       (from the top of the repo)
#
# IMAGES the images (default src/c4bb/images), LIBJS how libjs runs
# (default node libjs/cli.js). The library and the program reach C4IX on
# a third drive (drive 1 is persist's), mounted at /mnt. Prints
# "picfp: ok" if the calls gave what they should, and exits 1 if not.
IMAGES=${IMAGES:-src/c4bb/images}
LIBJS=${LIBJS:-node libjs/cli.js}
MMU=
[ "$1" = --mmu ] && MMU=--mmu
D=.picfp
rm -rf $D && mkdir -p $D/empty $D/drv || exit 1
LC="./c4sc-host32 -c 400000 compile -O"
$LC -fpic -c src/tests/picfp/lib_a.c $D/a.c4o > /dev/null &&
$LC -fpic -c src/tests/picfp/lib_b.c $D/b.c4o > /dev/null &&
./c4rlink32 -r $D/a.c4o $D/b.c4o -o $D/drv/libpicfp.c4s > /dev/null &&
$LC -fno-builtin -c -I src/c4ix/libc/include src/tests/picfp/main.c $D/m.c4o > /dev/null &&
./c4rlink32 $D/m.c4o -l $D/drv/libpicfp.c4s -l $IMAGES/build/lib/libc.c4s -o $D/drv/picfp.c4r > /dev/null ||
    { echo "picfp: FAILED: the build"; exit 1; }
# the drive's listing, as build-images.sh writes one for a host directory
(cd $D/drv && for f in *; do echo "$(stat -c %s $f) $f"; done) > $D/drv/.c4ix-dir
out=$(printf 'mount 2 /mnt\ncp /mnt/libpicfp.c4s /lib/libpicfp.c4s\ncp /mnt/picfp.c4r /tmp/picfp.c4r\n/tmp/picfp.c4r\nexit\n' |
    HOME=/nonexistent timeout 300 $LIBJS $MMU -m 64 -c 3000000000 -d $IMAGES/disk -d $D/empty -d $D/drv $IMAGES/c4ix32.c4r 2>&1)
want="picfp: g 7 s 11 t 21 gg 17 e 111"
if printf '%s\n' "$out" | grep -qx "$want"; then
    echo "picfp${MMU:+ $MMU}: ok"
else
    printf '%s\n' "$out" | grep -a "picfp\|c4ix: \(task\|trap\|loader\)" | grep -v "created\|exited 0" | tail -8
    echo "picfp${MMU:+ $MMU}: FAILED: want \"$want\""
    exit 1
fi
