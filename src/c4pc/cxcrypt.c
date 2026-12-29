/* cxcrypt.c -- C4IX's crypto accelerators, natively: the CX_* operations
 * 2 to 11 of src/c4ix/include/c4ix_accel.h, which src/c4ix/accel.mjs has
 * on the page. accel.c lists them in its table for the "c4ix" module.
 *
 * Each is a primitive, not a protocol: a SHA-256 or SHA-512 compression,
 * ChaCha20's blocks, Poly1305's blocks, an AES block, GHASH, X25519, and
 * Ed25519's point work. Dropbear calls them through its patches
 * (third_party/dropbear, 0005-c4ix-accel), the libc's crypt for $5$ and $6$
 * passwords, and libtls (docs/c4ix-tls.md, H2). The program keeps its own C
 * for every machine without them, and the bytes are the same either way
 * (dbkat, make test-dropbear; tlskat, make test-tls).
 *
 * Constant time, as the page's must be: nothing branches on a secret or
 * looks a table up with one. The field arithmetic is TweetNaCl's, as
 * Dropbear's curve25519.c has it (public domain): 16 limbs of 16 bits in
 * 64-bit integers, swaps by mask, a fixed ladder. AES's S-box is computed
 * (the inverse in GF(2^8) as x^254, four bytes at a time), never looked up.
 *
 * Every operation probes all it reads and writes before it writes, so a
 * fault under the MMU comes before anything is changed and the instruction
 * runs again as if it had not begun (accel.h). Values of 32 bits are words
 * of the program (4 bytes, or 8 on the 64-bit machine, as c4lc stores an
 * unsigned int), but 4 bytes for an LP64 program (the "c4ix-lp64" module);
 * values of 64 bits are 8 bytes, low first, at both sizes. */
#include "accel.h"


#define AT(a, k) ((word)((uword)(a) + (uword)(k)))
/* a 32-bit value's bytes, wb: a word, but 4 for an LP64 program (the
 * "c4ix-lp64" module, accel.c; plan-lp64 L6), whose unsigned int is 4 */
extern int acc_w4[32];
#define W32(m) (acc_w4[(m)->acc_k & 31] ? 4 : WB)
static u32 rd32w(rw_t *r, word a, int k, int wb) {
  if (wb != WB) {
    word p = AT(a, (word)k * 4);
    return (u32)(rd8(r, p) & 255) | (u32)(rd8(r, AT(p, 1)) & 255) << 8 | (u32)(rd8(r, AT(p, 2)) & 255) << 16 | (u32)(rd8(r, AT(p, 3)) & 255) << 24;
  }
  return (u32)(uword)rdw(r, AT(a, (word)k * WB));
}
static void wr32w(rw_t *w, word a, int k, u32 v, int wb) {
  if (wb != WB) { word p = AT(a, (word)k * 4); for (int i = 0; i < 4; i++) wr8(w, AT(p, i), (i32)(v >> (8 * i) & 255)); return; }
  wrw(w, AT(a, (word)k * WB), (word)(uword)v);
}
static void rdbytes(rw_t *r, word a, u8 *d, int n) { for (int i = 0; i < n; i++) d[i] = (u8)rd8(r, AT(a, i)); }
static void wrbytes(rw_t *w, word a, const u8 *s, int n) { for (int i = 0; i < n; i++) wr8(w, AT(a, i), s[i]); }
static u64 rd64le(rw_t *r, word a) { u64 v = 0; for (int i = 7; i >= 0; i--) v = v << 8 | (u64)rd8(r, AT(a, i)); return v; }
static void wr64le(rw_t *w, word a, u64 v) { for (int i = 0; i < 8; i++) { wr8(w, AT(a, i), (i32)(v & 255)); v >>= 8; } }
static void wipe(void *p, int n) { volatile u8 *b = p; while (n--) *b++ = 0; }
/* a count of blocks that fits what a program can address */
static word blocks(word n, int size) { return n <= 0 ? 0 : n > 0x7fffffff / size ? 0x7fffffff / size : n; }

