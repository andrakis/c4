// tlsaccel.c -- BearSSL's interfaces over C4IX's accelerators
// (src/c4ix/include/c4ix_accel.h, docs/c4ix-tls.md H2). BearSSL takes each
// primitive through a function pointer or a vtable, so an accelerated one
// is one more of those; SHA-2's blocks, which it does not, are patch 0005's.
//
// cx_find() is asked at each call, never kept: the machine's switch for an
// operating system's accelerators may turn between two records. What an
// accelerator does not do (a last part block, a curve or size it has not)
// BearSSL's C does, and all of it where there are none.
#include <string.h>
#include "inner.h"
#include "c4ix_accel.h"
#include "tlsaccel.h"

// ---- ChaCha20 (RFC 8439): the whole blocks; the C finishes

uint32_t tlsa_chacha20(const void *key, const void *iv, uint32_t cc, void *data, size_t len) {
    unsigned char *p = data;
    uint32_t st[16];
    int b = cx_find(), i, n;

    if (b && len >= 64) {
        st[0] = 0x61707865; st[1] = 0x3320646e; st[2] = 0x79622d32; st[3] = 0x6b206574;
        for (i = 0; i < 8; i++) st[4 + i] = br_dec32le((const unsigned char *)key + 4 * i);
        st[12] = cc;
        for (i = 0; i < 3; i++) st[13 + i] = br_dec32le((const unsigned char *)iv + 4 * i);
        n = cx_chacha20(b, (long)st, (long)p, (long)p, (long)len, 0);
        memset(st, 0, sizeof st);
        cc += (uint32_t)n;
        p += (size_t)n * 64;
        len -= (size_t)n * 64;
    }
    return len ? br_chacha20_ct_run(key, iv, cc, p, len) : cc;
}

// ---- Poly1305, as TLS uses it (RFC 8439 2.8): the key from ChaCha20's
// block 0, the additional data and the text each filled out with zeros to
// 16 bytes, then their lengths

// LEN bytes into H by R, the last block filled out with zeros
static void poly_blocks(int b, uint32_t *h, uint32_t *r, const unsigned char *p, size_t len) {
    unsigned char last[16];
    size_t whole = len & ~(size_t)15;
    if (whole) cx_poly1305(b, (long)h, (long)r, (long)p, (long)whole, 0);
    if (len > whole) {
        memset(last, 0, sizeof last);
        memcpy(last, p + whole, len - whole);
        cx_poly1305(b, (long)h, (long)r, (long)last, 16, 0);
    }
}

void tlsa_poly1305(const void *key, const void *iv, void *data, size_t len,
                   const void *aad, size_t aad_len, void *tag, br_chacha20_run ichacha, int encrypt) {
    unsigned char pk[32], foot[16];
    uint32_t r[5], h[5], g[5], c, mask;
    int b = cx_find(), i;

    if (!b) {
        TLSA_C_POLY1305(key, iv, data, len, aad, aad_len, tag, ichacha, encrypt);
        return;
    }
    memset(pk, 0, sizeof pk);
    ichacha(key, iv, 0, pk, sizeof pk);
    if (encrypt) ichacha(key, iv, 1, data, len);

    r[0] = br_dec32le(pk) & 0x3ffffff;
    r[1] = (br_dec32le(pk + 3) >> 2) & 0x3ffff03;
    r[2] = (br_dec32le(pk + 6) >> 4) & 0x3ffc0ff;
    r[3] = (br_dec32le(pk + 9) >> 6) & 0x3f03fff;
    r[4] = (br_dec32le(pk + 12) >> 8) & 0x00fffff;
    memset(h, 0, sizeof h);
    br_enc64le(foot, (uint64_t)aad_len);
    br_enc64le(foot + 8, (uint64_t)len);
    poly_blocks(b, h, r, aad, aad_len);
    poly_blocks(b, h, r, data, len);
    poly_blocks(b, h, r, foot, sizeof foot);

    // the limbs carried out, and 2^130 - 5 taken off where it goes
    c = h[1] >> 26; h[1] &= 0x3ffffff;
    h[2] += c; c = h[2] >> 26; h[2] &= 0x3ffffff;
    h[3] += c; c = h[3] >> 26; h[3] &= 0x3ffffff;
    h[4] += c; c = h[4] >> 26; h[4] &= 0x3ffffff;
    h[0] += c * 5; c = h[0] >> 26; h[0] &= 0x3ffffff;
    h[1] += c;
    c = 5;
    for (i = 0; i < 4; i++) { g[i] = h[i] + c; c = g[i] >> 26; g[i] &= 0x3ffffff; }
    g[4] = h[4] + c - (1 << 26);
    mask = (g[4] >> 31) - 1;            // all ones where h was 2^130 - 5 or more
    for (i = 0; i < 5; i++) h[i] = (h[i] & ~mask) | (g[i] & mask);

    // as 32-bit words, and the key's second half added, mod 2^128
    g[0] = h[0] | h[1] << 26;
    g[1] = h[1] >> 6 | h[2] << 20;
    g[2] = h[2] >> 12 | h[3] << 14;
    g[3] = h[3] >> 18 | h[4] << 8;
    for (i = 0, c = 0; i < 4; i++) {
        uint32_t k = br_dec32le(pk + 16 + 4 * i), s = g[i] + k, t = s + c;
        c = LT(s, k) | LT(t, c);
        br_enc32le((unsigned char *)tag + 4 * i, t);
    }
    memset(pk, 0, sizeof pk); memset(r, 0, sizeof r); memset(h, 0, sizeof h); memset(g, 0, sizeof g);
    if (!encrypt) ichacha(key, iv, 1, data, len);
}

