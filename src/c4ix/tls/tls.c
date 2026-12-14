// tls.c -- C4IX's TLS client: libtls's API over BearSSL (tls.h,
// docs/c4ix-tls.md). Linked into the programs that ask for it (fetch, pkg)
// with BearSSL's units as library members (tools/br-build.sh).
//
// One struct tls is one connection. Its BearSSL client context, X.509
// engine and 33 KB of record buffers live inside it: BearSSL itself never
// allocates. A struct tls_config holds the trust anchors, read from the
// PEM files once, when the first connection is configured with it.
//
// The X.509 engine is BearSSL's "minimal" one, wrapped (struct xw) so that
//   - the leaf certificate's SHA-256 is kept (tls_peer_cert_hash);
//   - the insecure options can skip the chain, the name or the dates;
//   - a refusal says which check failed (tls_cert_refusal): the dates
//     are checked here, through the engine's time callback.
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/random.h>
#include <sys/socket.h>
#include "bearssl.h"
#include "tls.h"

// The machine's date must be at least this, or it counts as none: the CA
// bundle's date (third_party/ca-certificates/VERSION, 2026-11-30 00:00 UTC),
// which test-tls checks against that file. A dead CMOS battery's 1980 or
// 2000 can't pass for a date.
#define TLS_DATE_FLOOR 1795996800
// days from 0000-01-01 (proleptic Gregorian) to 1970-01-01, as BearSSL counts
#define UNIX_EPOCH_DAYS 719528

enum { ERRLEN = 160, NSESSION = 4, NAMELEN = 256 };

struct tls_config {
    char *ca_file;                  // 0: the bundle and local/
    unsigned char *ca_mem;
    size_t ca_len;
    int noverifycert, noverifyname, noverifytime;
    br_x509_trust_anchor *ta;       // read at the first tls_configure
    size_t nta;
    int loaded;
    char err[ERRLEN];
    int refs;
};

// the wrapped X.509 engine
struct xw {
    const br_x509_class *vtable;
    br_x509_minimal_context mini;
    br_x509_decoder_context dec;    // the leaf's key, when the chain isn't checked
    br_sha256_context sha;
    unsigned char hash[32];
    int ncert, hashed;
    int nocert, noname, notime;
    int nodate;                     // the machine has no date (or one below the floor)
    uint32_t days, secs;            // now, as BearSSL counts
    const char *why;                // the date check's refusal
};

struct tls {
    struct tls_config *cfg;
    int fd, own_fd;
    int state;                      // 0 new, 1 connected, 2 handshake done, 3 closed
    int resumed, offered;
    char name[NAMELEN];
    char err[ERRLEN];
    const char *refusal;
    char hashtext[80];
    br_ssl_client_context cc;
    struct xw x;
    unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
};

// sessions to resume: the last NSESSION hosts this process finished a
// handshake with
static struct { char name[NAMELEN]; br_ssl_session_parameters p; int used; } sessions[NSESSION];
static int session_next;
static int randomness;          // 0 not read, 1 strong, 2 weak, 3 none
static int warned_weak;

static void seterr(char *e, const char *a, const char *b) {
    snprintf(e, ERRLEN, "%s%s", a, b ? b : "");
}

int tls_init(void) { return 0; }

// ---------------------------------------------------------------- config

struct tls_config *tls_config_new(void) {
    struct tls_config *c = calloc(1, sizeof *c);
    if (c) c->refs = 1;
    return c;
}

static void free_anchors(struct tls_config *c) {
    size_t i;
    for (i = 0; i < c->nta; i++) {
        br_x509_trust_anchor *a = &c->ta[i];
        free(a->dn.data);
        if (a->pkey.key_type == BR_KEYTYPE_RSA) {
            free(a->pkey.key.rsa.n);
            free(a->pkey.key.rsa.e);
        } else free(a->pkey.key.ec.q);
    }
    free(c->ta);
    c->ta = 0;
    c->nta = 0;
    c->loaded = 0;
}