/* ---- CX_SHA256 (state, buf, n): n 64-byte blocks into state (8 words) ---- */
static const u32 K256[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha256_block(u32 *H, const u8 *p) {
  u32 W[64], a, b, c, d, e, f, g, h;
  for (int i = 0; i < 16; i++) W[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    u32 s0 = ROR(W[i - 15], 7) ^ ROR(W[i - 15], 18) ^ (W[i - 15] >> 3);
    u32 s1 = ROR(W[i - 2], 17) ^ ROR(W[i - 2], 19) ^ (W[i - 2] >> 10);
    W[i] = W[i - 16] + s0 + W[i - 7] + s1;
  }
  a = H[0]; b = H[1]; c = H[2]; d = H[3]; e = H[4]; f = H[5]; g = H[6]; h = H[7];
  for (int i = 0; i < 64; i++) {
    u32 t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + (g ^ (e & (f ^ g))) + K256[i] + W[i];
    u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) | (c & (a | b)));
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  H[0] += a; H[1] += b; H[2] += c; H[3] += d; H[4] += e; H[5] += f; H[6] += g; H[7] += h;
  wipe(W, sizeof W);
}
word cx_sha256(machine *m) {
  word a[3]; acc_args(m, 3, a);
  int wb = W32(m);
  word st = a[0], buf = a[1], n = blocks(a[2], 64);
  if (n <= 0) return 0;
  acc_probe(m, buf, n * 64, 0);
  acc_probe(m, st, 8 * wb, 1);
  RW(rs); RW(rb); RW(ws);
  u32 H[8]; u8 blk[64];
  for (int k = 0; k < 8; k++) H[k] = rd32w(&rs, st, k, wb);
  for (word i = 0; i < n; i++) { rdbytes(&rb, AT(buf, i * 64), blk, 64); sha256_block(H, blk); }
  for (int k = 0; k < 8; k++) wr32w(&ws, st, k, H[k], wb);
  wipe(H, sizeof H); wipe(blk, sizeof blk);
  return 0;
}

/* ---- CX_SHA512 (state, buf, n): n 128-byte blocks into state (8 values
 * of 64 bits, 8 bytes each, low first) ---- */
static const u64 K512[80] = {
  0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
  0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
  0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
  0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
  0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
  0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
  0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
  0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
  0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
  0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
  0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
  0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
  0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
  0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
  0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
  0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
  0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
  0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
  0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
  0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL};
#define ROR64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))
static void sha512_block(u64 *H, const u8 *p) {
  u64 W[80], a, b, c, d, e, f, g, h;
  for (int i = 0; i < 16; i++) { u64 v = 0; for (int j = 0; j < 8; j++) v = v << 8 | p[8 * i + j]; W[i] = v; }
  for (int i = 16; i < 80; i++) {
    u64 s0 = ROR64(W[i - 15], 1) ^ ROR64(W[i - 15], 8) ^ (W[i - 15] >> 7);
    u64 s1 = ROR64(W[i - 2], 19) ^ ROR64(W[i - 2], 61) ^ (W[i - 2] >> 6);
    W[i] = W[i - 16] + s0 + W[i - 7] + s1;
  }
  a = H[0]; b = H[1]; c = H[2]; d = H[3]; e = H[4]; f = H[5]; g = H[6]; h = H[7];
  for (int i = 0; i < 80; i++) {
    u64 t1 = h + (ROR64(e, 14) ^ ROR64(e, 18) ^ ROR64(e, 41)) + (g ^ (e & (f ^ g))) + K512[i] + W[i];
    u64 t2 = (ROR64(a, 28) ^ ROR64(a, 34) ^ ROR64(a, 39)) + ((a & b) | (c & (a | b)));
    h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
  }
  H[0] += a; H[1] += b; H[2] += c; H[3] += d; H[4] += e; H[5] += f; H[6] += g; H[7] += h;
  wipe(W, sizeof W);
}
word cx_sha512(machine *m) {
  word a[3]; acc_args(m, 3, a);
  word st = a[0], buf = a[1], n = blocks(a[2], 128);
  if (n <= 0) return 0;
  acc_probe(m, buf, n * 128, 0);
  acc_probe(m, st, 64, 1);
  RW(rs); RW(rb); RW(ws);
  u64 H[8]; u8 blk[128];
  for (int k = 0; k < 8; k++) H[k] = rd64le(&rs, AT(st, 8 * k));
  for (word i = 0; i < n; i++) { rdbytes(&rb, AT(buf, i * 128), blk, 128); sha512_block(H, blk); }
  for (int k = 0; k < 8; k++) wr64le(&ws, AT(st, 8 * k), H[k]);
  wipe(H, sizeof H); wipe(blk, sizeof blk);
  return 0;
}