// ---- GCM: GHASH, and AES in CTR mode

void tlsa_ghash(void *y, const void *h, const void *data, size_t len) {
    int b = cx_find();
    if (b) cx_ghash(b, (long)y, (long)h, (long)data, (long)len);
    else TLSA_C_GHASH(y, h, data, len);
}

// four bytes through the S-box, computed (BearSSL's bitslice), not looked up
static uint32_t sub_word(uint32_t x) {
    uint32_t q[8];
    int i;
    for (i = 0; i < 8; i++) q[i] = x;
    br_aes_ct_ortho(q);
    br_aes_ct_bitslice_Sbox(q);
    br_aes_ct_ortho(q);
    return q[0];
}

// the round keys are FIPS-197's w[], which start with the key itself: the C
// makes its own from that, should the switch go off under a connection
static void aes_ctr_init(br_aes_big_ctr_keys *k, const void *key, size_t len) {
    static const unsigned char rcon[] = { 1, 2, 4, 8, 16, 32, 64, 128, 27, 54 };
    int nk = (int)(len >> 2), i;
    uint32_t t;
    k->vtable = &tlsa_aes_ctr_vtable;
    k->num_rounds = nk + 6;
    for (i = 0; i < nk; i++) k->skey[i] = br_dec32be((const unsigned char *)key + 4 * i);
    for (; i < 4 * (nk + 7); i++) {
        t = k->skey[i - 1];
        if (i % nk == 0) t = sub_word(t << 8 | t >> 24) ^ (uint32_t)rcon[i / nk - 1] << 24;
        else if (nk > 6 && i % nk == 4) t = sub_word(t);
        k->skey[i] = k->skey[i - nk] ^ t;
    }
}

static uint32_t aes_ctr_run(const br_aes_big_ctr_keys *k, const void *iv, uint32_t cc, void *data, size_t len) {
    unsigned char ctr[16], last[16], key[32], *p = data;
    int b = cx_find(), n = (int)(len >> 4), nk = (int)k->num_rounds - 6, i;
    br_aes_gen_ctr_keys c;

    // the accelerator's counter is 128 bits, GCM's 32: not up to its end
    if (b && (uint32_t)~cc > (uint32_t)n + 1) {
        memcpy(ctr, iv, 12);
        br_enc32be(ctr + 12, cc);
        if (n) cx_aes_ctr(b, (long)k->skey, (int)k->num_rounds, (long)ctr, (long)p, (long)p, n, 0);
        cc += (uint32_t)n;
        p += 16 * (size_t)n;
        len &= 15;
        if (len) {
            memset(last, 0, sizeof last);
            memcpy(last, p, len);
            cx_aes_ctr(b, (long)k->skey, (int)k->num_rounds, (long)ctr, (long)last, (long)last, 1, 0);
            memcpy(p, last, len);
            memset(last, 0, sizeof last);
            cc++;
        }
        return cc;
    }
    for (i = 0; i < nk; i++) br_enc32be(key + 4 * i, k->skey[i]);
    TLSA_C_AES_CTR->init(&c.vtable, key, 4 * (size_t)nk);
    cc = TLSA_C_AES_CTR->run(&c.vtable, iv, cc, data, len);
    memset(key, 0, sizeof key);
    memset(&c, 0, sizeof c);
    return cc;
}

