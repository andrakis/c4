#!/bin/bash
# test-minroot.sh - the minimal root archive (`make test-minroot`,
# plan-minroot, docs/c4ix-packages.md): what every boot of the libjs disk
# unpacks is what cc needs, and the rest comes as lazy files or packages.
#
#   - c4ix-root.tgz stays under 1 MB unpacked, so it cannot creep back to
#     the 33 MB that no longer fitted a 64 MB machine; c4ix-dev.tar (init
#     --dev) is /build, a plain tar read where it is (plan-devarch), and
#     with the disk's lazy usr/ and the minimal archive the whole tree;
#   - a 32 MB machine with no MMU and no drive 1 unpacks it with nothing
#     said, has the most of its memory free after, compiles and runs a
#     program with cc, and reads /usr's sources as lazy files;
#   - pkg install build from the disk's own repository (/usr/share/pkgs,
#     make disk-pkgs) installs build alone -- the disk is made of the
#     rest (c4ix-provides.txt) -- and b4ke -C /usr then remakes nothing.
set -u
cd "$(dirname "$0")/../.."
IMAGES=src/c4bb/images
D=$IMAGES/disk
LIBJS="node libjs/cli.js"
fail=0
ok()  { echo "test-minroot: $1 OK"; }
bad() { echo "test-minroot: $1 FAILED"; fail=1; }
[ -f $D/c4ix-root.tgz ] && [ -f $D/c4ix-dev.tar ] || { echo "test-minroot: no c4ix-root.tgz and c4ix-dev.tar in $D (make c4bb-images)"; exit 1; }

# ---- the two archives ----
rb=$(tar tvzf $D/c4ix-root.tgz | awk '{t += $3} END {print t + 0}')
db=$(tar tvf $D/c4ix-dev.tar | awk '{t += $3} END {print t + 0}')
if [ "$rb" -gt 0 ] && [ "$rb" -lt 1048576 ]; then ok "c4ix-root.tgz is $rb bytes unpacked, under 1 MB"
else bad "c4ix-root.tgz is $rb bytes unpacked, under 1 MB"; fi
# /build alone, a plain tar (persist reads it where it is, and would unpack
# a gzipped one), whose /build is the build package's (c4ixtree.py)
other=$(tar tf $D/c4ix-dev.tar | grep -v '^build/' | head -3)
if [ "$(head -c 2 $D/c4ix-dev.tar | od -An -tx1 | tr -d ' ')" != 1f8b ] && [ -z "$other" ] &&
   tar tf $D/c4ix-dev.tar | grep -qx 'build/c4ix.c4r' && tar tf $D/c4ix-dev.tar | grep -qx 'build/bin/c4ix-echo.c4r'; then
    ok "c4ix-dev.tar ($db bytes) is /build, a plain tar"
else bad "c4ix-dev.tar is /build, a plain tar"; echo "  not /build: $other"; fi
if grep -q '^usr/: hostdir(usr/)' <(tr -d '\t' < $D/c4ix.vfs.txt) && [ -f $D/usr/src/c4ix/user/sh.c ] && [ ! -e $D/usr/include ]; then
    ok "the disk has /usr's sources as lazy files (usr/), not the archive's include/"
else bad "the disk has /usr's sources as lazy files (usr/), not the archive's include/"; fi

# ---- 32 MB, no MMU, no drive 1 ----
# wait 4: the archive's unpacker (persist), its status after it. The shell
# says nothing of a child it waits for, as ash does ("[4] done (0)" was
# C4IX's old sh's, and is said now only for a task not its child)
out=$(printf 'wait 4; echo "unpacked $?"\ncat /proc/meminfo\ncc -o /tmp/h.c4r /usr/src/c4ix/examples/hello.c\n/tmp/h.c4r\ncat /usr/src/c4ix/user/echo.c | wc\nls /usr/docs\nexit\n' | \
      timeout 600 $LIBJS -m 32 -c 8000000000 -d $D $IMAGES/c4ix32.c4r 2>&1 | tr -d '\r')
used=$(echo "$out" | sed -n 's/^used \([0-9]*\)$/\1/p' | head -1)
if echo "$out" | grep -q "unpacked 0$" && ! echo "$out" | grep -qE 'persist:.*(out of memory|does not fit|failed)|tar: cannot' &&
   [ -n "$used" ] && [ "$used" -lt 8192 ]; then
    ok "32 MB, no MMU, no drive 1: the archive unpacks with nothing said, ${used} KB of the heap in use after"
else bad "32 MB, no MMU, no drive 1: the archive unpacks with nothing said, under 8 MB of the heap in use after"
    echo "$out" | grep -E 'persist|tar:|done|^unpacked|^used' | head -5; fi
if echo "$out" | grep -qF "hello from a program compiled inside C4IX"; then ok "cc compiles a program on the minimal archive, and it runs"
else bad "cc compiles a program on the minimal archive, and it runs"; echo "$out" | grep -E 'cc|c4lc|hello' | head -5; fi
b=$(wc -c < src/c4ix/user/echo.c); n=$(wc -l < src/c4ix/user/echo.c)
if echo "$out" | grep -qx "$b bytes $n lines" && echo "$out" | grep -qx 'c4ix-design.md'; then
    ok "/usr's sources and docs are there, read from the disk when opened"
else bad "/usr's sources and docs are there, read from the disk when opened"; echo "$out" | grep -E 'echo.c|design|cannot' | head -4; fi

# ---- pkg install build, from the disk's own repository ----
if [ ! -f $D/pkgs/INDEX ]; then
    bad "the disk has its own package repository (make disk-pkgs)"
else
    out=$(printf 'wait 4\npkg install build\npkg list\nb4ke -n -C /usr\ncat /proc/meminfo\nexit\n' | \
          timeout 1200 $LIBJS -m 64 -c 40000000000 -d $D $IMAGES/c4ix32.c4r 2>&1 | tr -d '\r')
    inst=$(echo "$out" | sed -n 's/^pkg: installing \([^ ]*\) .*/\1/p' | tr '\n' ' ')
    if [ "$inst" = "build-32 " ]; then ok "pkg install build installs build-32 alone, from /usr/share/pkgs: the disk is the rest"
    else bad "pkg install build installs build-32 alone, from /usr/share/pkgs: the disk is the rest (it installed: $inst)"
        echo "$out" | grep -E '^pkg' | head -8; fi
    if echo "$out" | grep -qF "b4ke: all built, in /build" && ! echo "$out" | grep -qE ": [1-9][0-9]* ran, "; then
        ok "b4ke -C /usr finds everything up to date after it"
    else bad "b4ke -C /usr finds everything up to date after it"; echo "$out" | grep -E 'b4ke' | grep -v ' 0 ran' | head -6; fi
fi

[ $fail = 0 ] && echo "test-minroot: all OK" || echo "test-minroot: FAILURES"
exit $fail
