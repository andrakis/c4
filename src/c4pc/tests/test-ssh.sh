#!/bin/bash
# test-ssh.sh -- password logins to C4IX over SSH (docs/c4ix-ssh.md, S2),
# make test-ssh.
#
# Dropbear (the images' /bin/dropbear, since S3) runs as
# `dropbear -F -E -p 22` in C4IX on c4pc-host (32-bit) and c4pc-host64w
# (64-bit), at 200 MHz with the MMU. The machine's card is on a UDP cable
# (--net), whose far end is a QEMU with no machine: a hub joining the cable
# to QEMU's user network, whose hostfwd puts this host's 127.0.0.1:PORT on
# the machine's 10.4.0.2:22. OpenSSH's ssh logs in there as root, its
# password given by SSH_ASKPASS (SSH_ASKPASS_REQUIRE=force).
#
# For the test only, laid over the tree's disk (no key ships in an image,
# and none is made here: a machine makes its own when sshd is turned on,
# which test-sshd checks):
#   - an ed25519 host key, made by ssh-keygen and turned into Dropbear's
#     format by ssh-hostkey.py, at /etc/dropbear/dropbear_ed25519_host_key;
#     ssh checks the server has it (StrictHostKeyChecking, known_hosts);
#   - /etc/shadow with a password for root, $5$ (SHA-256 crypt, openssl);
#     /etc/shadow-locked with root locked ("*"), as the images have it.
# The checks:
#   - ssh root@ 'echo hi; exit 3' prints hi and ends with status 3;
#   - the key exchange (S8): ssh -v's own choice is mlkem768x25519-sha256,
#     with no warning about post-quantum key exchange; sntrup761x25519-sha512
#     when it is asked for; curve25519-sha256 still taken from a client that
#     asks for nothing else. Each login's time, at 200 MHz. (Ubuntu's
#     OpenSSH 10.2p1 prints no such warning even against a server with no
#     post-quantum kex; upstream's 10.2p1 does, and not here: checked by
#     hand, docs/c4ix-ssh.md S8.)
#   - ssh root@ 'echo "a  b" c; ...' prints "a  b c": sh's quotes, and $HOME
#     inside words and double quotes, not in single ones;
#   - sftp (S7, the sftp subsystem: /bin/sftp-server at this word size):
#     a file put, got back the same, and removed;
#   - two connections that have not logged in are all Dropbear takes
#     (MAX_UNAUTH_CLIENTS 2): a third is closed with no greeting;
#   - ssh-pty.py: ssh -tt on a pty, the shell's TERM, HOME, SSH_TTY and
#     SSH_CONNECTION, ls, the shell's line editor (arrows, history,
#     Ctrl-keys, Tab, a line wider than the terminal), a library copied
#     over /lib's loaded again, a key line pasted as
#     sshd add 'LINE' arriving whole, a paste of two lines with a quote open across them, the size
#     (stty, top, resized under top), btop (ports/btop) in 24-bit colour
#     with braille and resized under it, raycast built by C4IX's cc (no
#     -conforming) with its 256-colour SGRs whole, Ctrl+C on spin with the
#     prompt back,
#     exit 5;
#   - a wrong password is refused, three times and no more (MAX_AUTH_TRIES);
#   - root locked (/etc/shadow-locked copied over /etc/shadow by a login):
#     the right password is refused;
#   - clients that go without logging in (ssh-leave.py): reset or closed
#     before the greeting, after it, after KEXINIT, inside a packet, and in
#     the key exchange. Dropbear's session for each ends at once, rather than
#     running flat out until the login time limit. On a machine of its own,
#     the client's TCP at the other end of its cable: QEMU's user network
#     would not pass a reset on;
#   - without the MMU (32-bit), dropbear says it needs it, and ends.
#   SSH_BITS="32 64"   which machines (default both)
#   SSH_ONLY=leave     only the clients that go without logging in
#   SSH_KEEP=1         leave the machines' output in .c4pc/ssh
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/ssh
HERE=$(dirname "$0")
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for t in ssh ssh-keygen openssl python3 qemu-system-x86_64; do
  command -v $t > /dev/null || { echo "test-ssh: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W

echo "  ---   the host key and root's password, for this test"
ssh-keygen -q -t ed25519 -N '' -C c4ix-test-ssh -f $W/hostkey || bad "ssh-keygen"
python3 $HERE/ssh-hostkey.py $W/hostkey $W/c4ix-sshkey && ok "host key $(ssh-keygen -lf $W/hostkey.pub | cut -d' ' -f2), in Dropbear's format" || bad "the key's conversion"
PW=$(head -c 12 /dev/urandom | base64 | tr -d '/+=' | cut -c1-12)
ALPW=Alice-$(head -c 9 /dev/urandom | base64 | tr -d '/+=' | cut -c1-9)
printf 'root:%s:::::::\n' "$(openssl passwd -5 "$PW")" > $W/c4ix-shadow
printf 'root:*:::::::\n' > $W/c4ix-shadow-locked
cat > $W/askpass.sh <<EOF
#!/bin/sh
# one line in tries for each time ssh asks
echo x >> "\$C4_TRIES"
printf '%s\n' "\$C4_PW"
EOF
chmod +x $W/askpass.sh

# a drive: the tree's disk, linked (the guest only reads it), with the
# key, the shadows and a manifest that puts them in /etc laid over it as
# copies; and the sizes C4IX's VFS believes of them
# (c4ix.sizes, disksizes.py): with the old line, the new /etc/shadow
# would read as long as the locked one
mkdrive () {
  local d=$2 a=$2.add
  rm -rf $d $a && mkdir -p $d $a
  cp -as "$(realpath $1)/." $d/
  cp $W/c4ix-sshkey $W/c4ix-shadow $W/c4ix-shadow-locked $a/
  for f in $a/*; do rm -f $d/$(basename $f); cp $f $d/; done
  rm -f $d/c4ix.sizes
  python3 $HERE/../pc/disksizes.py "$(realpath $1)/c4ix.sizes" $a > $d/c4ix.sizes
  rm -f $d/c4ix.vfs.txt
  sed 's/^\(\t*\)shadow: c4ix-shadow\( mode(0600)\)\{0,1\}$/&\n\1shadow-locked: c4ix-shadow-locked mode(0600)\n\1dropbear\/:\n\1\tdropbear_ed25519_host_key: c4ix-sshkey/' \
    "$(realpath $1)/c4ix.vfs.txt" > $d/c4ix.vfs.txt
  grep -q 'dropbear_ed25519_host_key' $d/c4ix.vfs.txt || bad "$d's manifest has no host key"
  grep -q 'dropbear: ilink(/bin/dropbearmulti)' $d/c4ix.vfs.txt || bad "$1 has no /bin/dropbear (an image from before S3?)"
}

# one machine: BITS RUN KERNEL DISK UDP TCP
machine () {
  local bits=$1 run=$2 k=$3 base=$4 udp=$5 tcp=$6
  local m=$W/m$bits qemu guest st n
  mkdir -p $m
  echo "  ---   C4IX on $run ($bits-bit), ssh to 127.0.0.1:$tcp"
  mkdrive $base $m/disk
  printf 'dropbear -F -E -p 22\necho sshd-ended\nexit\n' > $m/in.txt
  echo "[127.0.0.1]:$tcp $(cut -d' ' -f1,2 $W/hostkey.pub)" > $m/known_hosts
  qemu-system-x86_64 -M none -nodefaults -display none \
    -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,hostfwd=tcp:127.0.0.1:$tcp-10.4.0.2:22 \
    -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
    -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $m/qemu.log 2>&1 &
  qemu=$!
  # --dev: the whole tree, for raycast.c (/usr/src/tests) that ssh-pty.py compiles
  timeout -k 30 1800 $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 -d $m/disk $k --dev < $m/in.txt > $m/console.out 2> $m/console.err &
  guest=$!
  # up when Dropbear says it listens
  n=0
  while [ $n -lt 300 ] && kill -0 $guest 2> /dev/null && ! grep -qa "Not backgrounding" $m/console.out; do sleep 1; n=$((n + 1)); done
  if grep -qa "Not backgrounding" $m/console.out; then ok "$bits: dropbear -F -E listens on 22 ($n s after the boot began)"
  else bad "$bits: dropbear never said it listens"; tail -5 $m/console.out; kill $guest $qemu 2> /dev/null; wait; return; fi

  SSHO=(-F /dev/null -p $tcp -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$m/known_hosts
        -o GlobalKnownHostsFile=/dev/null -o PreferredAuthentications=password,keyboard-interactive
        -o PubkeyAuthentication=no -o ConnectTimeout=120 -o LogLevel=ERROR)
  export SSH_ASKPASS=$PWD/$W/askpass.sh SSH_ASKPASS_REQUIRE=force C4_TRIES C4_PW
  unset SSH_AUTH_SOCK DISPLAY

  # a command, its output and status
  C4_TRIES=$m/tries-a C4_PW=$PW
  local s=$(date +%s.%N) secs
  ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 'echo hi; exit 3' < /dev/null > $m/a.out 2> $m/a.err
  st=$?
  secs=$(awk "BEGIN { printf \"%.1f\", $(date +%s.%N) - $s }")
  [ "$(tr -d '\r' < $m/a.out)" = hi ] && ok "$bits: ssh root@ 'echo hi; exit 3' prints hi" || { bad "$bits: it printed $(head -c 200 $m/a.out | tr '\n' ' ')"; head -3 $m/a.err; }
  [ $st = 3 ] && ok "$bits: ... and ends with status 3 (the login and command took $secs s)" || bad "$bits: status $st"
  echo "$bits ${secs}" >> $W/login-times.txt

  # the key exchange (S8): ssh's own order, then each hybrid and the plain
  # curve asked for alone. Without LogLevel=ERROR (the last of SSHO), which
  # would hide OpenSSH's post-quantum warning; -v names the kex chosen. On
  # a terminal, as script(1) gives it one, as a user's would be.
  local kx want e ko cmd
  for kx in default sntrup761x25519-sha512 curve25519-sha256; do
    C4_TRIES=$m/tries-k$kx C4_PW=$PW
    want=$kx; [ $kx = default ] && want=mlkem768x25519-sha256
    ko=(); [ $kx = default ] || ko=(-o KexAlgorithms=$kx)
    e=$m/kex-$kx.txt
    cmd=$(printf '%q ' ssh -v "${SSHO[@]:0:${#SSHO[@]}-2}" "${ko[@]}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 'echo kex-ran')
    s=$(date +%s.%N)
    script -q -e -c "$cmd" $e < /dev/null > /dev/null 2>&1
    st=$?
    secs=$(awk "BEGIN { printf \"%.1f\", $(date +%s.%N) - $s }")
    if [ $st != 0 ] || ! grep -aq '^kex-ran' $e; then
      bad "$bits: kex $kx: status $st"; grep -a -i 'kex: \|error\|disconnect' $e | tail -4; continue
    fi
    if ! tr -d '\r' < $e | grep -aq "kex: algorithm: $want\$"; then
      bad "$bits: kex $kx: $(grep -a 'kex: algorithm:' $e | head -1), not $want"; continue
    fi
    if [ $kx = curve25519-sha256 ]; then
      ok "$bits: curve25519-sha256 asked for alone is still taken ($secs s)"
    elif grep -aq 'post-quantum' $e; then
      bad "$bits: kex $want: ssh still warns: $(grep -a 'post-quantum' $e | head -1)"
    else
      ok "$bits: ssh's $([ $kx = default ] && echo "own choice" || echo "kex asked for") is $want, with no post-quantum warning ($secs s)"
    fi
    echo "$bits $want $secs" >> $W/kex-times.txt
  done

  # quotes through ssh host CMD (sh -c): a word with two spaces in it, $
  # inside words and quotes, a quoted $ and ;
  C4_TRIES=$m/tries-q C4_PW=$PW
  local q='echo "a  b" c; echo "$HOME" ${HOME}x pre$HOME.post '\''$HOME'\'' "a;b"'
  ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 "$q" < /dev/null > $m/q.out 2> $m/q.err
  st=$?
  [ "$(tr -d '\r' < $m/q.out)" = "$(printf 'a  b c\n/root /rootx pre/root.post $HOME a;b')" ] && [ $st = 0 ] &&
    ok "$bits: ssh root@ 'echo \"a  b\" c' prints a  b c, and \$HOME expands inside words and quotes" ||
    { bad "$bits: quotes: status $st, it printed $(head -c 200 $m/q.out | tr '\n' '|')"; head -3 $m/q.err; }

  # sftp (S7): the sftp subsystem, this disk's /bin/sftp-server; a file
  # put, got back, and removed, the password asked once
  C4_TRIES=$m/tries-sftp C4_PW=$PW
  head -c 200000 /dev/urandom > $m/sftp.bin
  rm -f $m/sftp.back
  printf 'put %s /tmp/sftp.bin\nget /tmp/sftp.bin %s\nrm /tmp/sftp.bin\nls /tmp\n' $m/sftp.bin $m/sftp.back |
    sftp -F /dev/null -P $tcp "${SSHO[@]:4}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 > $m/sftp.out 2> $m/sftp.err
  st=$?
  cmp -s $m/sftp.bin $m/sftp.back && [ $st = 0 ] && ! grep -q '^sftp\.bin' $m/sftp.out &&
    ok "$bits: sftp: 200000 bytes put, got back the same, and removed" ||
    { bad "$bits: sftp: status $st, $(head -c 300 $m/sftp.err | tr '\n' '|')"; }

  # two that have not logged in, then a third
  python3 - $tcp > $m/unauth.out 2>&1 <<'EOF'
import socket, sys, time
port = int(sys.argv[1])
def greet(s, limit):
    s.settimeout(limit)
    try:
        return s.recv(256)
    except socket.timeout:
        return None
a = socket.create_connection(('127.0.0.1', port)); ga = greet(a, 90)
b = socket.create_connection(('127.0.0.1', port)); gb = greet(b, 90)
c = socket.create_connection(('127.0.0.1', port)); gc = greet(c, 30)
print('first', ga); print('second', gb); print('third', gc)
ok = bool(ga and ga.startswith(b'SSH-2.0-') and gb and gb.startswith(b'SSH-2.0-') and gc == b'')
for s in (a, b, c): s.close()
print('ok' if ok else 'bad')
EOF
  grep -q '^ok' $m/unauth.out && ok "$bits: two connections not logged in are greeted, a third is closed at once" || { bad "$bits: MAX_UNAUTH_CLIENTS"; cat $m/unauth.out | head -4; }
  sleep 2

  # a terminal
  C4_TRIES=$m/tries-pty C4_PW=$PW
  # a key line to paste after sshd add ', with two spaces and a # in its
  # comment (this test's host key: any ed25519 key's line will do)
  export C4_KEYLINE="$(cut -d' ' -f1,2 $W/hostkey.pub)  pasted  key  #$bits"
  # the C library this disk's Busybox loads, for ssh-pty.py's library
  # check: /bin/busybox is c4ix-busybox.c4r, whose format byte (its fourth)
  # is 4 for an LP64 image (PORTS_LP64=1, plan-lp64 L6), which loads
  # /lib/lp64/libc.c4s
  C4_BB_LIBC=/lib/libc.c4s
  [ "$(od -An -tu1 -j3 -N1 $base/c4ix-busybox.c4r 2> /dev/null | tr -d ' ')" = 4 ] && C4_BB_LIBC=/lib/lp64/libc.c4s
  export C4_BB_LIBC
  python3 $HERE/ssh-pty.py $m/pty.log ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=1 -tt root@127.0.0.1 > $m/pty.out 2>&1
  st=$?
  while read -r l; do case $l in ok*) ok "$bits: ${l#ok }" ;; FAIL*) bad "$bits: ${l#FAIL }" ;; esac; done < $m/pty.out
  [ $st = 0 ] || bad "$bits: ssh-pty.py: status $st"

  # a wrong password: three tries, then Dropbear ends it
  C4_TRIES=$m/tries-wrong C4_PW="not-$PW"
  rm -f $C4_TRIES
  ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=5 root@127.0.0.1 'echo in' < /dev/null > $m/wrong.out 2> $m/wrong.err
  st=$?
  n=$(cat $C4_TRIES 2> /dev/null | wc -l)
  [ $st = 255 ] && ! grep -q in $m/wrong.out && ok "$bits: a wrong password is refused" || bad "$bits: a wrong password: status $st, $(head -c 100 $m/wrong.out)"
  [ "$n" = 3 ] && ok "$bits: three tries, then the server closes" || bad "$bits: the password was asked for $n times, not 3"

  # root locked: by a login, then the right password is refused
  C4_TRIES=$m/tries-lock C4_PW=$PW
  ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 'cp /etc/shadow-locked /etc/shadow; echo locked' < /dev/null > $m/lock.out 2> $m/lock.err
  if grep -q locked $m/lock.out; then
    C4_TRIES=$m/tries-locked
    rm -f $C4_TRIES
    ssh "${SSHO[@]}" -o NumberOfPasswordPrompts=1 root@127.0.0.1 'echo in' < /dev/null > $m/locked.out 2> $m/locked.err
    st=$?
    n=$(cat $C4_TRIES 2> /dev/null | wc -l)
    # asked for the password, which was right, and refused all the same
    [ $st = 255 ] && [ "$n" = 1 ] && ! grep -q in $m/locked.out && ok "$bits: root locked (*): its password is refused" ||
      bad "$bits: root locked: status $st, asked $n times, $(head -c 100 $m/locked.out)"
  else bad "$bits: could not lock root: $(head -c 200 $m/lock.out $m/lock.err)"; fi

  # what Dropbear said on the console
  tr -d '\r' < $m/console.out > $m/console.txt
  n=$(grep -ac "Password auth succeeded for 'root'" $m/console.txt)
  [ "$n" = 8 ] && ok "$bits: the console has 8 password logins" || bad "$bits: the console has $n password logins, not 8"
  n=$(grep -ac "Bad password attempt for 'root'" $m/console.txt)
  [ "$n" -ge 3 ] && ok "$bits: ... and $n bad password attempts" || bad "$bits: $n bad password attempts on the console"
  grep -aE "Exit \(|Early exit|exit before auth|Max auth" $m/console.txt | head -8 | sed 's/^/        /'

  # the machine off: the power button, then the plug
  kill $guest 2> /dev/null
  n=0; while [ $n -lt 20 ] && kill -0 $guest 2> /dev/null; do sleep 1; n=$((n + 1)); done
  kill -9 $guest 2> /dev/null
  kill $qemu 2> /dev/null
  wait $guest $qemu 2> /dev/null
}

# clients that go without logging in: BITS RUN KERNEL DISK UDP. Four spins
# keep the machine busy, so that a reset comes while the session has yet to
# write its greeting
leavers () {
  local bits=$1 run=$2 k=$3 base=$4 udp=$5
  local m=$W/leave$bits guest n l
  mkdir -p $m
  echo "  ---   C4IX on $run ($bits-bit), clients that go without logging in"
  mkdrive $base $m/disk
  printf 'spin 100000 > /dev/null &\nspin 100000 > /dev/null &\nspin 100000 > /dev/null &\nspin 100000 > /dev/null &\ndropbear -F -E -p 22\nexit\n' > $m/in.txt
  timeout -k 30 900 $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 -d $m/disk $k --dev < $m/in.txt > $m/console.out 2> $m/console.err &
  guest=$!
  n=0
  while [ $n -lt 300 ] && kill -0 $guest 2> /dev/null && ! grep -qa "Not backgrounding" $m/console.out; do sleep 1; n=$((n + 1)); done
  if grep -qa "Not backgrounding" $m/console.out; then
    timeout 300 python3 $HERE/ssh-leave.py $m/console.out 10.4.0.2 10.4.0.50 $((udp + 1)) $udp > $m/leave.out 2>&1 ||
      grep -q '^FAIL' $m/leave.out || echo "FAIL ssh-leave.py: $(tail -1 $m/leave.out)" >> $m/leave.out
    while read -r l; do case $l in ok*) ok "$bits: ${l#ok }" ;; FAIL*) bad "$bits: ${l#FAIL }" ;; esac; done < $m/leave.out
  else bad "$bits: dropbear never said it listens"; tail -5 $m/console.out; fi
  kill $guest 2> /dev/null
  n=0; while [ $n -lt 20 ] && kill -0 $guest 2> /dev/null; do sleep 1; n=$((n + 1)); done
  kill -9 $guest 2> /dev/null
  wait $guest 2> /dev/null
}

# without the MMU there is no fork, so no server: it says so as it starts
nommu () {
  local m=$W/nommu
  mkdir -p $m
  echo "  ---   C4IX on ./c4pc-host (32-bit) without the MMU"
  mkdrive $IMAGES/disk $m/disk
  printf 'dropbear -F -E -p 22\necho sshd-ended\nexit\n' > $m/in.txt
  timeout -k 30 600 ./c4pc-host -s --no-mmu -hz 200 -m 64 -d $m/disk $IMAGES/c4ix32.c4r < $m/in.txt > $m/console.out 2> $m/console.err
  tr -d '\r' < $m/console.out > $m/console.txt
  grep -qa "the server needs C4IX's MMU" $m/console.txt && grep -qa "^sshd-ended" $m/console.txt &&
    ok "no MMU: dropbear says it needs the MMU, and ends" || { bad "no MMU: $(grep -a -i 'fork\|dropbear' $m/console.txt | head -3)"; }
}


# non-root logins (plan-users.md U6): alice is made at the console, the
# server runs with -g (root by key only), and she logs in by password and
# by key as uid 1000, her pty is hers (0620), she cannot read /etc/shadow
# or run vm, root's password is refused, and a group-writable
# authorized_keys is refused.
users () {
  local bits=$1 run=$2 k=$3 base=$4 udp=$5 tcp=$6
  local m=$W/users$bits guest qemu n st out apub
  mkdir -p $m
  echo "  ---   C4IX on $run ($bits-bit), non-root SSH logins (U6), ssh to 127.0.0.1:$tcp"
  mkdrive $base $m/disk
  ssh-keygen -q -t ed25519 -N '' -C c4ix-test-alice -f $m/aliceclient || { bad "$bits: alice's key"; return; }
  apub="$(cat $m/aliceclient.pub)"
  cat > $m/in.txt <<EOF
adduser -D alice
echo alice:$ALPW | chpasswd
busybox mkdir -p /home/alice/.ssh
echo $apub > /home/alice/.ssh/authorized_keys
busybox chown -R alice:alice /home/alice/.ssh
chmod 700 /home/alice/.ssh
chmod 600 /home/alice/.ssh/authorized_keys
dropbear -F -E -p 22 -g
echo sshd-ended
exit
EOF
  echo "[127.0.0.1]:$tcp $(cut -d' ' -f1,2 $W/hostkey.pub)" > $m/known_hosts
  qemu-system-x86_64 -M none -nodefaults -display none \
    -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,hostfwd=tcp:127.0.0.1:$tcp-10.4.0.2:22 \
    -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
    -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $m/qemu.log 2>&1 &
  qemu=$!
  timeout -k 30 1800 $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 -d $m/disk $k --dev < $m/in.txt > $m/console.out 2> $m/console.err &
  guest=$!
  n=0
  while [ $n -lt 300 ] && kill -0 $guest 2> /dev/null && ! grep -qa "Not backgrounding" $m/console.out; do sleep 1; n=$((n + 1)); done
  if ! grep -qa "Not backgrounding" $m/console.out; then bad "$bits: dropbear -g never listened (users)"; tail -5 $m/console.out; kill $guest $qemu 2> /dev/null; wait $guest $qemu 2> /dev/null; return; fi
  ok "$bits: dropbear -g listens (root by key only)"

  local C=(-F /dev/null -p $tcp -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$m/known_hosts
           -o GlobalKnownHostsFile=/dev/null -o ConnectTimeout=120 -o LogLevel=ERROR)
  local PWO=("${C[@]}" -o NumberOfPasswordPrompts=1 -o PreferredAuthentications=password -o PubkeyAuthentication=no)
  local KYO=("${C[@]}" -o PreferredAuthentications=publickey -o PasswordAuthentication=no -i $m/aliceclient)
  export SSH_ASKPASS=$PWD/$W/askpass.sh SSH_ASKPASS_REQUIRE=force C4_TRIES C4_PW
  unset SSH_AUTH_SOCK DISPLAY

  C4_TRIES=$m/t-apw C4_PW=$ALPW
  out=$(ssh "${PWO[@]}" alice@127.0.0.1 id < /dev/null 2> $m/apw.err | tr -d '\r')
  echo "$out" | grep -q 'uid=1000(alice)' && ok "$bits: alice logs in by password, uid 1000" || { bad "$bits: alice's password login: ${out:-$(head -1 $m/apw.err)}"; }
  out=$(ssh "${KYO[@]}" alice@127.0.0.1 id < /dev/null 2> $m/aky.err | tr -d '\r')
  echo "$out" | grep -q 'uid=1000(alice)' && ok "$bits: alice logs in by key, uid 1000" || { bad "$bits: alice's key login: ${out:-$(head -1 $m/aky.err)}"; }
  out=$(script -qec "ssh -tt -F /dev/null -p $tcp -o StrictHostKeyChecking=yes -o UserKnownHostsFile=$m/known_hosts -o GlobalKnownHostsFile=/dev/null -o ConnectTimeout=120 -o LogLevel=ERROR -o PreferredAuthentications=publickey -o PasswordAuthentication=no -i $m/aliceclient alice@127.0.0.1 'ls -l /dev/pts/; exit'" /dev/null 2> /dev/null | tr -d '\r')
  echo "$out" | grep -qE 'crw--w---- +1 alice +tty ' && ok "$bits: alice's pty is hers, 0620" || bad "$bits: alice's pty: $(echo "$out" | grep -E '/dev/pts|pts/' | head -1)"
  out=$(ssh "${KYO[@]}" alice@127.0.0.1 'busybox cat /etc/shadow 2>&1' < /dev/null | tr -d '\r')
  echo "$out" | grep -qi 'permission denied' && ok "$bits: alice cannot read /etc/shadow" || bad "$bits: alice read shadow: $out"
  out=$(ssh "${KYO[@]}" alice@127.0.0.1 'vm list 2>&1' < /dev/null | tr -d '\r')
  echo "$out" | grep -qiE 'permitted|only root|must be root|root' && ok "$bits: alice cannot run vm" || bad "$bits: alice vm: $out"
  C4_TRIES=$m/t-rpw C4_PW=$PW
  ssh "${PWO[@]}" root@127.0.0.1 id < /dev/null > $m/root.out 2> $m/root.err; st=$?
  { [ $st != 0 ] && ! grep -q 'uid=0' $m/root.out; } && ok "$bits: root's password is refused (dropbear -g)" || bad "$bits: root logged in by password despite -g: $(cat $m/root.out)"
  # a group/other-writable authorized_keys: Dropbear refuses it
  ssh "${KYO[@]}" alice@127.0.0.1 'chmod 666 /home/alice/.ssh/authorized_keys' < /dev/null 2> /dev/null
  ssh "${KYO[@]}" alice@127.0.0.1 id < /dev/null > $m/gw.out 2> $m/gw.err; st=$?
  { [ $st != 0 ] && ! grep -q 'uid=1000' $m/gw.out; } && ok "$bits: a group-writable authorized_keys is refused" || bad "$bits: writable keys still logged in: $(cat $m/gw.out)"

  kill $guest 2> /dev/null
  n=0; while [ $n -lt 20 ] && kill -0 $guest 2> /dev/null; do sleep 1; n=$((n + 1)); done
  kill -9 $guest 2> /dev/null; kill $qemu 2> /dev/null; wait $guest $qemu 2> /dev/null
}

rm -f $W/login-times.txt $W/kex-times.txt
for b in ${SSH_BITS:-32 64}; do
  case $b in
  32) [ "${SSH_ONLY:-}" = leave ] || { machine 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 7431 7430; nommu; }
      [ "${SSH_ONLY:-}" = leave ] || users 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 7435 7436
      leavers 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk 7433 ;;
  64) [ "${SSH_ONLY:-}" = leave ] || machine 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 7441 7440
      [ "${SSH_ONLY:-}" = leave ] || users 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 7445 7446
      leavers 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 7443 ;;
  esac
done
[ -f $W/login-times.txt ] && echo "  login and command (echo hi), seconds: $(tr '\n' ' ' < $W/login-times.txt)"
[ -f $W/kex-times.txt ] && echo "  login and command by key exchange (bits kex seconds): $(paste -sd ',' $W/kex-times.txt | sed 's/,/, /g')"
[ -z "${SSH_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W/m32/disk $W/m64/disk $W/leave32/disk $W/leave64/disk $W/nommu/disk
[ $fail = 0 ] && echo "test-ssh: OK" || { echo "test-ssh: FAILED (the machines' output: $W)"; exit 1; }
