// pgwire.c -- a PostgreSQL client (pgwire.h; plan-cepg P1): protocol 3.0,
// the startup message, trust, cleartext and MD5 authentication, the simple
// query protocol (values as text), COPY ... FROM STDIN, and Terminate.
// Every number on the wire is big-endian, and every u32 here is kept in an
// int masked to 32 bits, so the same code runs at 32 and 64 bits.
//
// tools/ce/test-pgwire.sh builds it on this host with tools/ce/pgw-host.h
// (POSIX under C4IX's names: -D PGW_HOST) and talks to tools/ce/fake-pg.mjs.

#ifdef PGW_HOST
#include "pgw-host.h"
#else
#include "c4ix_user.h"
#include "c4ix_net.h"
#endif
#include "pgwire.h"

static int M32;                       // 2^32 - 1 at 64 bits, -1 at 32: a u32's bits

static char *grow(char *p, int have, int want) {
    char *q;
    q = (char *)malloc(want);
    if (!q) return 0;
    if (have) memcpy(q, p, have);
    if (p) free(p);
    return q;
}

void pgw_init(struct pgw *c) {
    M32 = ((1 << 16) << 16) - 1;
    memset((char *)c, 0, sizeof(struct pgw));
    c->fd = -1;
}

// the error: A, then B (if any), cut to fit
static void seterr(struct pgw *c, char *a, char *b) {
    int n, m;
    n = ustrlen(a);
    if (n > 200) n = 200;
    memcpy(c->err, a, n);
    m = b ? ustrlen(b) : 0;
    if (m > 90) m = 90;
    if (m) memcpy(c->err + n, b, m);
    c->err[n + m] = 0;
}
// the connection is gone: closed here, and said so
static int lost(struct pgw *c, char *why) {
    if (c->fd >= 0) uclose(c->fd);
    c->fd = -1;
    seterr(c, why, 0);
    return -1;
}

// ---- numbers on the wire ----
static int rd32(char *b) {
    int v;
    // (int): a word, so that test-pgwire's int-a-word build shifts as 64-bit C4IX does
    v = ((int)(b[0] & 255) << 24) | ((b[1] & 255) << 16) | ((b[2] & 255) << 8) | (b[3] & 255);
    if (b[0] & 128) v = v | (-1 << 31);          // its sign, at either word
    return v;
}
static int rd16(char *b) { return ((b[0] & 255) << 8) | (b[1] & 255); }

// ---- the message being made ----
static int room(struct pgw *c, int n) {
    int k;
    if (c->outlen + n <= c->outcap) return 0;
    k = c->outcap * 2 + n + 256;
    if (!(c->out = grow(c->out, c->outlen, k))) { c->outcap = 0; c->outlen = 0; return -1; }
    c->outcap = k;
    return 0;
}
static void put8(struct pgw *c, int v) { if (room(c, 1) == 0) c->out[c->outlen++] = v; }
static void put32(struct pgw *c, int v) {
    if (room(c, 4)) return;
    c->out[c->outlen] = (v >> 24) & 255; c->out[c->outlen + 1] = (v >> 16) & 255;
    c->out[c->outlen + 2] = (v >> 8) & 255; c->out[c->outlen + 3] = v & 255;
    c->outlen = c->outlen + 4;
}
static void putmem(struct pgw *c, char *s, int n) {
    if (room(c, n)) return;
    memcpy(c->out + c->outlen, s, n);
    c->outlen = c->outlen + n;
}
static void putstr(struct pgw *c, char *s) { putmem(c, s, ustrlen(s) + 1); }
// a message: TYPE (0 for the startup message, which has none), then its
// length, which pgsend fills in once the rest is there
static void begin(struct pgw *c, int type) { c->outlen = 0; c->lenat = type ? 1 : 0; if (type) put8(c, type); put32(c, 0); }
static int pgsend(struct pgw *c) {
    int at, n, k, done;
    if (c->fd < 0) { seterr(c, "not connected", 0); return -1; }
    if (!c->out) return lost(c, "out of memory");
    at = c->lenat;
    n = c->outlen - at;
    c->out[at] = (n >> 24) & 255; c->out[at + 1] = (n >> 16) & 255; c->out[at + 2] = (n >> 8) & 255; c->out[at + 3] = n & 255;
    done = 0;
    while (done < c->outlen) {
        k = write(c->fd, c->out + done, c->outlen - done);
        if (k <= 0) return lost(c, "the connection ended while sending");
        done = done + k;
    }
    c->outlen = 0;
    return 0;
}