static void config_release(struct tls_config *c) {
    if (!c || --c->refs > 0) return;
    free_anchors(c);
    free(c->ca_file);
    free(c->ca_mem);
    free(c);
}

void tls_config_free(struct tls_config *c) { config_release(c); }
const char *tls_config_error(struct tls_config *c) { return c->err[0] ? c->err : 0; }

int tls_config_set_ca_file(struct tls_config *c, const char *path) {
    free(c->ca_file);
    c->ca_file = path ? strdup(path) : 0;
    free_anchors(c);
    return 0;
}

int tls_config_set_ca_mem(struct tls_config *c, const unsigned char *pem, size_t len) {
    free(c->ca_mem);
    c->ca_mem = malloc(len ? len : 1);
    if (!c->ca_mem) return -1;
    memcpy(c->ca_mem, pem, len);
    c->ca_len = len;
    free_anchors(c);
    return 0;
}

int tls_config_set_protocols(struct tls_config *c, unsigned int protocols) {
    if (!(protocols & TLS_PROTOCOL_TLSv1_2)) {
        seterr(c->err, "only TLS 1.2 is supported", 0);
        return -1;
    }
    return 0;
}

void tls_config_insecure_noverifycert(struct tls_config *c) { c->noverifycert = 1; }
void tls_config_insecure_noverifyname(struct tls_config *c) { c->noverifyname = 1; }
void tls_config_insecure_noverifytime(struct tls_config *c) { c->noverifytime = 1; }
void tls_config_verify(struct tls_config *c) { c->noverifycert = c->noverifyname = c->noverifytime = 0; }

// ------------------------------------------------------- trust anchors

// a growable byte string
struct bytes { unsigned char *p; size_t n, cap; };

static int bytes_add(struct bytes *b, const void *src, size_t len) {
    if (b->n + len > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 1024;
        unsigned char *q;
        while (cap < b->n + len) cap *= 2;
        q = realloc(b->p, cap);
        if (!q) return -1;
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->n, src, len);
    b->n += len;
    return 0;
}

static void bytes_dest(void *ctx, const void *src, size_t len) { bytes_add(ctx, src, len); }

static unsigned char *dup_bytes(const unsigned char *p, size_t n) {
    unsigned char *q = malloc(n ? n : 1);
    if (q) memcpy(q, p, n);
    return q;
}

// one DER certificate as a trust anchor
static int add_anchor(struct tls_config *c, const unsigned char *der, size_t len) {
    br_x509_decoder_context dc;
    struct bytes dn;
    br_x509_pkey *pk;
    br_x509_trust_anchor *a;

    memset(&dn, 0, sizeof dn);
    br_x509_decoder_init(&dc, bytes_dest, &dn);
    br_x509_decoder_push(&dc, der, len);
    pk = br_x509_decoder_get_pkey(&dc);
    if (!pk) { free(dn.p); return 0; }     // not one BearSSL takes (e.g. DSA): skip it
    if (c->nta % 32 == 0) {
        br_x509_trust_anchor *t = realloc(c->ta, (c->nta + 32) * sizeof *t);
        if (!t) { free(dn.p); return -1; }
        c->ta = t;
    }
    a = &c->ta[c->nta];
    memset(a, 0, sizeof *a);
    a->dn.data = dn.p;
    a->dn.len = dn.n;
    a->flags = br_x509_decoder_isCA(&dc) ? BR_X509_TA_CA : 0;
    a->pkey.key_type = pk->key_type;
    if (pk->key_type == BR_KEYTYPE_RSA) {
        a->pkey.key.rsa.n = dup_bytes(pk->key.rsa.n, pk->key.rsa.nlen);
        a->pkey.key.rsa.nlen = pk->key.rsa.nlen;
        a->pkey.key.rsa.e = dup_bytes(pk->key.rsa.e, pk->key.rsa.elen);
        a->pkey.key.rsa.elen = pk->key.rsa.elen;
    } else {
        a->pkey.key.ec.curve = pk->key.ec.curve;
        a->pkey.key.ec.q = dup_bytes(pk->key.ec.q, pk->key.ec.qlen);
        a->pkey.key.ec.qlen = pk->key.ec.qlen;
    }
    c->nta++;
    return 1;
}

