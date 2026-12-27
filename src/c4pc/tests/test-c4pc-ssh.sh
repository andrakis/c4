#!/bin/bash
# test-c4pc-ssh.sh -- SSH's S4 (docs/c4ix-ssh.md): logins to the
# hypervisor's machines, VM 0 and its guests, in QEMU c4pc; make
# test-c4pc-ssh.
#
# src/c4pc/tests/c4pc-ssh-test.py boots the CD's C4IX under c4pc.elf --hv (the
# 32-bit PC) and c4pc64.elf --hv (the x86-64 one) in QEMU with KVM, on
# QEMU's user network, with a guest b inside (NAT) and a guest c bridged
# onto the LAN (its own DHCP lease), and types at VM 0's console (COM1).
# The checks are its own (its comment):
#   - a fresh boot has nothing on 22: VM 0, b and c;
#   - vm ssh NAME on [-s] | off | key from VM 0, b's answers printed there,
#     and no password ever asked for through it;
#   - the host's ssh -> QEMU -> the PC's 2201 -> b's 22 (vm forward), and
#     to c at its lease;
#   - dbclient from VM 0 to b, with sshd client's key;
#   - VM 0 turned on (sshd on -s): a key login, and a jump through it to b.
# Needs c4pc.elf, c4pc64.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and
# .c4pc/disk.tar (make c4pc.iso), QEMU with KVM (~/opt/pctools), OpenSSH's
# ssh and ssh-keygen, and python3.
#   SSH4_ELFS="c4pc.elf c4pc64.elf"   which PCs (default both)
#   PORT=N    the host's ports N to N+3 (default 23000 + PID % 2000, then
#             +10 for the second PC)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
W=.c4pc/ssh4
fail=0
for f in c4pc.elf c4pc64.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-ssh: $f is not built (make c4pc.iso c4pc64.elf)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if ! command -v qemu-system-x86_64 > /dev/null || [ ! -w /dev/kvm ]; then
  skip_all "SSH in QEMU c4pc (no qemu-system-x86_64 with KVM)"
fi
for t in ssh ssh-keygen python3; do
  command -v $t > /dev/null || { echo "test-c4pc-ssh: no $t"; exit 1; }
done
rm -rf $W; mkdir -p $W
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-ssh4 -f $W/client || { echo "test-c4pc-ssh: ssh-keygen failed"; exit 1; }
P=${PORT:-$((23000 + $$ % 2000))}
for e in ${SSH4_ELFS:-c4pc.elf c4pc64.elf}; do
  python3 src/c4pc/tests/c4pc-ssh-test.py $e $W/${e%.elf} $P || fail=1
  P=$((P + 10))
done
[ $fail = 0 ] && echo "test-c4pc-ssh: OK" || { echo "test-c4pc-ssh: FAILED (COM1's logs: $W/*/com1.txt)"; exit 1; }
