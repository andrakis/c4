#!/bin/bash
# test-dropbear.sh -- Dropbear on C4IX (docs/c4ix-ssh.md, S0), make test-dropbear.
#
# dropbearmulti, dbkat and dbbench are built by tools/db-build.sh at 32 and
# 64 bits. Then C4IX boots on c4pc-host (32-bit) and c4pc-host64w (64-bit),
# at 200 MHz with the MMU, with them laid over the tree's disk, and runs:
#   - dbkat: the crypto's known answers (libtomcrypt's self-tests, RFC 7748's
#     X25519, RFC 8032's Ed25519, RFC 4231's HMACs, RFC 7539's Poly1305),
#     and the digest of a chacha20-poly1305@openssh.com packet, which has no
#     published vector: third_party/dropbear/c4ix/dbkat.txt's lines, line for
#     line (gcc's build of the same program on the build host). Twice: dbkat
#     -C with C4IX's accelerators off (Dropbear's C), then with them on (S5);
#   - dbkat -x: random inputs through every primitive both ways, the same
#     bytes (S5), and crypt's $5$ and $6$ both ways;
#   - dropbearkey -y on RFC 8032 test 1's key, which dbkat -k writes in
#     Dropbear's format: the public line must be the RFC's key, and the
#     SHA-256 fingerprint the one ssh-keygen gives for that line;
#   - dropbearkey -t ed25519, a key of its own made on the machine (what
#     sshd on does, S3): it must finish (it stopped the whole machine until
#     /dev/urandom's vnode outlived its last close, docs/c4ix-ssh.md), and
#     dropbearkey -y must read the same public line back, one ssh-keygen
#     takes as an Ed25519 key with the fingerprint Dropbear gave. c4ix-cycles
#     before and after times it, as the machine's seconds at 200 MHz.
# And before the machines: libjs/tests/cxcrypt.mjs, the page's operations
# (src/c4ix/accel.mjs) against node's crypto.
#   DB_LIBJS=1   the 32-bit session on libjs too (slower)
#   DB_CROSS=N   dbkat -x's rounds (default 6)
#   PORTS_LP64=1 the 64-bit build LP64 (c4lc -mlp64, /lib/lp64/libc.c4s;
#                plan-lp64 L6), as disk64.sh's then is
set -u
IMAGES=${IMAGES:-src/c4bb/images}
W=.c4pc/dropbear
G=third_party/dropbear/c4ix/dbkat.txt
# RFC 8032 7.1 test 1's public key, as an OpenSSH public line, and its fingerprint
PUB="ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAINdamAGCsQq31Uv+08lkBzoO4XLz2qYjJa8CGmj3B1Ea"
FP="SHA256:bbXpuKG6zhzdmnxq256TlqzFBzRl2f6OOg722cYNbU8"
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
mkdir -p $W
echo "  ---   the page's crypto accelerators against node's crypto"
if node libjs/tests/cxcrypt.mjs src/c4ix/accel.mjs libjs/accel.js 100 > $W/cxcrypt.out 2>&1; then
  ok "src/c4ix/accel.mjs: $(tail -1 $W/cxcrypt.out)"
else bad "src/c4ix/accel.mjs: $(tail -1 $W/cxcrypt.out)"; grep FAIL $W/cxcrypt.out | head -5; fi
echo "  ---   the builds"
tools/db-build.sh 32 $IMAGES/build/lib/libc.c4s $W/out32 $W/obj32 && ok "32 bits: $(ls $W/out32 | tr '\n' ' ')" || bad "the 32-bit build"
if [ "${PORTS_LP64:-}" = 1 ]; then L64=.c4pc/d64/lib/lp64/libc.c4s O64=$W/obj64lp M64=" (LP64)"; else L64=.c4pc/d64/lib/libc.c4s O64=$W/obj64 M64=; fi
tools/db-build.sh 64 $L64 $W/out64 $O64 && ok "64 bits$M64: $(ls $W/out64 | tr '\n' ' ')" || bad "the 64-bit build"