// every CERTIFICATE in a PEM buffer: how many were taken, or -1
static int add_pem(struct tls_config *c, const unsigned char *buf, size_t len) {
    br_pem_decoder_context pc;
    struct bytes der;
    int inobj = 0, n = 0;

    memset(&der, 0, sizeof der);
    br_pem_decoder_init(&pc);
    while (len > 0) {
        size_t k = br_pem_decoder_push(&pc, buf, len);
        buf += k;
        len -= k;
        switch (br_pem_decoder_event(&pc)) {
        case BR_PEM_BEGIN_OBJ:
            inobj = strcmp(br_pem_decoder_name(&pc), "CERTIFICATE") == 0 ||
                    strcmp(br_pem_decoder_name(&pc), "X509 CERTIFICATE") == 0 ||
                    strcmp(br_pem_decoder_name(&pc), "TRUSTED CERTIFICATE") == 0;
            der.n = 0;
            br_pem_decoder_setdest(&pc, inobj ? bytes_dest : 0, inobj ? &der : 0);
            break;
        case BR_PEM_END_OBJ:
            if (inobj) {
                int r = add_anchor(c, der.p, der.n);
                if (r < 0) { free(der.p); return -1; }
                n += r;
            }
            inobj = 0;
            break;
        case BR_PEM_ERROR:
            free(der.p);
            return -1;
        }
    }
    free(der.p);
    return n;
}

static int add_pem_file(struct tls_config *c, const char *path) {
    struct bytes b;
    unsigned char chunk[4096];
    int fd = open(path, O_RDONLY), r;
    ssize_t k;

    if (fd < 0) return -1;
    memset(&b, 0, sizeof b);
    while ((k = read(fd, chunk, sizeof chunk)) > 0)
        if (bytes_add(&b, chunk, k) < 0) { close(fd); free(b.p); return -1; }
    close(fd);
    r = add_pem(c, b.p, b.n);
    free(b.p);
    return r;
}

static int load_anchors(struct tls_config *c) {
    if (c->loaded) return 0;
    if (c->ca_mem) {
        if (add_pem(c, c->ca_mem, c->ca_len) < 0) { seterr(c->err, "bad PEM in the CA certificates given", 0); return -1; }
    } else if (c->ca_file) {
        if (add_pem_file(c, c->ca_file) < 0) { seterr(c->err, "can't read CA certificates from ", c->ca_file); return -1; }
    } else {
        DIR *d;
        struct dirent *e;
        if (add_pem_file(c, TLS_CA_CERT_FILE) < 0) { seterr(c->err, "can't read CA certificates from ", TLS_CA_CERT_FILE); return -1; }
        if ((d = opendir(TLS_CA_LOCAL_DIR))) {
            char path[300];
            while ((e = readdir(d))) {
                size_t n = strlen(e->d_name);
                if (n < 5 || strcmp(e->d_name + n - 4, ".pem") != 0) continue;
                snprintf(path, sizeof path, "%s/%s", TLS_CA_LOCAL_DIR, e->d_name);
                add_pem_file(c, path);
            }
            closedir(d);
        }
    }
    c->loaded = 1;
    return 0;
}

// --------------------------------------------- the wrapped X.509 engine

#define XW(ctx) ((struct xw *)(void *)(ctx))
#define MINI(x) (&(x)->mini.vtable)

static void xw_start_chain(const br_x509_class **ctx, const char *server_name) {
    struct xw *x = XW(ctx);
    x->ncert = 0;
    x->hashed = 0;
    x->why = 0;
    x->mini.vtable->start_chain(MINI(x), x->noname ? 0 : server_name);
}

static void xw_start_cert(const br_x509_class **ctx, uint32_t length) {
    struct xw *x = XW(ctx);
    if (x->ncert == 0) {
        br_sha256_init(&x->sha);
        if (x->nocert) br_x509_decoder_init(&x->dec, 0, 0);
    }
    x->mini.vtable->start_cert(MINI(x), length);
}

