// tlsaccel.h -- BearSSL's interfaces over C4IX's accelerators (tlsaccel.c,
// docs/c4ix-tls.md H2), for libtls and its test (tlskat.c)
#ifndef C4IX_TLSACCEL_H
#define C4IX_TLSACCEL_H

#include "bearssl.h"

// Each does what BearSSL's own does, to the byte; where the machine has no
// accelerators, or its switch is off, BearSSL's own does it.
uint32_t tlsa_chacha20(const void *key, const void *iv, uint32_t cc, void *data, size_t len);
void tlsa_poly1305(const void *key, const void *iv, void *data, size_t len,
                   const void *aad, size_t aad_len, void *tag, br_chacha20_run ichacha, int encrypt);
void tlsa_ghash(void *y, const void *h, const void *data, size_t len);
extern const br_block_ctr_class tlsa_aes_ctr_vtable;    // its context a br_aes_big_ctr_keys
extern const br_ec_impl tlsa_ec;                        // X25519; the other curves BearSSL's
uint32_t tlsa_rsa_vrfy(const unsigned char *x, size_t xlen, const unsigned char *hash_oid, size_t hash_len,
                       const br_rsa_public_key *pk, unsigned char *hash_out);
uint32_t tlsa_ecdsa_vrfy(const br_ec_impl *impl, const void *hash, size_t hash_len,
                         const br_ec_public_key *pk, const void *sig, size_t sig_len);

// BearSSL's own for this word size (tls.c's comment on pick says why these),
// by the preprocessor: a program links only its own size's
#if __c4_word__ == 4
#define TLSA_C_EC (&br_ec_all_m15)
#define TLSA_C_POLY1305 br_poly1305_ctmul32_run
#define TLSA_C_GHASH br_ghash_ctmul32
#define TLSA_C_AES_CTR (&br_aes_ct_ctr_vtable)
#define TLSA_C_RSA_PUBLIC br_rsa_i15_public
#define TLSA_C_RSA_VRFY br_rsa_i15_pkcs1_vrfy
#define TLSA_C_ECDSA_VRFY br_ecdsa_i15_vrfy_asn1
#else
#define TLSA_C_EC (&br_ec_all_m31)
#define TLSA_C_POLY1305 br_poly1305_ctmul_run
#define TLSA_C_GHASH br_ghash_ctmul64
#define TLSA_C_AES_CTR (&br_aes_ct64_ctr_vtable)
#define TLSA_C_RSA_PUBLIC br_rsa_i31_public
#define TLSA_C_RSA_VRFY br_rsa_i31_pkcs1_vrfy
#define TLSA_C_ECDSA_VRFY br_ecdsa_i31_vrfy_asn1
#endif

#endif
