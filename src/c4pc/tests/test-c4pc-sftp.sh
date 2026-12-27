#!/bin/bash
# test-c4pc-sftp.sh -- SSH's S7 (docs/c4ix-ssh.md): sftp to the
# hypervisor's machines, in QEMU c4pc; make test-c4pc-sftp.
#
# src/c4pc/tests/c4pc-sftp-test.py boots the CD's C4IX under c4pc.elf --hv (the
# 32-bit PC) and c4pc64.elf --hv (the x86-64 one) in QEMU with KVM, as
# test-c4pc-ssh6.sh (S6) does, with a guest b inside (NAT). OpenSSH's sftp
# -b, its SFTP protocol (Dropbear's sftp subsystem: /bin/sftp-server), on
# VM 0 (sshd on) and on b (vm ssh b on -s, keys only) through vm forward:
#   - pwd, ls -l and ls -n: the owner root, uid and gid 0
#   - mkdir, put, rename, get, rm, rmdir, with CRCs both ways; a file of
#     SFTP_BIG_MB MB (default 4) put and got back
#   - chmod, df (statvfs@openssh.com), ln (hardlink@openssh.com); ln -s
#     refused
#   - root's password over sftp: taken on VM 0, refused on b (keys only)
#   - dates: a file put now lists as today's, put -p keeps a 2001 date
#     (SETSTAT: utimes), and /bin/sh has the image's (its disk's
#     c4ix-root.tgz.date, SYS_CLOCK 3), not 1970
# Needs c4pc.elf, c4pc64.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and
# .c4pc/disk.tar (make c4pc.iso), QEMU with KVM (~/opt/pctools), OpenSSH's
# sftp, ssh and ssh-keygen, openssl and python3.
#   SFTP_ELFS="c4pc.elf c4pc64.elf"   which PCs (default both)
#   PORT=N    the host's ports N and N+1 (default 31000 + PID % 1000 * 2,
#             then +10 for the second PC)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
W=.c4pc/sftp-test
fail=0
for f in c4pc.elf c4pc64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-sftp: $f is not built (make c4pc.iso c4pc64.elf)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if ! command -v qemu-system-x86_64 > /dev/null || [ ! -w /dev/kvm ]; then
  skip_all "sftp in QEMU c4pc (no qemu-system-x86_64 with KVM)"
fi
for t in sftp ssh ssh-keygen openssl python3; do
  command -v $t > /dev/null || { echo "test-c4pc-sftp: no $t"; exit 1; }
done
rm -rf $W; mkdir -p $W
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-sftp -f $W/client || { echo "test-c4pc-sftp: ssh-keygen failed"; exit 1; }
# root's password for the test, and its /etc/shadow line ($5$: SHA-256 crypt)
head -c 12 /dev/urandom | base64 | tr -d '/+=' | cut -c1-12 > $W/password
printf 'root:%s:::::::\n' "$(openssl passwd -5 "$(cat $W/password)")" > $W/shadow
# the image's date, as the disk the PCs boot has it (not this tree's
# HEAD: a gate may run older or seeded images); empty for an image without
export SFTP_IMGDATE=$(tar -xOf .c4pc/disk.tar ./c4ix-root.tgz.date 2> /dev/null | head -1)
# the sftp client prints dates in this PC's time zone, and the test reads UTC's
export TZ=UTC
P=${PORT:-$((31000 + $$ % 1000 * 2))}
for e in ${SFTP_ELFS:-c4pc.elf c4pc64.elf}; do
  python3 src/c4pc/tests/c4pc-sftp-test.py $e $W/${e%.elf} $P || fail=1
  P=$((P + 10))
done
[ $fail = 0 ] && echo "test-c4pc-sftp: OK" || { echo "test-c4pc-sftp: FAILED (COM1's logs: $W/*/com1.txt)"; exit 1; }
