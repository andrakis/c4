#!/bin/sh
# tools/bb-vendor.sh -- Busybox 1.37.0's network applets, vendored into
# third_party/busybox (docs/busybox-port.md 6)
#
#   tools/bb-vendor.sh TARBALL [BUILD]
#
# TARBALL is busybox-1.37.0.tar.bz2, which must match its sha256. What is
# taken from it is what the host build BUILD (src/tests/bbport/
# bbnet-config.sh, then make) used: the units its link pulled in
# (busybox_unstripped.map, and applets.c), and the headers Kbuild saw
# them include (.*.o.cmd). BUILD's generated headers and .config come
# too, so building here never runs Kconfig. The list goes in
# third_party/busybox/FILES; without BUILD, that list is used again, and
# the generated headers and .config already there are kept.
#
# Then third_party/busybox/patches/NNNN-*.patch are applied in order:
# each is a P2 construct, listed in docs/busybox-port.md 6.
set -e
SHA=3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4
V=busybox-1.37.0
T=$1
B=$2
R=$(cd "$(dirname "$0")/.." && pwd)
D=$R/third_party/busybox
if [ ! -f "$T" ]; then echo "usage: tools/bb-vendor.sh $V.tar.bz2 [BUILD]"; exit 1; fi
if ! echo "$SHA  $T" | sha256sum -c --quiet - > /dev/null 2>&1; then echo "bb-vendor: $T is not $V's tarball"; exit 1; fi
W=$(mktemp -d "${TMPDIR:-$HOME}/bb-vendor.XXXXXX")
trap 'rm -rf "$W"' EXIT
tar -xjf "$T" -C "$W"
S=$W/$V

if [ -n "$B" ]; then
    [ -f "$B/busybox_unstripped.map" ] || { echo "bb-vendor: $B has no busybox_unstripped.map"; exit 1; }
    units=$( { grep -o '[a-z_0-9/]*/lib\.a([a-z_0-9-]*\.o)' "$B/busybox_unstripped.map" | sed 's|/lib\.a(|/|; s|\.o)$||'; echo applets/applets; } | sort -u)
    {
        for u in $units; do echo "unit $u.c"; done
        echo "gen include/autoconf.h"
        for u in $units; do
            c="$B/$(dirname $u)/.$(basename $u).o.cmd"
            [ -f "$c" ] || { echo "bb-vendor: no $c" >&2; exit 1; }
            # the source tree's files by absolute path (headers, and .c files
            # a unit includes, as xatonum.c does), the build's own by relative
            sed -n 's|^  *[^ ]*/'$V'/\([^ ]*\.[ch]\) *\\*$|src \1|p; s|^  *\(include/[^ ]*\.h\) *\\*$|gen \1|p' "$c"
        done
    } | sort -u | awk '$1 == "unit" { u[$2] = 1 } { l[NR] = $0; k[NR] = $1; f[NR] = $2 }
        END { for (i = 1; i <= NR; ++i) if (k[i] != "src" || !u[f[i]]) print l[i] }' > "$W/FILES"
else
    cp "$D/FILES" "$W/FILES"
fi

N=$W/new
mkdir -p "$N"
while read kind f; do
    mkdir -p "$N/$(dirname "$f")"
    if [ "$kind" != gen ]; then cp "$S/$f" "$N/$f"
    elif [ -n "$B" ]; then cp "$B/$f" "$N/$f"
    else cp "$D/$f" "$N/$f"; fi
done < "$W/FILES"
cp "$W/FILES" "$N/FILES"
for f in LICENSE README AUTHORS; do cp "$S/$f" "$N/$f"; done
if [ -n "$B" ]; then cp "$B/.config" "$N/.config"; else cp "$D/.config" "$N/.config"; fi
[ -f "$D/README.c4" ] && cp "$D/README.c4" "$N/README.c4"
if [ -d "$D/patches" ]; then
    cp -r "$D/patches" "$N/patches"
    for p in "$N"/patches/*.patch; do
        [ -f "$p" ] || continue
        patch -s -d "$N" -p1 < "$p" || { echo "bb-vendor: $(basename "$p") does not apply"; exit 1; }
    done
fi
rm -rf "$D"
mkdir -p "$(dirname "$D")"
cp -r "$N" "$D"
echo "bb-vendor: $(grep -c '^unit ' "$D/FILES") units, $(grep -c '\.h$' "$D/FILES") headers, $(ls "$D"/patches/*.patch 2>/dev/null | wc -l) patches, in third_party/busybox"
