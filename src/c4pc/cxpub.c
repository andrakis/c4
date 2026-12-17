/* cxpub.c -- C4IX's signature checks, natively: CX_RSA_PUB and
 * CX_ECDSA_VRFY (src/c4ix/include/c4ix_accel.h), which src/c4ix/accel.mjs
 * has on the page. accel.c lists them in its table for the "c4ix" module;
 * libtls calls them for a server's certificates (docs/c4ix-tls.md, H2).
 *
 * PUBLIC VALUES ONLY: a public key, a signature and a hash. Nothing here is
 * constant time, unlike cxcrypt.c, and nothing secret may be given to it.
 *
 * Numbers are arrays of 32-bit limbs, low first. A product mod an odd n is
 * Montgomery's, word by word; nothing divides, so the bare PC's 32-bit
 * build needs no helper of the compiler's. */
#include "accel.h"

#define AT(a, k) ((word)((uword)(a) + (uword)(k)))
static void rdbytes(rw_t *r, word a, u8 *d, int n) { for (int i = 0; i < n; i++) d[i] = (u8)rd8(r, AT(a, i)); }

enum { ML = 128 };              /* limbs of the longest number: 4096 bits */

/* big-endian bytes to L limbs; s has at most 4 * L */
static void dec(u32 *d, int L, const u8 *s, int n) {
  for (int i = 0; i < L; i++) d[i] = 0;
  for (int i = 0; i < n; i++) d[i >> 2] |= (u32)s[n - 1 - i] << (8 * (i & 3));
}
static void enc(u8 *d, int n, const u32 *s) { for (int i = 0; i < n; i++) d[n - 1 - i] = (u8)(s[i >> 2] >> (8 * (i & 3))); }
static int ge(const u32 *a, const u32 *b, int L) { while (L--) if (a[L] != b[L]) return a[L] > b[L]; return 1; }
static int zero(const u32 *a, int L) { while (L--) if (a[L]) return 0; return 1; }
static void cpy(u32 *d, const u32 *s, int L) { for (int i = 0; i < L; i++) d[i] = s[i]; }
static u32 add(u32 *d, const u32 *a, const u32 *b, int L) { u64 c = 0; for (int i = 0; i < L; i++) { c += (u64)a[i] + b[i]; d[i] = (u32)c; c >>= 32; } return (u32)c; }
static u32 sub(u32 *d, const u32 *a, const u32 *b, int L) { u64 c = 0; for (int i = 0; i < L; i++) { c = (u64)a[i] - b[i] - c; d[i] = (u32)c; c = c >> 63; } return (u32)c; }

/* an odd modulus, with what Montgomery's product needs */
typedef struct { const u32 *n; int L; u32 n0; } mod;
static u32 neginv(u32 x) { u32 y = 2 - x; for (int i = 0; i < 4; i++) y *= 2 - y * x; return 0 - y; }
/* d = a b / 2^(32 L) mod n, for a, b < n; d may be a or b */
static void mmul(u32 *d, const u32 *a, const u32 *b, const mod *m) {
  u32 t[ML + 2]; int L = m->L;
  if (L < 1 || L > ML) return;
  for (int i = 0; i < L + 2; i++) t[i] = 0;
  for (int i = 0; i < L; i++) {
    u64 c = 0;
    for (int j = 0; j < L; j++) { c += (u64)a[i] * b[j] + t[j]; t[j] = (u32)c; c >>= 32; }
    c += t[L]; t[L] = (u32)c; t[L + 1] = (u32)(c >> 32);
    u32 q = t[0] * m->n0;
    c = ((u64)q * m->n[0] + t[0]) >> 32;
    for (int j = 1; j < L; j++) { c += (u64)q * m->n[j] + t[j]; t[j - 1] = (u32)c; c >>= 32; }
    c += t[L]; t[L - 1] = (u32)c; t[L] = t[L + 1] + (u32)(c >> 32);
  }
  if (t[L] || ge(t, m->n, L)) sub(d, t, m->n, L); else cpy(d, t, L);
}
static void madd(u32 *d, const u32 *a, const u32 *b, const mod *m) { if (add(d, a, b, m->L) || ge(d, m->n, m->L)) sub(d, d, m->n, m->L); }
static void msub(u32 *d, const u32 *a, const u32 *b, const mod *m) { if (sub(d, a, b, m->L)) add(d, d, m->n, m->L); }
/* one = 2^(32 L) mod n (1 in Montgomery's form), rr = 2^(64 L) mod n */
static void mset(mod *m, const u32 *n, int L, u32 *one, u32 *rr) {
  m->n = n; m->L = L; m->n0 = neginv(n[0]);
  for (int i = 0; i < L; i++) rr[i] = 0;
  rr[0] = 1;
  if (ge(rr, n, L)) rr[0] = 0;          /* n is 1 */
  for (int i = 0; i < 64 * L; i++) { if (i == 32 * L) cpy(one, rr, L); madd(rr, rr, rr, m); }
}
/* d = a^e, a and d in Montgomery's form, e of n big-endian bytes */
static void mpow(u32 *d, const u32 *a, const u8 *e, int n, const u32 *one, const mod *m) {
  u32 b[ML]; cpy(b, a, m->L); cpy(d, one, m->L);
  for (int i = 0; i < 8 * n; i++) { mmul(d, d, d, m); if (e[i >> 3] >> (7 - (i & 7)) & 1) mmul(d, d, b, m); }
}

