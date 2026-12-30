// pxcrypt.h -- the plain C of pkg's checks, for a machine whose crypto
// accelerators are absent or turned off (plan-or1kpkg K0): SHA-512's blocks
// and Ed25519's [s]B - [h]A, the two that pkg had only by cx_sha512 and
// cx_ed25519_check (c4ix_accel.h). SHA-256's plain C is pkg.c's own sh_c.
//
// Included by pkg.c, so pkg still calls nothing that libc4ix got after
// 2026-12-14 (pkg.c's header: pkg-new runs this pkg on an older system's
// libraries). The same file serves pkg's OR1K Linux build.
//
// Every value is kept as bytes or in int limbs whose sums fit 32 bits; a
// 64-bit word is two 32-bit halves. So nothing depends on the machine's
// word size (C4IX's int is 4 or 8 bytes) or byte order (OR1K is big-endian),
// and the results are the accelerators' to the byte. Public values only
// (a key, a signature, a hash): nothing here is constant time.
//
// The Ed25519 arithmetic is TweetNaCl's (Bernstein, van Gastel, Janssen,
// Lange, Schwabe, Smetsers; public domain), its 16 limbs of 16 bits in 64-bit
// integers here split into 32 limbs of 8 bits in int (each product under
// 2^16, a row of 32 of them times 38 under 2^27), so that no 64-bit integer
// is needed at either word size.
//
// Needs M32 (0xffffffff at either word size: pkg.c's, set before use).

// ---- SHA-512: N 128-byte blocks at P into ST, eight 64-bit words low byte
// first, as cx_sha512 keeps them (pkg.c's s5_st)

static int PX_K512[160] = {
    0x428a2f98, 0xd728ae22L, 0x71374491, 0x23ef65cd, 0xb5c0fbcfL, 0xec4d3b2fL, 0xe9b5dba5L, 0x8189dbbcL,
    0x3956c25b, 0xf348b538L, 0x59f111f1, 0xb605d019L, 0x923f82a4L, 0xaf194f9bL, 0xab1c5ed5L, 0xda6d8118L,
    0xd807aa98L, 0xa3030242L, 0x12835b01, 0x45706fbe, 0x243185be, 0x4ee4b28c, 0x550c7dc3, 0xd5ffb4e2L,
    0x72be5d74, 0xf27b896fL, 0x80deb1feL, 0x3b1696b1, 0x9bdc06a7L, 0x25c71235, 0xc19bf174L, 0xcf692694L,
    0xe49b69c1L, 0x9ef14ad2L, 0xefbe4786L, 0x384f25e3, 0x0fc19dc6, 0x8b8cd5b5L, 0x240ca1cc, 0x77ac9c65,
    0x2de92c6f, 0x592b0275, 0x4a7484aa, 0x6ea6e483, 0x5cb0a9dc, 0xbd41fbd4L, 0x76f988da, 0x831153b5L,
    0x983e5152L, 0xee66dfabL, 0xa831c66dL, 0x2db43210, 0xb00327c8L, 0x98fb213fL, 0xbf597fc7L, 0xbeef0ee4L,
    0xc6e00bf3L, 0x3da88fc2, 0xd5a79147L, 0x930aa725L, 0x06ca6351, 0xe003826fL, 0x14292967, 0x0a0e6e70,
    0x27b70a85, 0x46d22ffc, 0x2e1b2138, 0x5c26c926, 0x4d2c6dfc, 0x5ac42aed, 0x53380d13, 0x9d95b3dfL,
    0x650a7354, 0x8baf63deL, 0x766a0abb, 0x3c77b2a8, 0x81c2c92eL, 0x47edaee6, 0x92722c85L, 0x1482353b,
    0xa2bfe8a1L, 0x4cf10364, 0xa81a664bL, 0xbc423001L, 0xc24b8b70L, 0xd0f89791L, 0xc76c51a3L, 0x0654be30,
    0xd192e819L, 0xd6ef5218L, 0xd6990624L, 0x5565a910, 0xf40e3585L, 0x5771202a, 0x106aa070, 0x32bbd1b8L,
    0x19a4c116, 0xb8d2d0c8L, 0x1e376c08, 0x5141ab53, 0x2748774c, 0xdf8eeb99L, 0x34b0bcb5, 0xe19b48a8L,
    0x391c0cb3, 0xc5c95a63L, 0x4ed8aa4a, 0xe3418acbL, 0x5b9cca4f, 0x7763e373, 0x682e6ff3, 0xd6b2b8a3L,
    0x748f82ee, 0x5defb2fc, 0x78a5636f, 0x43172f60, 0x84c87814L, 0xa1f0ab72L, 0x8cc70208L, 0x1a6439ec,
    0x90befffaL, 0x23631e28, 0xa4506cebL, 0xde82bde9L, 0xbef9a3f7L, 0xb2c67915L, 0xc67178f2L, 0xe372532bL,
    0xca273eceL, 0xea26619cL, 0xd186b8c7L, 0x21c0c207, 0xeada7dd6L, 0xcde0eb1eL, 0xf57d4f7fL, 0xee6ed178L,
    0x06f067aa, 0x72176fba, 0x0a637dc5, 0xa2c898a6L, 0x113f9804, 0xbef90daeL, 0x1b710b35, 0x131c471b,
    0x28db77f5, 0x23047d84, 0x32caab7b, 0x40c72493, 0x3c9ebe0a, 0x15c9bebc, 0x431d67c4, 0x9c100d4cL,
    0x4cc5d4be, 0xcb3e42b6L, 0x597f299c, 0xfc657e2aL, 0x5fcb6fab, 0x3ad6faec, 0x6c44198c, 0x4a475817 };

