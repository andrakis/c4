#!/bin/sh
# tools/db-vendor.sh -- Dropbear 2026.94, vendored into third_party/dropbear
# (docs/c4ix-ssh.md)
#
#   tools/db-vendor.sh TARBALL [BUILD]
#
# TARBALL is dropbear-2026.94.tar.bz2, which must match its sha256 (and
# whose signature, by Matt Johnston's key F7347EF2EE2E07A267628CA944931494F29C6773,
# was checked when it was downloaded). What is taken from it is what a host
# build used: BUILD is a gcc build of the tarball, configured as
# third_party/dropbear/config.h says, with third_party/dropbear/
# localoptions.h beside it, and made with
#   make PROGRAMS="dropbear dbclient dropbearkey scp" MULTI=1 \
#        LDFLAGS=-Wl,-Map=multi.map > make.log 2>&1
# From it: the units make compiled (make.log), the members of libtomcrypt
# and libtommath the link pulled in (multi.map), and the headers gcc -MM
# finds each of those include (headers, and a .c file one includes, as
# aes.c does aes_tab.c), run on its own line of make.log. The list
# goes in third_party/dropbear/FILES:
#   multi F    a unit of dropbearmulti alone
#   crypto F   a unit of dropbearmulti that dbkat and dbbench link too
#   test F     libtomcrypt's self-test of a kept primitive, for dbkat
#   src F      a header
#   gen F      a header the build made (default_options_guard.h)
# kat and bench lines (dbkat.c, dbbench.c, in c4ix/) are this tree's own,
# kept from the FILES already there. Without BUILD, that FILES is used again.
#
# The files that are this tree's own are kept: config.h, localoptions.h,
# README.c4, c4ix/. Then third_party/dropbear/patches/NNNN-*.patch are
# applied in order, each listed in docs/c4ix-ssh.md.
set -e
export LC_ALL=C	# one order for sort and comm
SHA=e098034a843699200c8c977a991fff73159735bf795d5f72ef672c41a6b1ae81
V=dropbear-2026.94
T=$1
B=$2
R=$(cd "$(dirname "$0")/.." && pwd)
D=$R/third_party/dropbear
if [ ! -f "$T" ]; then echo "usage: tools/db-vendor.sh $V.tar.bz2 [BUILD]"; exit 1; fi
if ! echo "$SHA  $T" | sha256sum -c --quiet - > /dev/null 2>&1; then echo "db-vendor: $T is not $V's tarball"; exit 1; fi
W=$(mktemp -d "${TMPDIR:-$HOME}/db-vendor.XXXXXX")
trap 'rm -rf "$W"' EXIT
tar -xjf "$T" -C "$W"
S=$W/$V

# the crypto units, which dbkat and dbbench link without the rest
CRYPTO="src/curve25519.c src/chachapoly.c src/sntrup761.c src/mlkem768.c src/dbhelpers.c src/dbmalloc.c"
# libtomcrypt's self-tests of what is kept, and what they call that
# dropbearmulti does not
TESTS="libtomcrypt/src/stream/chacha/chacha_test.c libtomcrypt/src/mac/poly1305/poly1305_test.c
libtomcrypt/src/modes/ctr/ctr_test.c libtomcrypt/src/mac/hmac/hmac_test.c
libtomcrypt/src/misc/compare_testvector.c libtomcrypt/src/stream/chacha/chacha_ivctr32.c
libtomcrypt/src/mac/hmac/hmac_memory.c libtomcrypt/src/misc/error_to_string.c libtomcrypt/src/modes/ctr/ctr_done.c
libtomcrypt/src/mac/poly1305/poly1305_memory.c"