/* ---- CX_RSA_PUB (x, xlen, n, nlen, e, elen): x = x^e mod n, in place ---- */
word cx_rsa_pub(machine *m) {
  word a[6]; acc_args(m, 6, a);
  word xp = a[0], xl = a[1], np = a[2], nl = a[3], ep = a[4], el = a[5];
  if (xl < 1 || xl > 4 * ML || nl < 1 || nl > 4 * ML + 8 || el < 1 || el > 8) return -1;
  acc_probe(m, np, nl, 0); acc_probe(m, ep, el, 0); acc_probe(m, xp, xl, 1);
  RW(r); RW(w);
  u8 nb[4 * ML + 8], xb[4 * ML], eb[8], *q = nb;
  rdbytes(&r, np, nb, (int)nl); rdbytes(&r, xp, xb, (int)xl); rdbytes(&r, ep, eb, (int)el);
  while (nl && !*q) { q++; nl--; }
  if (!nl || nl != xl || !(q[nl - 1] & 1)) return 0;
  u32 n[ML], x[ML], one[ML], rr[ML], d[ML]; mod md;
  int L = (int)((nl + 3) >> 2);
  dec(n, L, q, (int)nl); dec(x, L, xb, (int)xl);
  if (ge(x, n, L)) return 0;
  mset(&md, n, L, one, rr);
  mmul(x, x, rr, &md);
  mpow(d, x, eb, (int)el, one, &md);
  for (int i = 0; i < L; i++) rr[i] = i == 0;
  mmul(d, d, rr, &md);
  enc(xb, (int)xl, d);
  for (int i = 0; i < (int)xl; i++) wr8(&w, AT(xp, i), xb[i]);
  return 1;
}