static void xw_append(const br_x509_class **ctx, const unsigned char *buf, size_t len) {
    struct xw *x = XW(ctx);
    if (x->ncert == 0) {
        br_sha256_update(&x->sha, buf, len);
        if (x->nocert) br_x509_decoder_push(&x->dec, buf, len);
    }
    x->mini.vtable->append(MINI(x), buf, len);
}

static void xw_end_cert(const br_x509_class **ctx) {
    struct xw *x = XW(ctx);
    if (x->ncert == 0) {
        br_sha256_out(&x->sha, x->hash);
        x->hashed = 1;
    }
    x->ncert++;
    x->mini.vtable->end_cert(MINI(x));
}

static unsigned xw_end_chain(const br_x509_class **ctx) {
    struct xw *x = XW(ctx);
    unsigned r = x->mini.vtable->end_chain(MINI(x));
    return x->nocert ? 0 : r;
}

static const br_x509_pkey *xw_get_pkey(const br_x509_class *const *ctx, unsigned *usages) {
    struct xw *x = XW(ctx);
    if (x->nocert) {
        if (usages) *usages = BR_KEYTYPE_KEYX | BR_KEYTYPE_SIGN;
        return br_x509_decoder_get_pkey(&x->dec);
    }
    return x->mini.vtable->get_pkey((const br_x509_class *const *)MINI(x), usages);
}

static const br_x509_class xw_vtable = {
    sizeof(struct xw), xw_start_chain, xw_start_cert, xw_append, xw_end_cert, xw_end_chain, xw_get_pkey
};

// the dates, for each certificate of the chain: -1 not yet, 1 ended, 2 no date
static int xw_time(void *ctx, uint32_t nbd, uint32_t nbs, uint32_t nad, uint32_t nas) {
    struct xw *x = ctx;
    if (x->notime) return 0;
    if (x->nodate) { x->why = "no-date"; return 2; }
    if (x->days < nbd || (x->days == nbd && x->secs < nbs)) { x->why = "not-yet-valid"; return -1; }
    if (x->days > nad || (x->days == nad && x->secs > nas)) { x->why = "expired"; return 1; }
    return 0;
}

// ------------------------------------------------------------ the client

static const uint16_t suites[] = {
    BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
    BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
    BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
    BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
    BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384,
    BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
};