// a 64-bit value as its two 32-bit halves: hi in v[2k], lo in v[2k + 1]
static int px_shr32(int x, int n) { return n ? ((x & M32) >> n) & ((1 << (32 - n)) - 1) : x & M32; }

// R = (H, L) rotated right by N (0 < N < 64)
static void px_rotr(int h, int l, int n, int *rh, int *rl) {
    int t;
    if (n >= 32) { t = h; h = l; l = t; n = n - 32; }
    if (n == 0) { *rh = h & M32; *rl = l & M32; return; }
    *rh = (px_shr32(h, n) | (l << (32 - n))) & M32;
    *rl = (px_shr32(l, n) | (h << (32 - n))) & M32;
}

// R = (H, L) shifted right by N (0 < N < 32)
static void px_shrw(int h, int l, int n, int *rh, int *rl) {
    *rh = px_shr32(h, n);
    *rl = (px_shr32(l, n) | (h << (32 - n))) & M32;
}

// (AH, AL) += (BH, BL), mod 2^64, by 16-bit quarters (no carry flag to test)
static void px_add64(int *ah, int *al, int bh, int bl) {
    int lo, hi;
    lo = (*al & 65535) + (bl & 65535);
    hi = px_shr32(*al, 16) + px_shr32(bl, 16) + (lo >> 16);
    *al = (((hi & 65535) << 16) | (lo & 65535)) & M32;
    *ah = (*ah + bh + (hi >> 16)) & M32;
}

static int px_get32be(char *p) { return (((p[0] & 255) << 24) | ((p[1] & 255) << 16) | ((p[2] & 255) << 8) | (p[3] & 255)) & M32; }
// the 32 bits at P, low byte first
static int px_get32le(char *p) { return (((p[3] & 255) << 24) | ((p[2] & 255) << 16) | ((p[1] & 255) << 8) | (p[0] & 255)) & M32; }
static void px_put32le(char *p, int v) { p[0] = v & 255; p[1] = (v >> 8) & 255; p[2] = (v >> 16) & 255; p[3] = (v >> 24) & 255; }