/* ---- CX_ECDSA_VRFY (curve, hash, hlen, q, sig, siglen) ---- */
enum { CL = 12 };               /* limbs of a coordinate: 384 bits */
typedef u32 fe[CL];
typedef struct { fe x, y, z; } pnt;     /* Jacobian, in Montgomery's form; z 0: infinity */
/* FIPS 186-4 D.1.2.3 and D.1.2.4: p, the order, b and the base point */
static const u8 P256[5][32] = {
  {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff},
  {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51},
  {0x5a, 0xc6, 0x35, 0xd8, 0xaa, 0x3a, 0x93, 0xe7, 0xb3, 0xeb, 0xbd, 0x55, 0x76, 0x98, 0x86, 0xbc,
   0x65, 0x1d, 0x06, 0xb0, 0xcc, 0x53, 0xb0, 0xf6, 0x3b, 0xce, 0x3c, 0x3e, 0x27, 0xd2, 0x60, 0x4b},
  {0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63, 0xa4, 0x40, 0xf2,
   0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96},
  {0x4f, 0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f, 0x9b, 0x8e, 0xe7, 0xeb, 0x4a, 0x7c, 0x0f, 0x9e, 0x16,
   0x2b, 0xce, 0x33, 0x57, 0x6b, 0x31, 0x5e, 0xce, 0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5}
};
static const u8 P384[5][48] = {
  {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe,
   0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff},
  {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc7, 0x63, 0x4d, 0x81, 0xf4, 0x37, 0x2d, 0xdf,
   0x58, 0x1a, 0x0d, 0xb2, 0x48, 0xb0, 0xa7, 0x7a, 0xec, 0xec, 0x19, 0x6a, 0xcc, 0xc5, 0x29, 0x73},
  {0xb3, 0x31, 0x2f, 0xa7, 0xe2, 0x3e, 0xe7, 0xe4, 0x98, 0x8e, 0x05, 0x6b, 0xe3, 0xf8, 0x2d, 0x19,
   0x18, 0x1d, 0x9c, 0x6e, 0xfe, 0x81, 0x41, 0x12, 0x03, 0x14, 0x08, 0x8f, 0x50, 0x13, 0x87, 0x5a,
   0xc6, 0x56, 0x39, 0x8d, 0x8a, 0x2e, 0xd1, 0x9d, 0x2a, 0x85, 0xc8, 0xed, 0xd3, 0xec, 0x2a, 0xef},
  {0xaa, 0x87, 0xca, 0x22, 0xbe, 0x8b, 0x05, 0x37, 0x8e, 0xb1, 0xc7, 0x1e, 0xf3, 0x20, 0xad, 0x74,
   0x6e, 0x1d, 0x3b, 0x62, 0x8b, 0xa7, 0x9b, 0x98, 0x59, 0xf7, 0x41, 0xe0, 0x82, 0x54, 0x2a, 0x38,
   0x55, 0x02, 0xf2, 0x5d, 0xbf, 0x55, 0x29, 0x6c, 0x3a, 0x54, 0x5e, 0x38, 0x72, 0x76, 0x0a, 0xb7},
  {0x36, 0x17, 0xde, 0x4a, 0x96, 0x26, 0x2c, 0x6f, 0x5d, 0x9e, 0x98, 0xbf, 0x92, 0x92, 0xdc, 0x29,
   0xf8, 0xf4, 0x1d, 0xbd, 0x28, 0x9a, 0x14, 0x7c, 0xe9, 0xda, 0x31, 0x13, 0xb5, 0xf0, 0xb8, 0xc0,
   0x0a, 0x60, 0xb1, 0xce, 0x1d, 0x7e, 0x81, 0x9d, 0x7a, 0x43, 0x1d, 0x7c, 0x90, 0xea, 0x0e, 0x5f}
};

