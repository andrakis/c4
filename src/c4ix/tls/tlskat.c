// tlskat.c -- libtls's accelerated primitives (tlsaccel.c) against BearSSL's
// own C, and against signatures made elsewhere (docs/c4ix-tls.md, H2):
// test-tls runs it on every machine.
//   tlskat -x N       N rounds of random inputs, with the accelerators on
//                     and off: the same bytes
//   tlskat -v FILE    FILE's cases (libjs/tests/tlsvec.mjs), accelerated;
//                     -c before it: a few of them by the C too, which is slow
//   tlskat -t         how long each takes, both ways
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/random.h>
#include "inner.h"
#include "c4ix_accel.h"
#include "tlsaccel.h"

static int bad, runs;
static void check(const char *what, int n, int ok) {
    runs++;
    if (!ok) { bad++; printf("FAIL %s %d\n", what, n); }
}

static unsigned char key[32], iv[12], aad[48], text[2100], a[2100], b[2100], tag[2][64];

static void rnd(void *p, size_t n) {
    unsigned char *q = p;
    while (n) {
        size_t k = n > 256 ? 256 : n;
        if (getrandom(q, k, 0) != (ssize_t)k) { printf("tlskat: no random numbers\n"); exit(2); }
        q += k;
        n -= k;
    }
}
static int small(int n) { unsigned char c[2]; rnd(c, 2); return (c[0] | c[1] << 8) % n; }

static void sha_both(const char *what, const br_hash_class *hc, size_t size, int n, int cut) {
    unsigned char d[2][64];
    br_hash_compat_context h;
    int s;
    if (cut > n) cut = n;
    for (s = 0; s < 2; s++) {
        cx_os(s);
        hc->init(&h.vtable);
        hc->update(&h.vtable, text, cut);
        hc->update(&h.vtable, text + cut, n - cut);
        hc->out(&h.vtable, d[s]);
    }
    check(what, n, memcmp(d[0], d[1], size) == 0);
}

static void cross(int rounds) {
    int r, s, n, an, kl;
    uint32_t cc, c1, c2;
    br_aes_gen_ctr_keys ka, kb;
    unsigned char k[32], p1[32], p2[32];

    for (r = 0; r < rounds; r++) {
        rnd(key, 32); rnd(iv, 12); rnd(aad, sizeof aad); rnd(text, sizeof text);
        n = r == 0 ? 0 : r % 3 == 0 ? 16 * small(130) : small(sizeof text);
        an = small(sizeof aad);
        cc = r % 4 == 1 ? 0xffffffff - (uint32_t)small(20) : (uint32_t)small(1000);

        memcpy(a, text, n); memcpy(b, text, n);
        cx_os(1); c1 = tlsa_chacha20(key, iv, cc, a, n);
        cx_os(0); c2 = br_chacha20_ct_run(key, iv, cc, b, n);
        check("chacha20", n, c1 == c2 && memcmp(a, b, n) == 0);

        for (s = 0; s < 2; s++) {
            memcpy(a, text, n); memcpy(b, text, n);
            cx_os(1); tlsa_poly1305(key, iv, a, n, aad, an, tag[0], tlsa_chacha20, s);
            cx_os(0); TLSA_C_POLY1305(key, iv, b, n, aad, an, tag[1], br_chacha20_ct_run, s);
            check(s ? "chacha20-poly1305 encrypt" : "chacha20-poly1305 decrypt", n, memcmp(a, b, n) == 0 && memcmp(tag[0], tag[1], 16) == 0);
        }

        memcpy(a, aad, 16); memcpy(b, aad, 16);
        cx_os(1); tlsa_ghash(a, key, text, n);
        cx_os(0); TLSA_C_GHASH(b, key, text, n);
        check("ghash", n, memcmp(a, b, 16) == 0);

        // the key made with them on, the text half with them on, half off
        kl = 16 + 8 * (r % 3);
        cx_os(1); tlsa_aes_ctr_vtable.init(&ka.vtable, key, kl);
        cx_os(0); TLSA_C_AES_CTR->init(&kb.vtable, key, kl);
        memcpy(a, text, n); memcpy(b, text, n);
        s = (n / 2) & ~15;
        cx_os(1); c1 = tlsa_aes_ctr_vtable.run(&ka.vtable, iv, cc, a, s);
        cx_os(0); c1 = tlsa_aes_ctr_vtable.run(&ka.vtable, iv, c1, a + s, n - s);
        c2 = TLSA_C_AES_CTR->run(&kb.vtable, iv, cc, b, n);
        // the counter after a part block, which nothing uses, BearSSL's
        // 64-bit C gives uncounted and its 32-bit C counted, as ours
        if (n & 15) c1 = c2 = 0;
        check("aes-ctr, switched off halfway", n, c1 == c2 && memcmp(a, b, n) == 0);
        memcpy(a, text, n);
        cx_os(1); c1 = tlsa_aes_ctr_vtable.run(&ka.vtable, iv, cc, a, n);
        if (n & 15) c1 = 0;
        check("aes-ctr", n, c1 == c2 && memcmp(a, b, n) == 0);

        sha_both("sha256", &br_sha256_vtable, 32, n, an);
        sha_both("sha384", &br_sha384_vtable, 48, n, an);
        sha_both("sha512", &br_sha512_vtable, 64, n, an * 5);

        if (r < 2) {
            rnd(k, 32);
            kl = r ? 31 : 32;
            cx_os(1); c1 = (uint32_t)tlsa_ec.mulgen(p1, k, kl, BR_EC_curve25519);
            cx_os(0); c2 = (uint32_t)TLSA_C_EC->mulgen(p2, k, kl, BR_EC_curve25519);
            check("x25519 public", r, c1 == 32 && c2 == 32 && memcmp(p1, p2, 32) == 0);
            memcpy(p1, key, 32); memcpy(p2, key, 32);
            cx_os(1); c1 = tlsa_ec.mul(p1, 32, k, kl, BR_EC_curve25519);
            cx_os(0); c2 = TLSA_C_EC->mul(p2, 32, k, kl, BR_EC_curve25519);
            check("x25519 shared", r, c1 == 1 && c2 == 1 && memcmp(p1, p2, 32) == 0);
        }
    }
}