// BearSSL's implementations for this word size: at 32 bits the 15-bit
// integer and curve code (no 64-bit products, which c4lc makes from 16-bit
// limbs), at 64 bits the 31-bit code (one product an instruction)
static void pick(struct tls *t) {
    br_ssl_engine_context *e = &t->cc.eng;
    br_x509_minimal_context *m = &t->x.mini;
    static const br_hash_class *hashes[] = {
        &br_md5_vtable, &br_sha1_vtable, &br_sha224_vtable,
        &br_sha256_vtable, &br_sha384_vtable, &br_sha512_vtable
    };
    int id;

    for (id = br_md5_ID; id <= br_sha512_ID; id++) {
        br_ssl_engine_set_hash(e, id, hashes[id - 1]);
        // MD5 and SHA-1 signatures are not accepted on certificates
        if (id >= br_sha224_ID) br_x509_minimal_set_hash(m, id, hashes[id - 1]);
    }
    br_ssl_engine_set_prf_sha256(e, &br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(e, &br_tls12_sha384_prf);
    br_ssl_engine_set_gcm(e, &br_sslrec_in_gcm_vtable, &br_sslrec_out_gcm_vtable);
    br_ssl_engine_set_chapol(e, &br_sslrec_in_chapol_vtable, &br_sslrec_out_chapol_vtable);
    br_ssl_engine_set_chacha20(e, &br_chacha20_ct_run);
    if (sizeof(void *) == 4) {
        br_ssl_engine_set_ec(e, &br_ec_all_m15);
        br_ssl_engine_set_rsavrfy(e, &br_rsa_i15_pkcs1_vrfy);
        br_ssl_engine_set_ecdsa(e, &br_ecdsa_i15_vrfy_asn1);
        br_ssl_client_set_rsapub(&t->cc, &br_rsa_i15_public);
        br_ssl_engine_set_aes_ctr(e, &br_aes_ct_ctr_vtable);
        br_ssl_engine_set_ghash(e, &br_ghash_ctmul32);
        br_ssl_engine_set_poly1305(e, &br_poly1305_ctmul32_run);
    } else {
        br_ssl_engine_set_ec(e, &br_ec_all_m31);
        br_ssl_engine_set_rsavrfy(e, &br_rsa_i31_pkcs1_vrfy);
        br_ssl_engine_set_ecdsa(e, &br_ecdsa_i31_vrfy_asn1);
        br_ssl_client_set_rsapub(&t->cc, &br_rsa_i31_public);
        br_ssl_engine_set_aes_ctr(e, &br_aes_ct64_ctr_vtable);
        br_ssl_engine_set_ghash(e, &br_ghash_ctmul64);
        br_ssl_engine_set_poly1305(e, &br_poly1305_ctmul_run);
    }
    br_x509_minimal_set_rsa(m, br_ssl_engine_get_rsavrfy(e));
    br_x509_minimal_set_ecdsa(m, br_ssl_engine_get_ec(e), br_ssl_engine_get_ecdsa(e));
}

struct tls *tls_client(void) {
    struct tls *t = calloc(1, sizeof *t);
    if (t) t->fd = -1;
    return t;
}

int tls_configure(struct tls *t, struct tls_config *c) {
    if (load_anchors(c) < 0) { seterr(t->err, c->err, 0); return -1; }
    c->refs++;
    config_release(t->cfg);
    t->cfg = c;
    return 0;
}

void tls_reset(struct tls *t) {
    struct tls_config *c = t->cfg;
    if (t->own_fd && t->fd >= 0) close(t->fd);
    memset(t, 0, sizeof *t);
    t->fd = -1;
    t->cfg = c;
}

void tls_free(struct tls *t) {
    if (!t) return;
    if (t->own_fd && t->fd >= 0) close(t->fd);
    config_release(t->cfg);
    free(t);
}

// strong 1, weak 2, none 3: /proc/random's word, read once
static int random_source(void) {
    if (!randomness) {
        char w[16];
        int fd = open("/proc/random", O_RDONLY), n = -1;
        if (fd >= 0) { n = read(fd, w, sizeof w - 1); close(fd); }
        if (n <= 0) randomness = 1;     // a kernel without it: getrandom decides
        else {
            w[n] = 0;
            randomness = strncmp(w, "strong", 6) == 0 ? 1 : strncmp(w, "weak", 4) == 0 ? 2 : 3;
        }
    }
    return randomness;
}

int tls_connect_socket(struct tls *t, int fd, const char *servername) {
    struct tls_config *c = t->cfg;
    unsigned char seed[32];
    struct timespec ts;
    int i, rs;

    if (!c) { seterr(t->err, "tls_connect: not configured", 0); return -1; }
    if (!servername || strlen(servername) >= NAMELEN) { seterr(t->err, "tls_connect: no server name", 0); return -1; }
    rs = random_source();
    if (rs == 3) { seterr(t->err, "tls: no source of random numbers on this machine", 0); return -1; }
    if (rs == 2 && !warned_weak) {
        warned_weak = 1;
        fprintf(stderr, "tls: random numbers from a weak source (/proc/random)\n");
    }
    if (getrandom(seed, sizeof seed, 0) != (ssize_t)sizeof seed) {
        seterr(t->err, "tls: getrandom failed", 0);
        return -1;
    }

    t->fd = fd;
    strcpy(t->name, servername);
    t->err[0] = 0;
    t->refusal = 0;
    t->resumed = t->offered = 0;

    br_ssl_client_zero(&t->cc);
    br_ssl_engine_set_versions(&t->cc.eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(&t->cc.eng, suites, sizeof suites / sizeof suites[0]);
    br_x509_minimal_init(&t->x.mini, &br_sha256_vtable, c->ta, c->nta);
    t->x.vtable = &xw_vtable;
    t->x.nocert = c->noverifycert;
    t->x.noname = c->noverifyname;
    t->x.notime = c->noverifytime;
    pick(t);
    br_ssl_engine_set_x509(&t->cc.eng, &t->x.vtable);

    // the date
    t->x.nodate = 1;
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0 && (unsigned long)ts.tv_sec >= TLS_DATE_FLOOR) {
        unsigned long s = (unsigned long)ts.tv_sec;
        t->x.nodate = 0;
        t->x.days = (uint32_t)(s / 86400) + UNIX_EPOCH_DAYS;
        t->x.secs = (uint32_t)(s % 86400);
    }
    br_x509_minimal_set_time_callback(&t->x.mini, &t->x, xw_time);

    br_ssl_engine_set_buffer(&t->cc.eng, t->iobuf, sizeof t->iobuf, 1);
    br_ssl_engine_inject_entropy(&t->cc.eng, seed, sizeof seed);
    memset(seed, 0, sizeof seed);

    // a session to resume
    for (i = 0; i < NSESSION; i++)
        if (sessions[i].used && strcmp(sessions[i].name, servername) == 0) {
            br_ssl_engine_set_session_parameters(&t->cc.eng, &sessions[i].p);
            t->offered = 1;
            break;
        }
    if (!br_ssl_client_reset(&t->cc, servername, t->offered)) {
        seterr(t->err, "tls: can't start the handshake", 0);
        return -1;
    }
    t->state = 1;
    return 0;
}

int tls_connect_servername(struct tls *t, const char *host, const char *port, const char *servername) {
    struct addrinfo hints, *res, *ai;
    int fd = -1, r;

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if ((r = getaddrinfo((char *)host, (char *)(port ? port : "443"), &hints, &res)) != 0) {
        seterr(t->err, "can't find host ", host);
        return -1;
    }
    for (ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        snprintf(t->err, ERRLEN, "can't connect to %s port %s: %s", host, port ? port : "443", strerror(errno));
        return -1;
    }
    if (tls_connect_socket(t, fd, servername) < 0) { close(fd); t->fd = -1; return -1; }
    t->own_fd = 1;
    return 0;
}

int tls_connect(struct tls *t, const char *host, const char *port) {
    return tls_connect_servername(t, host, port, host);
}

// ----------------------------------------------------------- the engine

static const char *x509_refusal(struct tls *t, int err) {
    switch (err) {
    case BR_ERR_X509_EXPIRED: return t->x.why ? t->x.why : "expired";
    case BR_ERR_X509_TIME_UNKNOWN: return "no-date";
    case BR_ERR_X509_BAD_SERVER_NAME: return "wrong-host";
    case BR_ERR_X509_NOT_TRUSTED: return "unknown-issuer";
    case BR_ERR_X509_BAD_SIGNATURE: return "bad-signature";
    }
    return "bad-certificate";
}

static void engine_error(struct tls *t) {
    int err = br_ssl_engine_last_error(&t->cc.eng);
    const char *what = 0;

    if (err >= BR_ERR_X509_OK && err < BR_ERR_X509_OK + 32) {
        t->refusal = x509_refusal(t, err);
        if (strcmp(t->refusal, "no-date") == 0)
            snprintf(t->err, ERRLEN, "%s: no date on this machine: can't check the certificate's dates", t->name);
        else
            snprintf(t->err, ERRLEN, "%s: certificate refused: %s", t->name, t->refusal);
        return;
    }
    switch (err) {
    case BR_ERR_OK: what = "connection closed during the handshake"; break;
    case BR_ERR_UNSUPPORTED_VERSION: what = "the server doesn't speak TLS 1.2"; break;
    case BR_ERR_BAD_CIPHER_SUITE: what = "no cipher suite in common"; break;
    case BR_ERR_BAD_MAC: what = "a record failed its check"; break;
    case BR_ERR_BAD_SIGNATURE: what = "the server's handshake signature is wrong"; break;
    case BR_ERR_IO: what = "read or write failed"; break;
    }
    if (what) snprintf(t->err, ERRLEN, "%s: tls: %s", t->name, what);
    else if (err >= BR_ERR_RECV_FATAL_ALERT && err < BR_ERR_RECV_FATAL_ALERT + 256)
        snprintf(t->err, ERRLEN, "%s: tls: the server sent alert %d", t->name, err - BR_ERR_RECV_FATAL_ALERT);
    else if (err >= BR_ERR_SEND_FATAL_ALERT && err < BR_ERR_SEND_FATAL_ALERT + 256)
        snprintf(t->err, ERRLEN, "%s: tls: refused the server (alert %d)", t->name, err - BR_ERR_SEND_FATAL_ALERT);
    else snprintf(t->err, ERRLEN, "%s: tls: error %d", t->name, err);
}

// run the engine until its state has one of WANT's bits: 0, -1 for an
// error (t->err), TLS_WANT_POLLIN / POLLOUT for a socket that would wait
static int pump(struct tls *t, unsigned want) {
    br_ssl_engine_context *e = &t->cc.eng;
    for (;;) {
        unsigned st = br_ssl_engine_current_state(e);
        unsigned char *buf;
        size_t len;
        ssize_t n;

        if (st & BR_SSL_CLOSED) {
            if (br_ssl_engine_last_error(e) != BR_ERR_OK || t->state < 2) { engine_error(t); return -1; }
            return 0;
        }
        if (st & BR_SSL_SENDREC) {
            buf = br_ssl_engine_sendrec_buf(e, &len);
            n = write(t->fd, buf, len);
            if (n < 0) {
                if (errno == EAGAIN || errno == EINTR) return TLS_WANT_POLLOUT;
                snprintf(t->err, ERRLEN, "%s: tls: write failed: %s", t->name, strerror(errno));
                t->state = 3;
                return -1;
            }
            br_ssl_engine_sendrec_ack(e, n);
            continue;
        }
        if (st & want) return 0;
        if (st & BR_SSL_RECVAPP) return 0;      // data waits to be read
        if (st & BR_SSL_RECVREC) {
            buf = br_ssl_engine_recvrec_buf(e, &len);
            n = read(t->fd, buf, len);
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) return TLS_WANT_POLLIN;
            if (n <= 0) {
                if (t->state >= 2 && n == 0) {  // the peer closed without close_notify
                    t->state = 3;
                    return 0;
                }
                if (n == 0) snprintf(t->err, ERRLEN, "%s: tls: the server closed the connection during the handshake", t->name);
                else snprintf(t->err, ERRLEN, "%s: tls: read failed: %s", t->name, strerror(errno));
                t->state = 3;
                return -1;
            }
            br_ssl_engine_recvrec_ack(e, n);
            continue;
        }
        br_ssl_engine_flush(e, 0);
        if (!(br_ssl_engine_current_state(e) & (BR_SSL_SENDREC | BR_SSL_RECVREC | want | BR_SSL_CLOSED)))
            return 0;
    }
}

