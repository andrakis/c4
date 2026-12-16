#!/bin/sh
# tools/bb-vendor.sh -- Busybox 1.37.0, vendored into third_party/busybox
# (docs/busybox-port.md 6)
#
#   tools/bb-vendor.sh TARBALL [BUILD [BUILD_MMU [BUILD_SUID]]]
#
# TARBALL is busybox-1.37.0.tar.bz2, which must match its sha256. What is
# taken from it is what the host builds used (src/tests/bbport/
# bb-config.sh, then make): BUILD, the NOMMU configuration, and
# BUILD_MMU, the same with CONFIG_NOMMU off (busybox-mmu). From each, the
# units its link pulled in (busybox_unstripped.map, and applets.c) and
# the headers Kbuild saw them include (.*.o.cmd). Each build's generated
# headers and .config come too, BUILD's into gen/ and BUILD_MMU's into
# gen-mmu/, so building here never runs Kconfig; tools/bb-build.sh puts
# the one it builds on the include path (-I gen/include). The list goes in
# third_party/busybox/FILES:
#   unit F     a unit both builds link     nommu F  BUILD's alone
#   mmu F      BUILD_MMU's alone           src F    a header (or included .c)
#   gen F      BUILD's generated header    genmmu F BUILD_MMU's
# and BUILD_SUID, busybox-suid's (su and passwd, plan-users' U4): its units
# are "suid F", all of them, beside whatever else they are, and its
# generated headers "gensuid F", into gen-suid/.
# Without BUILD, that list is used again, and the generated headers and
# .configs already there are kept (BUILD_MMU needs BUILD).
#
# Then third_party/busybox/patches/NNNN-*.patch are applied in order:
# each is a P2 construct, listed in docs/busybox-port.md 6.
set -e
SHA=3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4
V=busybox-1.37.0
T=$1
B=$2
BM=$3
BS=$4
R=$(cd "$(dirname "$0")/.." && pwd)
D=$R/third_party/busybox
if [ ! -f "$T" ]; then echo "usage: tools/bb-vendor.sh $V.tar.bz2 [BUILD [BUILD_MMU [BUILD_SUID]]]"; exit 1; fi
if ! echo "$SHA  $T" | sha256sum -c --quiet - > /dev/null 2>&1; then echo "bb-vendor: $T is not $V's tarball"; exit 1; fi
W=$(mktemp -d "${TMPDIR:-$HOME}/bb-vendor.XXXXXX")
trap 'rm -rf "$W"' EXIT
tar -xjf "$T" -C "$W"
S=$W/$V

# A build's units ("unit F"), the source headers its units include
# ("src F"), and its generated ones ("gen F")
files_of() {
    [ -f "$1/busybox_unstripped.map" ] || { echo "bb-vendor: $1 has no busybox_unstripped.map" >&2; exit 1; }
    units=$( { grep -o '[a-z_0-9/-]*/lib\.a([a-z_0-9-]*\.o)' "$1/busybox_unstripped.map" | sed 's|/lib\.a(|/|; s|\.o)$||'; echo applets/applets; } | sort -u)
    {
        for u in $units; do echo "unit $u.c"; done
        echo "gen include/autoconf.h"
        for u in $units; do
            c="$1/$(dirname $u)/.$(basename $u).o.cmd"
            [ -f "$c" ] || { echo "bb-vendor: no $c" >&2; exit 1; }
            # the source tree's files by absolute path (headers, and .c files
            # a unit includes, as xatonum.c does), the build's own by relative
            sed -n 's|^  *[^ ]*/'$V'/\([^ ]*\.[ch]\) *\\*$|src \1|p; s|^  *\(include/[^ ]*\.h\) *\\*$|gen \1|p' "$c"
        done
    } | sort -u | awk '$1 == "unit" { u[$2] = 1 } { l[NR] = $0; k[NR] = $1; f[NR] = $2 }
        END { for (i = 1; i <= NR; ++i) if (k[i] != "src" || !u[f[i]]) print l[i] }'
}