// ---- cases from a file

static unsigned char raw[4][600];
static int rawlen[4];
static int hexval(int c) { return c >= 'a' ? c - 'a' + 10 : c - '0'; }
static char *field(char **p) {
    char *s = *p;
    while (**p && **p != ' ') (*p)++;
    if (**p) *(*p)++ = 0;
    return s;
}
static void hexfield(char **p, int i) {         // "-" is none
    char *s = field(p);
    int n = 0;
    while (s[0] && s[1] && n < 600) { raw[i][n++] = hexval(s[0]) << 4 | hexval(s[1]); s += 2; }
    rawlen[i] = n;
}

// an ASN.1 INTEGER of N big-endian bytes, at O: its length
static int der_int(unsigned char *o, const unsigned char *s, int n) {
    int k = 2, top;
    while (n > 1 && !*s) { s++; n--; }
    top = s[0] >> 7;
    o[0] = 2;
    o[1] = n + top;
    if (top) o[k++] = 0;
    memcpy(o + k, s, n);
    return k + n;
}

static void vectors(const char *file, int with_c) {
    static const unsigned char oid[3][10] = {
        { 9, 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 2, 1 }, { 9, 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 2, 2 }, { 9, 0x60, 0x86, 0x48, 1, 0x65, 3, 4, 2, 3 } };
    char *buf = 0, *p, *line, *w;
    int fd = open(file, O_RDONLY), n = 0, k = 0, x, want, r, no = 0, half, at, hl, curve, done[3] = { 0, 0, 0 };
    unsigned char out[64], der[300];
    br_rsa_public_key rk;
    br_ec_public_key ek;

    // to its end, not its size: a file of the host's has none (0)
    while (fd >= 0 && (buf = realloc(buf, n + 32769)) && (k = read(fd, buf + n, 32768)) > 0) n += k;
    if (fd < 0 || !buf || k < 0 || n == 0) { printf("tlskat: can't read %s\n", file); exit(2); }
    close(fd);
    buf[n] = 0;
    x = cx_find();
    for (p = buf; *p; ) {
        line = p;
        while (*p && *p != '\n') p++;
        if (*p) *p++ = 0;
        no++;
        w = field(&line);
        if (strcmp(w, "rsa") == 0) {
            for (k = 0; k < 4; k++) hexfield(&line, k);
            if (!x) continue;
            r = cx_rsa_pub(x, (long)raw[2], rawlen[2], (long)raw[0], rawlen[0], (long)raw[1], rawlen[1]);
            check("rsa, line", no, r == (rawlen[3] > 0) && (!r || memcmp(raw[2], raw[3], rawlen[3]) == 0));
        } else if (strcmp(w, "pkcs") == 0) {
            hl = atoi(field(&line));
            for (k = 0; k < 4; k++) hexfield(&line, k);
            want = atoi(line);
            rk.n = raw[0]; rk.nlen = rawlen[0]; rk.e = raw[1]; rk.elen = rawlen[1];
            k = hl / 16 - 2;
            r = tlsa_rsa_vrfy(raw[2], rawlen[2], oid[k], hl, &rk, out) && memcmp(out, raw[3], hl) == 0;
            check("rsa signature, line", no, r == want);
            if (with_c && done[2]++ < 2) {
                r = TLSA_C_RSA_VRFY(raw[2], rawlen[2], oid[k], hl, &rk, out) && memcmp(out, raw[3], hl) == 0;
                check("rsa signature by the C, line", no, r == want);
            }
        } else if (strcmp(w, "ecdsa") == 0) {
            curve = atoi(field(&line));
            for (k = 0; k < 3; k++) hexfield(&line, k);
            want = atoi(line);
            if (x) {
                r = cx_ecdsa_vrfy(x, curve, (long)raw[0], rawlen[0], (long)raw[1], (long)raw[2], rawlen[2]);
                check("ecdsa, line", no, r == want);
            }
            if (rawlen[2] & 1) continue;
            // and in ASN.1, as a certificate has it
            half = rawlen[2] / 2;
            k = der_int(der + 3, raw[2], half);
            k += der_int(der + 3 + k, raw[2] + half, half);
            at = k < 128;
            der[at] = 0x30;
            if (!at) der[1] = 0x81;
            der[2] = k;
            ek.curve = curve; ek.q = raw[1]; ek.qlen = rawlen[1];
            if (x) check("ecdsa in ASN.1, line", no, (int)tlsa_ecdsa_vrfy(TLSA_C_EC, raw[0], rawlen[0], &ek, der + at, k + 3 - at) == want);
            if (with_c && done[curve - 23]++ < 2)
                check("ecdsa by the C, line", no, (int)TLSA_C_ECDSA_VRFY(TLSA_C_EC, raw[0], rawlen[0], &ek, der + at, k + 3 - at) == want);
        }
    }
    free(buf);
}

