#!/usr/bin/env python3
# ssh-hostkey.py OPENSSH-KEY DROPBEAR-KEY -- an ed25519 private key that
# ssh-keygen made (unencrypted, "openssh-key-v1"), in Dropbear's own format
# (what dropbearconvert writes, docs/c4ix-ssh.md S2): test-ssh's host key,
# made on the build host for the test only. No key ships in an image; a
# machine makes its own when sshd is turned on (S3).
#
# OpenSSH's file: base64 between its two lines of the
#   "openssh-key-v1\0", cipher "none", kdf "none", kdf options "",
#   1 key, its public blob, and the private section:
#     two equal check words, "ssh-ed25519", the public key (32 bytes),
#     the private key (64: the seed and the public key), a comment, padding.
# Dropbear's: string "ssh-ed25519", then uint32 64 and those 64 bytes
# (src/ed25519.c, buf_put_ed25519_priv_key).
import base64, struct, sys

def strings(b, n):
    out, p = [], 0
    for _ in range(n):
        (l,) = struct.unpack('>I', b[p:p + 4])
        out.append(b[p + 4:p + 4 + l])
        p += 4 + l
    return out, p

text = open(sys.argv[1]).read().split('\n')
body = ''.join(l for l in text if l and not l.startswith('-----'))
raw = base64.b64decode(body)
magic = b'openssh-key-v1\0'
if not raw.startswith(magic):
    sys.exit('ssh-hostkey: not an openssh-key-v1 file')
raw = raw[len(magic):]
(cipher, kdf, kdfopt), p = strings(raw, 3)
if cipher != b'none' or kdf != b'none':
    sys.exit('ssh-hostkey: the key is encrypted (make it with -N "")')
(nkeys,) = struct.unpack('>I', raw[p:p + 4])
if nkeys != 1:
    sys.exit('ssh-hostkey: one key only')
(pubblob, priv), _ = strings(raw[p + 4:], 2)
c1, c2 = struct.unpack('>II', priv[:8])
if c1 != c2:
    sys.exit('ssh-hostkey: the check words differ')
(ktype, pub, sk), _ = strings(priv[8:], 3)
if ktype != b'ssh-ed25519' or len(pub) != 32 or len(sk) != 64 or sk[32:] != pub:
    sys.exit('ssh-hostkey: not an ed25519 key')
out = struct.pack('>I', 11) + b'ssh-ed25519' + struct.pack('>I', 64) + sk
open(sys.argv[2], 'wb').write(out)