// ---- messages read ----
// N bytes waiting in c->in from inpos: 0, or -1 (the connection ended)
static int need(struct pgw *c, int n) {
    int k, have;
    while (c->inlen - c->inpos < n) {
        have = c->inlen - c->inpos;
        if (c->inpos && have) memcpy(c->in, c->in + c->inpos, have);
        c->inlen = have; c->inpos = 0;
        if (n + 4096 > c->incap) {
            k = n + 65536;
            if (!(c->in = grow(c->in, have, k))) { c->incap = 0; c->inlen = 0; return lost(c, "out of memory"); }
            c->incap = k;
        }
        k = uread(c->fd, c->in + c->inlen, c->incap - c->inlen);
        if (k <= 0) return lost(c, "the connection ended");
        c->inlen = c->inlen + k;
    }
    return 0;
}
// the next message: its type, its body at *BODY, *LEN bytes; -1 if the connection ended.
// The body stays where it is until the next call.
static int nextmsg(struct pgw *c, char **body, int *len) {
    int t, n;
    if (c->fd < 0) { seterr(c, "not connected", 0); return -1; }
    if (need(c, 5)) return -1;
    t = c->in[c->inpos] & 255;
    n = rd32(c->in + c->inpos + 1);
    if (n < 4 || n > (1 << 30)) return lost(c, "not a PostgreSQL server (a message's length)");
    if (need(c, n + 1)) return -1;
    *body = c->in + c->inpos + 5;
    *len = n - 4;
    c->inpos = c->inpos + n + 1;
    return t;
}
// an ErrorResponse's fields into err: "SEVERITY SQLSTATE: message"
static void errfields(struct pgw *c, char *b, int n) {
    char *sev, *code, *msg, *p, *end;
    sev = ""; code = ""; msg = "";
    p = b; end = b + n;
    while (p < end && *p) {
        if (*p == 'S') sev = p + 1;
        else if (*p == 'C') code = p + 1;
        else if (*p == 'M') msg = p + 1;
        while (p < end && *p) ++p;
        ++p;
    }
    c->err[0] = 0;
    if (ustrlen(sev) + ustrlen(code) + 4 < 100) { ustrcpy(c->err, sev); ustrcat(c->err, " "); ustrcat(c->err, code); ustrcat(c->err, ": "); }
    n = ustrlen(msg);
    if (n > 299 - ustrlen(c->err)) n = 299 - ustrlen(c->err);
    p = c->err + ustrlen(c->err);
    memcpy(p, msg, n); p[n] = 0;
}

// ---- MD5 (RFC 1321), every word masked to 32 bits ----
// the table's constants and the starting state as 16-bit halves: no literal
// is past 2^31, so each compiler reads them the same at either word
static int md5k[128] = {
    0xd76a,0xa478, 0xe8c7,0xb756, 0x2420,0x70db, 0xc1bd,0xceee, 0xf57c,0x0faf, 0x4787,0xc62a, 0xa830,0x4613, 0xfd46,0x9501,
    0x6980,0x98d8, 0x8b44,0xf7af, 0xffff,0x5bb1, 0x895c,0xd7be, 0x6b90,0x1122, 0xfd98,0x7193, 0xa679,0x438e, 0x49b4,0x0821,
    0xf61e,0x2562, 0xc040,0xb340, 0x265e,0x5a51, 0xe9b6,0xc7aa, 0xd62f,0x105d, 0x0244,0x1453, 0xd8a1,0xe681, 0xe7d3,0xfbc8,
    0x21e1,0xcde6, 0xc337,0x07d6, 0xf4d5,0x0d87, 0x455a,0x14ed, 0xa9e3,0xe905, 0xfcef,0xa3f8, 0x676f,0x02d9, 0x8d2a,0x4c8a,
    0xfffa,0x3942, 0x8771,0xf681, 0x6d9d,0x6122, 0xfde5,0x380c, 0xa4be,0xea44, 0x4bde,0xcfa9, 0xf6bb,0x4b60, 0xbebf,0xbc70,
    0x289b,0x7ec6, 0xeaa1,0x27fa, 0xd4ef,0x3085, 0x0488,0x1d05, 0xd9d4,0xd039, 0xe6db,0x99e5, 0x1fa2,0x7cf8, 0xc4ac,0x5665,
    0xf429,0x2244, 0x432a,0xff97, 0xab94,0x23a7, 0xfc93,0xa039, 0x655b,0x59c3, 0x8f0c,0xcc92, 0xffef,0xf47d, 0x8584,0x5dd1,
    0x6fa8,0x7e4f, 0xfe2c,0xe6e0, 0xa301,0x4314, 0x4e08,0x11a1, 0xf753,0x7e82, 0xbd3a,0xf235, 0x2ad7,0xd2bb, 0xeb86,0xd391 };