static void pdbl(pnt *r, const pnt *a, const mod *p) {
  fe d, g, b, l, t, u;                  /* dbl-2001-b, for a curve whose a is -3 */
  mmul(d, a->z, a->z, p); mmul(g, a->y, a->y, p); mmul(b, a->x, g, p);
  msub(t, a->x, d, p); madd(u, a->x, d, p); mmul(t, t, u, p); madd(l, t, t, p); madd(l, l, t, p);
  madd(t, a->y, a->z, p); mmul(t, t, t, p); msub(t, t, g, p); msub(r->z, t, d, p);
  madd(b, b, b, p); madd(b, b, b, p);   /* 4 beta */
  mmul(t, l, l, p); msub(t, t, b, p); msub(t, t, b, p); cpy(r->x, t, p->L);
  msub(t, b, t, p); mmul(t, l, t, p); mmul(g, g, g, p);
  madd(g, g, g, p); madd(g, g, g, p); madd(g, g, g, p); msub(r->y, t, g, p);
}
static void pnt_add(pnt *r, const pnt *a, const pnt *b, const mod *p) {
  fe z1, z2, u1, u2, s1, s2, h, h2, h3, t;
  if (zero(b->z, p->L)) { pnt c = *a; *r = c; return; }
  if (zero(a->z, p->L)) { pnt c = *b; *r = c; return; }
  mmul(z1, a->z, a->z, p); mmul(z2, b->z, b->z, p);
  mmul(u1, a->x, z2, p); mmul(u2, b->x, z1, p);
  mmul(s1, a->y, z2, p); mmul(s1, s1, b->z, p);
  mmul(s2, b->y, z1, p); mmul(s2, s2, a->z, p);
  msub(h, u2, u1, p); msub(s2, s2, s1, p);
  if (zero(h, p->L)) {                  /* the same x: the same point, or its opposite */
    if (zero(s2, p->L)) { pnt c = *a; pdbl(r, &c, p); } else for (int i = 0; i < p->L; i++) r->z[i] = 0;
    return;
  }
  mmul(h2, h, h, p); mmul(h3, h2, h, p); mmul(u1, u1, h2, p);
  mmul(t, a->z, b->z, p); mmul(r->z, t, h, p);
  mmul(t, s2, s2, p); msub(t, t, h3, p); msub(t, t, u1, p); msub(r->x, t, u1, p);
  msub(t, u1, r->x, p); mmul(t, t, s2, p); mmul(s1, s1, h3, p); msub(r->y, t, s1, p);
}
/* N big-endian bytes, any zeros before them passed over, into d < n: 0 if not */
static int decmod(u32 *d, const u8 *s, int n, const mod *m) {
  while (n && !*s) { s++; n--; }
  if (n > 4 * m->L) return 0;
  dec(d, m->L, s, n);
  return !ge(d, m->n, m->L);
}
static word ecdsa(int cl, const u8 *cv, const u8 *hash, int hl, const u8 *q, const u8 *sig, int sl) {
  int L = cl >> 2;
  fe pn, nn, one, rr, none, nrr, x, y, t, u, r, s, e;
  mod p, n; u8 ex[48];
  dec(pn, L, cv, cl); dec(nn, L, cv + cl, cl);
  mset(&p, pn, L, one, rr); mset(&n, nn, L, none, nrr);
  if (sl & 1) return 0;
  if (!decmod(r, sig, sl >> 1, &n) || !decmod(s, sig + (sl >> 1), sl >> 1, &n) || zero(r, L) || zero(s, L)) return 0;
  /* the key: a point of the curve, y^2 = x^3 - 3x + b */
  if (q[0] != 4 || !decmod(x, q + 1, cl, &p) || !decmod(y, q + 1 + cl, cl, &p)) return 0;
  pnt T[4], A;
  mmul(T[2].x, x, rr, &p); mmul(T[2].y, y, rr, &p); cpy(T[2].z, one, L);
  mmul(t, T[2].x, T[2].x, &p); msub(t, t, one, &p); msub(t, t, one, &p); msub(t, t, one, &p); mmul(t, t, T[2].x, &p);
  dec(u, L, cv + 2 * cl, cl); mmul(u, u, rr, &p); madd(t, t, u, &p);
  mmul(u, T[2].y, T[2].y, &p); msub(t, t, u, &p);
  if (!zero(t, L)) return 0;
  dec(t, L, cv + 3 * cl, cl); mmul(T[1].x, t, rr, &p);
  dec(t, L, cv + 4 * cl, cl); mmul(T[1].y, t, rr, &p); cpy(T[1].z, one, L);
  pnt_add(&T[3], &T[1], &T[2], &p);
  /* 1/s = s^(n - 2); u1 = e/s for the base point, u2 = r/s for the key */
  dec(e, L, hash, hl < cl ? hl : cl);
  if (ge(e, nn, L)) sub(e, e, nn, L);
  for (int i = 0; i < cl; i++) ex[i] = cv[cl + i];
  ex[cl - 1] -= 2;                      /* both orders end above 2 */
  mmul(s, s, nrr, &n); mpow(t, s, ex, cl, none, &n);
  mmul(e, e, t, &n); mmul(u, r, t, &n);
  for (int i = 0; i < L; i++) A.x[i] = A.y[i] = A.z[i] = 0;
  for (int i = 32 * L - 1; i >= 0; i--) {
    int k = (int)(e[i >> 5] >> (i & 31) & 1) | (int)(u[i >> 5] >> (i & 31) & 1) << 1;
    pdbl(&A, &A, &p);
    if (k) pnt_add(&A, &A, &T[k], &p);
  }
  if (zero(A.z, L)) return 0;
  /* x = X / Z^2 is r, or r + n where that is below p: r Z^2 = X */
  mmul(t, A.z, A.z, &p);
  mmul(u, r, rr, &p); mmul(u, u, t, &p); msub(u, u, A.x, &p);
  if (zero(u, L)) return 1;
  if (add(r, r, nn, L) || ge(r, pn, L)) return 0;
  mmul(u, r, rr, &p); mmul(u, u, t, &p); msub(u, u, A.x, &p);
  return zero(u, L);
}
word cx_ecdsa_vrfy(machine *m) {
  word a[6]; acc_args(m, 6, a);
  int cl = a[0] == 23 ? 32 : a[0] == 24 ? 48 : 0;
  word hl = a[2], sl = a[5];
  if (!cl || hl < 1 || hl > 64 || sl < 2 || sl > 256) return -1;
  acc_probe(m, a[1], hl, 0); acc_probe(m, a[3], 2 * cl + 1, 0); acc_probe(m, a[4], sl, 0);
  RW(r);
  u8 h[64], q[97], s[256];
  rdbytes(&r, a[1], h, (int)hl); rdbytes(&r, a[3], q, 2 * cl + 1); rdbytes(&r, a[4], s, (int)sl);
  return ecdsa(cl, cl == 32 ? P256[0] : P384[0], h, (int)hl, q, s, (int)sl);
}