static void px_sha512(char *st, char *p, int nblk) {
    int w[160], s[16], v[16], i, k, t1h, t1l, t2h, t2l, xh, xl, yh, yl, zh, zl;
    while (nblk-- > 0) {
        i = 0;
        while (i < 16) { w[2 * i] = px_get32be(p + 8 * i); w[2 * i + 1] = px_get32be(p + 8 * i + 4); ++i; }
        while (i < 80) {
            // s0 = rotr(w15, 1) ^ rotr(w15, 8) ^ (w15 >> 7)
            px_rotr(w[2 * i - 30], w[2 * i - 29], 1, &xh, &xl);
            px_rotr(w[2 * i - 30], w[2 * i - 29], 8, &yh, &yl);
            px_shrw(w[2 * i - 30], w[2 * i - 29], 7, &zh, &zl);
            t1h = xh ^ yh ^ zh; t1l = xl ^ yl ^ zl;
            // s1 = rotr(w2, 19) ^ rotr(w2, 61) ^ (w2 >> 6)
            px_rotr(w[2 * i - 4], w[2 * i - 3], 19, &xh, &xl);
            px_rotr(w[2 * i - 4], w[2 * i - 3], 61, &yh, &yl);
            px_shrw(w[2 * i - 4], w[2 * i - 3], 6, &zh, &zl);
            t2h = xh ^ yh ^ zh; t2l = xl ^ yl ^ zl;
            w[2 * i] = w[2 * i - 32]; w[2 * i + 1] = w[2 * i - 31];
            px_add64(&w[2 * i], &w[2 * i + 1], t1h, t1l);
            px_add64(&w[2 * i], &w[2 * i + 1], w[2 * i - 14], w[2 * i - 13]);
            px_add64(&w[2 * i], &w[2 * i + 1], t2h, t2l);
            ++i;
        }
        // the state: word k is st[8k .. 8k+7], low byte first
        k = 0;
        while (k < 8) { s[2 * k] = px_get32le(st + 8 * k + 4); s[2 * k + 1] = px_get32le(st + 8 * k); ++k; }
        k = 0;
        while (k < 16) { v[k] = s[k]; ++k; }
        // a b c d e f g h are v[0..1] .. v[14..15]
        i = 0;
        while (i < 80) {
            // t1 = h + S1(e) + ch(e, f, g) + K[i] + w[i]
            px_rotr(v[8], v[9], 14, &xh, &xl);
            px_rotr(v[8], v[9], 18, &yh, &yl);
            px_rotr(v[8], v[9], 41, &zh, &zl);
            t1h = v[14]; t1l = v[15];
            px_add64(&t1h, &t1l, xh ^ yh ^ zh, xl ^ yl ^ zl);
            px_add64(&t1h, &t1l, (v[8] & v[10]) ^ ((~v[8]) & v[12] & M32), (v[9] & v[11]) ^ ((~v[9]) & v[13] & M32));
            px_add64(&t1h, &t1l, PX_K512[2 * i] & M32, PX_K512[2 * i + 1] & M32);
            px_add64(&t1h, &t1l, w[2 * i], w[2 * i + 1]);
            // t2 = S0(a) + maj(a, b, c)
            px_rotr(v[0], v[1], 28, &xh, &xl);
            px_rotr(v[0], v[1], 34, &yh, &yl);
            px_rotr(v[0], v[1], 39, &zh, &zl);
            t2h = xh ^ yh ^ zh; t2l = xl ^ yl ^ zl;
            px_add64(&t2h, &t2l, (v[0] & v[2]) ^ (v[0] & v[4]) ^ (v[2] & v[4]), (v[1] & v[3]) ^ (v[1] & v[5]) ^ (v[3] & v[5]));
            k = 14;
            while (k >= 2) { v[k] = v[k - 2]; v[k + 1] = v[k - 1]; k = k - 2; }
            px_add64(&v[8], &v[9], t1h, t1l);       // e = d + t1 (d moved into e's place)
            v[0] = t1h; v[1] = t1l;
            px_add64(&v[0], &v[1], t2h, t2l);       // a = t1 + t2
            ++i;
        }
        k = 0;
        while (k < 8) {
            px_add64(&s[2 * k], &s[2 * k + 1], v[2 * k], v[2 * k + 1]);
            px_put32le(st + 8 * k, s[2 * k + 1]); px_put32le(st + 8 * k + 4, s[2 * k]);
            ++k;
        }
        p = p + 128;
    }
}

// ---- Ed25519: a field element is 32 limbs of 8 bits (int), little-endian,
// each limb kept small enough that a product's row fits 32 bits

static int PX_D2[32], PX_X[32], PX_Y[32], PX_I[32], PX_D[32];
static int px_ready;

// carry O mod 2^255 - 19 until each limb is 0..255: the overflow of the top
// limb times 38 into the bottom (2^256 = 38 mod p), until there is none
static void px_car(int *o) {
    int i, c, more;
    more = 1;
    while (more) {
        more = 0;
        i = 0;
        while (i < 32) {
            // floor division by 256, whatever the sign (no signed shift)
            c = o[i] >= 0 ? o[i] / 256 : 0 - ((255 - o[i]) / 256);
            o[i] = o[i] - c * 256;
            if (i < 31) o[i + 1] = o[i + 1] + c;
            else if (c) { o[0] = o[0] + 38 * c; more = 1; }
            ++i;
        }
    }
}

static void px_set(int *r, int *a) { int i; i = 0; while (i < 32) { r[i] = a[i]; ++i; } }
static void px_zero(int *r) { int i; i = 0; while (i < 32) { r[i] = 0; ++i; } }
static void px_fadd(int *o, int *a, int *b) { int i; i = 0; while (i < 32) { o[i] = a[i] + b[i]; ++i; } }
// a - b, with 4p added (above 2^256, more than any b once carried), so the
// result is not below zero
static void px_fsub(int *o, int *a, int *b) {
    int i, bb[32];
    px_set(bb, b);
    px_car(bb);
    i = 0;
    while (i < 32) { o[i] = a[i] - bb[i] + (i == 0 ? 4 * 237 : i == 31 ? 4 * 127 : 4 * 255); ++i; }
    px_car(o);
}