/* ---- CX_CHACHA20 (state, in, out, len, ctr64): ChaCha20's keystream
 * (RFC 8439, 20 rounds) over the whole 64-byte blocks of len, xored from in
 * into out (the same place or apart), from the state's 16 words; the block
 * counter is word 12, and with ctr64 words 12 and 13 (the 64-bit counter of
 * the original ChaCha and chacha20-poly1305@openssh.com). It stops before a
 * block whose counter would wrap after it, which libtomcrypt's chacha_crypt
 * refuses, and gives the blocks it did; it writes back the counter ---- */
#define QR(a, b, c, d) \
  x[a] += x[b]; x[d] = ROR(x[d] ^ x[a], 16); x[c] += x[d]; x[b] = ROR(x[b] ^ x[c], 20); \
  x[a] += x[b]; x[d] = ROR(x[d] ^ x[a], 24); x[c] += x[d]; x[b] = ROR(x[b] ^ x[c], 25);
static void chacha_block(u8 *out, const u32 *in) {
  u32 x[16];
  for (int i = 0; i < 16; i++) x[i] = in[i];
  for (int i = 0; i < 10; i++) {
    QR(0, 4, 8, 12) QR(1, 5, 9, 13) QR(2, 6, 10, 14) QR(3, 7, 11, 15)
    QR(0, 5, 10, 15) QR(1, 6, 11, 12) QR(2, 7, 8, 13) QR(3, 4, 9, 14)
  }
  for (int i = 0; i < 16; i++) {
    u32 v = x[i] + in[i];
    out[4 * i] = (u8)v; out[4 * i + 1] = (u8)(v >> 8); out[4 * i + 2] = (u8)(v >> 16); out[4 * i + 3] = (u8)(v >> 24);
  }
  wipe(x, sizeof x);
}
word cx_chacha20(machine *m) {
  word a[5]; acc_args(m, 5, a);
  int wb = W32(m);
  word st = a[0], in = a[1], out = a[2], n = blocks(a[3] / 64, 64), c64 = a[4];
  if (n <= 0) return 0;
  acc_probe(m, st, 16 * wb, 1);
  acc_probe(m, in, n * 64, 0);
  acc_probe(m, out, n * 64, 1);
  RW(rs); RW(ri); RW(wo); RW(ws);
  u32 x[16]; u8 ks[64], b[64];
  for (int k = 0; k < 16; k++) x[k] = rd32w(&rs, st, k, wb);
  word done = 0;
  for (; done < n; done++) {
    if (x[12] == 0xffffffffu && (!c64 || x[13] == 0xffffffffu)) break;
    chacha_block(ks, x);
    rdbytes(&ri, AT(in, done * 64), b, 64);
    for (int i = 0; i < 64; i++) b[i] ^= ks[i];
    wrbytes(&wo, AT(out, done * 64), b, 64);
    if (++x[12] == 0 && c64) x[13]++;
  }
  wr32w(&ws, st, 12, x[12], wb);
  if (c64) wr32w(&ws, st, 13, x[13], wb);
  wipe(x, sizeof x); wipe(ks, sizeof ks); wipe(b, sizeof b);
  return done;
}

/* ---- CX_POLY1305 (h, r, in, len, final): Poly1305's 16-byte blocks of
 * len into the accumulator h by r, each five words of 26-bit limbs, as
 * poly1305-donna's 32-bit code and libtomcrypt keep them; final: the last,
 * padded block (no 2^128 bit). The same limbs as that C leaves ---- */
