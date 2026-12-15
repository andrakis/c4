#!/bin/bash
# tools/ca-refresh.sh -- the roots C4IX's TLS trusts (docs/c4ix-tls.md):
# third_party/ca-certificates/ca-certificates.crt, from the build host's own
# Mozilla set (Debian and Ubuntu's ca-certificates package,
# /etc/ssl/certs/ca-certificates.crt), and VERSION, which says which.
# make ca-refresh runs it; the result is committed on its own, so the
# images never depend on the build host's apt state.
#
# VERSION's date line is libtls's date floor (TLS_DATE_FLOOR in
# src/c4ix/tls/tls.c): a machine whose clock reads earlier has no date.
# Change both together; test-tls checks they agree.
set -eu
SRC=${1:-/etc/ssl/certs/ca-certificates.crt}
D=third_party/ca-certificates
mkdir -p $D
ver=$(dpkg-query -W -f '${Version}' ca-certificates 2> /dev/null || echo unknown)
# the package's date: Debian's versions start with it (20261130...)
day=$(echo "$ver" | grep -o '^20[0-9]\{6\}' || true)
[ -n "$day" ] || { echo "ca-refresh: no date in the package version '$ver'"; exit 1; }
cp "$SRC" $D/ca-certificates.crt
n=$(grep -c 'BEGIN CERTIFICATE' $D/ca-certificates.crt)
floor=$(date -u -d "${day:0:4}-${day:4:2}-${day:6:2}" +%s)
{ echo "ca-certificates $ver"
  echo "date ${day:0:4}-${day:4:2}-${day:6:2} $floor"
  echo "roots $n"
  echo "sha256 $(sha256sum $D/ca-certificates.crt | cut -d' ' -f1)"; } > $D/VERSION
echo "ca-refresh: $n roots, ca-certificates $ver; floor $floor (TLS_DATE_FLOOR in src/c4ix/tls/tls.c)"