static int md5s[16] = { 7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21 };
static int md5init[8] = { 0x6745,0x2301, 0xefcd,0xab89, 0x98ba,0xdcfe, 0x1032,0x5476 };
static int rotl(int x, int s) {
    x = x & M32;
    return ((x << s) | ((x >> (32 - s)) & ((1 << s) - 1))) & M32;
}
void pgw_md5hex(char *s, int n, char *out) {
    char *b;
    int len, i, j, k, g, f, a0, b0, c0, d0, A, B, C, D, m[16], st[4], t, v;
    if (!M32) M32 = ((1 << 16) << 16) - 1;
    len = ((n + 8) / 64 + 1) * 64;
    b = (char *)malloc(len);
    if (!b) { out[0] = 0; return; }
    memset(b, 0, len);
    if (n) memcpy(b, s, n);
    b[n] = 0x80;
    t = (n * 8) & M32;
    b[len - 8] = t & 255; b[len - 7] = (t >> 8) & 255; b[len - 6] = (t >> 16) & 255; b[len - 5] = (t >> 24) & 255;
    k = 0;
    while (k < 4) { st[k] = ((md5init[2 * k] << 16) | md5init[2 * k + 1]) & M32; ++k; }
    k = 0;
    while (k < len) {
        j = 0;
        while (j < 16) {
            m[j] = ((b[k + 4 * j] & 255) | ((b[k + 4 * j + 1] & 255) << 8) | ((b[k + 4 * j + 2] & 255) << 16) | ((b[k + 4 * j + 3] & 255) << 24)) & M32;
            ++j;
        }
        A = st[0]; B = st[1]; C = st[2]; D = st[3];
        i = 0;
        while (i < 64) {
            if (i < 16) { f = (B & C) | ((~B & M32) & D); g = i; }
            else if (i < 32) { f = (D & B) | ((~D & M32) & C); g = (5 * i + 1) % 16; }
            else if (i < 48) { f = B ^ C ^ D; g = (3 * i + 5) % 16; }
            else { f = (C ^ (B | (~D & M32))) & M32; g = (7 * i) % 16; }
            f = (f + A + (((md5k[2 * i] << 16) | md5k[2 * i + 1]) & M32) + m[g]) & M32;
            A = D; D = C; C = B;
            B = (B + rotl(f, md5s[(i / 16) * 4 + i % 4])) & M32;
            ++i;
        }
        st[0] = (st[0] + A) & M32; st[1] = (st[1] + B) & M32; st[2] = (st[2] + C) & M32; st[3] = (st[3] + D) & M32;
        k = k + 64;
    }
    free(b);
    // the digest: each word's bytes, low first, as hex
    k = 0;
    while (k < 16) {
        v = (st[k / 4] >> (8 * (k % 4))) & 255;
        out[2 * k] = "0123456789abcdef"[v >> 4];
        out[2 * k + 1] = "0123456789abcdef"[v & 15];
        ++k;
    }
    out[32] = 0;
}

static void clearres(struct pgw *c);

// ---- connecting ----
int pgw_open(struct pgw *c, char *host, int port, char *user, char *db, char *pass) {
    char *b, h1[40], h2[40], *t;
    int ip, n, typ, code, ul, pl;
    if (!M32) M32 = ((1 << 16) << 16) - 1;
    pgw_close(c);
    c->inlen = 0; c->inpos = 0;
    clearres(c); c->err[0] = 0;
    if (!(ip = uresolve(host))) { seterr(c, "no such host: ", host); return -1; }
    if ((c->fd = usocket(SOCK_TCP)) < 0) { c->fd = -1; seterr(c, "no socket (no network?)", 0); return -1; }
    if (uconnect(c->fd, ip, port) != 0) { uclose(c->fd); c->fd = -1; seterr(c, "cannot connect to ", host); return -1; }
    begin(c, 0);
    put32(c, 196608);                         // protocol 3.0
    putstr(c, "user"); putstr(c, user);
    putstr(c, "database"); putstr(c, db);
    putstr(c, "application_name"); putstr(c, "cedb");
    put8(c, 0);
    if (pgsend(c)) return -1;
    while (1) {
        if ((typ = nextmsg(c, &b, &n)) < 0) return -1;
        if (typ == 'R') {
            code = n >= 4 ? rd32(b) : -1;
            if (code == 0) continue;                                 // AuthenticationOk
            if (code == 3) { begin(c, 'p'); putstr(c, pass); if (pgsend(c)) return -1; continue; }   // cleartext
            if (code == 5 && n >= 8) {                               // MD5: md5(md5(pass user) salt)
                ul = ustrlen(user); pl = ustrlen(pass);
                t = (char *)malloc(pl + ul + 40);
                if (!t) return lost(c, "out of memory");
                memcpy(t, pass, pl); memcpy(t + pl, user, ul);
                pgw_md5hex(t, pl + ul, h1);
                memcpy(t, h1, 32); memcpy(t + 32, b + 4, 4);
                pgw_md5hex(t, 36, h2);
                free(t);
                ustrcpy(h1, "md5"); ustrcat(h1, h2);
                begin(c, 'p'); putstr(c, h1);
                if (pgsend(c)) return -1;
                continue;
            }
            if (code == 10) return lost(c, "the server asks for SCRAM-SHA-256, which pgwire does not speak: use trust or md5 in pg_hba.conf");
            return lost(c, "the server asks for an authentication pgwire does not speak");
        }
        if (typ == 'E') { errfields(c, b, n); uclose(c->fd); c->fd = -1; return -1; }
        if (typ == 'Z') return 0;                                    // ReadyForQuery
        // ParameterStatus, BackendKeyData, NoticeResponse: nothing to keep
    }
}

