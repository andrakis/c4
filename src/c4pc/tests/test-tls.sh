#!/bin/bash
# test-tls.sh -- HTTPS on C4IX (docs/c4ix-tls.md, H1), make test-tls.
#
# The disks' own /bin/fetch, against web servers on this host. A test CA is
# made for the run (tls-test-ca.sh; nothing of it is kept), and the servers
# answer with its certificates (tls-test-server.py, and openssl s_server for
# the protocols that refuses). C4IX boots on c4pc-host (32-bit) and
# c4pc-host64w (64-bit) at 200 MHz with the MMU. Its card is on a UDP cable
# to a QEMU with no machine, whose user network's guestfwd puts 10.4.0.10's
# ports on the servers'; /etc/hosts names 10.4.0.10 tls.test, other.test and
# a.wild.test. The disk's /etc/ssl/certs/ca-certificates.crt is Mozilla's;
# the run's two roots are laid over it in /etc/ssl/certs/local/test-ca.pem,
# so fetch trusts them with no --ca.
#
# The checks, on each machine:
#   - the roots are this tree's, 0644 and root's;
#   - fetch over https: an RSA chain; an ECDSA P-256 leaf under a P-384
#     intermediate; a wildcard name; 1 MB (CRC-32 against the host's); a
#     chunked body; a redirect to another port with an 800-character
#     Location; HTTP 404 (exit 2); plain http; a second connection in one run
#     resumed; AES-GCM with P-256 key exchange (s_server); as a user who is
#     not root (tls-asuser.c);
#   - each refused with exit 3 and its reason: expired, not yet valid, wrong
#     host, an unknown issuer, a self-signed certificate, a bad signature;
#   - fetch -k takes the self-signed one, and says it is insecure;
#   - a TLS 1.1 server and a CBC-only one: refused (exit 1);
#   - BearSSL's known answers for what libtls uses there (brtc1-3) and its
#     X.509 suite (brx509), the quicker ones: TLS_KAT says which;
#   - tlskat (src/c4ix/tls): libtls's accelerated primitives (H2) against
#     BearSSL's C on random inputs, and against keys and signatures node
#     made (libjs/tests/tlsvec.mjs), good and bad ones;
#   - with ports/curl here (CURL_CFLAGS, from the Makefile): libcurl, set up
#     by libtls (tls_c4_client_setup), through its test program curlget: the
#     chains, 1 MB, chunked, gzip and deflate inflated, a redirect followed,
#     a POST, HTTP 404, plain http, three at once on a multi handle, the
#     refusals, -k, and TLS 1.1 refused;
#   - in a boot beside it with the accelerators off (--no-osaccel), the
#     fetches that use each primitive: BearSSL's C does the same.
# And the page's operations (src/c4ix/accel.mjs): cxcrypt.mjs against node's
# crypto, and tlskat in C4IX on libjs.
# And NetSurf (ports/netsurf; the 32-bit disk's): a page over https drawn with
# -s, the same picture as gcc's build of NetSurf draws of the file
# (.netsurf/host/netsurf); an unknown issuer's server: not that page.
# And on the 32-bit machine booted again with no date (--date 0), with a
# date before the CA bundle's (the floor), and with no random numbers
# (--no-random): fetch refuses, and fetch -T works without the date.
# Before the machines: tls.c's TLS_DATE_FLOOR is the bundle's VERSION date,
# and the bundle is the one VERSION describes.
#   TLS_BITS="32 64"   which machines (default both)
#   TLS_KAT=quick      BearSSL's tests: quick, all (hours at 32 bits) or none.
#                      The X.509 suite (a minute and a half) has a boot of its
#                      own beside the others: quick runs it at 64 bits
#   TLS_KEEP=1         leave everything in .c4pc/tls
#   TLS_NETSURF=FILE   a NetSurf to run in place of the disk's
#   PORTS_LP64=1       the 64-bit programs LP64 (c4lc -mlp64, /lib/lp64/libc.c4s;
#                      plan-lp64 L6), as disk64.sh's fetch then is; curlget too,
#                      with libcurl's and libz's LP64 copies (.curl/lp64, L8d)
# Each check's seconds are in .c4pc/tls/NAME.secs.
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/tls
HERE=$(dirname "$0")
KAT=${TLS_KAT:-quick}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. $HERE/ports.sh
for t in openssl python3 node qemu-system-x86_64 nc ss; do
  command -v $t > /dev/null || { echo "test-tls: no $t (QEMU: . ~/opt/pctools/env.sh)"; exit 1; }