static void handshake_done(struct tls *t) {
    br_ssl_session_parameters p;
    int i;

    t->state = 2;
    br_ssl_engine_get_session_parameters(&t->cc.eng, &p);
    for (i = 0; i < NSESSION; i++)
        if (sessions[i].used && strcmp(sessions[i].name, t->name) == 0) break;
    if (i == NSESSION) { i = session_next; session_next = (session_next + 1) % NSESSION; }
    t->resumed = t->offered && sessions[i].used && strcmp(sessions[i].name, t->name) == 0 &&
                 p.session_id_len == sessions[i].p.session_id_len &&
                 memcmp(p.session_id, sessions[i].p.session_id, p.session_id_len) == 0;
    strcpy(sessions[i].name, t->name);
    sessions[i].p = p;
    sessions[i].used = 1;
}

int tls_handshake(struct tls *t) {
    int r;
    if (t->state == 0) { seterr(t->err, "tls_handshake: not connected", 0); return -1; }
    if (t->state >= 2) return 0;
    r = pump(t, BR_SSL_SENDAPP);
    if (r != 0) return r;
    if (t->state == 3) { engine_error(t); return -1; }
    handshake_done(t);
    return 0;
}

ssize_t tls_read(struct tls *t, void *buf, size_t len) {
    br_ssl_engine_context *e = &t->cc.eng;
    unsigned char *p;
    size_t avail;
    int r;

    if (t->state < 2 && (r = tls_handshake(t)) != 0) return r;
    if (t->state == 3) return 0;
    r = pump(t, BR_SSL_RECVAPP);
    if (r != 0) return r;
    if (t->state == 3) return 0;
    if (!(br_ssl_engine_current_state(e) & BR_SSL_RECVAPP)) return 0;   // closed cleanly
    p = br_ssl_engine_recvapp_buf(e, &avail);
    if (avail > len) avail = len;
    memcpy(buf, p, avail);
    br_ssl_engine_recvapp_ack(e, avail);
    return avail;
}

