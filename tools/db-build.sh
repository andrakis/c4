#!/bin/bash
# tools/db-build.sh -- Dropbear for C4IX: dropbearmulti.c4r (dropbear,
# dbclient, dropbearkey and scp in one program), and dbkat.c4r and
# dbbench.c4r, its crypto's known answers and timings, from
# third_party/dropbear (tools/db-vendor.sh; docs/c4ix-ssh.md)
#
#   tools/db-build.sh BITS LIBC OUTDIR OBJDIR
#
# Writes OUTDIR/c4ix-dropbearmulti.c4r, OUTDIR/c4ix-dbkat.c4r and
# OUTDIR/c4ix-dbbench.c4r. BITS 32 compiles with c4sc-host32 and links
# with c4rlink32; 64 with c4sc-host and c4rlink, as tools/bb-build.sh
# does. LIBC is the shared libc.c4s to link against, OBJDIR where the
# objects are kept. JOBS compiles at once (default 3); G a -g flag;
# DB_CFLAGS more flags for every unit (-D DEBUG_TRACE=1: -v traces);
# DB_LINK the programs to link (default all three: the images want
# dropbearmulti alone).
#
# scp's progress meter is on (PROGRESS_METER: progressmeter.c tests it
# before any include, so it is a flag here, not in localoptions.h).
#
# FILES lists the units: "multi" goes into dropbearmulti, "crypto" into
# all three, "test" (libtomcrypt's self-tests) and "kat" into dbkat,
# "bench" into dbbench. The crypto units are compiled twice, the second
# time with LTC_TEST for dbkat, whose self-tests a normal build leaves
# out (tomcrypt_dropbear.h's LTC_NO_TEST).
#
# Compiles again only when the vendored tree, libc's headers or the
# compiler changed since it did (OBJDIR/stamp); links again when a unit
# was compiled, or LIBC changed.
set -eu
BITS=$1 LIBC=$2 OUT=$3 O=$4
JOBS=${JOBS:-3}
G=${G-}
X=${DB_CFLAGS-}
DB=third_party/dropbear
INC=src/c4ix/libc/include
case $BITS in
32) if [ "${C4LC32:-compiled}" = interp ]; then CC="./c4sp32 -c 400000 src/c4sp/lisp/c4lc.lisp"; COMP=c4sp32
    else CC="./c4sc-host32 -c 400000 compile"; COMP=c4sc-host32; fi
    LINK=./c4rlink32 ;;
64) CC="./c4sc-host compile"; COMP=c4sc-host; LINK=./c4rlink
    # PORTS_LP64=1 (plan-lp64 L6): LP64, c4lc -mlp64 (LIBC the LP64 copy,
    # lp64/libc.c4s); the stamp says the model
    if [ "${PORTS_LP64:-}" = 1 ]; then CC="$CC -mlp64"; BITS=64lp; fi ;;
*) echo "db-build: BITS is 32 or 64"; exit 1 ;;
esac
list() { sed -n "s/^$1 //p" $DB/FILES; }
mkdir -p "$O/n" "$O/t" "$OUT"

if [ ! -f "$O/stamp" ] || [ "$(cat "$O/stamp")" != "$BITS $G $COMP $X" ] || \
   [ -n "$(find $DB $INC $COMP src/c4sp/lisp/c4lc*.lisp -newer "$O/stamp" -type f -print -quit)" ]; then
    echo "db-build: compiling Dropbear at $BITS bits"
    rm -f "$O"/n/* "$O"/t/* "$O/stamp"
    # each unit by its path in the repo (-I .), so the source map names
    # third_party/dropbear/...; the "..." includes are found beside it
    unit() {    # unit DIR PATH [FLAGS...]: compile PATH into DIR
        local d=$1 p=$2 n
        shift 2
        n=$(echo $p | tr / _ | sed 's/\.c$//')
        # libtomcrypt's own units see its internal macros, as its Makefile has them
        case $p in libtomcrypt/*) set -- "$@" -D LTC_SOURCE ;; esac
        $CC -O $G -conforming -fno-builtin -c $X "$@" \
            -D __c4__ -D LOCALOPTIONS_H_EXISTS -D DROPBEAR_SERVER -D DROPBEAR_CLIENT \
            -D DROPBEAR_MULTI -D DBMULTI_dropbear -D DBMULTI_dbclient -D DBMULTI_dropbearkey \
            -D DBMULTI_scp -D PROGRESS_METER \
            -I $DB -I $DB/src -I $DB/libtomcrypt/src/headers -I $DB/libtommath -I $INC -I src/c4ix/include -I . \
            "$DB/$p" "$O/$d/$n.c4o" > "$O/$d/$n.log" 2>&1 || touch "$O/$d/$n.bad"
    }
    for p in $(list multi) $(list crypto) $(list kat) $(list bench); do
        unit n $p &
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    done
    for p in $(list crypto) $(list test); do
        unit t $p -D LTC_TEST &
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    done
    wait
    bad=$(ls "$O"/n/*.bad "$O"/t/*.bad 2> /dev/null || true)
    if [ -n "$bad" ]; then
        for b in $bad; do
            echo "db-build: $(basename $b .bad) did not compile:"
            grep -v '^;;' "${b%.bad}.log" | tail -5
        done
        exit 1
    fi
    echo "$BITS $G $COMP $X" > "$O/stamp"
fi
objs() {    # objs DIR LIST...: the objects of the units in the lists
    local d=$1 p
    shift
    for l in "$@"; do for p in $(list $l); do echo "$O/$d/$(echo $p | tr / _ | sed 's/\.c$//').c4o"; done; done
}
link() {    # link NAME OBJS...
    local name=$1 out="$OUT/c4ix-$1.c4r"
    shift
    if [ ! -f "$out" ] || [ "$O/stamp" -nt "$out" ] || [ "$LIBC" -nt "$out" ] || [ "$LINK" -nt "$out" ]; then
        $LINK "$@" -l "$LIBC" -o "$out" > "$O/link-$name.log" 2>&1 || { echo "db-build: $name's link failed:"; tail -8 "$O/link-$name.log"; return 1; }
        echo "db-build: $out, $(wc -c < "$out") bytes"
    fi
}
st=0
want() { case " ${DB_LINK:-dropbearmulti dbkat dbbench} " in *" $1 "*) return 0 ;; esac; return 1; }
if want dropbearmulti; then link dropbearmulti $(objs n multi crypto) || st=1; fi
if want dbkat; then link dbkat $(objs n kat) $(objs t crypto test) || st=1; fi
if want dbbench; then link dbbench $(objs n bench crypto) || st=1; fi
exit $st
