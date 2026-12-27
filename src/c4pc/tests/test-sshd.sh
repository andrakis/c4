#!/bin/bash
# test-sshd.sh -- SSH's S3 (docs/c4ix-ssh.md): sshd on, off and key, a
# machine's own host key made and kept, root's authorized keys, keys only;
# make test-sshd.
#
# src/c4pc/tests/sshd-test.py boots C4IX on c4pc-host (32-bit) and c4pc-host64w
# (64-bit), at 200 MHz with the MMU, from the images as they are: Dropbear
# and sshd are on the disk, and nothing is laid over it. Each machine's
# drive 1 is a folder that persist keeps its changes on, so booting it
# again with the same folder is booting the same machine. It types at the
# console and logs in with OpenSSH's ssh, through a QEMU with no machine
# joining the machine's UDP cable to QEMU's user network (test-ssh.sh's way
# in). The checks are sshd-test.py's:
#   - weak random numbers (--weak-random): sshd on refuses, makes no key;
#   - a fresh image: nothing listens on 22;
#   - sshd on asks for root's password where root is locked and has no key,
#     makes an ed25519 host key, starts the server and saves (sync); ssh
#     gets in with the password, shown the key sshd key prints;
#   - a key in /root/.ssh/authorized_keys: ssh -o BatchMode=yes -i gets in;
#   - booted again, the server is up from /etc/rc, with the same key;
#   - sshd off: nothing listens on 22, the key is still there, and still at
#     the next boot;
#   - another machine: sshd on -s (keys only) asks for no password, makes a
#     key that is not the first's; the key gets in, a password is refused.
#   SSHD_BITS="32 64"   which word sizes (default both)
#   SSHD_KEEP=1         keep the machines' drives in .c4pc/sshd
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/sshd
HERE=$(dirname "$0")
fail=0
for t in ssh ssh-keygen python3 qemu-system-x86_64; do
  command -v $t > /dev/null || { echo "test-sshd: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-sshd -f $W/client || { echo "test-sshd: ssh-keygen failed"; exit 1; }
for b in ${SSHD_BITS:-32 64}; do
  case $b in
  32) python3 $HERE/sshd-test.py 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk $W/m32 7451 7450 || fail=1 ;;
  64) python3 $HERE/sshd-test.py 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W/m64 7461 7460 || fail=1 ;;
  esac
done
[ -z "${SSHD_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W/m*/keep-*
[ $fail = 0 ] && echo "test-sshd: OK" || { echo "test-sshd: FAILED (the machines' consoles: $W)"; exit 1; }