word cx_poly1305(machine *m) {
  word a[5]; acc_args(m, 5, a);
  int wb = W32(m);
  word hp = a[0], rp = a[1], in = a[2], n = blocks(a[3] / 16, 16), fin = a[4];
  if (n <= 0) return 0;
  acc_probe(m, rp, 5 * wb, 0);
  acc_probe(m, in, n * 16, 0);
  acc_probe(m, hp, 5 * wb, 1);
  RW(rr); RW(rh); RW(ri); RW(wh);
  const u32 hibit = fin ? 0 : (1u << 24);
  u32 r0 = rd32w(&rr, rp, 0, wb), r1 = rd32w(&rr, rp, 1, wb), r2 = rd32w(&rr, rp, 2, wb), r3 = rd32w(&rr, rp, 3, wb), r4 = rd32w(&rr, rp, 4, wb);
  u32 s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
  u32 h0 = rd32w(&rh, hp, 0, wb), h1 = rd32w(&rh, hp, 1, wb), h2 = rd32w(&rh, hp, 2, wb), h3 = rd32w(&rh, hp, 3, wb), h4 = rd32w(&rh, hp, 4, wb);
  u8 p[16];
  for (word i = 0; i < n; i++) {
    rdbytes(&ri, AT(in, i * 16), p, 16);
#define LD(k) ((u32)p[k] | (u32)p[(k) + 1] << 8 | (u32)p[(k) + 2] << 16 | (u32)p[(k) + 3] << 24)
    h0 += LD(0) & 0x3ffffff;
    h1 += (LD(3) >> 2) & 0x3ffffff;
    h2 += (LD(6) >> 4) & 0x3ffffff;
    h3 += (LD(9) >> 6) & 0x3ffffff;
    h4 += (LD(12) >> 8) | hibit;
#undef LD
    u64 d0 = (u64)h0 * r0 + (u64)h1 * s4 + (u64)h2 * s3 + (u64)h3 * s2 + (u64)h4 * s1;
    u64 d1 = (u64)h0 * r1 + (u64)h1 * r0 + (u64)h2 * s4 + (u64)h3 * s3 + (u64)h4 * s2;
    u64 d2 = (u64)h0 * r2 + (u64)h1 * r1 + (u64)h2 * r0 + (u64)h3 * s4 + (u64)h4 * s3;
    u64 d3 = (u64)h0 * r3 + (u64)h1 * r2 + (u64)h2 * r1 + (u64)h3 * r0 + (u64)h4 * s4;
    u64 d4 = (u64)h0 * r4 + (u64)h1 * r3 + (u64)h2 * r2 + (u64)h3 * r1 + (u64)h4 * r0;
    u32 c;
    c = (u32)(d0 >> 26); h0 = (u32)d0 & 0x3ffffff;
    d1 += c; c = (u32)(d1 >> 26); h1 = (u32)d1 & 0x3ffffff;
    d2 += c; c = (u32)(d2 >> 26); h2 = (u32)d2 & 0x3ffffff;
    d3 += c; c = (u32)(d3 >> 26); h3 = (u32)d3 & 0x3ffffff;
    d4 += c; c = (u32)(d4 >> 26); h4 = (u32)d4 & 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff;
    h1 += c;
  }
  wr32w(&wh, hp, 0, h0, wb); wr32w(&wh, hp, 1, h1, wb); wr32w(&wh, hp, 2, h2, wb); wr32w(&wh, hp, 3, h3, wb); wr32w(&wh, hp, 4, h4, wb);
  wipe(p, sizeof p);
  return 0;
}

/* ---- CX_AES (rk, rounds, in, out, n): AES's encryption of n 16-byte
 * blocks (FIPS-197), with the round keys rk, 4 * (rounds + 1) words each
 * a w[i] of FIPS-197 5.2 as a number (its first byte the high one), as
 * libtomcrypt's rijndael_setup leaves them; rounds 10, 12 or 14. Four
 * bytes at a time in a word, the column's first byte high, and SubBytes
 * computed: the inverse in GF(2^8) as x^254, then the affine map ---- */
