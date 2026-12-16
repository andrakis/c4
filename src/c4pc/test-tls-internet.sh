#!/bin/bash
# test-tls-internet.sh -- /bin/fetch and real https servers (docs/c4ix-tls.md,
# H1), make test-tls-internet: by hand, never in the gate. What it fetches is
# compared with this host's curl. C4IX on c4pc-host and c4pc-host64w, its
# card's cable joined to a QEMU with no machine, whose user network is the
# way out; names are asked of that network's DNS. With no way out: SKIP.
#   - the C4IX package repository, https://pkgs.jaithe.dev: its INDEX;
#   - a file from GitHub, by a redirect to another host;
#   - badssl.com's servers with a bad certificate each: refused, exit 3.
#   TLS_BITS="32 64"   which machines (default both)
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/tlsnet
HERE=$(dirname "$0")
REPO=https://pkgs.jaithe.dev/INDEX
HUB=https://github.com/andrakis/c4/raw/master/README.md
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. $HERE/ports.sh
for t in curl python3 qemu-system-x86_64 ss; do
  command -v $t > /dev/null || { echo "test-tls-internet: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
rm -rf $W; mkdir -p $W
curl -sSf -m 30 -o $W/index $REPO 2> $W/curl.err && curl -sSfL -m 30 -o $W/hub $HUB 2>> $W/curl.err ||
  { echo "test-tls-internet: SKIP, this host can't fetch them itself ($(tail -1 $W/curl.err))"; exit 0; }
crc () { python3 -c 'import sys, zlib; d = open(sys.argv[1], "rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' "$1"; }
c () { echo "echo '@@ $1'; $2; echo \"@@ $1 end \$?\""; }
{ echo "ifconfig gw 10.4.0.254 dns 10.4.0.3"
  c index "fetch -v -o /tmp/index $REPO; crc32 /tmp/index"
  c hub "fetch -v -o /tmp/hub $HUB; crc32 /tmp/hub"
  for h in expired wrong.host self-signed untrusted-root; do c $h "fetch -v https://$h.badssl.com/"; done
  echo exit; } > $W/in.txt

part () { awk -v n="$2" '$0 == "@@ " n { on = 1; next } on && index($0, "@@ " n " end ") == 1 { exit } on' $W/$1.out; }
expect () {    # expect RUN NAME STATUS TEXT
  local st=$(sed -n "s/^@@ $2 end \([0-9]*\)$/\1/p" $W/$1.out | head -1)
  [ "$st" = "$3" ] && part $1 $2 | grep -qF -- "$4" && ok "$1: $2: status $3, '$4'" ||
    bad "$1: $2: status '$st', not $3 with '$4': $(part $1 $2 | tail -3 | tr '\n' ' ')"
}
cable () {     # cable UDP: the QEMU with no machine, its end of the cable UDP + 1
  exec qemu-system-x86_64 -M none -nodefaults -display none \
    -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dns=10.4.0.3,dhcpstart=10.4.0.100 \
    -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$(($1 + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$1 \
    -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu$bits.log 2>&1
}
for bits in ${TLS_BITS:-32 64}; do
  if [ $bits = 32 ]; then run=./c4pc-host k=$IMAGES/c4ix32.c4r base=$IMAGES/disk
  else run=./c4pc-host64w k=.c4pc/disk64/c4ix.c4r base=.c4pc/disk64; fi
  r=m$bits; : > $W/$r.raw
  echo "  ---   C4IX at $bits bits"
  # the cable's two UDP ports: again on two others where another test got one
  # of them first (ports.sh)
  for try in $(seq $PORT_TRIES); do
    st=1
    udp=$(free_ports udp 2) || break
    cable $udp & q=$!
    if has_port udp $((udp + 1)) $q; then
      timeout -k 30 900 $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 -d $base $k < $W/in.txt > $W/$r.raw 2> $W/$r.err
      st=$?
    else
      echo "QEMU did not get port $((udp + 1)), or that port is taken: $(head -1 $W/qemu$bits.log)" > $W/$r.err
    fi
    kill $q 2> /dev/null; wait $q 2> /dev/null
    [ $st = 0 ] || ! grep -q "or that port is taken" $W/$r.err || continue
    break
  done
  tr -d '\r' < $W/$r.raw > $W/$r.out
  [ $st = 0 ] && ok "$r: the session ends with status 0" || bad "$r: status $st"
  expect $r index 0 "$(crc $W/index)"
  part $r index | grep "^fetch: "
  expect $r hub 0 "$(crc $W/hub)"
  part $r hub | grep "^fetch: "
  expect $r expired 3 "certificate refused: expired"
  expect $r wrong.host 3 "certificate refused: wrong-host"
  expect $r self-signed 3 "certificate refused: unknown-issuer"
  expect $r untrusted-root 3 "certificate refused: unknown-issuer"
done
[ $fail = 0 ] && echo "test-tls-internet: OK" || echo "test-tls-internet: FAILED (.c4pc/tlsnet)"
exit $fail
