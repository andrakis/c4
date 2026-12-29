#!/bin/bash
# tools/bb-build.sh -- Busybox's network applets for C4IX: busybox.c4r,
# from third_party/busybox (tools/bb-vendor.sh; docs/busybox-port.md 6)
#
#   tools/bb-build.sh BITS LIBC OUT OBJDIR [CONFIG]
#
# CONFIG is nommu (the default: vfork, and re-exec through
# /proc/self/exe) or mmu (busybox-mmu: fork, which C4IX has under its
# MMU), or suid (busybox-suid: su and passwd alone, the setuid one, as
# nommu). Each has its generated headers (gen/, gen-mmu/, gen-suid/) and
# its units in FILES ("unit" the first two, "nommu" or "mmu" one, "suid").
#
# BITS 32 compiles with c4sc-host32 (or c4lc under c4sp32, C4LC32=interp,
# as build-images.sh's lc32) and links with c4rlink32; BITS 64 with
# c4sc-host and c4rlink, as src/c4pc/disk64.sh does. LIBC is the shared
# libc.c4s to link against, OUT the image, OBJDIR where the units'
# objects are kept. JOBS compiles at once (default 3); G a -g flag for
# them all (build-images.sh's IMG_G).
#
# The units are compiled again only when the vendored tree, libc's
# headers or the compiler changed since they were (OBJDIR/stamp); linked
# again when they were, or LIBC changed.
set -eu
BITS=$1 LIBC=$2 OUT=$3 O=$4 CONFIG=${5:-nommu}
JOBS=${JOBS:-3}
G=${G-}
BB=third_party/busybox
INC=src/c4ix/libc/include
case $CONFIG in
nommu) GEN=$BB/gen/include ;;
mmu)   GEN=$BB/gen-mmu/include ;;
suid)  GEN=$BB/gen-suid/include ;;
*) echo "bb-build: CONFIG is nommu, mmu or suid"; exit 1 ;;
esac
case $BITS in
32) if [ "${C4LC32:-compiled}" = interp ]; then CC="./c4sp32 -c 400000 src/c4sp/lisp/c4lc.lisp"; COMP=c4sp32
    else CC="./c4sc-host32 -c 400000 compile"; COMP=c4sc-host32; fi
    LINK=./c4rlink32 ;;
64) CC="./c4sc-host compile"; COMP=c4sc-host; LINK=./c4rlink
    # PORTS_LP64=1 (plan-lp64 L6): LP64, c4lc -mlp64 (LIBC the LP64 copy,
    # lp64/libc.c4s); the stamp says the model
    if [ "${PORTS_LP64:-}" = 1 ]; then CC="$CC -mlp64"; BITS=64lp; fi ;;
*) echo "bb-build: BITS is 32 or 64"; exit 1 ;;
esac
if [ $CONFIG = suid ]; then units=$(sed -n 's/^suid \(.*\)\.c$/\1/p' $BB/FILES)
else units=$(sed -n 's/^\(unit\|'$CONFIG'\) \(.*\)\.c$/\2/p' $BB/FILES); fi
mkdir -p "$O" "$(dirname "$OUT")"

if [ ! -f "$O/stamp" ] || [ "$(cat "$O/stamp")" != "$BITS $G $COMP $CONFIG" ] || \
   [ -n "$(find $BB $INC $COMP src/c4sp/lisp/c4lc*.lisp -newer "$O/stamp" -type f -print -quit)" ]; then
    echo "bb-build: compiling Busybox's $(echo $units | wc -w) units at $BITS bits ($CONFIG)"
    rm -f "$O"/*.c4o "$O"/*.log "$O"/*.bad "$O"/*.w.c "$O/stamp"
    # each unit through a wrapper that includes autoconf.h first, as
    # Kbuild's -include does (hush tests ENABLE_HUSH_CASE before it has
    # included anything that would), then the unit by its whole path, so
    # its own "..." includes are found beside it. By its path in the repo
    # (-I .), so the source map names third_party/busybox/..., which
    # C4IX has at /usr/third_party/busybox, where the
    # IDE's Code tab looks (explore.c: lazy files under a hostdir, as the
    # games' sources are, build-images.sh); an absolute path was the build
    # machine's, found nowhere
    unit() {
        local n
        n=$(echo $1 | tr / _)
        printf '#include "autoconf.h"\n#include "%s"\n' "$BB/$1.c" > "$O/$n.w.c"
        $CC -O $G -conforming -fno-builtin -funsigned-char -c \
            -D __c4__ -D NDEBUG -D _GNU_SOURCE -D 'BB_VER="1.37.0"' \
            -I $GEN -I $BB/include -I $BB/libbb -I $INC -I . "$O/$n.w.c" "$O/$n.c4o" > "$O/$n.log" 2>&1 || touch "$O/$n.bad"
    }
    for u in $units; do
        unit $u &
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    done
    wait
    bad=$(ls "$O"/*.bad 2> /dev/null || true)
    if [ -n "$bad" ]; then
        for b in $bad; do
            echo "bb-build: $(basename $b .bad) did not compile:"
            grep -v '^;;' "${b%.bad}.log" | tail -5
        done
        exit 1
    fi
    echo "$BITS $G $COMP $CONFIG" > "$O/stamp"
fi
if [ ! -f "$OUT" ] || [ "$O/stamp" -nt "$OUT" ] || [ "$LIBC" -nt "$OUT" ] || [ "$LINK" -nt "$OUT" ]; then
    $LINK "$O"/*.c4o -l "$LIBC" -o "$OUT" > "$O/link.log" 2>&1 || { echo "bb-build: the link failed:"; tail -5 "$O/link.log"; exit 1; }
    echo "bb-build: $OUT, $(wc -c < "$OUT") bytes"
fi
