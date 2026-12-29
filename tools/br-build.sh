#!/bin/bash
# tools/br-build.sh -- C4IX's TLS (docs/c4ix-tls.md): fetch, over libtls
# (src/c4ix/tls) and BearSSL (third_party/bearssl, tools/br-vendor.sh), and
# BearSSL's own test programs
#
#   tools/br-build.sh BITS LIBC OUTDIR OBJDIR
#
# Writes into OUTDIR:
#   c4ix-fetch.c4r          /bin/fetch
#   c4ix-brtc1.c4r .. brtc3 BearSSL's known-answer tests (test_crypto.c, in
#                           three parts: patches/0002), each taking test names
#   c4ix-brx509.c4r         its X.509 suite: run it where test/x509 is
#   c4ix-brspeed.c4r        its timings, by name
#   c4ix-tlskat.c4r         libtls's accelerators against BearSSL's C (tlskat.c)
#   c4ix-curlget.c4r        ports/curl's test program, when BR_LINK names it:
#                           BR_CURLGET is its objects (test-tls.sh)
# BITS 32 compiles with c4sc-host32 and links with c4rlink32; 64 with
# c4sc-host and c4rlink, as tools/db-build.sh does. LIBC is libc.c4s,
# OBJDIR where the objects are kept. JOBS compiles at once (default 3);
# BR_CFLAGS more flags for every unit; BR_LINK the programs to link
# (default all); G=-g source maps (the disks').
#
# BearSSL's units are linked as library members (--start-lib): a program
# gets only the units it reaches.
#
# Compiles again only when the vendored tree, src/c4ix/tls, libc's headers
# or the compiler changed since it did (OBJDIR/stamp); links again when a
# unit was compiled, or LIBC changed.
set -eu
BITS=$1 LIBC=$2 OUT=$3 O=$4
JOBS=${JOBS:-3}
X=${BR_CFLAGS-}
G=${G-}
BR=third_party/bearssl
TLS=src/c4ix/tls
INC=src/c4ix/libc/include
case $BITS in
32) if [ "${C4LC32:-compiled}" = interp ]; then CC="./c4sp32 -c 400000 src/c4sp/lisp/c4lc.lisp"; COMP=c4sp32
    else CC="./c4sc-host32 -c 400000 compile"; COMP=c4sc-host32; fi
    LINK=./c4rlink32 ;;
64) CC="./c4sc-host compile"; COMP=c4sc-host; LINK=./c4rlink
    # PORTS_LP64=1 (plan-lp64 L6): LP64, c4lc -mlp64 (LIBC the LP64 copy,
    # lp64/libc.c4s); the stamp says the model
    if [ "${PORTS_LP64:-}" = 1 ]; then CC="$CC -mlp64"; BITS=64lp; fi ;;
*) echo "br-build: BITS is 32 or 64"; exit 1 ;;
esac
list() { sed -n "s/^$1 //p" $BR/FILES; }
oname() { echo "$O/$(echo $1 | tr / _ | sed 's/\.c$//')${2-}.c4o"; }
# our own units
C4UNITS="$TLS/tls.c $TLS/tlsaccel.c $TLS/fetch.c $TLS/fetchcmd.c $TLS/tlskat.c"
mkdir -p "$O" "$OUT"

if [ ! -f "$O/stamp" ] || [ "$(cat "$O/stamp")" != "$BITS $G $COMP $X" ] || \
   [ -n "$(find $BR $TLS $INC src/c4ix/include/c4ix_accel.h $COMP src/c4sp/lisp/c4lc*.lisp -newer "$O/stamp" -type f -print -quit)" ]; then
    echo "br-build: compiling at $BITS bits"
    rm -f "$O"/*.c4o "$O"/*.log "$O"/*.bad "$O/stamp"
    unit() {    # unit PATH SUFFIX [FLAGS...]: compile PATH, by its path in the repo (-I .)
        local p=$1 n
        n=$(oname $p $2)
        shift 2
        $CC -O $G -conforming -fno-builtin -c $X "$@" -D __c4__ \
            -I $BR/inc -I $BR/src -I $INC -I src/c4ix/include -I $TLS -I . \
            "$p" "$n" > "${n%.c4o}.log" 2>&1 || touch "${n%.c4o}.bad"
    }
    go() { "$@" & while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done; }
    for p in $(list lib) test/test_x509.c test/test_speed.c; do go unit $BR/$p ""; done
    for n in 1 2 3; do go unit $BR/test/test_crypto.c _$n -D TC_PART=$n; done
    for p in $C4UNITS; do go unit $p ""; done
    wait
    bad=$(ls "$O"/*.bad 2> /dev/null || true)
    if [ -n "$bad" ]; then
        echo "br-build: $(echo $bad | wc -w) units did not compile"
        for b in $bad; do
            echo "br-build: $(basename $b .bad):"
            grep -v '^;;' "${b%.bad}.log" | grep -v '^warning' | tail -3
        done
        exit 1
    fi
    echo "$BITS $G $COMP $X" > "$O/stamp"
fi
libobjs() { local p; for p in $(list lib); do oname $BR/$p ""; done; }
link() {    # link NAME OBJS...: the objects, BearSSL as members
    local name=$1 out="$OUT/c4ix-$1.c4r"
    shift
    if [ ! -f "$out" ] || [ "$O/stamp" -nt "$out" ] || [ "$LIBC" -nt "$out" ] || [ "$LINK" -nt "$out" ]; then
        $LINK "$@" --start-lib $(libobjs) --end-lib -l "$LIBC" -o "$out" > "$O/link-$name.log" 2>&1 ||
            { echo "br-build: $name's link failed:"; grep -v '^;;' "$O/link-$name.log" | tail -8; return 1; }
        echo "br-build: $out, $(wc -c < "$out") bytes"
    fi
}
st=0
want() { case " ${BR_LINK:-fetch brtc1 brtc2 brtc3 brx509 brspeed tlskat} " in *" $1 "*) return 0 ;; esac; return 1; }
if want fetch; then link fetch $(oname $TLS/fetchcmd.c "") $(oname $TLS/fetch.c "") $(oname $TLS/tls.c "") $(oname $TLS/tlsaccel.c "") || st=1; fi
if want tlskat; then link tlskat $(oname $TLS/tlskat.c "") $(oname $TLS/tlsaccel.c "") || st=1; fi
# ports/curl's test program: BR_CURLGET its objects (curlget, libcurl, libz),
# libtls under them; only when BR_LINK names it (test-tls)
if want curlget; then link curlget ${BR_CURLGET:?no BR_CURLGET} $(oname $TLS/tls.c "") $(oname $TLS/tlsaccel.c "") || st=1; fi
for n in 1 2 3; do
    if want brtc$n; then link brtc$n $(oname $BR/test/test_crypto.c _$n) || st=1; fi
done
if want brx509; then link brx509 $(oname $BR/test/test_x509.c "") || st=1; fi
if want brspeed; then link brspeed $(oname $BR/test/test_speed.c "") || st=1; fi
exit $st