// ---- the result ----
static void clearres(struct pgw *c) { c->nf = 0; c->nr = 0; c->namelen = 0; c->dlen = 0; c->tag[0] = 0; }
static int keep(struct pgw *c, char *s, int n) {
    int at, k;
    if (c->dlen + n + 1 > c->dcap) {
        k = c->dcap * 2 + n + 4096;
        if (!(c->data = grow(c->data, c->dlen, k))) { c->dcap = 0; c->dlen = 0; return -1; }
        c->dcap = k;
    }
    at = c->dlen;
    if (n) memcpy(c->data + at, s, n);
    c->data[at + n] = 0;
    c->dlen = at + n + 1;
    return at;
}
static int rowdesc(struct pgw *c, char *b, int n) {
    int k, f, l;
    char *p, *end;
    clearres(c);
    if (n < 2) return -2;
    f = rd16(b);
    p = b + 2; end = b + n;
    k = 0;
    while (k < f && p < end) {
        l = 0; while (p + l < end && p[l]) ++l;
        if (c->namelen + l + 1 > c->namecap) {
            c->names = grow(c->names, c->namelen, c->namecap * 2 + l + 256);
            if (!c->names) { c->namecap = 0; c->namelen = 0; return -1; }
            c->namecap = c->namecap * 2 + l + 256;
        }
        memcpy(c->names + c->namelen, p, l + 1);
        c->namelen = c->namelen + l + 1;
        p = p + l + 1 + 18;                        // table oid, column, type oid, size, modifier, format
        ++k;
    }
    if (k < f || p > end) return -2;               // fewer fields than it says
    c->nf = f;
    return 0;
}
// a DataRow: 0, -1 out of memory, -2 not well made (a length past its end)
static int datarow(struct pgw *c, char *b, int n) {
    int k, f, l, at;
    char *p, *end;
    if (n < 2) return -2;
    f = rd16(b);
    end = b + n;
    if (f != c->nf) { c->nf = f; }
    if ((c->nr + 1) * f > c->cellcap) {
        k = c->cellcap * 2 + f + 1024;
        c->cell = (int *)grow((char *)c->cell, c->nr * f * sizeof(int), k * sizeof(int));
        c->vlen = (int *)grow((char *)c->vlen, c->nr * f * sizeof(int), k * sizeof(int));
        if (!c->cell || !c->vlen) { c->cellcap = 0; return -1; }
        c->cellcap = k;
    }
    p = b + 2;
    k = 0;
    while (k < f) {
        if (end - p < 4) return -2;
        l = rd32(p); p = p + 4;
        if (l > end - p || l < -1) return -2;
        if (l < 0) { c->cell[c->nr * f + k] = -1; c->vlen[c->nr * f + k] = 0; }
        else {
            if ((at = keep(c, p, l)) < 0) return -1;
            c->cell[c->nr * f + k] = at; c->vlen[c->nr * f + k] = l;
            p = p + l;
        }
        ++k;
    }
    ++c->nr;
    return 0;
}