ssize_t tls_write(struct tls *t, const void *buf, size_t len) {
    br_ssl_engine_context *e = &t->cc.eng;
    unsigned char *p;
    size_t room;
    int r;

    if (t->state < 2 && (r = tls_handshake(t)) != 0) return r;
    if (t->state == 3) { seterr(t->err, "tls_write: the connection is closed", 0); return -1; }
    r = pump(t, BR_SSL_SENDAPP);
    if (r != 0) return r;
    if (!(br_ssl_engine_current_state(e) & BR_SSL_SENDAPP)) { engine_error(t); return -1; }
    p = br_ssl_engine_sendapp_buf(e, &room);
    if (room > len) room = len;
    memcpy(p, buf, room);
    br_ssl_engine_sendapp_ack(e, room);
    br_ssl_engine_flush(e, 0);
    r = pump(t, BR_SSL_SENDAPP);    // send the record now
    if (r == -1) return -1;
    return room;
}

int tls_close(struct tls *t) {
    if (t->state == 1 || t->state == 2) {
        // send close_notify; don't wait for the server's
        br_ssl_engine_close(&t->cc.eng);
        pump(t, BR_SSL_RECVREC);
    }
    t->state = 3;
    if (t->own_fd && t->fd >= 0) { close(t->fd); t->fd = -1; }
    return 0;
}

