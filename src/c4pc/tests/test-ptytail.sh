#!/bin/bash
# test-ptytail.sh -- a pty session's output reaches the client whole when
# its command ends (Dropbear's patch 0009-c4ix-pty-dup, docs/c4ix-ssh.md,
# S2's "Its end"). Run by test-c4pc.sh, or alone (make test-ptytail).
#
# Dropbear (`dropbear -F -E -p 22`) in C4IX on c4pc-host (32-bit) and
# c4pc-host64w (64-bit), with the MMU at 200 MHz, its card on a UDP cable
# to a QEMU hub with a user network, as test-ssh.sh has it. About 600 KB of
# base64 is laid over the disk at /etc/ptytail.bin. OpenSSH's ssh runs
# `cat /etc/ptytail.bin; echo TAIL-MARK` on a pty (-tt) through
# ptytail-client.py, once for each way a session's end came too soon:
#   - the command's end, the client sending nothing (on a pty of this
#     host's): Dropbear closed the master's write side once its child had
#     ended, which closed the read side too, and the pty's last bytes went;
#   - the client's EOF at once (ssh < /dev/null): the same close, before
#     anything was read, so nothing came at all;
#   - the client's EOF partway through (stdin closed after 100 KB, as
#     script(1) sends it): the session hung up there, the rest lost.
# Each must come whole: the file with every LF made CRLF (the pty's
# ONLCR), then TAIL-MARK, and ssh's status 0. ssh -T (no pty) first, the
# file exactly, as the check the rest is measured against.
#   PTYTAIL_BITS=32   that size alone (no 64-bit disk)
set -u
IMAGES=${PTYTAIL_IMAGES:-src/c4bb/images}
D64=${PTYTAIL_DISK64:-.c4pc/disk64}
W=$PWD/.c4pc/ptytail
HERE=$(cd "$(dirname "$0")" && pwd)
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for t in ssh ssh-keygen openssl python3 qemu-system-x86_64; do
  command -v $t > /dev/null || { echo "test-ptytail: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W && mkdir -p $W
echo "  ---   a pty session's output whole at its end"
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-ptytail -f $W/hostkey || bad "ssh-keygen"
python3 $HERE/ssh-hostkey.py $W/hostkey $W/c4ix-sshkey || bad "the host key's conversion"
PW=$(head -c 12 /dev/urandom | base64 | tr -d '/+=' | cut -c1-12)
printf 'root:%s:::::::\n' "$(openssl passwd -5 "$PW")" > $W/c4ix-shadow
head -c 450000 /dev/urandom | base64 > $W/c4ix-ptytail
python3 -c "
import sys; d=open(sys.argv[1],'rb').read()+b'TAIL-MARK\n'
open(sys.argv[2],'wb').write(d)
open(sys.argv[3],'wb').write(d.replace(b'\n',b'\r\n'))" $W/c4ix-ptytail $W/want-T $W/want-pty
printf '#!/bin/sh\nprintf "%%s\\n" "$C4_PW"\n' > $W/askpass.sh
chmod +x $W/askpass.sh

# the disk, linked (the guest only reads it), with the host key, root's
# password and the payload laid over it as copies, and their sizes
mkdrive () {
  local d=$2 a=$2.add
  rm -rf $d $a && mkdir -p $d $a
  cp -as "$(realpath $1)/." $d/
  cp $W/c4ix-sshkey $W/c4ix-shadow $W/c4ix-ptytail $a/
  for f in $a/*; do rm -f $d/$(basename $f); cp $f $d/; done
  rm -f $d/c4ix.sizes
  python3 $HERE/../pc/disksizes.py "$(realpath $1)/c4ix.sizes" $a > $d/c4ix.sizes
  rm -f $d/c4ix.vfs.txt
  sed 's/^\(\t*\)shadow: c4ix-shadow\( mode(0600)\)\{0,1\}$/&\n\1ptytail.bin: c4ix-ptytail\n\1dropbear\/:\n\1\tdropbear_ed25519_host_key: c4ix-sshkey/' \
    "$(realpath $1)/c4ix.vfs.txt" > $d/c4ix.vfs.txt
  grep -q 'ptytail.bin' $d/c4ix.vfs.txt || bad "$d's manifest has no /etc/ptytail.bin"
  grep -q 'dropbear: ilink(/bin/dropbearmulti)' $d/c4ix.vfs.txt || bad "$1 has no /bin/dropbear"
}

# NAME GOT WANT STATUS: all of it, and status 0; or where it stopped
same () {
  local name=$1 got=$2 want=$3 st=$4
  if cmp -s $got $want && [ "$st" = 0 ]; then ok "$name: all $(stat -c %s $want) bytes, TAIL-MARK last, status 0"; return; fi
  python3 - $got $want "$name" "$st" <<'PY'
import sys
g=open(sys.argv[1],'rb').read(); w=open(sys.argv[2],'rb').read()
n=0
while n < len(g) and n < len(w) and g[n]==w[n]: n+=1
print('  FAIL  %s: status %s, %d of %d bytes, the same for the first %d; TAIL-MARK %s; then %r'
      % (sys.argv[3], sys.argv[4], len(g), len(w), n, 'came' if b'TAIL-MARK' in g else 'lost', g[n:n+40]))
PY
  fail=1
}

# BITS RUN KERNEL DISK UDP TCP
machine () {
  local bits=$1 run=$2 k=$3 base=$4 udp=$5 tcp=$6
  local m=$W/m$bits qemu guest n st
  mkdir -p $m
  mkdrive $base $m/disk
  printf 'dropbear -F -E -p 22\necho sshd-ended\nexit\n' > $m/in.txt
  echo "[127.0.0.1]:$tcp $(cut -d' ' -f1,2 $W/hostkey.pub)" > $m/known_hosts
  qemu-system-x86_64 -M none -nodefaults -display none \
    -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,hostfwd=tcp:127.0.0.1:$tcp-10.4.0.2:22 \
    -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
    -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $m/qemu.log 2>&1 &
  qemu=$!
  timeout -k 30 900 $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 -d $m/disk $k < $m/in.txt > $m/console.out 2> $m/console.err &
  guest=$!
  n=0
  while [ $n -lt 300 ] && kill -0 $guest 2> /dev/null && ! grep -qa "Not backgrounding" $m/console.out; do sleep 1; n=$((n + 1)); done
  if ! grep -qa "Not backgrounding" $m/console.out; then
    bad "$bits: dropbear never said it listens"; tail -5 $m/console.out; kill $guest $qemu 2> /dev/null; wait $guest $qemu 2> /dev/null; return
  fi
  local O=(-F /dev/null -p $tcp -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$m/known_hosts
           -o GlobalKnownHostsFile=/dev/null -o PreferredAuthentications=password,keyboard-interactive
           -o PubkeyAuthentication=no -o NumberOfPasswordPrompts=1 -o ConnectTimeout=120 -o LogLevel=ERROR)
  export SSH_ASKPASS=$W/askpass.sh SSH_ASKPASS_REQUIRE=force C4_PW=$PW
  unset SSH_AUTH_SOCK DISPLAY
  local cmd='cat /etc/ptytail.bin; echo TAIL-MARK' how
  timeout 300 ssh "${O[@]}" -T root@127.0.0.1 "$cmd" < /dev/null > $m/T.out 2> $m/T.err
  st=$?
  same "$bits: ssh -T (pipes)" $m/T.out $W/want-T $st
  for how in pty eof eof:100000; do
    case $how in
    pty) name="ssh -tt, the command's end, the client sending nothing" ;;
    eof) name="ssh -tt < /dev/null, EOF at once" ;;
    *)   name="ssh -tt, EOF after ${how#eof:} bytes" ;;
    esac
    st=$(timeout 300 python3 $HERE/ptytail-client.py $how $m/$how.out ssh "${O[@]}" -tt root@127.0.0.1 "$cmd" 2> $m/$how.err | sed -n 's/^status //p')
    same "$bits: $name" $m/$how.out $W/want-pty "${st:-none}"
  done
  kill $guest 2> /dev/null
  n=0; while [ $n -lt 20 ] && kill -0 $guest 2> /dev/null; do sleep 1; n=$((n + 1)); done
  kill -9 $guest 2> /dev/null; kill $qemu 2> /dev/null; wait $guest $qemu 2> /dev/null
}

for b in ${PTYTAIL_BITS:-32 64}; do
  case $b in
  32) machine 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 7490 7491 ;;
  64) machine 64 ./c4pc-host64w $D64/c4ix.c4r $D64 7492 7493 ;;
  esac
done
[ $fail = 0 ] && rm -rf $W/m32/disk $W/m64/disk
[ $fail = 0 ] && echo "test-ptytail: OK" || { echo "test-ptytail: FAILED (the machines' output: $W)"; exit 1; }