done
for d in $IMAGES/disk .c4pc/disk64; do
  [ -f $d/c4ix-fetch.c4r ] && [ -f $d/c4ix-ca-certificates.crt ] || { echo "test-tls: no fetch or roots in $d (an image from before H1?)"; exit 1; }
done
rm -rf $W; mkdir -p $W

echo "  ---   the date floor"
floor_c=$(sed -n 's/^#define TLS_DATE_FLOOR \([0-9]*\).*/\1/p' src/c4ix/tls/tls.c)
floor_v=$(awk '$1 == "date" { print $3 }' third_party/ca-certificates/VERSION)
[ -n "$floor_c" ] && [ "$floor_c" = "$floor_v" ] && ok "TLS_DATE_FLOOR $floor_c is the CA bundle's date ($(awk '$1 == "date" { print $2 }' third_party/ca-certificates/VERSION))" \
  || bad "TLS_DATE_FLOOR $floor_c, the bundle's VERSION says $floor_v"

[ "$(awk '$1 == "sha256" { print $2 }' third_party/ca-certificates/VERSION)" = "$(sha256sum third_party/ca-certificates/ca-certificates.crt | cut -d' ' -f1)" ] \
  && ok "the bundle is the one VERSION describes ($(awk '$1 == "roots" { print $2 }' third_party/ca-certificates/VERSION) roots)" || bad "ca-certificates.crt is not VERSION's"

echo "  ---   the page's accelerators against node's crypto"
if node libjs/tests/cxcrypt.mjs src/c4ix/accel.mjs libjs/accel.js 40 > $W/cxcrypt.out 2>&1; then ok "src/c4ix/accel.mjs: $(tail -1 $W/cxcrypt.out)"
else bad "src/c4ix/accel.mjs: $(tail -1 $W/cxcrypt.out)"; grep FAIL $W/cxcrypt.out | head -5; fi
node libjs/tests/tlsvec.mjs $W/tlsvec.txt 12 > $W/tlsvec.out 2>&1 && ok "$(cat $W/tlsvec.out)" || bad "tlsvec.mjs: $(tail -1 $W/tlsvec.out)"

echo "  ---   the builds"
P=tlskat
[ $KAT = none ] || P="tlskat brtc1 brtc2 brtc3 brx509"
# build BITS LIBC: BearSSL's tests and tls-asuser, for the drive
build () {
  local b=$1 libc=$2 cc=./c4sc-host ln=./c4rlink m= ob=$1
  mkdir -p $W/out$b
  [ $b = 32 ] && { cc="./c4sc-host32 -c 400000"; ln=./c4rlink32; }
  [ $b = 64 ] && [ "${PORTS_LP64:-}" = 1 ] && { m=-mlp64; ob=64lp; }
  $cc compile -O -conforming -fno-builtin $m -c -I src/c4ix/libc/include $HERE/tls-asuser.c $W/asuser$b.c4o > $W/asuser$b.log 2>&1 &&
    $ln $W/asuser$b.c4o -l $libc -o $W/out$b/c4ix-asuser.c4r >> $W/asuser$b.log 2>&1 || return 1
  # the objects are the disks' (.c4pc/bin's 32-bit fetch, disk64.sh's with -g)
  [ -z "$P" ] || BR_LINK=$P G=$([ $b = 64 ] && echo "${IMG_G--g}") tools/br-build.sh $b $libc $W/out$b .c4pc/bearssl/obj$ob > $W/build$b.log 2>&1 || return 1
  # ports/curl's curlget, with libcurl and libz, over libtls (LP64: their
  # -mlp64 copies, .curl/lp64 and .zlib/lp64, and BearSSL's objects fetch's)
  local cb=$b; [ -n "$m" ] && cb=lp64
  if [ -n "${CURL_CFLAGS:-}" ] && [ -f .curl/$cb/libcurl.c4l ]; then
    $cc compile -O -conforming -fno-builtin $m -c -D __C4IX_UNSIGNED_SIZE_T=2 $CURL_CFLAGS -I third_party/bearssl/inc -I src/c4ix/libc/include \
      ports/curl/c4/tests/curlget.c $W/curlget$b.c4o > $W/curlget$b.log 2>&1 &&
      BR_LINK=curlget BR_CURLGET="$W/curlget$b.c4o .curl/$cb/libcurl.c4l .zlib/$cb/libz.c4l" G=$([ $b = 64 ] && echo "${IMG_G--g}") \
        tools/br-build.sh $b $libc $W/out$b .c4pc/bearssl/obj$ob >> $W/curlget$b.log 2>&1 || { tail -5 $W/curlget$b.log; return 1; }
  fi
}
build 32 $IMAGES/build/lib/libc.c4s && ok "32 bits: $(ls $W/out32 | tr '\n' ' ')" || { bad "the 32-bit build"; tail -5 $W/asuser32.log $W/build32.log; }
if [ "${PORTS_LP64:-}" = 1 ]; then L64=.c4pc/d64/lib/lp64/libc.c4s M64=" (LP64)"; else L64=.c4pc/d64/lib/libc.c4s M64=; fi
build 64 $L64 && ok "64 bits$M64: $(ls $W/out64 | tr '\n' ' ')" || { bad "the 64-bit build"; tail -5 $W/asuser64.log $W/build64.log; }