// ---- how long

static long now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000L + t.tv_nsec / 1000; }
static unsigned char big[16384];
static br_aes_gen_ctr_keys tk;
static br_hash_compat_context th;
static void sha_big(const br_hash_class *hc) { hc->init(&th.vtable); hc->update(&th.vtable, big, sizeof big); hc->out(&th.vtable, tag[0]); }
static void timing(void) {
    static const char *name[] = { "sha256", "sha384", "chacha20-poly1305", "aes-128-ctr", "ghash", "x25519" };
    int s, i, k, n;
    long t;
    rnd(big, 2048);
    for (k = 0; k < 6; k++) for (s = 1; s >= 0; s--) {
        cx_os(s);
        n = s ? 8 : 1;
        t = now_us();
        for (i = 0; i < n; i++) {
            if (k == 0) sha_big(&br_sha256_vtable);
            if (k == 1) sha_big(&br_sha384_vtable);
            if (k == 2) tlsa_poly1305(key, iv, big, sizeof big, aad, 13, tag[0], tlsa_chacha20, 1);
            if (k == 3) { tlsa_aes_ctr_vtable.init(&tk.vtable, key, 16); tlsa_aes_ctr_vtable.run(&tk.vtable, iv, 1, big, sizeof big); }
            if (k == 4) tlsa_ghash(a, key, big, sizeof big);
            if (k == 5) tlsa_ec.mulgen(a, key, 32, BR_EC_curve25519);
        }
        t = (now_us() - t) / n;
        printf("%-18s %s %8ld us%s\n", name[k], s ? "on " : "off", t, k == 5 ? "" : " for 16 KB");
    }
}

int main(int argc, char **argv) {
    int was = cx_os(-1), i, c = 0;
    if (!cx_find()) printf("tlskat: no accelerators on: BearSSL's C\n");
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0) c = 1;
        else if (strcmp(argv[i], "-x") == 0 && i + 1 < argc) cross(atoi(argv[++i]));
        else if (strcmp(argv[i], "-v") == 0 && i + 1 < argc) { cx_os(was & 1); vectors(argv[++i], c); }
        else if (strcmp(argv[i], "-t") == 0) timing();
        else { printf("usage: tlskat [-x ROUNDS] [-c] [-v FILE] [-t]\n"); return 2; }
    }
    cx_os(was & 1);
    if (runs) printf("tlskat: %d of %d failed\n", bad, runs);
    return bad != 0;
}
