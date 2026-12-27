#!/bin/bash
# src/c4pc/tests/tls-test-ca.sh DIR -- a throwaway CA and server certificates for
# C4IX's TLS tests (docs/c4ix-tls.md), made with the build host's openssl.
# Everything is made fresh in DIR on each run and never kept in the tree:
# the keys are test keys, but keys all the same.
#
# The names are under .test (RFC 2606); the guest finds them in its
# /etc/hosts. In DIR:
#   ca-rsa.pem          root, RSA-2048 (trusted)
#   ca-ec.pem           root, P-384 (trusted)
#   ica-ec.pem          intermediate, P-384, under ca-ec
#   trust.pem           ca-rsa.pem + ca-ec.pem: what the guest trusts
#   NAME.crt NAME.key   a server's chain (leaf first) and key, for:
#     rsa        tls.test, RSA-2048 under ca-rsa
#     ec         tls.test, P-256 under ica-ec (the chain carries ica-ec)
#     wild       *.wild.test, RSA under ca-rsa
#     expired    tls.test, RSA under ca-rsa, ended 2020-01-31
#     future     tls.test, RSA under ca-rsa, starts 2099-01-01
#     wronghost  other.test, RSA under ca-rsa
#     untrusted  tls.test, RSA under a root the guest doesn't trust
#     selfsigned tls.test, its own issuer
#     badsig     ec's chain, one byte of the server certificate's
#                signature changed (under an intermediate: a certificate
#                straight under a root BearSSL only calls untrusted)
set -eu
D=$1
mkdir -p "$D"
cd "$D"
rm -f ./*.pem ./*.crt ./*.key ./*.csr ./*.srl ./*.ext
O=openssl
S=/CN
rsakey() { $O genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$1" 2> /dev/null; }
eckey() { $O genpkey -algorithm EC -pkeyopt ec_paramgen_curve:$2 -out "$1" 2> /dev/null; }
root() {    # root NAME KEY
    $O req -x509 -new -key "$2" -subj "$S=C4IX test $1" -days 3650 -sha256 \
        -addext basicConstraints=critical,CA:TRUE -addext keyUsage=critical,keyCertSign,cRLSign \
        -out "$1.pem" 2> /dev/null
}
# leaf NAME KEY ISSUER ISSUERKEY SAN [CA] [x509 dates...]: NAME.pem signed by ISSUER
sign() {
    local name=$1 key=$2 iss=$3 isskey=$4 san=$5 ca=$6
    shift 6
    $O req -new -key "$key" -subj "$S=$name" -out "$name.csr" 2> /dev/null
    if [ "$ca" = ca ]; then
        printf "basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n" > "$name.ext"
    else
        printf "basicConstraints=CA:FALSE\nkeyUsage=critical,digitalSignature,keyEncipherment\nextendedKeyUsage=serverAuth\nsubjectAltName=%s\n" "$san" > "$name.ext"
    fi
    $O x509 -req -in "$name.csr" -CA "$iss" -CAkey "$isskey" -CAcreateserial -sha256 \
        -extfile "$name.ext" "$@" -out "$name.pem" 2> /dev/null
    rm -f "$name.csr" "$name.ext"
}
rsakey ca-rsa.key; root ca-rsa ca-rsa.key
eckey ca-ec.key secp384r1; root ca-ec ca-ec.key
eckey ica-ec.key secp384r1; sign ica-ec ica-ec.key ca-ec.pem ca-ec.key - ca -days 3650
rsakey other-root.key; root other-root other-root.key
cat ca-rsa.pem ca-ec.pem > trust.pem

rsakey rsa.key; sign rsa rsa.key ca-rsa.pem ca-rsa.key DNS:tls.test - -days 825
cp rsa.pem rsa.crt
eckey ec.key prime256v1; sign ec ec.key ica-ec.pem ica-ec.key DNS:tls.test - -days 825
cat ec.pem ica-ec.pem > ec.crt
rsakey wild.key; sign wild wild.key ca-rsa.pem ca-rsa.key 'DNS:*.wild.test' - -days 825
cp wild.pem wild.crt
rsakey expired.key; sign expired expired.key ca-rsa.pem ca-rsa.key DNS:tls.test - \
    -not_before 20190101000000Z -not_after 20200131000000Z
cp expired.pem expired.crt
rsakey future.key; sign future future.key ca-rsa.pem ca-rsa.key DNS:tls.test - \
    -not_before 20990101000000Z -not_after 20991231000000Z
cp future.pem future.crt
rsakey wronghost.key; sign wronghost wronghost.key ca-rsa.pem ca-rsa.key DNS:other.test - -days 825
cp wronghost.pem wronghost.crt
rsakey untrusted.key; sign untrusted untrusted.key other-root.pem other-root.key DNS:tls.test - -days 825
cp untrusted.pem untrusted.crt
rsakey selfsigned.key
$O req -x509 -new -key selfsigned.key -subj "$S=tls.test" -days 825 -sha256 \
    -addext subjectAltName=DNS:tls.test -out selfsigned.crt 2> /dev/null
# badsig: ec's certificate, the last byte of its signature (the DER's last
# byte) changed; the server still holds the matching key
cp ec.key badsig.key
$O x509 -in ec.pem -outform DER -out badsig.der
python3 -c 'import sys; b=bytearray(open(sys.argv[1],"rb").read()); b[-1]^=1; open(sys.argv[1],"wb").write(b)' badsig.der
$O x509 -inform DER -in badsig.der -out badsig.crt 2> /dev/null || {
    # openssl may refuse to re-encode it; write the PEM by hand
    { echo "-----BEGIN CERTIFICATE-----"; base64 -w 64 badsig.der; echo "-----END CERTIFICATE-----"; } > badsig.crt; }
cat ica-ec.pem >> badsig.crt
rm -f badsig.der ./*.srl
echo "tls-test-ca: $(ls ./*.crt | wc -l) server chains in $D"