echo "  ---   the test CA and the servers"
bash $HERE/tls-test-ca.sh $W/ca > /dev/null && ok "$(ls $W/ca/*.crt | wc -l) server chains" || bad "tls-test-ca.sh"
mkdir -p $W/www
echo "hello from the test server" > $W/www/hello.txt
head -c 1048576 /dev/urandom > $W/www/big.bin
crc () { python3 -c 'import sys, zlib; print("%08x" % (zlib.crc32(open(sys.argv[1], "rb").read()) & 0xffffffff))' "$1"; }
BIGCRC=$(crc $W/www/big.bin)
python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes(97 + i % 26 for i in range(25000)))' $W/chunked.ref
CHCRC=$(crc $W/chunked.ref)
python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes(97 + i % 26 for i in range(100000)))' $W/gzip.ref
GZCRC=$(crc $W/gzip.ref)
# NetSurf's page, and gcc's NetSurf's picture of it (the file)
NSOK=
if [ -f $IMAGES/disk/c4ix-netsurf.c4r ] || [ -n "${TLS_NETSURF:-}" ]; then
  printf '<html><head><title>tls</title></head><body style="margin:0;background:#ffffff">%s%s</body></html>\n' \
    '<div style="height:60px;background:#2040c0"></div>' '<p>Over https, from the test server.</p>' > $W/www/page.html
  # gcc's NetSurf in the faces C4IX's has (the disk's c4ix-font-*, its
  # /usr/share/fonts/c4ix), from its ~/.netsurf/c4ix as test-netsurf's
  # does: without them it drew in its internal font, not C4IX's picture
  rm -rf $W/nshome; mkdir -p $W/nshome/.netsurf/c4ix
  for f in $IMAGES/disk/c4ix-font-*; do [ -f "$f" ] && cp "$f" $W/nshome/.netsurf/c4ix/${f##*/c4ix-font-}; done
  if [ ! -x .netsurf/host/netsurf ]; then bad "gcc's NetSurf is not built (make netsurf-host; make test-tls and test-c4pc build it)"; else
  HOME=$W/nshome NETSURFRES=$PWD/ports/netsurf/frontends/framebuffer/res/ timeout 300 .netsurf/host/netsurf -w 320 -h 240 \
    -s $W/ns-host.ppm "file://$(realpath $W/www/page.html)" > $W/ns-host.log 2>&1 < /dev/null
  if [ -f $W/ns-host.ppm ]; then NSOK=1 NSCRC=$(crc $W/ns-host.ppm); ok "NetSurf (gcc's) draws the page: $NSCRC"
  else bad "gcc's NetSurf drew no page: $(tail -2 $W/ns-host.log | tr '\n' ' ')"; fi
  fi
  [ -z "${TLS_NETSURF:-}" ] || cp $TLS_NETSURF $W/out32/c4ix-nstls.c4r
fi

# the servers: NAME GUESTPORT, each on a port of its own here (ports.sh)
SERVERS="rsa:443 ec:8443 wild:8444 expired:8445 future:8446 untrusted:8447 selfsigned:8448 badsig:8449 http:80 tls11:8450 cbc:8451 gcm:8452 hello:8453"
pids=
FWD=
serve () {     # serve NAME PORT: the server started, its process in $!
  local name=$1 hp=$2
  case $name in
    http) python3 $HERE/tls-test-server.py $hp $W/www > $W/srv-$name.log 2>&1 & ;;
    tls11) (cd $W/www && exec openssl s_server -quiet -accept 127.0.0.1:$hp -cert ../ca/rsa.crt -key ../ca/rsa.key \
             -tls1_1 -cipher 'DEFAULT@SECLEVEL=0' -WWW) > $W/srv-$name.log 2>&1 & ;;
    cbc) (cd $W/www && exec openssl s_server -quiet -accept 127.0.0.1:$hp -cert ../ca/rsa.crt -key ../ca/rsa.key \
             -tls1_2 -cipher ECDHE-RSA-AES128-SHA256 -WWW) > $W/srv-$name.log 2>&1 & ;;
    gcm) (cd $W/www && exec openssl s_server -quiet -accept 127.0.0.1:$hp -cert ../ca/rsa.crt -key ../ca/rsa.key \
             -tls1_2 -cipher ECDHE-RSA-AES128-GCM-SHA256 -groups P-256 -WWW) > $W/srv-$name.log 2>&1 & ;;
    hello) (cd $W/www && exec openssl s_server -accept 127.0.0.1:$hp -cert ../ca/rsa.crt -key ../ca/rsa.key \
             -tls1_2 -WWW -trace) > $W/srv-$name.log 2>&1 < /dev/null & ;;
    *) python3 $HERE/tls-test-server.py $hp $W/www $W/ca/$name.crt $W/ca/$name.key > $W/srv-$name.log 2>&1 & ;;
  esac
}
for s in $SERVERS; do
  name=${s%:*} gp=${s#*:} p=
  for try in $(seq $PORT_TRIES); do
    hp=$(free_ports tcp 1) || break
    serve $name $hp; p=$!
    has_port tcp $hp $p && break
    kill $p 2> /dev/null; wait $p 2> /dev/null; p=
  done
  [ -n "$p" ] || { bad "the server $name did not start: $(head -3 $W/srv-$name.log)"; continue; }
  pids="$pids $p"
  FWD="$FWD,guestfwd=tcp:10.4.0.10:$gp-cmd:nc -N 127.0.0.1 $hp"
done

# a drive: the disk linked, with our programs, the X.509 suite's data, and a
# manifest with /etc/hosts and the test's roots (tls-manifest.py)
mkdrive () {    # mkdrive BASE DIR OUT
  local d=$2 a=$2.add
  rm -rf $d $a && mkdir -p $d $a
  cp -as "$(realpath $1)/." $d/
  for f in $3/*.c4r; do rm -f $d/$(basename $f); cp $f $d/; done
  printf '127.0.0.1 localhost\n10.4.0.10 tls.test other.test a.wild.test\n' > $a/c4ix-tls-hosts
  cp $W/ca/trust.pem $a/c4ix-tls-testca.pem
  cp $W/tlsvec.txt $a/
  for f in $a/*; do rm -f $d/$(basename $f); cp $f $d/; done
  mkdir -p $d/test && cp -r third_party/bearssl/test/x509 $d/test/
  rm -f $d/c4ix.sizes $d/c4ix.vfs.txt
  python3 $HERE/../pc/disksizes.py "$(realpath $1)/c4ix.sizes" $a > $d/c4ix.sizes
  python3 $HERE/tls-manifest.py "$(realpath $1)/c4ix.vfs.txt" $d/c4ix.vfs.txt \
    hosts=c4ix-tls-hosts ssl/certs/local/test-ca.pem=c4ix-tls-testca.pem || bad "the manifest"
}

# run NAME RUN KERNEL DRIVE IN [FLAGS...]: one boot, its console in $W/NAME.out.
# Its cable is two UDP ports, C4IX's and the next, QEMU's; booted again on two
# others where another test got one of them first
run () {
  local name=$1 run=$2 k=$3 d=$4 in=$5 q st udp try
  shift 5; : > $W/$name.raw
  for try in $(seq $PORT_TRIES); do
    udp=$(free_ports udp 2) || { st=1; break; }
    cable $name $udp & q=$!
    st=1
    if has_port udp $((udp + 1)) $q; then
      timeout -k 30 ${TLS_TIMEOUT:-1700} $run -s --mmu -hz 200 -m 64 --net udp:$udp:$((udp + 1)) --net-id 1 "$@" -d $d $k < $in > $W/$name.raw 2> $W/$name.err
      st=$?
    else
      echo "QEMU did not get port $((udp + 1)), or that port is taken: $(head -1 $W/qemu-$name.log)" > $W/$name.err
    fi
    kill $q 2> /dev/null; wait $q 2> /dev/null
    [ $st = 0 ] || ! grep -q "or that port is taken" $W/$name.err || continue
    break
  done
  tr -d '\r' < $W/$name.raw > $W/$name.out
  return $st
}
cable () {     # cable NAME UDP: the QEMU with no machine, in this process
  local name=$1 udp=$2
  exec qemu-system-x86_64 -M none -nodefaults -display none \
    -netdev "user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on$FWD" \
    -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
    -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu-$name.log 2>&1
}

# a check's lines: what the guest printed between "@@ NAME" and "@@ NAME end STATUS"
part () { awk -v n="$2" '$0 == "@@ " n { on = 1; next } on && index($0, "@@ " n " end ") == 1 { exit } on' $W/$1.out; }
status () { sed -n "s/^@@ $2 end \([0-9]*\)$/\1/p" $W/$1.out | head -1; }
# expect RUN NAME STATUS [TEXT]: the check ended with STATUS, its lines have TEXT
expect () {
  local r=$1 nm=$2 want=$3 text=${4-} st
  st=$(status $r $nm)
  if [ "$st" != "$want" ]; then bad "$r: $nm: status '$st', not $want: $(part $r $nm | tail -3 | tr '\n' ' ')"; return; fi
  if [ -n "$text" ] && ! part $r $nm | grep -qF -- "$text"; then bad "$r: $nm: no '$text' in: $(part $r $nm | tail -3 | tr '\n' ' ')"; return; fi
  ok "$r: $nm: status $want${text:+, '$text'}"
}

F="fetch -v"
U=https://tls.test
c () { echo "echo '@@ $1'; $2; echo \"@@ $1 end \$?\"; date +%s"; }
# the seconds each check took, from the date after each
secs () { awk '/^@@ .* end [0-9]+$/ { n = $2; next } n && /^[0-9]+$/ { if (t) print $1 - t, n; t = $1; n = "" }' $W/$1.out > $W/$1.secs; }

# BearSSL's known answers, one check each: what libtls uses at each word size
kats () {   # kats BITS: "PROGRAM TEST" lines
  local q32="brtc1 SHA256
brtc2 ChaCha20_ct
brtc2 Poly1305_ctmul32
brtc3 GHASH_ctmul32
brtc3 GCM"
  local q64="brtc1 SHA256
brtc1 SHA384
brtc2 ChaCha20_ct
brtc2 Poly1305_ctmul
brtc3 GHASH_ctmul64
brtc3 GCM"
  case $KAT$1 in
    quick32) echo "$q32" ;;
    quick64) echo "$q64" ;;
    all32) echo "$q32"; printf 'brtc1 %s\n' SHA384 SHA512 HMAC HMAC_DRBG PRF; printf 'brtc3 %s\n' RSA_i15 EC_prime_i15 EC_p256_m15 EC_c25519_m15 ECDSA_i15; echo "brtc2 AES_ct" ;;
    all64) echo "$q64"; printf 'brtc1 %s\n' SHA512 HMAC HMAC_DRBG PRF; printf 'brtc3 %s\n' RSA_i31 EC_prime_i31 EC_p256_m31 EC_c25519_m31 ECDSA_i31; echo "brtc2 AES_ct64" ;;
  esac
}

script () {    # script BITS: what the machine runs
  echo "cd /"
  echo "date +%s"
  c roots "busybox stat -c '%a %u %g' /etc/ssl/certs/ca-certificates.crt; crc32 /etc/ssl/certs/ca-certificates.crt"
  c rsa "$F $U/hello.txt"
  c rsaca "$F --ca /etc/ssl/certs/local/test-ca.pem $U/hello.txt"
  c user "c4ix-asuser.c4r 1000 $F $U/hello.txt"
  c ec "$F $U:8443/hello.txt"
  c wild "$F https://a.wild.test:8444/hello.txt"
  c big "$F -o /tmp/big $U/big.bin; crc32 /tmp/big"
  c chunked "$F -o /tmp/ch $U/chunked/25000; crc32 /tmp/ch"
  c redirect "$F '$U/redirect/800?to=$U:8443/hello.txt'"
  c notfound "$F $U/status/404"
  c http "$F http://tls.test/hello.txt"
  c resumed "cd /tmp; fetch -v -O $U/hello.txt $U/hello.txt; cd /"
  c gcm "$F -o /tmp/g $U:8452/big.bin; crc32 /tmp/g"
  c hello "$F $U:8453/hello.txt"
  c expired "$F $U:8445/hello.txt"
  c future "$F $U:8446/hello.txt"
  c wronghost "$F https://other.test/hello.txt"
  c untrusted "$F $U:8447/hello.txt"
  c selfsigned "$F $U:8448/hello.txt"
  c badsig "$F $U:8449/hello.txt"
  c insecure "$F -k $U:8448/hello.txt"
  c tls11 "$F $U:8450/hello.txt"
  c cbc "$F $U:8451/hello.txt"
  c route "ifconfig gw 10.4.0.254 dns 10.4.0.3; ifconfig"
  c tlskat "c4ix-tlskat.c4r -x 6 -c -v tlsvec.txt"
  c usage "fetch"
  c help "fetch --help"
  kats $1 | while read p t; do c $t "c4ix-$p.c4r $t"; done
  if [ -f $W/out$1/c4ix-curlget.c4r ]; then
    local G=c4ix-curlget.c4r
    c curl_rsa "$G $U/hello.txt"
    c curl_ec "$G $U:8443/hello.txt"
    c curl_big "$G $U/big.bin"
    c curl_chunked "$G $U/chunked/25000"
    c curl_gzip "$G -z $U/gzip/100000"
    c curl_deflate "$G -z $U/deflate/100000"
    c curl_redirect "$G -L '$U/redirect/800?to=$U:8443/hello.txt'"
    c curl_post "$G -d 'name=c4ix&tls=1' $U/echo"
    c curl_notfound "$G $U/status/404"
    c curl_http "$G http://tls.test/hello.txt"
    c curl_multi "$G -m $U/hello.txt $U:8443/big.bin $U/chunked/25000"
    c curl_expired "$G $U:8445/hello.txt"
    c curl_wronghost "$G https://other.test/hello.txt"
    c curl_untrusted "$G $U:8447/hello.txt"
    c curl_insecure "$G -k $U:8448/hello.txt"
    c curl_tls11 "$G $U:8450/hello.txt"
  fi
  echo exit
}

# what runs with the accelerators off: each primitive, through a fetch
offscript () {
  echo "cd /"
  echo "date +%s"
  c rsa "$F $U/hello.txt"
  c ec "$F $U:8443/hello.txt"
  c gcm "$F -o /tmp/g $U:8452/big.bin; crc32 /tmp/g"
  c big "$F -o /tmp/big $U/big.bin; crc32 /tmp/big"
  c badsig "$F $U:8449/hello.txt"
  c tlskat "c4ix-tlskat.c4r -v tlsvec.txt"
  echo exit
}

machine () {   # machine BITS RUN KERNEL DISK: the run; its checks are check's
  local bits=$1 r=m$1 s=$(date +%s) xp=
  mkdrive $4 $W/disk$bits $W/out$bits
  if [ $KAT = all ] || [ $KAT$1 = quick64 ]; then
    { echo "cd /"; c brx509 "c4ix-brx509.c4r"; echo exit; } > $W/inx$bits.txt
    run x$bits $2 $3 $W/disk$bits $W/inx$bits.txt & xp=$!
  fi
  offscript > $W/inoff$bits.txt
  run off$bits $2 $3 $W/disk$bits $W/inoff$bits.txt --no-osaccel & xp="$xp $!"
  script $bits > $W/in$bits.txt
  run $r $2 $3 $W/disk$bits $W/in$bits.txt
  echo "$? $(( $(date +%s) - s ))" > $W/$r.status
  secs $r
  [ -z "$xp" ] || wait $xp
}

check () {     # check BITS
  local r=m$1 st s t
  read st s < $W/$r.status
  echo "  ---   C4IX at $1 bits"
  [ "$st" = 0 ] && ok "$r: the session ends with status 0 ($s s)" || bad "$r: status $st ($(tail -2 $W/$r.err | tr '\n' ' '))"
  expect $r roots 0 "$(crc third_party/ca-certificates/ca-certificates.crt) "
  part $r roots | grep -qx "644 0 0" && ok "$r: /etc/ssl/certs/ca-certificates.crt is 0644, root's" || bad "$r: the roots' mode: $(part $r roots | head -1)"
  expect $r rsa 0 "hello from the test server"
  part $r rsa | grep -q "TLSv1.2 ECDHE-RSA-CHACHA20-POLY1305 SHA256:" && ok "$r: rsa: TLS 1.2, ECDHE-RSA-CHACHA20-POLY1305" || bad "$r: rsa: $(part $r rsa | grep 'fetch: TLS')"
  expect $r rsaca 0 "hello from the test server"
  expect $r user 0 "hello from the test server"
  part $r user | grep -q "^asuser: uid 1000 " && ok "$r: user: fetch ran as uid 1000" || bad "$r: user: $(part $r user | head -1)"
  expect $r ec 0 "ECDHE-ECDSA-CHACHA20-POLY1305"
  expect $r wild 0 "hello from the test server"
  expect $r big 0 "$BIGCRC 1048576"
  expect $r chunked 0 "$CHCRC 25000"
  expect $r redirect 0 "hello from the test server"
  expect $r notfound 2 "HTTP 404"
  expect $r http 0 "hello from the test server"
  expect $r resumed 0 " resumed"
  expect $r gcm 0 "ECDHE-RSA-AES128-GCM-SHA256"
  expect $r gcm 0 "$BIGCRC 1048576"
  expect $r hello 0 "hello from the test server"
  expect $r tlskat 0 "tlskat: 0 of "
  expect $r expired 3 "certificate refused: expired"
  expect $r future 3 "certificate refused: not-yet-valid"
  expect $r wronghost 3 "certificate refused: wrong-host"
  expect $r untrusted 3 "certificate refused: unknown-issuer"
  expect $r selfsigned 3 "certificate refused: unknown-issuer"
  expect $r badsig 3 "certificate refused: bad-signature"
  expect $r insecure 0 "NOT checked"
  expect $r tls11 1 "tls:"
  expect $r cbc 1 "tls:"
  # ifconfig gw under the MMU, which test-tls-internet needs
  expect $r route 0 "gateway 10.4.0.254  dns 10.4.0.3"
  expect $r usage 4 "usage: fetch"
  expect $r help 0 "Exit status:"
  for t in $(kats $1 | cut -d' ' -f2); do expect $r $t 0 "done."; done
  if [ -f $W/out$1/c4ix-curlget.c4r ]; then
    expect $r curl_rsa 0 "hello from the test server"
    expect $r curl_rsa 0 "suite 0xcca8"             # ECDHE-RSA-CHACHA20-POLY1305
    expect $r curl_ec 0 "suite 0xcca9"              # ECDHE-ECDSA-CHACHA20-POLY1305
    expect $r curl_big 0 "$BIGCRC 1048576"
    expect $r curl_chunked 0 "$CHCRC 25000"
    expect $r curl_gzip 0 "$GZCRC 100000"
    expect $r curl_deflate 0 "$GZCRC 100000"
    expect $r curl_redirect 0 "hello from the test server"
    expect $r curl_post 0 "posted 15 bytes: name=c4ix&tls=1"
    expect $r curl_notfound 2 "HTTP 404"
    expect $r curl_http 0 "hello from the test server"
    expect $r curl_multi 0 "$BIGCRC 1048576"
    expect $r curl_multi 0 "$CHCRC 25000"
    expect $r curl_expired 3 "certificate refused: expired"
    expect $r curl_wronghost 3 "certificate refused: wrong-host"
    expect $r curl_untrusted 3 "certificate refused: unknown-issuer"
    expect $r curl_insecure 0 "hello from the test server"
    expect $r curl_tls11 1 "error 35"
  else
    echo "  ---   no curl checks: ports/curl is not here"
  fi
  if [ -f $W/inx$1.txt ]; then expect x$1 brx509 0; fi
  # with the accelerators off
  secs off$1
  expect off$1 rsa 0 "hello from the test server"
  expect off$1 ec 0 "ECDHE-ECDSA-CHACHA20-POLY1305"
  expect off$1 gcm 0 "$BIGCRC 1048576"
  expect off$1 big 0 "$BIGCRC 1048576"
  expect off$1 badsig 3 "certificate refused: bad-signature"
  expect off$1 tlskat 0 "tlskat: 0 of "
  part off$1 tlskat | grep -q "no accelerators on" && ok "off$1: the accelerators were off" || bad "off$1: the accelerators were on"
}

# the machines, side by side; the date's and random numbers' after them
echo "  ---   the machines"
for bits in ${TLS_BITS:-32 64}; do
  if [ $bits = 32 ]; then machine 32 ./c4pc-host $IMAGES/c4ix32.c4r $IMAGES/disk &
  else machine 64 ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 & fi
  mp="${mp-} $!"
done
wait $mp
for bits in ${TLS_BITS:-32 64}; do check $bits; done
# what fetch offers, as openssl's server read it
offers () { sed -n "/extension_type=$1/,/extension_type/p" $W/srv-hello.log | sed -n 's/^ *\([a-z][a-z0-9_]*\) .*(.*)$/\1/p' | awk '!s[$0]++' | tr '\n' ' '; }
groups=$(offers supported_groups) sigs=$(offers signature_algorithms)
case $groups in "ecdh_x25519 "*) ok "fetch offers X25519 first ($groups)" ;; *) bad "the curves fetch offers: '$groups'" ;; esac
case $sigs in *sha1*|*md5*|"") bad "the signatures fetch takes: '$sigs'" ;; *) ok "fetch takes no SHA-1 or MD5 signature ($sigs)" ;; esac

case " ${TLS_BITS:-32 64} " in *" 32 "*)
  echo "  ---   C4IX on libjs, as the page has it (32-bit)"
  { echo "cd /"; c tlskat "c4ix-tlskat.c4r -x 2 -v tlsvec.txt"; echo exit; } > $W/inpage.txt
  timeout 900 node libjs/cli.js -s --mmu -m 64 -d $W/disk32 $IMAGES/c4ix32.c4r < $W/inpage.txt 2> $W/page.err | tr -d '\r' > $W/page.out
  expect page tlskat 0 "tlskat: 0 of "
  part page tlskat | grep -q "no accelerators on" && bad "page: the accelerators were off"
  echo "  ---   no date, a date before the floor, no random numbers (32-bit); NetSurf"
  { echo "cd /"
    c nodate "$F $U/hello.txt"
    c nodateT "$F -T $U/hello.txt"
    echo exit; } > $W/in-date.txt
  { echo "cd /"; c norandom "$F $U/hello.txt"; echo exit; } > $W/in-rand.txt
  run nodate ./c4pc-host $IMAGES/c4ix32.c4r $W/disk32 $W/in-date.txt --date 0 & mp=$!
  run floor ./c4pc-host $IMAGES/c4ix32.c4r $W/disk32 $W/in-date.txt --date 1000000000 & mp="$mp $!"
  run norandom ./c4pc-host $IMAGES/c4ix32.c4r $W/disk32 $W/in-rand.txt --no-random & mp="$mp $!"
  if [ "$NSOK" ]; then
    NS=netsurf; [ -z "${TLS_NETSURF:-}" ] || NS=c4ix-nstls.c4r
    { echo "cd /"
      c ns_https "$NS -w 320 -h 240 -s /tmp/ns1.ppm $U/page.html; crc32 /tmp/ns1.ppm"
      c ns_untrusted "$NS -w 320 -h 240 -s /tmp/ns2.ppm $U:8447/page.html; crc32 /tmp/ns2.ppm"
      echo exit; } > $W/in-ns.txt
    run ns ./c4pc-host $IMAGES/c4ix32.c4r $W/disk32 $W/in-ns.txt -m 192 & mp="$mp $!"
  fi
  wait $mp
  expect nodate nodate 3 "no date on this machine"
  expect nodate nodateT 0 "hello from the test server"
  expect floor nodate 3 "no date on this machine"
  expect norandom norandom 1 "no source of random numbers"
  if [ "$NSOK" ]; then
    echo "  ---   NetSurf over https (32-bit)"
    expect ns ns_https 0 "$NSCRC 230415 /tmp/ns1.ppm"
    s2=$(part ns ns_untrusted | grep -o '^[0-9a-f]\{8\} [0-9]* /tmp/ns2.ppm')
    if [ -n "$s2" ] && [ "${s2%% *}" != "$NSCRC" ]; then ok "ns: ns_untrusted: an unknown issuer's: not the page ($s2)"
    else bad "ns: ns_untrusted: $(part ns ns_untrusted | tail -3 | tr '\n' ' ')"; fi
  fi
esac

kill $pids 2> /dev/null; wait 2> /dev/null
[ "${TLS_KEEP:-}" ] || rm -rf $W/disk32 $W/disk64 $W/disk32.add $W/disk64.add $W/www $W/ca
[ $fail = 0 ] && echo "test-tls: OK" || echo "test-tls: FAILED"
exit $fail