const br_block_ctr_class tlsa_aes_ctr_vtable = {
    sizeof(br_aes_big_ctr_keys), 16, 4,
    (void (*)(const br_block_ctr_class **, const void *, size_t))&aes_ctr_init,
    (uint32_t (*)(const br_block_ctr_class *const *, const void *, uint32_t, void *, size_t))&aes_ctr_run
};

// ---- the curves: X25519 accelerated; key exchange on P-256 and P-384,
// rare and secret, stays BearSSL's

static const unsigned char *ec_generator(int curve, size_t *len) { return TLSA_C_EC->generator(curve, len); }
static const unsigned char *ec_order(int curve, size_t *len) { return TLSA_C_EC->order(curve, len); }
static size_t ec_xoff(int curve, size_t *len) { return TLSA_C_EC->xoff(curve, len); }

static uint32_t ec_mul(unsigned char *G, size_t Glen, const unsigned char *x, size_t xlen, int curve) {
    unsigned char k[32];
    size_t i;
    int b;
    if (curve == BR_EC_curve25519 && Glen == 32 && xlen <= 32 && (b = cx_find())) {
        memset(k, 0, sizeof k);
        for (i = 0; i < xlen; i++) k[i] = x[xlen - 1 - i];      // BearSSL's scalar: the high byte first
        cx_x25519(b, (long)G, (long)k, (long)G);
        memset(k, 0, sizeof k);
        return 1;
    }
    return TLSA_C_EC->mul(G, Glen, x, xlen, curve);
}

static size_t ec_mulgen(unsigned char *R, const unsigned char *x, size_t xlen, int curve) {
    if (curve == BR_EC_curve25519) {
        memset(R, 0, 32);
        R[0] = 9;
        ec_mul(R, 32, x, xlen, curve);
        return 32;
    }
    return TLSA_C_EC->mulgen(R, x, xlen, curve);
}

static uint32_t ec_muladd(unsigned char *A, const unsigned char *B, size_t len, const unsigned char *x, size_t xlen,
                          const unsigned char *y, size_t ylen, int curve) {
    return TLSA_C_EC->muladd(A, B, len, x, xlen, y, ylen, curve);
}

const br_ec_impl tlsa_ec = {
    (uint32_t)0x23800000,               // P-256, P-384, P-521 and X25519, as br_ec_all_*
    &ec_generator, &ec_order, &ec_xoff, &ec_mul, &ec_mulgen, &ec_muladd
};

// ---- the checks of signatures: all public

uint32_t tlsa_rsa_vrfy(const unsigned char *x, size_t xlen, const unsigned char *hash_oid, size_t hash_len,
                       const br_rsa_public_key *pk, unsigned char *hash_out) {
    unsigned char sig[BR_MAX_RSA_SIZE >> 3];
    int b = cx_find(), r;
    if (b && xlen <= sizeof sig) {
        memcpy(sig, x, xlen);
        r = cx_rsa_pub(b, (long)sig, (long)xlen, (long)pk->n, (long)pk->nlen, (long)pk->e, (long)pk->elen);
        if (r == 0) return 0;
        if (r == 1) return br_rsa_pkcs1_sig_unpad(sig, xlen, hash_oid, hash_len, hash_out);
    }
    return TLSA_C_RSA_VRFY(x, xlen, hash_oid, hash_len, pk, hash_out);
}

uint32_t tlsa_ecdsa_vrfy(const br_ec_impl *impl, const void *hash, size_t hash_len,
                         const br_ec_public_key *pk, const void *sig, size_t sig_len) {
    unsigned char raw[2 * 128];         // twice as long as it may be: a bad one can grow
    int b = cx_find(), r;
    size_t n;
    if (b && sig_len <= sizeof raw / 2 &&
        pk->qlen == (pk->curve == BR_EC_secp256r1 ? 65 : pk->curve == BR_EC_secp384r1 ? 97 : 0)) {
        memcpy(raw, sig, sig_len);
        n = br_ecdsa_asn1_to_raw(raw, sig_len);
        if (n == 0) return 0;
        r = cx_ecdsa_vrfy(b, pk->curve, (long)hash, (long)hash_len, (long)pk->q, (long)raw, (long)n);
        if (r >= 0) return (uint32_t)r;
    }
    return TLSA_C_ECDSA_VRFY(impl, hash, hash_len, pk, sig, sig_len);
}