// -------------------------------------------------------------- reports

const char *tls_error(struct tls *t) { return t->err[0] ? t->err : 0; }
const char *tls_cert_refusal(struct tls *t) { return t->refusal; }
int tls_conn_session_resumed(struct tls *t) { return t->resumed; }

const char *tls_conn_version(struct tls *t) {
    return t->state >= 2 && br_ssl_engine_get_version(&t->cc.eng) == BR_TLS12 ? "TLSv1.2" : 0;
}

const char *tls_conn_cipher(struct tls *t) {
    br_ssl_session_parameters p;
    if (t->state < 2) return 0;
    br_ssl_engine_get_session_parameters(&t->cc.eng, &p);
    switch (p.cipher_suite) {
    case BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256: return "ECDHE-ECDSA-CHACHA20-POLY1305";
    case BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256: return "ECDHE-RSA-CHACHA20-POLY1305";
    case BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256: return "ECDHE-ECDSA-AES128-GCM-SHA256";
    case BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256: return "ECDHE-RSA-AES128-GCM-SHA256";
    case BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384: return "ECDHE-ECDSA-AES256-GCM-SHA384";
    case BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384: return "ECDHE-RSA-AES256-GCM-SHA384";
    }
    return "?";
}

const char *tls_peer_cert_hash(struct tls *t) {
    static const char hex[] = "0123456789abcdef";
    int i;
    if (!t->x.hashed) return 0;
    strcpy(t->hashtext, "SHA256:");
    for (i = 0; i < 32; i++) {
        t->hashtext[7 + 2 * i] = hex[t->x.hash[i] >> 4];
        t->hashtext[8 + 2 * i] = hex[t->x.hash[i] & 15];
    }
    t->hashtext[71] = 0;
    return t->hashtext;
}