char *pgw_val(struct pgw *c, int row, int field) {
    int at;
    if (row < 0 || row >= c->nr || field < 0 || field >= c->nf) return 0;
    at = c->cell[row * c->nf + field];
    return at < 0 ? 0 : c->data + at;
}
int pgw_len(struct pgw *c, int row, int field) {
    if (row < 0 || row >= c->nr || field < 0 || field >= c->nf) return 0;
    return c->vlen[row * c->nf + field];
}
char *pgw_name(struct pgw *c, int field) {
    char *p;
    if (field < 0 || field >= c->nf) return 0;
    p = c->names;
    while (field > 0) { p = p + ustrlen(p) + 1; --field; }
    return p;
}

// the answers to what was sent, to ReadyForQuery: 0, or -1 if any was an error.
// COPY: 1 at CopyInResponse (only if COPYOK; otherwise the COPY is refused)
static int answers(struct pgw *c, int copyok) {
    char *b;
    int typ, n, bad, l;
    bad = 0;
    while (1) {
        if ((typ = nextmsg(c, &b, &n)) < 0) return -1;
        if (typ == 'T') { l = rowdesc(c, b, n); if (l == -1) return lost(c, "out of memory"); if (l) return lost(c, "a RowDescription not well made"); }
        else if (typ == 'D') { l = datarow(c, b, n); if (l == -1) return lost(c, "out of memory"); if (l) return lost(c, "a DataRow not well made"); }
        else if (typ == 'C') { l = n < 63 ? n : 63; memcpy(c->tag, b, l); c->tag[l] = 0; }
        else if (typ == 'E') { errfields(c, b, n); bad = 1; }
        else if (typ == 'G') {
            if (copyok) return 1;
            begin(c, 'f'); putstr(c, "pgw_query does not copy: pgw_copyin");
            if (pgsend(c)) return -1;
        }
        else if (typ == 'Z') return bad ? -1 : 0;
        // 'I' (an empty query), 'N' (a notice), 'S' (a parameter): nothing to keep
    }
}

int pgw_query(struct pgw *c, char *sql) {
    clearres(c);
    c->err[0] = 0;
    begin(c, 'Q'); putstr(c, sql);
    if (pgsend(c)) return -1;
    return answers(c, 0);
}

int pgw_copyin(struct pgw *c, char *sql) {
    int r;
    clearres(c);
    c->err[0] = 0;
    begin(c, 'Q'); putstr(c, sql);
    if (pgsend(c)) return -1;
    r = answers(c, 1);
    if (r == 1) return 0;
    if (r == 0) seterr(c, "not a COPY ... FROM STDIN", 0);
    return -1;
}
int pgw_copydata(struct pgw *c, char *b, int n) {
    begin(c, 'd'); putmem(c, b, n);
    return pgsend(c);
}
int pgw_copyend(struct pgw *c) {
    begin(c, 'c');
    if (pgsend(c)) return -1;
    return answers(c, 0);
}
// (anything else in the middle of a COPY, a Query among them, is a protocol error to the
// server, which then ends the connection: "protocol synchronization was lost")
int pgw_copyfail(struct pgw *c, char *why) {
    begin(c, 'f'); putstr(c, why);
    if (pgsend(c)) return -1;
    answers(c, 0);
    return -1;
}

void pgw_close(struct pgw *c) {
    if (c->fd >= 0) { begin(c, 'X'); pgsend(c); if (c->fd >= 0) uclose(c->fd); }
    c->fd = -1;
}
void pgw_free(struct pgw *c) {
    pgw_close(c);
    if (c->in) free(c->in);
    if (c->out) free(c->out);
    if (c->names) free(c->names);
    if (c->cell) free((char *)c->cell);
    if (c->vlen) free((char *)c->vlen);
    if (c->data) free(c->data);
    pgw_init(c);
}

int pgw_quote(char *out, int max, char *s) {
    int n;
    if (max < 4) return -1;
    out[0] = 'E'; out[1] = '\'';
    n = 2;
    while (*s) {
        if (n + 4 > max) return -1;
        if (*s == '\'') { out[n++] = '\''; out[n++] = '\''; }
        else if (*s == '\\') { out[n++] = '\\'; out[n++] = '\\'; }
        else out[n++] = *s;
        ++s;
    }
    out[n++] = '\'';
    out[n] = 0;
    return n;
}

static int hexv(int ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}
int pgw_unhex(char *hex, int n, char *out) {
    int k, a, b;
    if (n < 2 || hex[0] != '\\' || hex[1] != 'x' || (n & 1)) return -1;
    k = 2;
    while (k < n) {
        a = hexv(hex[k] & 255); b = hexv(hex[k + 1] & 255);
        if (a < 0 || b < 0) return -1;
        out[(k - 2) / 2] = (a << 4) | b;
        k = k + 2;
    }
    return (n - 2) / 2;
}
