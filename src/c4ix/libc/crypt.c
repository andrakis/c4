// libc: crypt and crypt_r, encrypt and setkey -- musl 1.2.5's (musl/crypt*.c,
// musl/encrypt.c; MIT, crypt_blowfish.c Solar Designer's public domain, the
// DES code's BSD terms: musl/COPYRIGHT), as they are. One unit: each file's
// own statics renamed apart (ror too: c4lc takes a second definition of
// a static without a word, and SHA-256 rotated with SHA-512's), and its
// macros undefined after it. crypt_r
// picks the method by the salt: $1$ MD5, $2?$ bcrypt, $5$ SHA-256, $6$
// SHA-512, else DES (two characters of salt)
#define __C4IX_UNSIGNED_SIZE_T 1    // size_t as musl has it (libc.h)
#define hidden
#define weak_alias(old, new)
#include <crypt.h>
#include "../include/c4ix_accel.h"

/* SHA-256's and SHA-512's compressions are the machine's where it has them
   (docs/c4ix-ssh.md, S5): a $5$ password's 5,000 rounds took 2 s of a 32-bit
   machine at 200 MHz. musl/patches/0002-c4ix-sha-accel.patch calls these */
static int cx_sha_block(int sha512, void *h, const unsigned char *buf)
{
    int b = cx_find();
    if (!b) return 0;
    if (sha512) cx_sha512(b, h, buf, 1);
    else cx_sha256(b, h, buf, 1);
    return 1;
}
#define C4IX_SHA256_BLOCK(h, buf) cx_sha_block(0, (h), (buf))
#define C4IX_SHA512_BLOCK(h, buf) cx_sha_block(1, (h), (buf))

#include "musl/crypt.c"
#include "musl/crypt_r.c"
char *crypt_r(const char *key, const char *salt, struct crypt_data *data) { return __crypt_r(key, salt, data); }

#define processblock md5_processblock
#define pad md5_pad
#define b64 md5_b64
#define to64 md5_to64
#include "musl/crypt_md5.c"
#undef processblock
#undef pad
#undef b64
#undef to64
#undef KEY_MAX
#undef SALT_MAX
#undef F
#undef G
#undef H
#undef I
#undef FF
#undef GG
#undef HH
#undef II

#define processblock sha256_processblock
#define ror sha256_ror
#define pad sha256_pad
#define b64 sha256_b64
#define to64 sha256_to64
#define K sha256_K
#define hashmd sha256_hashmd
#include "musl/crypt_sha256.c"
#undef processblock
#undef ror
#undef pad
#undef b64
#undef to64
#undef K
#undef hashmd
#undef KEY_MAX
#undef SALT_MAX
#undef ROUNDS_DEFAULT
#undef ROUNDS_MIN
#undef ROUNDS_MAX
#undef Ch
#undef Maj
#undef S0
#undef S1
#undef R0
#undef R1

#define processblock sha512_processblock
#define ror sha512_ror
#define pad sha512_pad
#define b64 sha512_b64
#define to64 sha512_to64
#define K sha512_K
#define hashmd sha512_hashmd
#include "musl/crypt_sha512.c"
#undef processblock
#undef ror
#undef pad
#undef b64
#undef to64
#undef K
#undef hashmd
#undef KEY_MAX
#undef SALT_MAX
#undef ROUNDS_DEFAULT
#undef ROUNDS_MIN
#undef ROUNDS_MAX
#undef Ch
#undef Maj
#undef S0
#undef S1
#undef R0
#undef R1

#include "musl/crypt_blowfish.c"
#include "musl/crypt_des.c"
#include "musl/encrypt.c"