static u32 xt4(u32 x) { return ((x & 0x7f7f7f7fu) << 1) ^ (((x >> 7) & 0x01010101u) * 0x1bu); }
static u32 gmul4(u32 a, u32 b) {
  u32 r = 0;
  for (int i = 0; i < 8; i++) { r ^= a & (((b >> i) & 0x01010101u) * 0xffu); a = xt4(a); }
  return r;
}
static u32 rotb(u32 x, int k) {      /* each byte rotated left by k */
  u32 hi = (0xffu << k) & 0xffu, lo = 0xffu >> (8 - k);
  return ((x << k) & (hi * 0x01010101u)) | ((x >> (8 - k)) & (lo * 0x01010101u));
}
static u32 sub4(u32 x) {
  u32 x2 = gmul4(x, x), x3 = gmul4(x2, x), x6 = gmul4(x3, x3), x12 = gmul4(x6, x6);
  u32 x15 = gmul4(x12, x3), x30 = gmul4(x15, x15), x60 = gmul4(x30, x30), x120 = gmul4(x60, x60);
  u32 x240 = gmul4(x120, x120), x252 = gmul4(x240, x12), y = gmul4(x252, x2);
  return y ^ rotb(y, 1) ^ rotb(y, 2) ^ rotb(y, 3) ^ rotb(y, 4) ^ 0x63636363u;
}
static u32 rot8(u32 x, int n) { return (x << n) | (x >> (32 - n)); }
static void aes_block(const u32 *rk, int nr, const u8 *in, u8 *out) {
  u32 s[4], t[4];
  for (int c = 0; c < 4; c++) s[c] = ((u32)in[4 * c] << 24 | (u32)in[4 * c + 1] << 16 | (u32)in[4 * c + 2] << 8 | in[4 * c + 3]) ^ rk[c];
  for (int r = 1; r <= nr; r++) {
    for (int c = 0; c < 4; c++) s[c] = sub4(s[c]);
    for (int c = 0; c < 4; c++)
      t[c] = (s[c] & 0xff000000u) | (s[(c + 1) & 3] & 0x00ff0000u) | (s[(c + 2) & 3] & 0x0000ff00u) | (s[(c + 3) & 3] & 0x000000ffu);
    for (int c = 0; c < 4; c++) {
      u32 x = t[c];
      if (r < nr) { u32 x2 = xt4(x); x = x2 ^ rot8(x ^ x2, 8) ^ rot8(x, 16) ^ rot8(x, 24); }
      s[c] = x ^ rk[4 * r + c];
    }
  }
  for (int c = 0; c < 4; c++) { out[4 * c] = (u8)(s[c] >> 24); out[4 * c + 1] = (u8)(s[c] >> 16); out[4 * c + 2] = (u8)(s[c] >> 8); out[4 * c + 3] = (u8)s[c]; }
  wipe(s, sizeof s); wipe(t, sizeof t);
}
word cx_aes(machine *m) {
  word a[5]; acc_args(m, 5, a);
  int wb = W32(m);
  word rkp = a[0], nr = a[1], in = a[2], out = a[3], n = blocks(a[4], 16);
  if (nr != 10 && nr != 12 && nr != 14) return -1;
  if (n <= 0) return 0;
  acc_probe(m, rkp, 4 * (nr + 1) * wb, 0);
  acc_probe(m, in, n * 16, 0);
  acc_probe(m, out, n * 16, 1);
  RW(rr); RW(ri); RW(wo);
  u32 rk[60]; u8 b[16];
  for (int k = 0; k < 4 * (nr + 1); k++) rk[k] = rd32w(&rr, rkp, k, wb);
  for (word i = 0; i < n; i++) {
    rdbytes(&ri, AT(in, i * 16), b, 16);
    aes_block(rk, (int)nr, b, b);
    wrbytes(&wo, AT(out, i * 16), b, 16);
  }
  wipe(rk, sizeof rk); wipe(b, sizeof b);
  return 0;
}

/* ---- CX_AES_CTR (rk, rounds, ctr, in, out, n, pre): AES in CTR mode over
 * n whole blocks, xored from in into out; the counter 16 bytes, one
 * big-endian number that wraps, incremented before each block with pre
 * (libtomcrypt's ctr_encrypt, whose counter is the last block's), else
 * after it (NIST SP 800-38A's, mbedTLS's). Writes the counter back ---- */