static void px_fmul(int *o, int *a, int *b) {
    int t[63], i, j, aa[32], bb[32];
    px_set(aa, a); px_set(bb, b);
    px_car(aa); px_car(bb);
    i = 0; while (i < 63) { t[i] = 0; ++i; }
    i = 0;
    while (i < 32) {
        j = 0;
        while (j < 32) { t[i + j] = t[i + j] + aa[i] * bb[j]; ++j; }
        // keep each limb of t under 2^24 as rows add up
        if ((i & 7) == 7) {
            j = 0;
            while (j < 62) { t[j + 1] = t[j + 1] + t[j] / 256; t[j] = t[j] % 256; ++j; }
        }
        ++i;
    }
    j = 0;
    while (j < 62) { t[j + 1] = t[j + 1] + t[j] / 256; t[j] = t[j] % 256; ++j; }
    // 2^256 = 38: the top half times 38 into the bottom
    i = 0;
    while (i < 31) { o[i] = t[i] + 38 * t[i + 32]; ++i; }
    o[31] = t[31];
    px_car(o);
    px_car(o);
}

static void px_fsq(int *o, int *a) { px_fmul(o, a, a); }

// the fully reduced bytes of N into O (32)
static void px_pack25519(char *o, int *n) {
    int t[32], m[32], i, j, b, c;
    px_set(t, n);
    px_car(t);
    j = 0;
    while (j < 2) {
        // m = t - p; keep it where it did not go below zero
        c = 0;
        i = 0;
        while (i < 32) {
            m[i] = t[i] - (i == 0 ? 237 : i == 31 ? 127 : 255) - c;
            c = m[i] < 0 ? 1 : 0;
            if (c) m[i] = m[i] + 256;
            ++i;
        }
        b = c;                      // 1: t < p
        if (!b) px_set(t, m);
        ++j;
    }
    i = 0;
    while (i < 32) { o[i] = t[i] & 255; ++i; }
}

static int px_neq25519(int *a, int *b) {
    char c[32], d[32];
    int i;
    px_pack25519(c, a); px_pack25519(d, b);
    i = 0;
    while (i < 32) { if ((c[i] & 255) != (d[i] & 255)) return 1; ++i; }
    return 0;
}

static int px_par25519(int *a) { char d[32]; px_pack25519(d, a); return d[0] & 1; }

static void px_unpack25519(int *o, char *n) {
    int i;
    i = 0;
    while (i < 32) { o[i] = n[i] & 255; ++i; }
    o[31] = o[31] & 127;
}

static void px_inv25519(int *o, int *i_) {
    int c[32], a;
    px_set(c, i_);
    a = 253;
    while (a >= 0) {
        px_fsq(c, c);
        if (a != 2 && a != 4) px_fmul(c, c, i_);
        --a;
    }
    px_set(o, c);
}

static void px_pow2523(int *o, int *i_) {
    int c[32], a;
    px_set(c, i_);
    a = 250;
    while (a >= 0) {
        px_fsq(c, c);
        if (a != 1) px_fmul(c, c, i_);
        --a;
    }
    px_set(o, c);
}

// a point is four field elements X, Y, Z, T: p[0..31], p[32..63], ...
static void px_padd(int *p, int *q) {
    int a[32], b[32], c[32], d[32], t[32], e[32], f[32], g[32], h[32];
    px_fsub(a, p + 32, p);
    px_fsub(t, q + 32, q);
    px_fmul(a, a, t);
    px_fadd(b, p, p + 32);
    px_fadd(t, q, q + 32);
    px_fmul(b, b, t);
    px_fmul(c, p + 96, q + 96);
    px_fmul(c, c, PX_D2);
    px_fmul(d, p + 64, q + 64);
    px_fadd(d, d, d);
    px_fsub(e, b, a);
    px_fsub(f, d, c);
    px_fadd(g, d, c);
    px_fadd(h, b, a);
    px_fmul(p, e, f);
    px_fmul(p + 32, h, g);
    px_fmul(p + 64, g, f);
    px_fmul(p + 96, e, h);
}

static void px_pset(int *r, int *p) { int i; i = 0; while (i < 128) { r[i] = p[i]; ++i; } }

static void px_ppack(char *r, int *p) {
    int tx[32], ty[32], zi[32];
    px_inv25519(zi, p + 64);
    px_fmul(tx, p, zi);
    px_fmul(ty, p + 32, zi);
    px_pack25519(r, ty);
    r[31] = r[31] ^ (px_par25519(tx) << 7);
}

