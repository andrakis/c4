#!/bin/bash
# src/tests/bbport/bbftp.sh -- Busybox's FTP and passwords in C4IX, over
# loopback (docs/busybox-port.md): one boot of the images' C4IX under
# libjs, and what each applet did, checked.
#
#   src/tests/bbport/bbftp.sh [--fork]   (from the top of the repo)
#
# cryptpw's hashes are libc's crypt (musl's), against the host's (glibc's,
# by Perl); passwd sets root's password in /etc/shadow; tcpsvd starts ftpd
# for each connection, which takes root and that password (libc's
# getpwnam, getspnam and crypt), and ftpput and ftpget move a file both
# ways; a wrong password is refused; ftpd's folder is its root (chroot:
# nothing above it reachable); ftpd -a takes anonymous logins.
# --fork runs busybox-mmu (the MMU on): tcpsvd forks its children, where
# busybox re-executes itself.
#
# IMAGES the images (default src/c4bb/images), LIBJS how libjs runs
# (default node libjs/cli.js). Prints a line per check, "bbftp: ok" at
# the end if all held, and exits 1 if one did not.
IMAGES=${IMAGES:-src/c4bb/images}
LIBJS=${LIBJS:-node libjs/cli.js}
MMU= FORK= BB=busybox NAMES=/usr/busybox/bin
[ "${1:-}" = --fork ] && { MMU=--mmu FORK=--fork BB=busybox-mmu NAMES=/usr/busybox/mmu/bin; }
TAG="bbftp${FORK:+ $FORK}"
out=$(HOME=/nonexistent timeout 900 $LIBJS $MMU -m 64 -c 40000000000 -d $IMAGES/disk $IMAGES/c4ix32.c4r 2>&1 <<EOF
echo BB-CRYPT
$BB cryptpw -m sha512 -S saltsalt secret
$BB cryptpw -m sha256 -S saltsalt secret
$BB cryptpw -m md5 -S saltsalt secret
$BB cryptpw -m des -S ab secret
echo BB-END
echo BB-SHADOW1
cat /etc/shadow
echo BB-END
$BB passwd
secret
secret
echo BB-SHADOW2
cat /etc/shadow
echo BB-END
mkdir /tmp/ftp
echo hello-ftp-c4ix > /tmp/up.txt
$NAMES/tcpsvd -vE 127.0.0.1 21 $NAMES/ftpd -w /tmp/ftp &
$BB ping -c 1 127.0.0.1
$BB ftpput -u root -p secret 127.0.0.1 put.txt /tmp/up.txt
$BB ftpget -u root -p secret 127.0.0.1 /tmp/got.txt put.txt
crc32 /tmp/up.txt
crc32 /tmp/got.txt
crc32 /tmp/ftp/put.txt
echo BB-BAD
$BB ftpget -u root -p wrong 127.0.0.1 /tmp/bad.txt put.txt
echo BB-END
echo BB-JAIL
$BB ftpget -u root -p secret 127.0.0.1 /tmp/esc1.txt /etc/shadow
$BB ftpget -u root -p secret 127.0.0.1 /tmp/esc2.txt ../../etc/shadow
echo BB-END
ls /tmp/esc1.txt /tmp/esc2.txt
kill %1
wait
$NAMES/tcpsvd -vE 127.0.0.1 2121 $NAMES/ftpd -a root /tmp/ftp &
$BB ping -c 1 127.0.0.1
$BB ftpget -P 2121 -u anonymous -p guest 127.0.0.1 /tmp/anon.txt put.txt
crc32 /tmp/anon.txt
kill %1
wait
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
section() { printf '%s\n' "$out" | sed -n "/^$1\$/,/^BB-END\$/p" | grep -v "^$1\$\|^BB-END\$\|^c4ix@\|^\$\|^persist: \|^tar: cannot write /build/"; }
host() { perl -e 'print crypt($ARGV[0], $ARGV[1]), "\n"' "$@"; }

want="$(host secret '$6$saltsalt$')
$(host secret '$5$saltsalt$')
$(host secret '$1$saltsalt$')
$(host secret ab)"
check "cryptpw's SHA-512, SHA-256, MD5 and DES are the host's" \
    $( [ "$(section BB-CRYPT)" = "$want" ] && echo yes || echo no)
check "/etc/shadow first: root locked" $( [ "$(section BB-SHADOW1)" = "root:*:::::::" ] && echo yes || echo no)
check "passwd: root's SHA-256 hash in /etc/shadow" \
    $(yes_if eval 'section BB-SHADOW2 | grep -q "^root:\\\$5\\\$[^:]*:[0-9]*:"')
crc=$(printf '%s\n' "$out" | sed -n "s|^\([0-9a-f]* [0-9]*\) /tmp/up.txt\$|\1|p" | head -1)
same() { [ -n "$crc" ] && printf '%s\n' "$out" | grep -qx "$crc $1"; }
check "ftpput as root, its password: the file in ftpd's folder" $(yes_if same /tmp/ftp/put.txt)
check "ftpget as root: every byte back" $(yes_if same /tmp/got.txt)
check "a wrong password: 530" $(yes_if eval 'section BB-BAD | grep -q "530"')
check "ftpd's folder is its root: /etc/shadow, and ../../etc/shadow, not there (550)" \
    $(yes_if eval '[ $(section BB-JAIL | grep -c "550") -ge 2 ] && ! printf "%s
" "$out" | grep -q "^/tmp/esc"')
check "ftpd -a: anonymous gets the file" $(yes_if same /tmp/anon.txt)
check "tcpsvd said each connection" $(yes_if eval 'printf "%s\n" "$out" | grep -q "^tcpsvd: .*127.0.0.1"')
if [ $fails = 0 ]; then echo "$TAG: ok"; exit 0; fi
printf '%s\n' "$out" | grep -v "^sl4b" > ${BBFTP_LOG:-/dev/null}
exit 1