static void inc128(u8 *c) { for (int i = 15; i >= 0; i--) if (++c[i]) break; }
word cx_aes_ctr(machine *m) {
  word a[7]; acc_args(m, 7, a);
  int wb = W32(m);
  word rkp = a[0], nr = a[1], cp = a[2], in = a[3], out = a[4], n = blocks(a[5], 16), pre = a[6] & 1;
  if (nr != 10 && nr != 12 && nr != 14) return -1;
  if (n <= 0) return 0;
  acc_probe(m, rkp, 4 * (nr + 1) * wb, 0);
  acc_probe(m, in, n * 16, 0);
  acc_probe(m, cp, 16, 1);
  acc_probe(m, out, n * 16, 1);
  RW(rr); RW(rc); RW(ri); RW(wo); RW(wc);
  u32 rk[60]; u8 c[16], ks[16], b[16];
  for (int k = 0; k < 4 * (nr + 1); k++) rk[k] = rd32w(&rr, rkp, k, wb);
  rdbytes(&rc, cp, c, 16);
  for (word i = 0; i < n; i++) {
    if (pre) inc128(c);
    aes_block(rk, (int)nr, c, ks);
    if (!pre) inc128(c);
    rdbytes(&ri, AT(in, i * 16), b, 16);
    for (int j = 0; j < 16; j++) b[j] ^= ks[j];
    wrbytes(&wo, AT(out, i * 16), b, 16);
  }
  wrbytes(&wc, cp, c, 16);
  wipe(rk, sizeof rk); wipe(ks, sizeof ks); wipe(b, sizeof b);
  return 0;
}

/* ---- the field mod 2^255 - 19 and Ed25519's points: TweetNaCl's ---- */
typedef i64 gf[16];
static const gf gf0, gf1 = {1}, _121665 = {0xDB41, 1},
  D = {0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070, 0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203},
  D2 = {0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0, 0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406},
  X = {0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c, 0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169},
  Y = {0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666},
  I = {0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43, 0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83};

