#!/bin/bash
# test-c4dos-tls: C4DOS's FETCH over https (plan-c4dos-net.md N7), modelled
# on test-tls (src/c4pc/tests/test-tls.sh), whose test CA and servers it uses: web
# servers on this host, their certificates under a CA made for the run
# (tls-test-ca.sh; nothing of it kept), reached from the machine through a
# QEMU with no machine of its own, whose user network forwards 10.4.0.10's
# ports to them (the machine 10.4.0.2 on a UDP cable to it). C4DOS on
# c4pc-host (32 bits) and c4pc-host64w (64), with NET.SYS, FETCH, the CA
# bundle (\NET\CACERTS.CRT), the test's roots and a HOSTS file naming
# tls.test:
#   - FETCH https:// from an RSA server and an ECDSA one (its chain through
#     an intermediate): the body, TLS 1.2 and the suite (-v); 256 KB, its
#     cksum the file's;
#   - refused: the test's server by the bundle's roots alone (unknown
#     issuer), an expired certificate, an untrusted root's, one for
#     another host (wrong host); http:// as before;
#   - the same fetches with the machine's accelerators off (--no-osaccel):
#     BearSSL's C does the same;
#   - no random numbers (--no-random): refused.
# Needs openssl, python3, nc and qemu-system-x86_64 (~/opt/pctools/env.sh
# on helios).
#   C4DOS_TLS_BITS="32 64"   which machines (default both)
set -u
cd "$(dirname "$0")/../../.."
HERE=src/c4pc/tests
. $HERE/ports.sh
W=$(mktemp -d "${TMPDIR:-/tmp}/c4dostls.XXXXXX")
pids=
trap 'for p in $pids; do kill $p 2> /dev/null; done; rm -rf "$W"' EXIT
fail=0
ok()  { echo "test-c4dos-tls: $1 OK"; }
bad() { echo "test-c4dos-tls: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -12 | sed 's/^/  /'; fail=1; }
for t in openssl python3 qemu-system-x86_64 nc ss; do
  command -v $t > /dev/null || { echo "test-c4dos-tls: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
BITS=${C4DOS_TLS_BITS:-32 64}
for b in $BITS; do
  if [ $b = 32 ]; then fs="c4pc-host c4dos32.c4r .dosnet/NET.SYS .dosnet/fetch.c4r"
  else fs="c4pc-host64w c4dos-clock.c4r .dosnet64/NET.SYS .dosnet64/fetch.c4r"; fi
  for f in $fs; do [ -f $f ] || { echo "test-c4dos-tls: $f is missing (make test-c4dos-tls builds it)"; exit 1; }; done
done

# ---- the test CA and the servers
bash $HERE/tls-test-ca.sh $W/ca > /dev/null || { echo "test-c4dos-tls: tls-test-ca.sh failed"; exit 1; }
mkdir -p $W/www
echo "hello from the test server" > $W/www/hello.txt
head -c 262144 /dev/urandom > $W/www/big.bin
bigsum=$(printf '%08x' "$(cksum < $W/www/big.bin | cut -d' ' -f1)")
SERVERS="rsa:443 ec:8443 expired:8445 untrusted:8447 http:80"
FWD=
for s in $SERVERS; do
  name=${s%:*} gp=${s#*:} p=
  for try in $(seq $PORT_TRIES); do
    hp=$(free_ports tcp 1) || break
    if [ $name = http ]; then python3 $HERE/tls-test-server.py $hp $W/www > $W/srv-$name.log 2>&1 &
    else python3 $HERE/tls-test-server.py $hp $W/www $W/ca/$name.crt $W/ca/$name.key > $W/srv-$name.log 2>&1 & fi
    p=$!
    has_port tcp $hp $p && break
    kill $p 2> /dev/null; wait $p 2> /dev/null; p=
  done
  [ -n "$p" ] || { bad "the server $name did not start" "$(head -3 $W/srv-$name.log)"; continue; }
  pids="$pids $p"
  FWD="$FWD,guestfwd=tcp:10.4.0.10:$gp-cmd:nc -N 127.0.0.1 $hp"
done

# ---- a disk: C4DOS, and in \NET NET.SYS, FETCH, the roots and HOSTS
mkdisk() {    # mkdisk DIR BITS
  local d=$1
  rm -rf $d; mkdir -p $d/NET
  if [ $2 = 32 ]; then cp c4dos32.c4r $d/c4dos.c4r; cp .dosnet/NET.SYS .dosnet/fetch.c4r $d/NET/
  else cp c4dos-clock.c4r $d/c4dos.c4r; cp .dosnet64/NET.SYS .dosnet64/fetch.c4r $d/NET/; fi
  cp third_party/ca-certificates/ca-certificates.crt $d/NET/CACERTS.CRT
  cp $W/ca/trust.pem $d/NET/TESTCA.PEM
  printf '127.0.0.1 localhost\r\n10.4.0.10 tls.test other.test\r\n' > $d/NET/HOSTS
  printf 'DEVICE=CLOCK.SYS\r\nDEVICE=RAMDISK.SYS SIZE=4194304\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=\\NET\\NET.SYS\r\n' > $d/config.sys
  printf '@ECHO OFF\r\nPATH \\NET\r\n' > $d/autoexec.bat
  (cd $d/NET && ls -1 | grep -v '^c4dos.dir$'; echo c4dos.dir) > $d/NET/c4dos.dir
  (cd $d && echo NET/; ls -p | grep -v '/$' | grep -v '^c4dos.dir$'; echo c4dos.dir) > $d/c4dos.dir
}
# boot NAME HOST DISK IN [FLAGS...]: one boot on a cable to a QEMU of its own
boot() {
  local name=$1 host=$2 d=$3 in=$4 udp q st try
  shift 4
  for try in $(seq $PORT_TRIES); do
    udp=$(free_ports udp 2) || { st=1; break; }
    qemu-system-x86_64 -M none -nodefaults -display none \
      -netdev "user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on$FWD" \
      -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
      -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu-$name.log 2>&1 &
    q=$!
    st=1
    if has_port udp $((udp + 1)) $q; then
      timeout -k 10 900 ./$host -hz 200 "$@" --net udp:$udp:127.0.0.1:$((udp + 1)) --net-id 1 -d $d $d/c4dos.c4r < $in > $W/$name.out 2>&1
      st=$?
      kill $q 2> /dev/null; wait $q 2> /dev/null
      break
    fi
    kill $q 2> /dev/null; wait $q 2> /dev/null
  done
  return $st
}
# what came between "@@ NAME" and the next "@@"
part() { awk -v n="@@ $2" 'index($0, "@@ ") && on { exit } index($0, n) { on = 1; next } on' $W/$1.out | tr -d '\r'; }
has() { grep -qF -- "$2" <<<"$1"; }

CA='--ca \NET\TESTCA.PEM'
for b in $BITS; do
  host=c4pc-host; [ $b = 64 ] && host=c4pc-host64w
  echo "  ---   $b bits ($host)"
  mkdisk $W/d$b $b
  {
    printf 'ECHO @@ rsa\nFETCH -v %s https://tls.test/hello.txt\n' "$CA"
    printf 'ECHO @@ ec\nFETCH -v %s https://tls.test:8443/hello.txt\n' "$CA"
    printf 'ECHO @@ big\nFETCH -v -o BIG.BIN %s https://tls.test/big.bin\n' "$CA"
    printf 'ECHO @@ roots\nFETCH https://tls.test/hello.txt\n'
    printf 'ECHO @@ expired\nFETCH %s https://tls.test:8445/hello.txt\n' "$CA"
    printf 'ECHO @@ untrusted\nFETCH %s https://tls.test:8447/hello.txt\n' "$CA"
    printf 'ECHO @@ wronghost\nFETCH %s https://other.test/hello.txt\n' "$CA"
    printf 'ECHO @@ http\nFETCH http://tls.test/hello.txt\n'
    printf 'ECHO @@ end\nEXIT\n'
  } > $W/in.txt
  for acc in on off; do
    r=b$b-$acc
    t0=$(date +%s)
    if [ $acc = on ]; then boot $r $host $W/d$b $W/in.txt; else boot $r $host $W/d$b $W/in.txt --no-osaccel; fi
    st=$?
    secs=$(( $(date +%s) - t0 ))
    l="$b bits, accelerators $acc"
    [ $st = 0 ] || bad "$l: the machine's status $st" "$(tail -8 $W/$r.out)"
    p=$(part $r rsa); has "$p" "hello from the test server" && has "$p" "FETCH: TLSv1.2 ECDHE-RSA-" \
      && ok "$l: https from an RSA server, TLS 1.2 ($(grep -o 'ECDHE-RSA-[A-Z0-9-]*' <<<"$p" | head -1))" || bad "$l: https, RSA" "$p"
    p=$(part $r ec); has "$p" "hello from the test server" && has "$p" "FETCH: TLSv1.2 ECDHE-ECDSA-" \
      && ok "$l: ... from an ECDSA server, through an intermediate" || bad "$l: https, ECDSA" "$p"
    p=$(part $r big); has "$p" "cksum $bigsum 262144" && ok "$l: ... 256 KB, its cksum the file's ($(grep -o '[0-9]* KB/s' <<<"$p" | head -1))" || bad "$l: 256 KB over https ($bigsum)" "$p"
    p=$(part $r roots); has "$p" "unknown-issuer" && ! has "$p" "hello from" && ok "$l: refused by the bundle's roots alone: unknown issuer" || bad "$l: the bundle's roots" "$p"
    p=$(part $r expired); has "$p" "refused: expired" && ! has "$p" "hello from" && ok "$l: refused: an expired certificate" || bad "$l: expired" "$p"
    p=$(part $r untrusted); has "$p" "unknown-issuer" && ! has "$p" "hello from" && ok "$l: refused: an untrusted root's" || bad "$l: untrusted" "$p"
    p=$(part $r wronghost); has "$p" "wrong-host" && ! has "$p" "hello from" && ok "$l: refused: a certificate for another host" || bad "$l: wrong host" "$p"
    p=$(part $r http); has "$p" "hello from the test server" && ok "$l: http:// as before" || bad "$l: http" "$p"
    echo "test-c4dos-tls: ($l: ${secs} s)"
  done
  # no random numbers: refused
  printf 'ECHO @@ norandom\nFETCH %s https://tls.test/hello.txt\nECHO @@ end\nEXIT\n' "$CA" > $W/in-nr.txt
  boot b$b-nr $host $W/d$b $W/in-nr.txt --no-random
  p=$(part b$b-nr norandom); has "$p" "no source of random numbers" && ! has "$p" "hello from" \
    && ok "$b bits: no random numbers (--no-random): refused" || bad "$b bits: --no-random" "$p"
done

[ $fail = 0 ] && echo "test-c4dos-tls: all passed" || { echo "test-c4dos-tls: FAILED"; exit 1; }
