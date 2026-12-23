#!/bin/bash
# tools/doas-build.sh -- OpenDoas for C4IX: c4ix-doas.c4r from
# third_party/opendoas (plan-users.md U5, docs/c4ix-users.md).
#
#   tools/doas-build.sh BITS LIBC OUTDIR OBJDIR
#
# Writes OUTDIR/c4ix-doas.c4r.  BITS 32 compiles with c4sc-host32 and
# links with c4rlink32; 64 with c4sc-host and c4rlink, as tools/db-build.sh
# does.  LIBC is the shared libc.c4s to link against, OBJDIR where the
# objects are kept.  JOBS compiles at once (default 3); G a -g flag.
#
# Compiles again only when the vendored tree, libc's headers or the
# compiler changed since it did (OBJDIR/stamp); links again when a unit
# was compiled, or LIBC/the linker changed.
set -eu
BITS=$1 LIBC=$2 OUT=$3 O=$4
JOBS=${JOBS:-3}
G=${G-}
OD=third_party/opendoas
INC=src/c4ix/libc/include
case $BITS in
32) if [ "${C4LC32:-compiled}" = interp ]; then CC="./c4sp32 -c 400000 src/c4sp/lisp/c4lc.lisp"; COMP=c4sp32
    else CC="./c4sc-host32 -c 400000 compile"; COMP=c4sc-host32; fi
    LINK=./c4rlink32 ;;
64) CC="./c4sc-host compile"; COMP=c4sc-host; LINK=./c4rlink ;;
*) echo "doas-build: BITS is 32 or 64"; exit 1 ;;
esac
units() { grep -v '^#' $OD/FILES; }
mkdir -p "$O/n" "$OUT"

if [ ! -f "$O/stamp" ] || [ "$(cat "$O/stamp")" != "$BITS $G $COMP" ] || \
   [ -n "$(find $OD $INC $COMP src/c4sp/lisp/c4lc*.lisp -newer "$O/stamp" -type f -print -quit)" ]; then
    echo "doas-build: compiling OpenDoas at $BITS bits"
    rm -f "$O"/n/* "$O/stamp"
    unit() {    # unit PATH: compile third_party/opendoas/PATH into OBJDIR/n
        local p=$1 n
        n=$(echo $p | tr / _ | sed 's/\.c$//')
        # -I .../c4ix first, so <err.h> resolves to our shim
        $CC -O $G -conforming -fno-builtin -c \
            -D __c4__ \
            -I $OD/c4ix -I $OD -I $OD/libopenbsd -I $INC -I src/c4ix/include -I . \
            "$OD/$p" "$O/n/$n.c4o" > "$O/n/$n.log" 2>&1 || touch "$O/n/$n.bad"
    }
    for p in $(units); do
        unit $p &
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    done
    wait
    bad=$(ls "$O"/n/*.bad 2> /dev/null || true)
    if [ -n "$bad" ]; then
        for b in $bad; do
            echo "doas-build: $(basename $b .bad) did not compile:"
            grep -v '^;;' "${b%.bad}.log" | tail -8
        done
        exit 1
    fi
    echo "$BITS $G $COMP" > "$O/stamp"
fi

out="$OUT/c4ix-doas.c4r"
if [ ! -f "$out" ] || [ "$O/stamp" -nt "$out" ] || [ "$LIBC" -nt "$out" ] || [ "$LINK" -nt "$out" ]; then
    objs=""
    for p in $(units); do objs="$objs $O/n/$(echo $p | tr / _ | sed 's/\.c$//').c4o"; done
    $LINK $objs -l "$LIBC" -o "$out" > "$O/link.log" 2>&1 || { echo "doas-build: link failed:"; tail -12 "$O/link.log"; exit 1; }
    echo "doas-build: $out, $(wc -c < "$out") bytes"
fi
