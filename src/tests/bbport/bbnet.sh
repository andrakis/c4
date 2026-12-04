#!/bin/bash
# src/tests/bbport/bbnet.sh -- Busybox's network applets in C4IX, over
# loopback (docs/busybox-port.md): one boot of the images' C4IX under
# libjs, and what each applet did, checked.
#
#   src/tests/bbport/bbnet.sh [--mmu]       (from the top of the repo)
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
MMU=
[ "$1" = --mmu ] && MMU=--mmu
F=/usr/lib/c4ke.c4r
out=$(HOME=/nonexistent timeout 600 $LIBJS $MMU -m 64 -c 4000000000 -d $IMAGES/disk $IMAGES/c4ix32.c4r 2>&1 <<EOF
echo BB-LIST
busybox --list
echo BB-END
echo BB-NAMES
ls /usr/busybox/bin
echo BB-END
busybox httpd -f -p 8080 -h /usr/lib &
busybox ping -c 3 127.0.0.1
busybox wget -O /got1 http://127.0.0.1:8080/c4ke.c4r
busybox wget -q -O - http://127.0.0.1:8080/nothing-here
kill %1
wait
crc32 /got1 $F
busybox nc -l -p 9000 > /got2 &
busybox ping -c 1 127.0.0.1
nc 127.0.0.1 9000 < $F
wait
crc32 /got2
nc -l 9001 < $F &
busybox ping -c 1 127.0.0.1
busybox nc 127.0.0.1 9001 < /dev/null > /got3
wait
crc32 /got3
busybox nc -l -p 9002 &
busybox ping -c 1 127.0.0.1
echo hello-telnet | busybox telnet 127.0.0.1 9002
wait
echo BB-DNS
/usr/busybox/bin/nslookup localhost
echo BB-END
exit
EOF
)
fails=0
check() {
    if [ "$2" = yes ]; then echo "bbnet${MMU:+ $MMU}: $1"; else echo "bbnet${MMU:+ $MMU}: FAILED: $1"; fails=$((fails + 1)); fi
}
yes_if() { if "$@" > /dev/null 2>&1; then echo yes; else echo no; fi; }
section() { printf '%s\n' "$out" | sed -n "/^$1\$/,/^BB-END\$/p" | grep -v "^$1\$\|^BB-END\$\|^c4ix:\|^\$" | sort; }

check "busybox --list says the six" \
    $( [ "$(section BB-LIST | tr '\n' ' ')" = "httpd nc nslookup ping telnet wget " ] && echo yes || echo no)
check "/usr/busybox/bin holds the six" \
    $( [ "$(section BB-NAMES | tr '\n' ' ')" = "httpd nc nslookup ping telnet wget " ] && echo yes || echo no)
crc=$(printf '%s\n' "$out" | sed -n "s|^\([0-9a-f]*\) [0-9]* $F\$|\1 |p" | head -1)
size=$(printf '%s\n' "$out" | sed -n "s|^[0-9a-f]* \([0-9]*\) $F\$|\1|p" | head -1)
same() { printf '%s\n' "$out" | grep -qx "${crc}$size $1"; }
check "ping -c 3: three replies, no loss" \
    $(yes_if eval 'printf "%s\n" "$out" | grep -q "^3 packets transmitted, 3 packets received, 0% packet loss$" &&
                   [ $(printf "%s\n" "$out" | grep -c "^64 bytes from 127.0.0.1: seq=[0-2] ttl=64 time=") -ge 3 ]')
check "httpd -f to wget: $F, every byte" $(yes_if same /got1)
check "httpd's 404 to wget" $(yes_if eval 'printf "%s\n" "$out" | grep -q "^wget: server returned error: HTTP/1.1 404 Not Found"')
check "nc -l from C4IX's nc: every byte" $(yes_if same /got2)
check "nc to C4IX's nc -l: every byte" $(yes_if same /got3)
check "telnet's line to nc -l" \
    $(yes_if eval 'printf "%s\n" "$out" | grep -q "^Connected to 127.0.0.1" && printf "%s\n" "$out" | grep -q "^hello-telnet"')
check "nslookup localhost, by its own name" \
    $( [ "$(section BB-DNS | tr '\n' '|')" = "Address 1: 127.0.0.1 localhost|Address 1: 127.0.0.1 localhost|Name:      localhost|Server:    127.0.0.1|" ] && echo yes || echo no)
[ -n "$crc" ] || { echo "bbnet${MMU:+ $MMU}: no crc32 of $F"; fails=$((fails + 1)); }
if [ $fails = 0 ]; then echo "bbnet${MMU:+ $MMU}: ok"; exit 0; fi
printf '%s\n' "$out" | grep -v "^sl4b" | tail -60 > ${BBNET_LOG:-/dev/null}
exit 1
