#!/bin/bash
# tools/sftp-build.sh -- OpenSSH's sftp-server for C4IX (docs/c4ix-ssh.md,
# S7), from third_party/openssh (tools/sftp-vendor.sh): Dropbear runs it
# for the "sftp" subsystem (localoptions.h's SFTPSERVER_PATH)
#
#   tools/sftp-build.sh BITS LIBC OUT OBJDIR
#
# Writes OUT (c4ix-sftp-server.c4r). BITS 32 compiles with c4sc-host32 and
# links with c4rlink32; 64 with c4sc-host and c4rlink, as tools/db-build.sh
# does. LIBC is the shared libc.c4s to link against, OBJDIR where the
# objects are kept. JOBS compiles at once (default 3); G a -g flag;
# SFTP_CFLAGS more flags for every unit.
#
# FILES lists the units: "unit F" from OpenSSH, "own F" this tree's
# (c4ix/). Each is compiled -O -conforming
# -fno-builtin, by its path in the repository, as Dropbear's are.
# Compiles again only when the vendored tree, libc's headers or the
# compiler changed since it did (OBJDIR/stamp); links again when a unit
# was compiled, or LIBC changed.
set -eu
BITS=$1 LIBC=$2 OUT=$3 O=$4
JOBS=${JOBS:-3}
G=${G-}
X=${SFTP_CFLAGS-}
S=third_party/openssh
INC=src/c4ix/libc/include
case $BITS in
32) if [ "${C4LC32:-compiled}" = interp ]; then CC="./c4sp32 -c 400000 src/c4sp/lisp/c4lc.lisp"; COMP=c4sp32
    else CC="./c4sc-host32 -c 400000 compile"; COMP=c4sc-host32; fi
    LINK=./c4rlink32 ;;
64) CC="./c4sc-host compile"; COMP=c4sc-host; LINK=./c4rlink ;;
*) echo "sftp-build: BITS is 32 or 64"; exit 1 ;;
esac
units() { sed -n 's/^\(unit\|own\) //p' $S/FILES; }
obj() { echo "$O/$(echo $1 | tr / _ | sed 's/\.c$//').c4o"; }
mkdir -p "$O" "$(dirname "$OUT")"

if [ ! -f "$O/stamp" ] || [ "$(cat "$O/stamp")" != "$BITS $G $COMP $X" ] || \
   [ -n "$(find $S $INC $COMP src/c4sp/lisp/c4lc*.lisp -newer "$O/stamp" -type f -print -quit)" ]; then
    echo "sftp-build: compiling sftp-server at $BITS bits"
    rm -f "$O"/*.c4o "$O"/*.log "$O"/*.bad "$O/stamp"
    unit() {    # unit PATH: compile PATH
        local p=$1 o
        o=$(obj $p)
        $CC -O $G -conforming -fno-builtin -c $X -D __c4__ -D HAVE_CONFIG_H \
            -I $S -I $S/openbsd-compat -I $INC -I $S/c4ix/include -I src/c4ix/include -I . \
            "$S/$p" "$o" > "${o%.c4o}.log" 2>&1 || touch "${o%.c4o}.bad"
    }
    for p in $(units); do
        unit $p &
        while [ "$(jobs -rp | wc -l)" -ge "$JOBS" ]; do wait -n || true; done
    done
    wait
    bad=$(ls "$O"/*.bad 2> /dev/null || true)
    if [ -n "$bad" ]; then
        for b in $bad; do
            echo "sftp-build: $(basename $b .bad) did not compile:"
            grep -v '^;;' "${b%.bad}.log" | tail -5
        done
        exit 1
    fi
    echo "$BITS $G $COMP $X" > "$O/stamp"
fi
if [ ! -f "$OUT" ] || [ "$O/stamp" -nt "$OUT" ] || [ "$LIBC" -nt "$OUT" ] || [ "$LINK" -nt "$OUT" ]; then
    $LINK $(for p in $(units); do obj $p; done) -l "$LIBC" -o "$OUT" > "$O/link.log" 2>&1 ||
        { echo "sftp-build: the link failed:"; tail -12 "$O/link.log"; exit 1; }
    echo "sftp-build: $OUT, $(wc -c < "$OUT") bytes"
fi