// P = [S]Q, S 32 bytes little-endian (all 256 bits); not constant time
static void px_scalarmult(int *p, int *q, char *s) {
    int qq[128], i;
    px_pset(qq, q);
    px_zero(p); px_zero(p + 32); px_zero(p + 64); px_zero(p + 96);
    p[32] = 1; p[64] = 1;           // the neutral point (0, 1, 1, 0)
    i = 255;
    while (i >= 0) {
        px_padd(p, p);
        if ((s[i >> 3] >> (i & 7)) & 1) px_padd(p, qq);
        --i;
    }
}

static char PX_HX[32] = {
    0x1a, 0xd5, 0x25, 0x8f, 0x60, 0x2d, 0x56, 0xc9, 0xb2, 0xa7, 0x25, 0x95, 0x60, 0xc7, 0x2c, 0x69,
    0x5c, 0xdc, 0xd6, 0xfd, 0x31, 0xe2, 0xa4, 0xc0, 0xfe, 0x53, 0x6e, 0xcd, 0xd3, 0x36, 0x69, 0x21 };
static char PX_HY[32] = {
    0x58, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66,
    0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66 };
static char PX_HD[32] = {
    0xa3, 0x78, 0x59, 0x13, 0xca, 0x4d, 0xeb, 0x75, 0xab, 0xd8, 0x41, 0x41, 0x4d, 0x0a, 0x70, 0x00,
    0x98, 0xe8, 0x79, 0x77, 0x79, 0x40, 0xc7, 0x8c, 0x73, 0xfe, 0x6f, 0x2b, 0xee, 0x6c, 0x03, 0x52 };
static char PX_HI[32] = {
    0xb0, 0xa0, 0x0e, 0x4a, 0x27, 0x1b, 0xee, 0xc4, 0x78, 0xe4, 0x2f, 0xad, 0x06, 0x18, 0x43, 0x2f,
    0xa7, 0xd7, 0xfb, 0x3d, 0x99, 0x00, 0x4d, 0x2b, 0x0b, 0xdf, 0xc1, 0x4f, 0x80, 0x24, 0x83, 0x2b };

static void px_init() {
    if (px_ready) return;
    px_unpack25519(PX_X, PX_HX);
    px_unpack25519(PX_Y, PX_HY);
    px_unpack25519(PX_D, PX_HD);
    px_fadd(PX_D2, PX_D, PX_D);
    px_car(PX_D2);
    px_unpack25519(PX_I, PX_HI);
    px_ready = 1;
}

// R = -A from its encoding: 0, or -1 where it is no point
static int px_unpackneg(int *r, char *p) {
    int t[32], chk[32], num[32], den[32], den2[32], den4[32], den6[32], one[32];
    px_zero(one); one[0] = 1;
    px_zero(r + 64); r[64] = 1;
    px_unpack25519(r + 32, p);
    px_fsq(num, r + 32);
    px_fmul(den, num, PX_D);
    px_fsub(num, num, one);
    px_fadd(den, one, den);
    px_fsq(den2, den);
    px_fsq(den4, den2);
    px_fmul(den6, den4, den2);
    px_fmul(t, den6, num);
    px_fmul(t, t, den);
    px_pow2523(t, t);
    px_fmul(t, t, num);
    px_fmul(t, t, den);
    px_fmul(t, t, den);
    px_fmul(r, t, den);
    px_fsq(chk, r);
    px_fmul(chk, chk, den);
    if (px_neq25519(chk, num)) px_fmul(r, r, PX_I);
    px_fsq(chk, r);
    px_fmul(chk, chk, den);
    if (px_neq25519(chk, num)) return 0 - 1;
    if (px_par25519(r) == ((p[31] >> 7) & 1)) { px_zero(t); px_fsub(r, t, r); }
    px_fmul(r + 96, r, r + 32);
    return 0;
}

// OUT = the encoding of [S]B - [H]A, from A's encoding (32 bytes each), as
// cx_ed25519_check: 0, or -1 where A is no point (OUT not written)
static int px_ed25519_check(char *out, char *s, char *h, char *a) {
    int p[128], q[128], b[128];
    px_init();
    if (px_unpackneg(q, a) < 0) return 0 - 1;
    px_scalarmult(p, q, h);                 // [h](-A)
    px_set(b, PX_X); px_set(b + 32, PX_Y);
    px_zero(b + 64); b[64] = 1;
    px_fmul(b + 96, PX_X, PX_Y);
    px_scalarmult(q, b, s);                 // [s]B
    px_padd(p, q);
    px_ppack(out, p);
    return 0;
}
