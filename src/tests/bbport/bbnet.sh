#!/bin/bash
# src/tests/bbport/bbnet.sh -- Busybox's network applets in C4IX, over
# loopback (docs/busybox-port.md): one boot of the images' C4IX under
# libjs, and what each applet did, checked.
#
#   src/tests/bbport/bbnet.sh [--mmu] [--fork]   (from the top of the repo)
#
# --fork runs busybox-mmu (the MMU on): the same applets built to fork,
# httpd a child for each connection, where busybox re-executes itself;
# its names are in /usr/busybox/mmu/bin.
#
# IMAGES the images (default src/c4bb/images), LIBJS how libjs runs
# (default node libjs/cli.js). Prints a line per check, "bbnet: ok" at
# the end if all held, and exits 1 if one did not.
#
# nc goes both ways against C4IX's own nc. Busybox's, as nc 1.10, ends
# when the other side closes, and a background job's stdin here is at its
# end from the start: so the side that listens in the background is the
# one whose end does not matter (Busybox's, receiving; or C4IX's, which
# sends a file, its stdin, and waits for the other side).
IMAGES=${IMAGES:-src/c4bb/images}
LIBJS=${LIBJS:-node libjs/cli.js}
MMU= FORK= BB=busybox NAMES=/usr/busybox/bin
for a in "$@"; do
    case $a in
    --mmu) MMU=--mmu ;;
    --fork) MMU=--mmu FORK=--fork BB=busybox-mmu NAMES=/usr/busybox/mmu/bin ;;
    esac
done
TAG="bbnet${MMU:+ $MMU}${FORK:+ $FORK}"
F=/usr/lib/c4ke.c4r
out=$(HOME=/nonexistent timeout 600 $LIBJS $MMU -m 64 -c 4000000000 -d $IMAGES/disk $IMAGES/c4ix32.c4r 2>&1 <<EOF
echo BB-LIST
$BB --list
echo BB-END
echo BB-NAMES
ls $NAMES
echo BB-END
$BB httpd -f -p 8080 -h /usr/lib &
$BB ping -c 3 127.0.0.1
$BB wget -O /got1 http://127.0.0.1:8080/c4ke.c4r
$BB wget -q -O - http://127.0.0.1:8080/nothing-here
${FORK:+hload -n 40 -c 4 -q http://127.0.0.1:8080/c4ke.c4r}
kill %1
wait
crc32 /got1 $F
$BB nc -l -p 9000 > /got2 &
$BB ping -c 1 127.0.0.1
nc 127.0.0.1 9000 < $F
wait
crc32 /got2
nc -l 9001 < $F &
$BB ping -c 1 127.0.0.1
$BB nc 127.0.0.1 9001 < /dev/null > /got3
wait
crc32 /got3
$BB nc -l -p 9002 &
$BB ping -c 1 127.0.0.1
echo hello-telnet | $BB telnet 127.0.0.1 9002
wait
echo BB-DNS
$NAMES/nslookup localhost
echo BB-END
exit
EOF
)
fails=0
check() {
    if [ "$2" = yes ]; then echo "$TAG: $1"; else echo "$TAG: FAILED: $1"; fails=$((fails + 1)); fi
}
yes_if() { if "$@" > /dev/null 2>&1; then echo yes; else echo no; fi; }
# persist (the root's copy, written at a first boot) runs beside the test and
# may print into a section, as it ran out of memory in bbftp's 64 MB
section() { printf '%s\n' "$out" | sed -n "/^$1\$/,/^BB-END\$/p" | grep -v "^$1\$\|^BB-END\$\|^c4ix@\|^\$\|^persist: \|^tar: cannot write /build/" | sort; }

# the applets: the disk manifest's BUSYBOX line (src/c4bb/fs/c4ix.vfs.txt),
# which is the configuration's (bb-config.sh), sorted as section() sorts --
# but for passwd, which each Busybox has and whose name is busybox-suid's,
# as su's is (docs/c4ix-users.md, U4): /usr/busybox/bin has those two. With
# --fork, busybox-mmu's: its BUSYBOX_MMU line too (ash and configure's
# tools, 2026-12-20), which /usr/busybox/mmu/bin names as well. And test's
# other two names, [ and [[ (TEST1, TEST2; plan-shtools, 2026-12-31): the
# line says test, and of those two only /bin's [ is a name on the disk
names() { echo "$(sed -n 's/^BUSYBOX = //p' src/c4bb/fs/c4ix.vfs.txt) ${FORK:+$(sed -n 's/^BUSYBOX_MMU = //p' src/c4bb/fs/c4ix.vfs.txt)} $*" | tr ' ' '\n' | grep . | sort | tr '\n' ' '; }
ALL="$(names passwd '[' '[[')"
HELD="$(if [ -n "$FORK" ]; then names; else names passwd su; fi)"
check "busybox --list says the $(echo $ALL | wc -w) the manifest has" \
    $( [ "$(section BB-LIST | tr '\n' ' ')" = "$ALL" ] && echo yes || echo no)
check "$NAMES holds its $(echo $HELD | wc -w)" \
    $( [ "$(section BB-NAMES | tr '\n' ' ')" = "$HELD" ] && echo yes || echo no)
crc=$(printf '%s\n' "$out" | sed -n "s|^\([0-9a-f]*\) [0-9]* $F\$|\1 |p" | head -1)
size=$(printf '%s\n' "$out" | sed -n "s|^[0-9a-f]* \([0-9]*\) $F\$|\1|p" | head -1)
same() { printf '%s\n' "$out" | grep -qx "${crc}$size $1"; }
check "ping -c 3: three replies, no loss" \
    $(yes_if eval 'printf "%s\n" "$out" | grep -q "^3 packets transmitted, 3 packets received, 0% packet loss$" &&
                   [ $(printf "%s\n" "$out" | grep -c "^64 bytes from 127.0.0.1: seq=[0-2] ttl=64 time=") -ge 3 ]')
check "httpd -f to wget: $F, every byte" $(yes_if same /got1)
check "httpd's 404 to wget" $(yes_if eval 'printf "%s\n" "$out" | grep -q "^wget: server returned error: HTTP/1.1 404 Not Found"')
[ -n "$FORK" ] && check "httpd forks for 40 quick connections, 4 at once: none lost" \
    $(yes_if eval 'printf "%s\n" "$out" | grep -q "^Complete requests: *40$" && printf "%s\n" "$out" | grep -q "^Failed requests: *0$"')
check "nc -l from C4IX's nc: every byte" $(yes_if same /got2)
check "nc to C4IX's nc -l: every byte" $(yes_if same /got3)
check "telnet's line to nc -l" \
    $(yes_if eval 'printf "%s\n" "$out" | grep -q "^Connected to 127.0.0.1" && printf "%s\n" "$out" | grep -q "^hello-telnet"')
check "nslookup localhost, by its own name" \
    $( [ "$(section BB-DNS | tr '\n' '|')" = "Address 1: 127.0.0.1 localhost|Address 1: 127.0.0.1 localhost|Name:      localhost|Server:    127.0.0.1|" ] && echo yes || echo no)
[ -n "$crc" ] || { echo "$TAG: no crc32 of $F"; fails=$((fails + 1)); }
if [ $fails = 0 ]; then echo "$TAG: ok"; exit 0; fi
printf '%s\n' "$out" | grep -v "^sl4b" | tail -60 > ${BBNET_LOG:-/dev/null}
exit 1