static void set25519(gf r, const gf a) { for (int i = 0; i < 16; i++) r[i] = a[i]; }
static void car25519(gf o) {
  for (int i = 0; i < 16; i++) {
    o[i] += (i64)1 << 16;
    i64 c = o[i] >> 16;
    o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
    o[i] -= (i64)((u64)c << 16);
  }
}
static void sel25519(gf p, gf q, int b) {
  i64 c = ~((i64)b - 1);
  for (int i = 0; i < 16; i++) { i64 t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void pack25519(u8 *o, const gf n) {
  gf m, t;
  set25519(t, n);
  car25519(t); car25519(t); car25519(t);
  for (int j = 0; j < 2; j++) {
    m[0] = t[0] - 0xffed;
    for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
    m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
    int b = (int)((m[15] >> 16) & 1);
    m[14] &= 0xffff;
    sel25519(t, m, 1 - b);
  }
  for (int i = 0; i < 16; i++) { o[2 * i] = (u8)(t[i] & 0xff); o[2 * i + 1] = (u8)(t[i] >> 8); }
}
static int neq25519(const gf a, const gf b) {
  u8 c[32], d[32]; u32 x = 0;
  pack25519(c, a); pack25519(d, b);
  for (int i = 0; i < 32; i++) x |= (u32)(c[i] ^ d[i]);
  return x != 0;
}
static u8 par25519(const gf a) { u8 d[32]; pack25519(d, a); return d[0] & 1; }
static void unpack25519(gf o, const u8 *n) {
  for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8);
  o[15] &= 0x7fff;
}
static void A(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void Z(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void M(gf o, const gf a, const gf b) {
  i64 t[31];
  for (int i = 0; i < 31; i++) t[i] = 0;
  for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
  for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
  for (int i = 0; i < 16; i++) o[i] = t[i];
  car25519(o); car25519(o);
}
static void S(gf o, const gf a) { M(o, a, a); }
static void inv25519(gf o, const gf i) {
  gf c; set25519(c, i);
  for (int a = 253; a >= 0; a--) { S(c, c); if (a != 2 && a != 4) M(c, c, i); }
  set25519(o, c);
}
static void pow2523(gf o, const gf i) {
  gf c; set25519(c, i);
  for (int a = 250; a >= 0; a--) { S(c, c); if (a != 1) M(c, c, i); }
  set25519(o, c);
}

/* CX_X25519 (out, scalar, point): RFC 7748's X25519, the scalar clamped
 * and the point's top bit ignored; dropbear_curve25519_scalarmult */
static void x25519(u8 *q, const u8 *n, const u8 *p) {
  u8 z[32]; i64 r; gf x, a, b, c, d, e, f, x32, x16;
  for (int i = 0; i < 31; i++) z[i] = n[i];
  z[31] = (n[31] & 127) | 64;
  z[0] &= 248;
  unpack25519(x, p);
  for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
  a[0] = d[0] = 1;
  for (int i = 254; i >= 0; --i) {
    r = (z[i >> 3] >> (i & 7)) & 1;
    sel25519(a, b, (int)r); sel25519(c, d, (int)r);
    A(e, a, c); Z(a, a, c); A(c, b, d); Z(b, b, d); S(d, e); S(f, a); M(a, c, a); M(c, b, e);
    A(e, a, c); Z(a, a, c); S(b, a); Z(c, d, f); M(a, c, _121665); A(a, a, d); M(c, c, a);
    M(a, d, f); M(d, b, x); S(b, e);
    sel25519(a, b, (int)r); sel25519(c, d, (int)r);
  }
  inv25519(x32, c);
  M(x16, a, x32);
  pack25519(q, x16);
  wipe(z, sizeof z); wipe(a, sizeof a); wipe(b, sizeof b); wipe(c, sizeof c); wipe(d, sizeof d);
  wipe(e, sizeof e); wipe(f, sizeof f); wipe(x16, sizeof x16); wipe(x32, sizeof x32);
}
word cx_x25519(machine *m) {
  word a[3]; acc_args(m, 3, a);
  acc_probe(m, a[1], 32, 0); acc_probe(m, a[2], 32, 0); acc_probe(m, a[0], 32, 1);
  RW(r); RW(w);
  u8 n[32], p[32], q[32];
  rdbytes(&r, a[1], n, 32); rdbytes(&r, a[2], p, 32);
  x25519(q, n, p);
  wrbytes(&w, a[0], q, 32);
  wipe(n, 32); wipe(q, 32);
  return 0;
}

/* Edwards points as TweetNaCl keeps them: extended coordinates X, Y, Z, T */
static void padd(gf p[4], gf q[4]) {
  gf a, b, c, d, t, e, f, g, h;
  Z(a, p[1], p[0]); Z(t, q[1], q[0]); M(a, a, t);
  A(b, p[0], p[1]); A(t, q[0], q[1]); M(b, b, t);
  M(c, p[3], q[3]); M(c, c, D2);
  M(d, p[2], q[2]); A(d, d, d);
  Z(e, b, a); Z(f, d, c); A(g, d, c); A(h, b, a);
  M(p[0], e, f); M(p[1], h, g); M(p[2], g, f); M(p[3], e, h);
}
static void cswap(gf p[4], gf q[4], u8 b) { for (int i = 0; i < 4; i++) sel25519(p[i], q[i], b); }
static void ppack(u8 *r, gf p[4]) {
  gf tx, ty, zi;
  inv25519(zi, p[2]); M(tx, p[0], zi); M(ty, p[1], zi);
  pack25519(r, ty);
  r[31] ^= (u8)(par25519(tx) << 7);
}
/* p = s q, s 32 bytes (all 256 bits); q is used up */
static void scalarmult(gf p[4], gf q[4], const u8 *s) {
  set25519(p[0], gf0); set25519(p[1], gf1); set25519(p[2], gf1); set25519(p[3], gf0);
  for (int i = 255; i >= 0; --i) {
    u8 b = (s[i / 8] >> (i & 7)) & 1;
    cswap(p, q, b); padd(q, p); padd(p, p); cswap(p, q, b);
  }
}
static void scalarbase(gf p[4], const u8 *s) {
  gf q[4];
  set25519(q[0], X); set25519(q[1], Y); set25519(q[2], gf1); M(q[3], X, Y);
  scalarmult(p, q, s);
  wipe(q, sizeof q);
}

/* CX_ED25519_BASE (out, scalar): the encoding of [scalar]B, the scalar 32
 * bytes (all 256 bits): a public key from its secret, a signature's R */
word cx_ed25519_base(machine *m) {
  word a[2]; acc_args(m, 2, a);
  acc_probe(m, a[1], 32, 0); acc_probe(m, a[0], 32, 1);
  RW(r); RW(w);
  u8 s[32], o[32]; gf p[4];
  rdbytes(&r, a[1], s, 32);
  scalarbase(p, s);
  ppack(o, p);
  wrbytes(&w, a[0], o, 32);
  wipe(s, 32); wipe(p, sizeof p);
  return 0;
}

/* -A from A's encoding, as curve25519.c's unpackneg: -1 where it is none */
static int unpackneg(gf r[4], const u8 *p) {
  static const u8 P[32] = {0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f};
  gf t, chk, num, den, den2, den4, den6;
  set25519(r[2], gf1);
  unpack25519(r[1], p);
  /* y < p (public: a key being checked) */
  int lt = -1;
  for (int i = 31; i >= 0; i--) {
    int yb = i == 31 ? (p[31] & 0x7f) : p[i];
    if (yb < P[i]) { lt = 0; break; }
    if (yb > P[i]) break;
  }
  if (lt) return -1;
  S(num, r[1]); M(den, num, D); Z(num, num, r[2]); A(den, r[2], den);
  S(den2, den); S(den4, den2); M(den6, den4, den2); M(t, den6, num); M(t, t, den);
  pow2523(t, t); M(t, t, num); M(t, t, den); M(t, t, den); M(r[0], t, den);
  S(chk, r[0]); M(chk, chk, den);
  if (neq25519(chk, num)) M(r[0], r[0], I);
  S(chk, r[0]); M(chk, chk, den);
  if (neq25519(chk, num)) return -1;
  if (par25519(r[0]) == (p[31] >> 7)) Z(r[0], gf0, r[0]);
  M(r[3], r[0], r[1]);
  return 0;
}

/* CX_ED25519_CHECK (out, s, h, A): the encoding of [s]B - [h]A, which a
 * signature (R, s) is good for when it is R; h is SHA-512(R || A || M)
 * reduced mod L, s and h 32 bytes. 0, or -1 where A encodes no point (and
 * out is not written). Everything here is public: a verification */
word cx_ed25519_check(machine *m) {
  word a[4]; acc_args(m, 4, a);
  acc_probe(m, a[1], 32, 0); acc_probe(m, a[2], 32, 0); acc_probe(m, a[3], 32, 0); acc_probe(m, a[0], 32, 1);
  RW(r); RW(w);
  u8 s[32], h[32], pk[32], o[32]; gf p[4], q[4];
  rdbytes(&r, a[1], s, 32); rdbytes(&r, a[2], h, 32); rdbytes(&r, a[3], pk, 32);
  if (unpackneg(q, pk)) return -1;
  scalarmult(p, q, h);
  scalarbase(q, s);
  padd(p, q);
  ppack(o, p);
  wrbytes(&w, a[0], o, 32);
  return 0;
}

/* ---- CX_GHASH (y, h, data, len): GCM's GHASH (NIST SP 800-38D 6.4) over
 * data, the last block filled out with zeros, into y by h, 16 bytes each.
 * A bit of y at a time, every bit the same work: h is secret ---- */
word cx_ghash(machine *m) {
  word a[4]; acc_args(m, 4, a);
  word yp = a[0], hp = a[1], dp = a[2], len = a[3];
  if (len <= 0) return 0;
  acc_probe(m, hp, 16, 0); acc_probe(m, dp, len, 0); acc_probe(m, yp, 16, 1);
  RW(rh); RW(rd); RW(w);
  u8 yb[16], hb[16]; u64 h0 = 0, h1 = 0;
  rdbytes(&rh, yp, yb, 16); rdbytes(&rh, hp, hb, 16);
  for (int i = 0; i < 8; i++) { h0 = h0 << 8 | hb[i]; h1 = h1 << 8 | hb[8 + i]; }
  for (word at = 0; at < len; at += 16) {
    int n = len - at < 16 ? (int)(len - at) : 16;
    for (int i = 0; i < n; i++) yb[i] ^= (u8)rd8(&rd, AT(dp, at + i));
    u64 z0 = 0, z1 = 0, v0 = h0, v1 = h1;
    for (int i = 0; i < 128; i++) {
      u64 k = 0 - (u64)(yb[i >> 3] >> (7 - (i & 7)) & 1), c = 0 - (v1 & 1);
      z0 ^= v0 & k; z1 ^= v1 & k;
      v1 = v1 >> 1 | v0 << 63;
      v0 = v0 >> 1 ^ (c & 0xe100000000000000ULL);
    }
    for (int i = 7; i >= 0; i--) { yb[i] = (u8)z0; z0 >>= 8; yb[8 + i] = (u8)z1; z1 >>= 8; }
  }
  wrbytes(&w, yp, yb, 16);
  wipe(yb, 16); wipe(hb, 16); wipe(&h0, 8); wipe(&h1, 8);
  return 0;
}