if [ -n "$B" ]; then
    [ -f "$B/make.log" ] && [ -f "$B/multi.map" ] || { echo "db-vendor: $B has no make.log or multi.map"; exit 1; }
    # the build's source tree, as make.log names it
    BS=$(grep -o '[^ ]*/'$V'/src/dbutil\.c' "$B/make.log" | head -1 | sed 's|/src/dbutil\.c$||')
    [ -n "$BS" ] || { echo "db-vendor: make.log does not name $V/src/dbutil.c"; exit 1; }
    {
        for u in $(grep -o 'obj/[a-z0-9_-]*\.o' "$B/make.log" | sort -u | sed 's|^obj/||; s|\.o$||'); do
            echo "src/$u.c"
        done
        for m in $(sed -n '/^Archive member included/,/^Discarded/p' "$B/multi.map" |
                   grep -o 'lib[a-z]*\.a([a-z0-9_]*\.o)' | sort -u); do
            lib=${m%%.a(*}; o=${m#*(}; o=${o%.o)}
            f=$(cd "$S" && find $lib -name "$o.c" | head -1)
            [ -n "$f" ] || { echo "db-vendor: no source for $m" >&2; exit 1; }
            echo "$f"
        done
    } > "$W/units.txt"
    # each unit's headers: its compile line from make.log, with -MM
    for u in $(cat "$W/units.txt") $TESTS; do
        line=$(grep -E "^gcc .* $BS/$u( |$)" "$B/make.log" | head -1)
        case $u in libtomcrypt/*/*_test.c|*/compare_testvector.c)
            line=$(grep -E "^gcc .* $BS/libtomcrypt/src/hashes/sha2/sha256\.c( |$)" "$B/make.log" | head -1 | sed "s|$BS/libtomcrypt/src/hashes/sha2/sha256\.c|$BS/$u|") ;;
        esac
        [ -n "$line" ] || { echo "db-vendor: no compile line for $u" >&2; exit 1; }
        dir=.
        case $u in libtomcrypt/*) dir=libtomcrypt ;; libtommath/*) dir=libtommath ;; esac
        (cd "$B/$dir" && eval "$(echo "$line" | sed 's/ -o [^ ]*//; s/ -c / /; s/$/ -MM -DLTC_TEST/')") |
            tr ' \\' '\n\n' | grep '\.[ch]$' | sed "s|^$BS/||" | grep -v '^/\|^\.\./' |
            grep -v '^config\.h$\|^localoptions\.h$' || true
    done | sed -E 's|/\./|/|g; :a; s|[^/]+/\.\./||; ta' | sort -u > "$W/deps.txt"
    # the headers, and a .c file a unit includes (aes.c's aes_tab.c), not
    # the units themselves
    { cat "$W/units.txt"; for u in $TESTS; do echo $u; done; } | sort -u > "$W/self.txt"
    comm -23 "$W/deps.txt" "$W/self.txt" > "$W/headers.txt"
    {
        for u in $(cat "$W/units.txt"); do
            k=multi
            case " $CRYPTO " in *" $u "*) k=crypto ;; esac
            case $u in libtom*) k=crypto ;; esac
            echo "$k $u"
        done
        for u in $TESTS; do echo "test $u"; done
        grep '^\(kat\|bench\) ' "$D/FILES" 2>/dev/null || true
        # a header the build made (default_options_guard.h, from
        # src/default_options.h by ifndef_wrapper.sh) comes from the build
        for h in $(cat "$W/headers.txt"); do
            if [ -f "$S/$h" ]; then echo "src $h"; else echo "gen $h"; fi
        done
    } > "$W/FILES"
else
    cp "$D/FILES" "$W/FILES"
fi

N=$W/new
mkdir -p "$N"
while read kind f; do
    case $kind in kat|bench) continue ;; esac
    from=$S/$f
    if [ $kind = gen ]; then from=${B:+$B/$f}; [ -n "$B" ] || from=$D/$f; fi
    mkdir -p "$N/$(dirname "$f")"
    cp "$from" "$N/$f"
done < "$W/FILES"
cp "$W/FILES" "$N/FILES"
for f in LICENSE README.md CHANGES; do cp "$S/$f" "$N/$f"; done
cp "$S/libtomcrypt/LICENSE" "$N/libtomcrypt/LICENSE"
cp "$S/libtommath/LICENSE" "$N/libtommath/LICENSE"
for f in config.h localoptions.h README.c4; do [ -f "$D/$f" ] && cp "$D/$f" "$N/$f"; done
[ -d "$D/c4ix" ] && cp -r "$D/c4ix" "$N/c4ix"
if [ -d "$D/patches" ]; then
    cp -r "$D/patches" "$N/patches"
    for p in "$N"/patches/*.patch; do
        [ -f "$p" ] || continue
        patch -s -d "$N" -p1 < "$p" || { echo "db-vendor: $(basename "$p") does not apply"; exit 1; }
    done
fi
rm -rf "$D"
mkdir -p "$(dirname "$D")"
cp -r "$N" "$D"
echo "db-vendor: $(grep -c '^\(multi\|crypto\) ' "$D/FILES") units ($(grep -c '^crypto ' "$D/FILES") crypto)," \
     "$(grep -c '^test ' "$D/FILES") self-tests, $(grep -c '^src ' "$D/FILES") headers," \
     "$(ls "$D"/patches/*.patch 2>/dev/null | wc -l) patches, in third_party/dropbear"
