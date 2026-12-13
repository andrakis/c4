#!/bin/sh
# tools/sftp-vendor.sh -- OpenSSH portable 10.6p2's sftp-server, vendored
# into third_party/openssh (docs/c4ix-ssh.md, S7)
#
#   tools/sftp-vendor.sh TARBALL
#
# TARBALL is openssh-10.6p2.tar.gz from cdn.openbsd.org, which must match
# its SHA-256 (published in the release notes; its signature, by Damien
# Miller's key 7168 B983 815A 5EEF 59A4 ADFD 2A3F 414E 7360 60BA, was
# checked when it was downloaded). What is taken from it is
# third_party/openssh/FILES: the units a host build of sftp-server alone
# linked (configure --without-openssl --without-zlib, `make sftp-server`
# with a link map: its own four, and the members of libssh.a and
# libopenbsd-compat.a it pulled in), the headers gcc -MM finds for each,
# and LICENCE:
#   unit F     a unit of sftp-server
#   src F      a header
#   doc F      a file kept as it is (the licence)
# and "own F", a unit of this tree's own (c4ix/), which it leaves alone.
#
# The files that are this tree's own are kept: FILES, config.h, README.c4,
# c4ix/. Then third_party/openssh/patches/NNNN-*.patch are applied in
# order, each listed in docs/c4ix-ssh.md.
set -e
export LC_ALL=C
SHA=9ae44872090cf2f06b3cf9ff147e7f16f309671340763ed2f99248398ae29d5b
V=openssh-10.6p2
T=$1
R=$(cd "$(dirname "$0")/.." && pwd)
D=$R/third_party/openssh
if [ ! -f "$T" ]; then echo "usage: tools/sftp-vendor.sh $V.tar.gz"; exit 1; fi
if ! echo "$SHA  $T" | sha256sum -c --quiet - > /dev/null 2>&1; then echo "sftp-vendor: $T is not $V's tarball"; exit 1; fi
[ -f "$D/FILES" ] || { echo "sftp-vendor: no $D/FILES"; exit 1; }
W=$(mktemp -d "${TMPDIR:-$HOME}/sftp-vendor.XXXXXX")
trap 'rm -rf "$W"' EXIT
tar -xzf "$T" -C "$W"
S=$W/$V
# a new tree beside the old one: the old one is replaced only when the new
# one is whole
N=$W/new
mkdir -p "$N"
for f in $(sed -n 's/^\(unit\|src\|doc\) //p' "$D/FILES"); do
    [ -f "$S/$f" ] || { echo "sftp-vendor: $V has no $f"; exit 1; }
    mkdir -p "$N/$(dirname $f)"
    cp "$S/$f" "$N/$f"
done
for f in FILES config.h README.c4 c4ix patches; do
    [ -e "$D/$f" ] && cp -a "$D/$f" "$N/"
done
for p in "$N"/patches/[0-9]*.patch; do
    [ -f "$p" ] || continue
    (cd "$N" && patch -s -p1 < "$p") || { echo "sftp-vendor: $(basename $p) did not apply"; exit 1; }
done
rm -rf "$D"
mv "$N" "$D"
echo "sftp-vendor: $(grep -c '^unit ' "$D/FILES") units, $(grep -c '^src ' "$D/FILES") headers, $(du -sk "$D" | cut -f1) KB"
