#!/bin/bash
# test-c4pc-ssh6.sh -- SSH's S6 (docs/c4ix-ssh.md): scp and port forwarding
# to the hypervisor's machines, in QEMU c4pc; make test-c4pc-ssh6.
#
# src/c4pc/tests/c4pc-ssh6-test.py boots the CD's C4IX under c4pc.elf --hv (the
# 32-bit PC) and c4pc64.elf --hv (the x86-64 one) in QEMU with KVM, as
# test-c4pc-ssh.sh (S4) does, with a guest b inside (NAT) serving files
# with httpd and a guest c bridged onto the LAN. The checks are its own
# (its comment):
#   - scp (the host's OpenSSH scp -O) a 1 MB file to b and back: crc32 at
#     b and the bytes back are the host's; C4IX's own scp, VM 0 <-> b;
#   - ssh -L reaches b's httpd: to b's own loopback, and through VM 0 to
#     10.4.0.2:80;
#   - ssh -R 0.0.0.0:8080 to c opens on c's 127.0.0.1 alone: its LAN
#     address's 8080 is refused, from inside c and from the host;
#   - a key with no-port-forwarding (given to b by vm ssh with its option)
#     logs in and copies, and its -R and -L are refused;
#   - sshd add: an unknown option refused, the same key's options replaced.
# Needs c4pc.elf, c4pc64.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and
# .c4pc/disk.tar (make c4pc.iso), QEMU with KVM (~/opt/pctools), OpenSSH's
# ssh, scp (with -O) and ssh-keygen, and python3.
#   SSH6_ELFS="c4pc.elf c4pc64.elf"   which PCs (default both)
#   PORT=N    the host's ports N to N+9 (default 25000 + PID % 2000, then
#             +10 for the second PC)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
W=.c4pc/ssh6
fail=0
for f in c4pc.elf c4pc64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-ssh6: $f is not built (make c4pc.iso c4pc64.elf)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if ! command -v qemu-system-x86_64 > /dev/null || [ ! -w /dev/kvm ]; then
  skip_all "scp and forwarding in QEMU c4pc (no qemu-system-x86_64 with KVM)"
fi
for t in ssh scp ssh-keygen python3; do
  command -v $t > /dev/null || { echo "test-c4pc-ssh6: no $t"; exit 1; }
done
rm -rf $W; mkdir -p $W
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-ssh6 -f $W/client || { echo "test-c4pc-ssh6: ssh-keygen failed"; exit 1; }
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-ssh6-limited -f $W/limited || { echo "test-c4pc-ssh6: ssh-keygen failed"; exit 1; }
P=${PORT:-$((25000 + $$ % 2000 * 2))}
for e in ${SSH6_ELFS:-c4pc.elf c4pc64.elf}; do
  python3 src/c4pc/tests/c4pc-ssh6-test.py $e $W/${e%.elf} $P || fail=1
  P=$((P + 10))
done
[ $fail = 0 ] && echo "test-c4pc-ssh6: OK" || { echo "test-c4pc-ssh6: FAILED (COM1's logs: $W/*/com1.txt)"; exit 1; }