# a drive: the tree's disk, linked (the guest only reads it), with S0's
# programs laid over it as copies
mkdrive () {
  rm -rf $2 && mkdir -p $2
  cp -as "$(realpath $1)/." $2/
  for f in $3/*.c4r; do rm -f $2/$(basename $f); cp $f $2/; done
}
mkdrive $IMAGES/disk $W/disk32 $W/out32
mkdrive .c4pc/disk64 $W/disk64 $W/out64
{ echo c4ix-dbkat.c4r -C
  echo c4ix-dbkat.c4r
  echo c4ix-dbkat.c4r -x ${DB_CROSS:-6}
  echo c4ix-dbkat.c4r -k /tmp/rfc8032-1.key
  echo c4ix-dropbearmulti.c4r dropbearkey -y -f /tmp/rfc8032-1.key
  echo c4ix-cycles.c4r
  echo c4ix-dropbearmulti.c4r dropbearkey -t ed25519 -f /tmp/k
  echo c4ix-cycles.c4r
  echo c4ix-dropbearmulti.c4r dropbearkey -y -f /tmp/k
  echo exit; } > $W/in.txt

# check NAME STATUS OUT BITS: what the session printed
check () {
  local name=$1 st=$2 out=$3 bits=$4 pub fp sk n c
  [ $st = 0 ] && ok "$name: the session ends with status 0" || bad "$name: status $st"
  tr -d '\r' < $out > $out.all
  # up to dropbearkey -t's line: dbkat, and -y on the RFC's key
  sed '/^Generating /,$d' $out.all > $out.txt
  sed -n '/^Generating /,$p' $out.all > $out.gen
  # dbkat -C (the C), then dbkat (the accelerators): each run's lines
  for run in off on; do
    awk -v run=$run '$0 ~ ("dbkat: accelerators " run "$") { on = 1; next } /dbkat: accelerators / { on = 0 } on' $out.txt |
      sed '/^dbkat: [0-9]* of [0-9]* failed/,$d' > $out.$run
    if [ ! -s $out.$run ]; then bad "$name: no dbkat run with the accelerators $run"
    elif grep -a -E '^(kat|sha256) ' $out.$run | cmp -s - $G; then
      ok "$name: accelerators $run: dbkat's $(grep -c '^kat .* ok$' $G) known answers pass, its digest is gcc's"
    else bad "$name: accelerators $run: dbkat differs from gcc's"; diff <(grep -a -E '^(kat|sha256) ' $out.$run) $G | head -10; fi
  done
  c=$(grep -a -o 'dbkat: cross: .*' $out.txt)
  case "$c" in
  "dbkat: cross: 0 of "*) c=${c#dbkat: cross: 0 of }; ok "$name: dbkat -x: the C and the accelerators agree (${c% failed} checks)" ;;
  *) bad "$name: dbkat -x: ${c:-nothing}"; grep -a '^cross .* FAIL' $out.txt | head -6 ;;
  esac
  pub=$(grep -a '^ssh-ed25519 ' $out.txt | cut -d' ' -f1,2)
  fp=$(grep -a '^Fingerprint: ' $out.txt | cut -d' ' -f2)
  [ "$pub" = "$PUB" ] && ok "$name: dropbearkey -y gives RFC 8032's public key" ||
    { bad "$name: dropbearkey -y's public line: $pub"; grep -a -E 'dbkat: RFC|rror|xit' $out.txt | head -4; }
  [ "$fp" = "$FP" ] && ok "$name: its fingerprint, $fp" || bad "$name: fingerprint $fp, not $FP"
  if command -v ssh-keygen > /dev/null; then
    echo "$pub c4ix" > $out.pub
    sk=$(ssh-keygen -lf $out.pub 2>&1 | cut -d' ' -f2)
    [ "$sk" = "$fp" ] && ok "$name: ssh-keygen agrees" || bad "$name: ssh-keygen says $sk"
  else echo "  skip  ssh-keygen's fingerprint (no ssh-keygen)"; fi
  # dropbearkey -t's key: its public line as -t printed it and as -y reads it back
  n=$(grep -a -c '^ssh-ed25519 ' $out.gen)
  pub=$(grep -a '^ssh-ed25519 ' $out.gen | cut -d' ' -f1,2 | sort -u)
  fp=$(grep -a '^Fingerprint: ' $out.gen | cut -d' ' -f2 | sort -u)
  if [ "$n" = 2 ] && [ $(echo "$pub" | wc -l) = 1 ] && [ $(echo "$fp" | wc -l) = 1 ] && [ "$pub" != "$PUB" ]; then
    ok "$name: dropbearkey -t ed25519 made a key, and -y reads the same one back"
  else bad "$name: dropbearkey -t then -y: $n public lines"; grep -a -v '^c4ix@' $out.gen | head -8; fi
  if command -v ssh-keygen > /dev/null; then
    echo "$pub c4ix" > $out.gen.pub
    sk=$(ssh-keygen -lf $out.gen.pub 2>&1)
    [ "$(echo "$sk" | cut -d' ' -f2)" = "$fp" ] && echo "$sk" | grep -q '^256 .*(ED25519)$' &&
      ok "$name: ssh-keygen takes it as an Ed25519 key, $fp" || bad "$name: ssh-keygen says $sk (Dropbear $fp)"
  else echo "  skip  ssh-keygen on the key made (no ssh-keygen)"; fi
  # the cycle counter either side of -t: a word wide (wraps at 32 bits)
  c=$(sed -n 's/^cycles: userland reached at \(-\{0,1\}[0-9]*\) cycles$/\1/p' $out.all | tail -2 | tr '\n' ' ')
  if [ $(echo $c | wc -w) = 2 ]; then
    set -- $c
    n=$(( $2 - $1 )); [ $bits = 32 ] && n=$(( n & 0xFFFFFFFF ))
    echo "  info  $name: dropbearkey -t ed25519 took $(awk -v n=$n 'BEGIN { printf "%.2f", n / 200e6 }') s at 200 MHz ($n cycles)"
  fi
}

echo "  ---   C4IX on c4pc-host (32-bit)"
timeout -k 30 1800 ./c4pc-host -s --mmu -hz 200 -m 64 -d $W/disk32 $IMAGES/c4ix32.c4r < $W/in.txt > $W/host32.out 2> $W/host32.err
check c4pc-host $? $W/host32.out 32
echo "  ---   C4IX on c4pc-host64w (64-bit)"
timeout -k 30 1800 ./c4pc-host64w -s --mmu -hz 200 -m 64 -d $W/disk64 .c4pc/disk64/c4ix.c4r < $W/in.txt > $W/host64.out 2> $W/host64.err
check c4pc-host64w $? $W/host64.out 64
if [ -n "${DB_LIBJS:-}" ]; then
  echo "  ---   C4IX on libjs (32-bit)"
  timeout -k 30 3600 node libjs/cli.js -s --mmu -hz 200 -m 64 -d $W/disk32 $IMAGES/c4ix32.c4r < $W/in.txt > $W/libjs.out 2> $W/libjs.err
  check libjs $? $W/libjs.out 32
fi
[ $fail = 0 ] && echo "test-dropbear: OK" || { echo "test-dropbear: FAILED"; exit 1; }