if [ -n "$B" ]; then
    files_of "$B" > "$W/n.txt"
    if [ -n "$BM" ]; then
        files_of "$BM" > "$W/m.txt"
        # units both link stay "unit", the others say whose they are; the
        # headers are both builds'; the MMU build's generated ones, genmmu
        {
            awk 'NR == FNR { if ($1 == "unit") m[$2] = 1; next }
                 $1 == "unit" { print (m[$2] ? "unit " : "nommu ") $2; n[$2] = 1; next }
                 { print }
                 END { for (f in m) if (!n[f]) print "mmu " f }' "$W/m.txt" "$W/n.txt"
            grep '^src ' "$W/m.txt"
            sed -n 's/^gen /genmmu /p' "$W/m.txt"
        } | sort -u > "$W/FILES"
    else
        cp "$W/n.txt" "$W/FILES"
    fi
    # a unit is also a src of another (xatonum.c's template): once, as a unit
    awk '$1 != "src" { u[$2] = 1 } { l[NR] = $0; k[NR] = $1; f[NR] = $2 }
         END { for (i = 1; i <= NR; ++i) if (k[i] != "src" || !u[f[i]]) print l[i] }' "$W/FILES" > "$W/FILES.1"
    mv "$W/FILES.1" "$W/FILES"
    if [ -n "$BS" ]; then
        files_of "$BS" > "$W/s.txt"
        {
            cat "$W/FILES"
            sed -n 's/^unit /suid /p; s/^gen /gensuid /p' "$W/s.txt"
            awk 'NR == FNR { h[$2] = 1; next } $1 == "src" && !h[$2]' "$W/FILES" "$W/s.txt"
        } | sort -u > "$W/FILES.1"
        mv "$W/FILES.1" "$W/FILES"
    else grep '^\(suid\|gensuid\) ' "$D/FILES" >> "$W/FILES" || true
    fi
else
    cp "$D/FILES" "$W/FILES"
fi

N=$W/new
mkdir -p "$N"
while read kind f; do
    case $kind in
    gen)    t=gen/$f;     from=${B:+$B/$f};  [ -n "$B" ] || from=$D/gen/$f ;;
    genmmu) t=gen-mmu/$f; from=${BM:+$BM/$f}; [ -n "$BM" ] || from=$D/gen-mmu/$f ;;
    gensuid) t=gen-suid/$f; from=${BS:+$BS/$f}; [ -n "$BS" ] || from=$D/gen-suid/$f ;;
    *)      t=$f;         from=$S/$f ;;
    esac
    mkdir -p "$N/$(dirname "$t")"
    cp "$from" "$N/$t"
done < "$W/FILES"
cp "$W/FILES" "$N/FILES"
for f in LICENSE README AUTHORS; do cp "$S/$f" "$N/$f"; done
mkdir -p "$N/gen"
if [ -n "$B" ]; then cp "$B/.config" "$N/gen/.config"; else cp "$D/gen/.config" "$N/gen/.config"; fi
if grep -q '^genmmu ' "$W/FILES"; then
    mkdir -p "$N/gen-mmu"
    if [ -n "$BM" ]; then cp "$BM/.config" "$N/gen-mmu/.config"; else cp "$D/gen-mmu/.config" "$N/gen-mmu/.config"; fi
fi
if grep -q '^gensuid ' "$W/FILES"; then
    mkdir -p "$N/gen-suid"
    if [ -n "$BS" ]; then cp "$BS/.config" "$N/gen-suid/.config"; else cp "$D/gen-suid/.config" "$N/gen-suid/.config"; fi
fi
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
echo "bb-vendor: $(grep -c '^\(unit\|nommu\|mmu\) ' "$D/FILES") units ($(grep -c '^nommu ' "$D/FILES") NOMMU's alone, $(grep -c '^mmu ' "$D/FILES") the MMU build's)," \
     "$(grep -c '\.h$' "$D/FILES") headers, $(ls "$D"/patches/*.patch 2>/dev/null | wc -l) patches, in third_party/busybox"
