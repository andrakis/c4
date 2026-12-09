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
#     line (gcc's build of the same program on the build host);
#   - dropbearkey -y on RFC 8032 test 1's key, which dbkat -k writes in
#     Dropbear's format: the public line must be the RFC's key, and the
#     SHA-256 fingerprint the one ssh-keygen gives for that line.
# Not here: dropbearkey -t, which stops the whole machine partway through
# making the key (docs/c4ix-ssh.md, S0's blocker).
#   DB_LIBJS=1   the 32-bit session on libjs too (slower)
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
echo "  ---   the builds"
tools/db-build.sh 32 $IMAGES/build/lib/libc.c4s $W/out32 $W/obj32 && ok "32 bits: $(ls $W/out32 | tr '\n' ' ')" || bad "the 32-bit build"
tools/db-build.sh 64 .c4pc/d64/lib/libc.c4s $W/out64 $W/obj64 && ok "64 bits: $(ls $W/out64 | tr '\n' ' ')" || bad "the 64-bit build"

# a drive: the tree's disk, linked (the guest only reads it), with S0's
# programs laid over it as copies
mkdrive () {
  rm -rf $2 && mkdir -p $2
  cp -as "$(realpath $1)/." $2/
  for f in $3/*.c4r; do rm -f $2/$(basename $f); cp $f $2/; done
}
mkdrive $IMAGES/disk $W/disk32 $W/out32
mkdrive .c4pc/disk64 $W/disk64 $W/out64
printf 'c4ix-dbkat.c4r\nc4ix-dbkat.c4r -k /tmp/rfc8032-1.key\nc4ix-dropbearmulti.c4r dropbearkey -y -f /tmp/rfc8032-1.key\nexit\n' > $W/in.txt

# check NAME STATUS OUT: what the session printed
check () {
  local name=$1 st=$2 out=$3 pub fp sk
  [ $st = 0 ] && ok "$name: the session ends with status 0" || bad "$name: status $st"
  tr -d '\r' < $out > $out.txt
  if grep -a -E '^(kat|sha256) ' $out.txt | cmp -s - $G; then
    ok "$name: dbkat's $(grep -c '^kat .* ok$' $G) known answers pass, its digest is gcc's"
  else bad "$name: dbkat differs from gcc's"; diff <(grep -a -E '^(kat|sha256) ' $out.txt) $G | head -10; fi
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
}

echo "  ---   C4IX on c4pc-host (32-bit)"
timeout -k 30 1800 ./c4pc-host -s --mmu -hz 200 -m 64 -d $W/disk32 $IMAGES/c4ix32.c4r < $W/in.txt > $W/host32.out 2> $W/host32.err
check c4pc-host $? $W/host32.out
echo "  ---   C4IX on c4pc-host64w (64-bit)"
timeout -k 30 1800 ./c4pc-host64w -s --mmu -hz 200 -m 64 -d $W/disk64 .c4pc/disk64/c4ix.c4r < $W/in.txt > $W/host64.out 2> $W/host64.err
check c4pc-host64w $? $W/host64.out
if [ -n "${DB_LIBJS:-}" ]; then
  echo "  ---   C4IX on libjs (32-bit)"
  timeout -k 30 3600 node libjs/cli.js -s --mmu -hz 200 -m 64 -d $W/disk32 $IMAGES/c4ix32.c4r < $W/in.txt > $W/libjs.out 2> $W/libjs.err
  check libjs $? $W/libjs.out
fi
[ $fail = 0 ] && echo "test-dropbear: OK" || { echo "test-dropbear: FAILED"; exit 1; }
