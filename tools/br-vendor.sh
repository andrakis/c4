#!/bin/bash
# tools/br-vendor.sh -- vendor BearSSL into third_party/bearssl
# (docs/c4ix-tls.md), as tools/db-vendor.sh does Dropbear's
#
#   tools/br-vendor.sh SRC
#
# SRC is a BearSSL git checkout (https://www.bearssl.org/git/BearSSL), at
# the commit README.c4 names. Copies what C4IX builds -- the library
# (src/, inc/) and three of its test programs with their data (test/) --
# then applies patches/NNNN-*.patch in order and writes FILES. Not copied:
# samples/ (which holds private keys), tools/ (brssl: C4IX's fetch does
# its client's job), T0's compiler (T0Comp.exe: the C it generated is in
# src/), test_math.c (GMP) and the Makefiles.
set -eu
SRC=$1
D=third_party/bearssl
[ -f "$SRC/inc/bearssl.h" ] || { echo "br-vendor: $SRC is not a BearSSL tree"; exit 1; }
COMMIT=$(git -C "$SRC" rev-parse HEAD)
keep=$(mktemp -d)
[ -d $D/patches ] && cp -a $D/patches/. "$keep"/
[ -f $D/README.c4 ] && cp $D/README.c4 "$keep"/README.c4
rm -rf $D
mkdir -p $D/test $D/patches
cp "$SRC/LICENSE.txt" "$SRC/README.txt" $D/
cp -a "$SRC/inc" "$SRC/src" $D/
cp "$SRC/test/test_crypto.c" "$SRC/test/test_x509.c" "$SRC/test/test_speed.c" $D/test/
cp -a "$SRC/test/x509" $D/test/
cp -a "$keep"/. $D/patches/
[ -f $D/patches/README.c4 ] && mv $D/patches/README.c4 $D/README.c4
rm -rf "$keep"
for p in $D/patches/[0-9]*.patch; do
    [ -f "$p" ] || continue
    echo "br-vendor: $(basename $p)"
    patch -s -p1 -d $D < "$p"
done
# FILES: "lib" every library unit; "test" the test programs' units
{
    echo "# BearSSL $COMMIT, vendored by tools/br-vendor.sh"
    (cd $D && find src -name '*.c' | LC_ALL=C sort | sed 's/^/lib /')
    echo "test test/test_crypto.c"
    echo "test test/test_x509.c"
    echo "test test/test_speed.c"
} > $D/FILES
echo "br-vendor: $D from $COMMIT, $(grep -c '^lib ' $D/FILES) library units"
