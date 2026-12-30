// C4IX userland: cedb -- the code engine's database server (docs/codeengine.md,
// "cedb"). It answers CE1 requests about the builds in a store -- images,
// files, functions, their code decoded and named, source lines, references
// both ways, names -- in JSON, on TCP port 7070.
//
//   cedb on [OPTIONS]    serve now and at every boot: its line in the boot
//                        script (/etc/rc), saved (sync)
//   cedb off             stop it and take its line out
//   cedb                 whether it is on, and running
//   cedb -d [OPTIONS]    serve in the background (the boot script's line):
//                        a copy started, its task id in /tmp/cedb.pid
//   cedb -f [OPTIONS]    serve, in the foreground
//   cedb -1 [OPTIONS] REQUEST...   each request answered on standard output
// OPTIONS: -p PORT (7070), -D DIR (the store, /var/ce/db), -b BACKEND (ces1),
// -c KB (the block cache, 4096)
//
// CE1 (docs/codeengine.md): a request is a line, "VERB key=value ...", the
// values %-escaped; the answer is "STATUS LENGTH" and a newline, then LENGTH
// bytes of JSON. A connection carries one request after another. STATUS is
// HTTP's: 200, 400 for a request it cannot take, 404 for a build, image,
// file or function there is not, 500 for a store it cannot read. Any
// number of connections are served together, one request at a time.
//
// The requests are written here once, over the backend interface
// (ce_backend.h): a store is tables of records whose ids are positions, so
// another database is another backend, and the same requests run on it.
// tools/ce/ce-oracle.mjs works every answer out again from the store, in
// JavaScript, and test-ce-db compares the two.
//
// Off until turned on. It serves anyone who reaches the port what the store
// holds (programs' code and the source they came from); keep it on a
// network you trust.

#include "ce_backend.h"
#include "c4ix_net.h"
#include "pgwire.h"
// cepg.c (plan-cepg): the store in PostgreSQL
int cepg_load(struct ce_be *be, struct pgw *c, int build, int quiet);
int cepg_drop(struct pgw *c, int build, int quiet);

enum {
    PORT = 7070, O_NONBLOCK = 2048, SIGTERM = 15, SIGKILL = 9,
    OHEAD = 32, OB0 = 65536, OBMAX = 8388608, RQ = 4096, NCONN = 16, TIMEOUT = 30000,
    NARG = 16, KEYLEN = 16, ARGLEN = 1024, MAXCOUNT = 500, DEFCOUNT = 50, MAXB = 256, NODEF = -2147483647
};

char ce_err[256];
int ce_cache_kb = 4096;

static char *me = "cedb";
static char *RC = "/etc/rc";
static char *PIDF = "/tmp/cedb.pid";
static char *BIN = "/bin/cedb";
static char *DB = "/var/ce/db";
static struct ce_be *be;

int ce_ucmp(int a, int b) {
    if ((a < 0) != (b < 0)) return a < 0 ? 1 : -1;
    return a < b ? -1 : a > b ? 1 : 0;
}

static int usage() {
    ufprintf(STDERR, "usage: cedb on [-p PORT] [-D DIR] [-b BACKEND] [-c KB]   serve now and at every boot (port %d, %s)\n", PORT, DB);
    ufprintf(STDERR, "       cedb off              stop, and not at boot\n");
    ufprintf(STDERR, "       cedb                  whether it is on\n");
    ufprintf(STDERR, "       cedb -d|-f [OPTIONS]  serve, in the background or the foreground\n");
    ufprintf(STDERR, "       cedb -1 [OPTIONS] REQUEST...   the answers on standard output\n");
    ufprintf(STDERR, "       cedb load N [-D DIR] [PG]      build N of the store copied into PostgreSQL (plan-cepg)\n");
    ufprintf(STDERR, "       cedb drop N [PG]               build N taken out of PostgreSQL\n");
    ufprintf(STDERR, "       PG: -P HOST:PORT (127.0.0.1:5432) -U USER (cedb) -B DATABASE (ce)\n");
    return 2;
}

// ---- the answer: JSON into a buffer that grows, OHEAD bytes kept before it
// for "STATUS LENGTH\n" ------------------------------------------------------

static char *ob;
static int on_, ocap, ofull;

static void oput(char *s, int n) {
    char *nb;
    int c;
    if (ofull) return;
    if (on_ + n + 1 > ocap) {
        c = ocap;
        while (on_ + n + 1 > c && c < OBMAX) c = c * 2;
        if (on_ + n + 1 > c || !(nb = (char *)malloc(c))) { ofull = 1; return; }
        memcpy(nb, ob, on_);
        free(ob);
        ob = nb; ocap = c;
    }
    memcpy(ob + on_, s, n);
    on_ = on_ + n;
}
static void oc(int c) { char b[1]; b[0] = c; oput(b, 1); }
static void os(char *s) { oput(s, ustrlen(s)); }
// a comma, unless the value or member is a container's first
static void osep() { if (on_ > OHEAD && ob[on_ - 1] != '{' && ob[on_ - 1] != '[') oc(','); }
static void okey(char *k) { osep(); oc('"'); os(k); oc('"'); oc(':'); }
static void onum(long long v) {
    char d[24];
    int n;
    if (v < 0) { oc('-'); v = 0 - v; }
    n = 0;
    d[n++] = '0' + (int)(v % 10); v = v / 10;
    while (v) { d[n++] = '0' + (int)(v % 10); v = v / 10; }
    while (n) oc(d[--n]);
}
// a field as the u32 it is stored as (cedb reads them sign-extended)
static long long u32(int v) {
    long long x;
    if (v >= 0) return (long long)v;
    x = (long long)(v & 2147483647);
    return x + 1073741824 + 1073741824;
}
static void ou(int v) { onum(u32(v)); }
static void od(int v) { onum((long long)v); }
static void onone(int v) { if (v == CE_NONE) os("null"); else ou(v); }
// N bytes as a JSON string: " \ and control characters escaped, the rest as they are
static void oqn(char *s, int n) {
    int k, c;
    char e[8];
    oc('"');
    k = 0;
    while (k < n) {
        c = s[k] & 255;
        if (c == '"' || c == '\\') { oc('\\'); oc(c); }
        else if (c == 10) os("\\n");
        else if (c == 13) os("\\r");
        else if (c == 9) os("\\t");
        else if (c < 32) {
            e[0] = '\\'; e[1] = 'u'; e[2] = '0'; e[3] = '0';
            e[4] = "0123456789abcdef"[c >> 4]; e[5] = "0123456789abcdef"[c & 15]; e[6] = 0;
            os(e);
        } else oc(c);
        ++k;
    }
    oc('"');
}
static void oq(char *s) { oqn(s, ustrlen(s)); }
static void kn(char *k, int v) { okey(k); ou(v); }          // "k":u32
static void kd(char *k, int v) { okey(k); od(v); }          // "k":signed
static void kx(char *k, int v) { okey(k); onone(v); }       // "k":u32 or null
static void ks(char *k, char *s) { okey(k); oq(s); }

static char sb[1024];
// a string of the store's, quoted
static void ostr(int s) { be->str(s, sb, 1024); oq(sb); }
static void kstr(char *k, int s) { okey(k); ostr(s); }

static int ofail;                         // the answer is an error's, written
static void ostart() { on_ = OHEAD; ofull = 0; ofail = 0; }
static int fail(int status, char *msg, char *more) {
    char m[300];
    ustrcpy(m, msg);
    if (more && ustrlen(m) + ustrlen(more) < 299) ustrcat(m, more);
    ostart();
    oc('{'); ks("error", m); oc('}');
    ofail = 1;
    return status;
}

// ---- the request: its verb, and its key=value pairs -------------------------

static char verb[KEYLEN];
static int nargs, aused[NARG];
static char akey[NARG * KEYLEN], aval[NARG * ARGLEN];
static int perr;                          // a status (400) once an argument is wrong
static char pmsg[200];

static int hexv(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static void perror_(char *a, char *b, char *c) {
    if (perr) return;
    perr = 400;
    ustrcpy(pmsg, a);
    if (b) ustrcat(pmsg, b);
    if (c) ustrcat(pmsg, c);
}

// LINE (NUL-ended, no newline) into the verb and the arguments
static void parse(char *line) {
    char *p, *k, *v;
    int n, i;
    perr = 0; nargs = 0;
    p = line;
    n = 0;
    while (*p && *p != ' ' && n < KEYLEN - 1) verb[n++] = *p++;
    verb[n] = 0;
    if (*p && *p != ' ') { perror_("no such request", 0, 0); return; }
    while (*p == ' ') {
        ++p;
        if (nargs == NARG) { perror_("too many arguments", 0, 0); return; }
        k = akey + nargs * KEYLEN; v = aval + nargs * ARGLEN;
        n = 0;
        while (*p && *p != '=' && *p != ' ' && n < KEYLEN - 1) k[n++] = *p++;
        k[n] = 0;
        if (*p != '=' || !n) { perror_("not key=value: ", k, 0); return; }
        ++p;
        n = 0;
        while (*p && *p != ' ') {
            if (n == ARGLEN - 1) { perror_(k, "= is too long", 0); return; }
            if (*p == '%' && hexv(p[1]) >= 0 && hexv(p[2]) >= 0) { v[n++] = hexv(p[1]) * 16 + hexv(p[2]); p = p + 3; }
            else v[n++] = *p++;
        }
        v[n] = 0;
        i = 0;
        while (i < nargs) { if (!ustrcmp(akey + i * KEYLEN, k)) { perror_(k, " given twice", 0); return; } ++i; }
        aused[nargs] = 0;
        ++nargs;
    }
}
// argument KEY's value, or 0; marked as taken
static char *arg(char *key) {
    int i;
    i = 0;
    while (i < nargs) {
        if (!ustrcmp(akey + i * KEYLEN, key)) { aused[i] = 1; return aval + i * ARGLEN; }
        ++i;
    }
    return 0;
}
// whether argument KEY is given (not marked as taken)
static int given(char *key) {
    int i;
    i = 0;
    while (i < nargs) { if (!ustrcmp(akey + i * KEYLEN, key)) return 1; ++i; }
    return 0;
}
// a number argument (0 to 2^31 - 1); DEF if not given, which NODEF says it must be
static int num(char *key, int def) {
    char *v;
    int x, n;
    if (!(v = arg(key))) { if (def == NODEF) perror_(verb, " needs ", key); return def == NODEF ? 0 : def; }
    x = 0; n = 0;
    while (v[n] >= '0' && v[n] <= '9' && n < 10) {
        if (x > 214748364 || (x == 214748364 && v[n] > '7')) { n = 11; break; }
        x = x * 10 + (v[n] - '0');
        ++n;
    }
    if (n == 0 || n > 10 || v[n]) { perror_(key, "= is not a number", 0); return 0; }
    return x;
}
// every argument taken: 0, else 400
static int done() {
    int i;
    i = 0;
    while (i < nargs) { if (!aused[i]) perror_(verb, " takes no ", akey + i * KEYLEN); ++i; }
    return perr;
}
static int pstart, pcount;
static void page() {
    pstart = num("start", 0);
    pcount = num("count", DEFCOUNT);
    if (pcount > MAXCOUNT) perror_("count is at most 500", 0, 0);
}

// a name filter: "^abc" a prefix, else a part anywhere, "" everything
static int match(char *s, char *q) {
    int n, k;
    if (!q || !*q) return 1;
    if (q[0] == '^') return ustarts(s, q + 1);
    n = ustrlen(q);
    while (*s) {
        k = 0;
        while (k < n && s[k] == q[k]) ++k;
        if (k == n) return 1;
        ++s;
    }
    return 0;
}
// two strings' bytes in order: <0, 0, >0
static int bcmp_(char *a, char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (*a & 255) - (*b & 255);
}

// ---- searching the tables ---------------------------------------------------

// records LO..HI-1 of TABLE ordered by FIELD (u32): the first not below KEY
static int lowerf(int table, int lo, int hi, int field, int key) {
    int m, r[CE_MAXFIELDS];
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(table, m, r);
        if (ce_ucmp(r[field], key) < 0) lo = m + 1; else hi = m;
    }
    return lo;
}
// image IM's function at code offset OFF, or NONE
static int funcat(int *im, int off) {
    int lo, hi, m, r[FN_N];
    if (off < 0 || off >= im[IM_CODE] || !im[IM_NFUNC]) return CE_NONE;
    lo = im[IM_FUNC0]; hi = im[IM_FUNC0] + im[IM_NFUNC];
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(CE_FUNCS, m, r);
        if (r[FN_START] <= off) lo = m + 1; else hi = m;
    }
    return lo > im[IM_FUNC0] ? lo - 1 : CE_NONE;
}
// image IM's row (its last at or before OFF), or -1
static int rowat(int *im, int off) {
    int lo, hi, m, r[RW_N];
    lo = im[IM_ROW0]; hi = im[IM_ROW0] + im[IM_NROW];
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(CE_ROWS, m, r);
        if (r[RW_OFF] <= off) lo = m + 1; else hi = m;
    }
    return lo > im[IM_ROW0] ? lo - 1 : -1;
}
// refs-to.idx: the first reference to (KIND, TARGET) or past them, or (UPPER) the first past them
static int refsto(int kind, int target, int upper) {
    int lo, hi, m, x[1], r[RF_N], c;
    lo = 0; hi = be->count(CE_REFSTO);
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(CE_REFSTO, m, x);
        be->rec(CE_REFS, x[0], r);
        c = ce_ucmp(r[RF_KIND], kind);
        if (!c) c = ce_ucmp(r[RF_TARGET], target);
        if (c < 0 || (upper && c == 0)) lo = m + 1; else hi = m;
    }
    return lo;
}

// ---- the answers --------------------------------------------------------------

static int bid[MAXB], nbuild, build;
static int im[IM_N];

static void oref(int *r) {
    osep(); oc('{');
    kn("image", r[RF_IMAGE]); kx("from", r[RF_FROM]); kx("fromsym", r[RF_FROMSYM]); kn("at", r[RF_AT]);
    kn("kind", r[RF_KIND]); kx("target", r[RF_TARGET]); kd("delta", r[RF_DELTA]);
    oc('}');
}
static void ofunc(int *f) {
    kn("id", f[FN_ID]); kstr("name", f[FN_NAME]); kn("start", f[FN_START]); kn("words", f[FN_WORDS]);
    kx("file", f[FN_FILE]); kn("line", f[FN_LINE]); kn("endline", f[FN_ENDLINE]); kn("flags", f[FN_FLAGS]); kn("nth", f[FN_NTH]);
}
// argument KEY an image of the build, into im[]: 0, or a status
static int getimage(char *key) {
    int i;
    i = num(key, NODEF);
    if (perr) return perr;
    if (i >= be->count(CE_IMAGES) || be->rec(CE_IMAGES, i, im) < 0) { ustrcpy(pmsg, "no image "); uitoa(i, pmsg + 9); return 404; }
    return 0;
}

static int v_images() {
    char *q;
    int n, i, total;
    q = arg("q");
    page();
    if (done()) return perr;
    oc('{'); kn("build", build);
    okey("items"); oc('[');
    n = be->count(CE_IMAGES);
    total = 0;
    i = 0;
    while (i < n) {
        be->rec(CE_IMAGES, i, im);
        be->str(im[IM_PATH], sb, 1024);
        if (match(sb, q)) {
            if (total >= pstart && total < pstart + pcount) {
                osep(); oc('{');
                kn("id", im[IM_ID]); ks("path", sb); kn("size", im[IM_SIZE]); kn("crc", im[IM_CRC]); kn("bits", im[IM_BITS]);
                kn("code", im[IM_CODE]); kn("data", im[IM_DATA]); kn("memsz", im[IM_MEMSZ]); kn("entry", im[IM_ENTRY]);
                kn("funcs", im[IM_NFUNC]); kn("rows", im[IM_NROW]); kn("syms", im[IM_NSYM]); kn("refs", im[IM_NREF]);
                kn("patches", im[IM_NPATCH]); kn("files", im[IM_NFILES]);
                oc('}');
            }
            ++total;
        }
        ++i;
    }
    oc(']'); kn("total", total); kn("start", pstart); oc('}');
    return 200;
}

static int v_files() {
    int s, lo, hi, r[IF_N], f[FI_N];
    if ((s = getimage("image"))) return s;
    if (done()) return perr;
    oc('{'); kn("build", build); kn("image", im[IM_ID]);
    okey("items"); oc('[');
    lo = lowerf(CE_IMGFILES, 0, be->count(CE_IMGFILES), IF_IMAGE, im[IM_ID]);
    hi = be->count(CE_IMGFILES);
    while (lo < hi) {
        be->rec(CE_IMGFILES, lo, r);
        if (r[IF_IMAGE] != im[IM_ID]) break;
        be->rec(CE_FILES, r[IF_FILE], f);
        osep(); oc('{');
        kn("id", f[FI_ID]); kstr("path", f[FI_PATH]); kn("size", f[FI_SIZE]); kn("crc", f[FI_CRC]);
        kn("flags", f[FI_FLAGS]); kn("lines", f[FI_NLINES]);
        oc('}');
        ++lo;
    }
    oc(']'); oc('}');
    return 200;
}

// FUNCS' order: by address (id), by name, or biggest first
static int *sk1, *sk2, sortby;
static int before(int a, int b) {
    if (sortby == 1 && sk1[a] != sk1[b]) return sk1[a] < sk1[b];
    if (sortby == 2 && sk2[a] != sk2[b]) return sk2[a] > sk2[b];
    return a < b;
}
static int v_funcs() {
    char *q, *sort;
    int s, n, i, j, gap, t, *ids, total, f[FN_N];
    if ((s = getimage("image"))) return s;
    q = arg("q");
    sort = arg("sort");
    page();
    if (done()) return perr;
    sortby = 0;
    if (sort && !ustrcmp(sort, "name")) sortby = 1;
    else if (sort && !ustrcmp(sort, "size")) sortby = 2;
    else if (sort && ustrcmp(sort, "addr")) { perror_("sort is addr, name or size", 0, 0); return perr; }
    n = im[IM_NFUNC];
    ids = (int *)malloc((n + 1) * sizeof(int));
    sk1 = (int *)malloc((n + 1) * sizeof(int));
    sk2 = (int *)malloc((n + 1) * sizeof(int));
    if (!ids || !sk1 || !sk2) return fail(500, "no memory", 0);
    // the functions the filter keeps, as offsets from the image's first (keys by it)
    total = 0;
    i = 0;
    while (i < n) {
        be->rec(CE_FUNCS, im[IM_FUNC0] + i, f);
        sk1[i] = f[FN_NAME]; sk2[i] = f[FN_WORDS];
        if (!q || !*q || (be->str(f[FN_NAME], sb, 1024) >= 0 && match(sb, q))) ids[total++] = i;
        ++i;
    }
    if (sortby) {
        gap = total / 2;
        while (gap > 0) {
            i = gap;
            while (i < total) {
                t = ids[i]; j = i;
                while (j >= gap && before(t, ids[j - gap])) { ids[j] = ids[j - gap]; j = j - gap; }
                ids[j] = t;
                ++i;
            }
            gap = gap / 2;
        }
    }
    oc('{'); kn("build", build); kn("image", im[IM_ID]); kn("total", total); kn("start", pstart);
    okey("items"); oc('[');
    i = pstart;
    while (i < total && i < pstart + pcount) {
        be->rec(CE_FUNCS, im[IM_FUNC0] + ids[i], f);
        osep(); oc('{'); ofunc(f); oc('}');
        ++i;
    }
    oc(']'); oc('}');
    free((char *)ids); free((char *)sk1); free((char *)sk2);
    return 200;
}

static char tx[1024];
// FUNC id= [start= count=]: the whole listing, or (with either) COUNT
// instructions from the START'th, with "total" and "first" (START; the
// function's own "start" is its code's), and only the
// rows from the first of them to the next after them
static int v_func() {
    struct c4rx x;
    int id, k, lo, hi, end, paged, first, last, from, to, r[RW_N];
    char nm[16];
    id = num("id", NODEF);
    paged = given("start") || given("count");
    if (paged) page();
    if (done()) return perr;
    if (id >= be->count(CE_FUNCS)) return fail(404, "no function", 0);
    if (c4rx_decode(be, id, &x, 1) < 0) { c4rx_free(&x); return fail(500, "its code cannot be read", 0); }
    end = x.fr[FN_START] + x.fr[FN_WORDS];
    first = 0; last = x.n; from = x.fr[FN_START]; to = end;
    if (paged) {
        first = pstart < x.n ? pstart : x.n;
        last = pcount < x.n - first ? first + pcount : x.n;
        from = first < x.n ? x.off[first] : end;
        to = last < x.n ? x.off[last] : end;
    }
    oc('{'); kn("build", build); ofunc(x.fr); kn("image", x.fr[FN_IMAGE]);
    if (paged) { kn("total", x.n); kn("first", pstart); }
    okey("insns"); oc('[');
    k = first;
    while (k < last) {
        osep(); oc('{');
        kn("off", x.off[k]);
        ks("op", (x.flag[k] & X_WORD) ? ".word" : c4rx_opname(x.op[k], nm));
        c4rx_text(be, &x, k, tx, 1024);
        ks("text", tx);
        if (x.kind[k]) { kn("kind", x.kind[k]); kx("target", x.target[k]); kd("delta", x.delta[k]); }
        // a call c4rlink left out: the name it called, which no function has now
        if (x.kind[k] == R_STUB) kstr("name", x.target[k]);
        else if (x.flag[k] & X_LABEL) kn("label", x.target[k]);
        oc('}');
        ++k;
    }
    oc(']');
    okey("rows"); oc('[');
    lo = lowerf(CE_ROWS, x.im[IM_ROW0], x.im[IM_ROW0] + x.im[IM_NROW], RW_OFF, from);
    hi = x.im[IM_ROW0] + x.im[IM_NROW];
    while (lo < hi) {
        be->rec(CE_ROWS, lo, r);
        if (r[RW_OFF] >= to) break;
        osep(); oc('{'); kn("off", r[RW_OFF]); kx("file", r[RW_FILE]); kn("line", r[RW_LINE]); oc('}');
        ++lo;
    }
    oc(']'); oc('}');
    c4rx_free(&x);
    return 200;
}

static int v_source() {
    int id, first, count, n, a, b, len, f[FI_N];
    char *buf;
    id = num("file", NODEF);
    first = num("start", 1);
    count = num("count", MAXCOUNT);
    if (count > MAXCOUNT) perror_("count is at most 500", 0, 0);
    if (done()) return perr;
    if (id >= be->count(CE_FILES) || be->rec(CE_FILES, id, f) < 0) return fail(404, "no file", 0);
    if (!(f[FI_FLAGS] & FF_TEXT)) return fail(404, "no text stored for the file", 0);
    oc('{'); kn("build", build); kn("file", id); kstr("path", f[FI_PATH]); kn("lines", f[FI_NLINES]); kn("start", first);
    okey("text"); oc('[');
    n = first < 1 ? 1 : first;
    while (n < first + count && n <= f[FI_NLINES]) {
        a = be->line(f[FI_LINE0] + n - 1);
        b = n < f[FI_NLINES] ? be->line(f[FI_LINE0] + n) : f[FI_TEXTLEN];
        len = b - a;
        if (len < 0) len = 0;
        if (!(buf = (char *)malloc(len + 1))) return fail(500, "no memory", 0);
        len = be->text(f[FI_TEXT] + a, buf, len);
        if (len > 0 && buf[len - 1] == 10) --len;
        osep(); oqn(buf, len);
        free(buf);
        ++n;
    }
    oc(']'); oc('}');
    return 200;
}

static int v_line() {
    int file, line, img, lo, hi, m, c, x[1], r[RW_N], nx[RW_N], rows, f;
    file = num("file", NODEF);
    line = num("line", NODEF);
    img = num("image", -1);
    if (done()) return perr;
    if (file >= be->count(CE_FILES)) return fail(404, "no file", 0);
    if (img >= be->count(CE_IMAGES)) return fail(404, "no image", 0);
    // rows-line.idx: rows by (file, line, image, off)
    lo = 0; hi = be->count(CE_ROWSLINE);
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(CE_ROWSLINE, m, x);
        be->rec(CE_ROWS, x[0], r);
        c = ce_ucmp(r[RW_FILE], file);
        if (!c) c = ce_ucmp(r[RW_LINE], line);
        if (!c && img >= 0) c = ce_ucmp(r[RW_IMAGE], img);
        if (c < 0) lo = m + 1; else hi = m;
    }
    oc('{'); kn("build", build); kn("file", file); kn("line", line);
    okey("items"); oc('[');
    rows = be->count(CE_ROWS);
    hi = be->count(CE_ROWSLINE);
    while (lo < hi) {
        be->rec(CE_ROWSLINE, lo, x);
        be->rec(CE_ROWS, x[0], r);
        if (r[RW_FILE] != file || r[RW_LINE] != line || (img >= 0 && r[RW_IMAGE] != img)) break;
        be->rec(CE_IMAGES, r[RW_IMAGE], im);
        f = im[IM_CODE];
        if (x[0] + 1 < rows && be->rec(CE_ROWS, x[0] + 1, nx) == 0 && nx[RW_IMAGE] == r[RW_IMAGE]) f = nx[RW_OFF];
        osep(); oc('{');
        kn("image", r[RW_IMAGE]); kx("func", funcat(im, r[RW_OFF])); kn("from", r[RW_OFF]); kn("to", f);
        oc('}');
        ++lo;
    }
    oc(']'); oc('}');
    return 200;
}

static int v_at() {
    int s, off, k, r[RW_N];
    if ((s = getimage("image"))) return s;
    off = num("off", NODEF);
    if (done()) return perr;
    oc('{'); kn("build", build); kn("image", im[IM_ID]); kn("off", off); kx("func", funcat(im, off));
    okey("row");
    k = off < im[IM_CODE] ? rowat(im, off) : -1;
    if (k < 0) os("null");
    else { be->rec(CE_ROWS, k, r); oc('{'); kn("off", r[RW_OFF]); kx("file", r[RW_FILE]); kn("line", r[RW_LINE]); oc('}'); }
    oc('}');
    return 200;
}

static int v_refs() {
    int id, lo, hi, k, kind, f[FN_N], r[RF_N], x[1];
    id = num("func", NODEF);
    if (done()) return perr;
    if (id >= be->count(CE_FUNCS) || be->rec(CE_FUNCS, id, f) < 0) return fail(404, "no function", 0);
    be->rec(CE_IMAGES, f[FN_IMAGE], im);
    oc('{'); kn("build", build); kn("func", id);
    okey("out"); oc('[');
    lo = lowerf(CE_REFS, im[IM_REF0], im[IM_REF0] + im[IM_NREF], RF_FROM, id);
    hi = im[IM_REF0] + im[IM_NREF];
    while (lo < hi) {
        be->rec(CE_REFS, lo, r);
        if (r[RF_FROM] != id) break;
        oref(r);
        ++lo;
    }
    oc(']');
    okey("in"); oc('[');
    k = 0;
    while (k < 4) {
        kind = k == 0 ? R_CALL : k == 1 ? R_TAKEN : k == 2 ? R_CODE : R_DFUNC;
        lo = refsto(kind, id, 0);
        hi = refsto(kind, id, 1);
        while (lo < hi) { be->rec(CE_REFSTO, lo, x); be->rec(CE_REFS, x[0], r); oref(r); ++lo; }
        ++k;
    }
    oc(']'); oc('}');
    return 200;
}

static int v_xref() {
    int kind, target, lo, hi, i, r[RF_N], x[1];
    kind = num("kind", NODEF);
    target = num("target", NODEF);
    page();
    if (done()) return perr;
    lo = refsto(kind, target, 0);
    hi = refsto(kind, target, 1);
    oc('{'); kn("build", build); kn("kind", kind); kn("target", target); kn("total", hi - lo); kn("start", pstart);
    okey("items"); oc('[');
    i = lo + pstart;
    while (i < hi && i < lo + pstart + pcount) { be->rec(CE_REFSTO, i, x); be->rec(CE_REFS, x[0], r); oref(r); ++i; }
    oc(']'); oc('}');
    return 200;
}

static char *nkind[5] = { "", "image", "file", "func", "global" };
static int v_search() {
    char *q, *kind;
    int kn_, lo, hi, m, n, total, k, r[NM_N];
    q = arg("q");
    kind = arg("kind");
    page();
    if (done()) return perr;
    kn_ = 0;
    if (kind && *kind) {
        k = 1;
        while (k <= 4 && ustrcmp(kind, nkind[k])) ++k;
        if (k > 4) { perror_("kind is image, file, func or global", 0, 0); return perr; }
        kn_ = k;
    }
    n = be->count(CE_NAMES);
    lo = 0;
    // a prefix: from the first name not below it (names.idx is by the names' bytes)
    if (q && q[0] == '^' && q[1]) {
        hi = n;
        while (lo < hi) {
            m = lo + (hi - lo) / 2;
            be->rec(CE_NAMES, m, r);
            be->str(r[NM_NAME], sb, 1024);
            if (bcmp_(sb, q + 1) < 0) lo = m + 1; else hi = m;
        }
    }
    oc('{'); kn("build", build);
    okey("items"); oc('[');
    total = 0;
    while (lo < n) {
        be->rec(CE_NAMES, lo, r);
        be->str(r[NM_NAME], sb, 1024);
        if (q && q[0] == '^' && q[1] && !ustarts(sb, q + 1)) break;
        if ((!kn_ || ((r[NM_WHAT] >> 28) & 15) == kn_) && match(sb, q)) {
            if (total >= pstart && total < pstart + pcount) {
                osep(); oc('{'); ks("kind", nkind[(r[NM_WHAT] >> 28) & 15]); kn("id", r[NM_WHAT] & 268435455); ks("name", sb); oc('}');
            }
            ++total;
        }
        ++lo;
    }
    oc(']'); kn("total", total); kn("start", pstart); oc('}');
    return 200;
}

static int v_stats() {
    struct c4rx x;
    int id, s, k, n, j, t, gap, i, rows, rk, f[FN_N], r[RW_N], *pf, *pl, *ord;
    char *a1, *a2;
    a1 = arg("func"); a2 = arg("image");
    if ((a1 == 0) == (a2 == 0)) { perror_("STATS takes func= or image=", 0, 0); done(); return perr; }
    if (a2) {
        if ((s = getimage("image"))) return s;
        if (done()) return perr;
        oc('{'); kn("build", build); kn("image", im[IM_ID]);
        okey("funcs"); oc('[');
        k = 0;
        while (k < im[IM_NFUNC]) {
            if (c4rx_decode(be, im[IM_FUNC0] + k, &x, 0) < 0) { c4rx_free(&x); return fail(500, "its code cannot be read", 0); }
            osep(); oc('{'); kn("func", im[IM_FUNC0] + k); kn("insns", x.n); oc('}');
            c4rx_free(&x);
            ++k;
        }
        oc(']'); oc('}');
        return 200;
    }
    id = num("func", NODEF);
    if (done()) return perr;
    if (id >= be->count(CE_FUNCS) || be->rec(CE_FUNCS, id, f) < 0) return fail(404, "no function", 0);
    if (c4rx_decode(be, id, &x, 0) < 0) { c4rx_free(&x); return fail(500, "its code cannot be read", 0); }
    // each instruction's row: the image's last at or before it
    pf = (int *)malloc((x.n + 1) * sizeof(int));
    pl = (int *)malloc((x.n + 1) * sizeof(int));
    ord = (int *)malloc((x.n + 1) * sizeof(int));
    if (!pf || !pl || !ord) { c4rx_free(&x); return fail(500, "no memory", 0); }
    rows = x.im[IM_ROW0] + x.im[IM_NROW];
    rk = x.n ? rowat(x.im, x.off[0]) : -1;
    k = 0;
    while (k < x.n) {
        j = rk < 0 ? x.im[IM_ROW0] : rk + 1;
        while (j < rows && be->rec(CE_ROWS, j, r) == 0 && r[RW_OFF] <= x.off[k]) { rk = j; ++j; }
        if (rk >= 0) { be->rec(CE_ROWS, rk, r); pf[k] = r[RW_FILE]; pl[k] = r[RW_LINE]; }
        else { pf[k] = CE_NONE; pl[k] = 0; }
        ord[k] = k;
        ++k;
    }
    // by (file, line), then counted
    gap = x.n / 2;
    while (gap > 0) {
        i = gap;
        while (i < x.n) {
            t = ord[i]; j = i;
            while (j >= gap && (ce_ucmp(pf[t], pf[ord[j - gap]]) < 0 ||
                                (pf[t] == pf[ord[j - gap]] && ce_ucmp(pl[t], pl[ord[j - gap]]) < 0))) { ord[j] = ord[j - gap]; j = j - gap; }
            ord[j] = t;
            ++i;
        }
        gap = gap / 2;
    }
    oc('{'); kn("build", build); kn("func", id);
    okey("lines"); oc('[');
    k = 0;
    while (k < x.n) {
        n = 1;
        while (k + n < x.n && pf[ord[k + n]] == pf[ord[k]] && pl[ord[k + n]] == pl[ord[k]]) ++n;
        osep(); oc('{'); kx("file", pf[ord[k]]); kn("line", pl[ord[k]]); kn("insns", n); oc('}');
        k = k + n;
    }
    oc(']'); oc('}');
    free((char *)pf); free((char *)pl); free((char *)ord);
    c4rx_free(&x);
    return 200;
}

// ---- two builds compared (plan-cegcc C2): MATCH, CMP and OPS --------------------

// a build in the manifest
static int livebuild(int b) {
    int k;
    k = 0;
    while (k < nbuild) { if (bid[k] == b) return 1; ++k; }
    return 0;
}
// the image of the build in use whose path is PATH (images.rec is sorted by
// path bytes): its id, or -1
static char pb[1024];
static int image_by_path(char *path) {
    int lo, hi, m, c, r[IM_N];
    lo = 0; hi = be->count(CE_IMAGES);
    while (lo < hi) {
        m = lo + (hi - lo) / 2;
        be->rec(CE_IMAGES, m, r);
        be->str(r[IM_PATH], pb, 1024);
        c = bcmp_(pb, path);
        if (!c) return m;
        if (c < 0) lo = m + 1; else hi = m;
    }
    return -1;
}
// a name's length as functions are matched by it: up to its first dot, so
// that gcc's clones (f.constprop.0, f.isra.0, f.part.0, f.cold) are f's
static int basename_(char *s) {
    int n;
    n = 0;
    while (s[n] && s[n] != '.') ++n;
    return n;
}

// one image's functions, as two builds are compared by them: each one's key
// ("BASE\1FILE", FILE its source's path or empty), name, words and instructions
struct side {
    int n, *id, *words, *insns, *key, *name, *ord;
    char *pool;
    int plen, pcap;
    int image, code, data, memsz, total;
};
static struct side ca, cb, cm;
// the sides of the last CMP, kept for its next page: (build, image, other) of
// them, or cbuild -1. Builds are never rewritten, so they stay right.
static int cbuild = -1, cimage, cother;
static int spool(struct side *s, char *t, int n) {
    char *p;
    int at, c;
    if (s->plen + n + 1 > s->pcap) {
        c = s->pcap * 2 + n + 4096;
        p = malloc(c);
        if (!p) return -1;
        if (s->plen) memcpy(p, s->pool, s->plen);
        if (s->pool) free(s->pool);
        s->pool = p; s->pcap = c;
    }
    at = s->plen;
    memcpy(s->pool + at, t, n);
    s->pool[at + n] = 0;
    s->plen = at + n + 1;
    return at;
}
static void side_free(struct side *s) {
    if (s->id) { free((char *)s->id); free((char *)s->words); free((char *)s->insns); free((char *)s->key);
                 free((char *)s->name); free((char *)s->ord); }
    if (s->pool) free(s->pool);
    s->id = 0; s->pool = 0; s->n = 0; s->plen = 0; s->pcap = 0;
}
static struct side *srt;
static int keybefore(int a, int b) {
    int c;
    c = bcmp_(srt->pool + srt->key[a], srt->pool + srt->key[b]);
    return c < 0 || (c == 0 && a < b);
}
// image IM (a record of the build in use) into S; DECODE: its functions'
// instructions counted (c4rx), as STATS image= counts them. 0, or a status
static char kb[2100];
static int side_load(struct side *s, int *imr, int decode) {
    struct c4rx x;
    int k, n, b, i, j, gap, t, f[FN_N], fi[FI_N];
    side_free(s);
    n = imr[IM_NFUNC];
    s->image = imr[IM_ID]; s->code = imr[IM_CODE]; s->data = imr[IM_DATA]; s->memsz = imr[IM_MEMSZ];
    s->total = 0; s->n = n;
    s->id = (int *)malloc((n + 1) * sizeof(int)); s->words = (int *)malloc((n + 1) * sizeof(int));
    s->insns = (int *)malloc((n + 1) * sizeof(int)); s->key = (int *)malloc((n + 1) * sizeof(int));
    s->name = (int *)malloc((n + 1) * sizeof(int)); s->ord = (int *)malloc((n + 1) * sizeof(int));
    if (!s->id || !s->words || !s->insns || !s->key || !s->name || !s->ord) return fail(500, "no memory", 0);
    k = 0;
    while (k < n) {
        be->rec(CE_FUNCS, imr[IM_FUNC0] + k, f);
        s->id[k] = f[FN_ID]; s->words[k] = f[FN_WORDS]; s->ord[k] = k;
        be->str(f[FN_NAME], sb, 1024);
        if ((s->name[k] = spool(s, sb, ustrlen(sb))) < 0) return fail(500, "no memory", 0);
        b = basename_(sb);
        memcpy(kb, sb, b); kb[b] = 1; kb[b + 1] = 0;
        if (f[FN_FILE] != CE_NONE && be->rec(CE_FILES, f[FN_FILE], fi) == 0) { be->str(fi[FI_PATH], sb, 1024); ustrcat(kb, sb); }
        if ((s->key[k] = spool(s, kb, ustrlen(kb))) < 0) return fail(500, "no memory", 0);
        s->insns[k] = 0;
        if (decode) {
            if (c4rx_decode(be, f[FN_ID], &x, 0) < 0) { c4rx_free(&x); return fail(500, "its code cannot be read", 0); }
            s->insns[k] = x.n; s->total = s->total + x.n;
            c4rx_free(&x);
        }
        ++k;
    }
    // by key, then id
    srt = s;
    gap = n / 2;
    while (gap > 0) {
        i = gap;
        while (i < n) {
            t = s->ord[i]; j = i;
            while (j >= gap && keybefore(t, s->ord[j - gap])) { s->ord[j] = s->ord[j - gap]; j = j - gap; }
            s->ord[j] = t;
            ++i;
        }
        gap = gap / 2;
    }
    return 0;
}
static void osum(char *k, struct side *s) {
    okey(k); oc('{');
    kn("code", s->code); kn("data", s->data); kn("memsz", s->memsz); kn("funcs", s->n); kn("insns", s->total);
    oc('}');
}
// the functions of S in its order from *P on whose key is KEY, as a list; *P moved past them
static void ogroup(char *k, struct side *s, int *p, char *key) {
    int j;
    okey(k); oc('[');
    while (*p < s->n && !ustrcmp(s->pool + s->key[s->ord[*p]], key)) {
        j = s->ord[*p];
        osep(); oc('{');
        kn("id", s->id[j]); ks("name", s->pool + s->name[j]); kn("words", s->words[j]); kn("insns", s->insns[j]);
        oc('}');
        *p = *p + 1;
    }
    oc(']');
}

// CMP image= other= [start] [count]: the image beside the one of its path
// in build OTHER, function by function, matched by key (base name and file)
static int v_cmp() {
    int s, other, i, j, total, c, sh, r[IM_N];
    char *key, *t;
    if ((s = getimage("image"))) return s;
    other = num("other", NODEF);
    page();
    if (done()) return perr;
    if (!livebuild(other)) return fail(404, "no such build", 0);
    if (cbuild != build || cimage != im[IM_ID] || cother != other) {
        cbuild = -1;
        be->str(im[IM_PATH], kb, 1024);
        t = malloc(1100);
        if (!t) return fail(500, "no memory", 0);
        ustrcpy(t, kb);
        if ((s = side_load(&ca, im, 1))) { free(t); side_free(&ca); return s; }
        if (be->use(other) < 0) { free(t); side_free(&ca); return fail(500, "the build cannot be read: ", ce_err); }
        if ((i = image_by_path(t)) < 0) { free(t); side_free(&ca); return fail(404, "no image of that path in the other build", 0); }
        free(t);
        be->rec(CE_IMAGES, i, r);
        if ((s = side_load(&cb, r, 1))) { side_free(&ca); side_free(&cb); return s; }
        cbuild = build; cimage = im[IM_ID]; cother = other;
    }
    // the keys of both, merged in order: counted, then the page written
    oc('{'); kn("build", build); kn("image", ca.image); kn("other", other); kn("oimage", cb.image);
    osum("a", &ca); osum("b", &cb);
    total = 0; i = 0; j = 0;
    while (i < ca.n || j < cb.n) {
        if (i >= ca.n) c = 1;
        else if (j >= cb.n) c = -1;
        else c = bcmp_(ca.pool + ca.key[ca.ord[i]], cb.pool + cb.key[cb.ord[j]]);
        key = c <= 0 ? ca.pool + ca.key[ca.ord[i]] : cb.pool + cb.key[cb.ord[j]];
        if (c <= 0) while (i < ca.n && !ustrcmp(ca.pool + ca.key[ca.ord[i]], key)) ++i;
        if (c >= 0) while (j < cb.n && !ustrcmp(cb.pool + cb.key[cb.ord[j]], key)) ++j;
        ++total;
    }
    kn("total", total); kn("start", pstart);
    okey("items"); oc('[');
    total = 0; i = 0; j = 0;
    while ((i < ca.n || j < cb.n) && total < pstart + pcount) {
        if (i >= ca.n) c = 1;
        else if (j >= cb.n) c = -1;
        else c = bcmp_(ca.pool + ca.key[ca.ord[i]], cb.pool + cb.key[cb.ord[j]]);
        key = c <= 0 ? ca.pool + ca.key[ca.ord[i]] : cb.pool + cb.key[cb.ord[j]];
        if (total >= pstart) {
            sh = 0; while (key[sh] != 1) ++sh;
            osep(); oc('{');
            okey("name"); oqn(key, sh);
            okey("file"); if (key[sh + 1]) oq(key + sh + 1); else os("null");
            if (c <= 0) ogroup("a", &ca, &i, key); else { okey("a"); oc('['); oc(']'); }
            if (c >= 0) ogroup("b", &cb, &j, key); else { okey("b"); oc('['); oc(']'); }
            oc('}');
        } else {
            if (c <= 0) while (i < ca.n && !ustrcmp(ca.pool + ca.key[ca.ord[i]], key)) ++i;
            if (c >= 0) while (j < cb.n && !ustrcmp(cb.pool + cb.key[cb.ord[j]], key)) ++j;
        }
        ++total;
    }
    oc(']'); oc('}');
    return 200;
}

// MATCH image= other=: the image of the same path in build OTHER, or null.
// MATCH func= other=: the functions of build OTHER with its key, in that image
static int v_match() {
    int s, other, id, i, b, f[FN_N], fi[FI_N], r[IM_N];
    char *a1, *a2, *t;
    a1 = arg("func"); a2 = arg("image");
    if ((a1 == 0) == (a2 == 0)) { perror_("MATCH takes func= or image=", 0, 0); done(); return perr; }
    if (a2) {
        if ((s = getimage("image"))) return s;
        other = num("other", NODEF);
        if (done()) return perr;
        if (!livebuild(other)) return fail(404, "no such build", 0);
        be->str(im[IM_PATH], kb, 1024);
        t = malloc(1100); if (!t) return fail(500, "no memory", 0);
        ustrcpy(t, kb);
        if (be->use(other) < 0) { free(t); return fail(500, "the build cannot be read: ", ce_err); }
        i = image_by_path(t);
        free(t);
        oc('{'); kn("build", build); kn("image", im[IM_ID]); kn("other", other);
        okey("match"); if (i < 0) os("null"); else ou(i);
        oc('}');
        return 200;
    }
    id = num("func", NODEF);
    other = num("other", NODEF);
    if (done()) return perr;
    if (!livebuild(other)) return fail(404, "no such build", 0);
    if (id >= be->count(CE_FUNCS) || be->rec(CE_FUNCS, id, f) < 0) return fail(404, "no function", 0);
    t = malloc(3200); if (!t) return fail(500, "no memory", 0);
    be->str(f[FN_NAME], sb, 1024);
    b = basename_(sb);
    memcpy(t, sb, b); t[b] = 1; t[b + 1] = 0;
    if (f[FN_FILE] != CE_NONE && be->rec(CE_FILES, f[FN_FILE], fi) == 0) { be->str(fi[FI_PATH], sb, 1024); ustrcat(t, sb); }
    be->rec(CE_IMAGES, f[FN_IMAGE], r);
    be->str(r[IM_PATH], t + 2100, 1024);
    if (be->use(other) < 0) { free(t); return fail(500, "the build cannot be read: ", ce_err); }
    i = image_by_path(t + 2100);
    oc('{'); kn("build", build); kn("func", id); kn("other", other);
    okey("image"); if (i < 0) os("null"); else ou(i);
    okey("items"); oc('[');
    if (i >= 0) {
        be->rec(CE_IMAGES, i, r);
        if ((s = side_load(&cm, r, 0))) { free(t); side_free(&cm); return s; }
        b = 0;
        while (b < cm.n) {
            if (!ustrcmp(cm.pool + cm.key[cm.ord[b]], t)) { be->rec(CE_FUNCS, cm.id[cm.ord[b]], f); osep(); oc('{'); ofunc(f); oc('}'); }
            ++b;
        }
        side_free(&cm);
    }
    oc(']'); oc('}');
    free(t);
    return 200;
}

// OPS func=: its instructions counted by opcode, the most first (ties by name)
static int v_ops() {
    struct c4rx x;
    int id, k, j, n, t, gap, i, f[FN_N], cnt[512], nm_[512], ord[512];
    char nm[16], names[512 * 16];
    id = num("func", NODEF);
    if (done()) return perr;
    if (id >= be->count(CE_FUNCS) || be->rec(CE_FUNCS, id, f) < 0) return fail(404, "no function", 0);
    if (c4rx_decode(be, id, &x, 0) < 0) { c4rx_free(&x); return fail(500, "its code cannot be read", 0); }
    n = 0;
    k = 0;
    while (k < x.n) {
        if (x.flag[k] & X_WORD) ustrcpy(nm, ".word"); else c4rx_opname(x.op[k], nm);
        j = 0;
        while (j < n && ustrcmp(names + j * 16, nm)) ++j;
        if (j == n) { if (n == 512) { c4rx_free(&x); return fail(500, "too many opcodes", 0); } ustrcpy(names + n * 16, nm); cnt[n] = 0; ++n; }
        ++cnt[j];
        ++k;
    }
    c4rx_free(&x);
    k = 0; while (k < n) { ord[k] = k; nm_[k] = k; ++k; }
    gap = n / 2;
    while (gap > 0) {
        i = gap;
        while (i < n) {
            t = ord[i]; j = i;
            while (j >= gap && (cnt[t] > cnt[ord[j - gap]] || (cnt[t] == cnt[ord[j - gap]] && bcmp_(names + t * 16, names + ord[j - gap] * 16) < 0))) {
                ord[j] = ord[j - gap]; j = j - gap;
            }
            ord[j] = t;
            ++i;
        }
        gap = gap / 2;
    }
    oc('{'); kn("build", build); kn("func", id);
    okey("ops"); oc('[');
    k = 0;
    while (k < n) { osep(); oc('{'); ks("op", names + ord[k] * 16); kn("n", cnt[ord[k]]); oc('}'); ++k; }
    oc(']'); oc('}');
    return 200;
}

static char info[4096];
static int v_builds() {
    char *p, *q, *v;
    int k, n;
    if (done()) return perr;
    oc('{'); okey("builds"); oc('[');
    k = 0;
    while (k < nbuild) {
        osep(); oc('{'); kn("id", bid[k]);
        if ((n = be->info(bid[k], info, 4096)) > 0) {
            p = info;
            while (*p) {
                q = p;
                while (*q && *q != 10) ++q;
                v = p;
                while (v < q && *v != ':') ++v;
                if (v + 1 < q && v[1] == ' ' && v > p && !(v - p == 2 && p[0] == 'i' && p[1] == 'd')) {
                    *v = 0;
                    okey(p);
                    oqn(v + 2, q - v - 2);
                    *v = ':';
                }
                p = *q ? q + 1 : q;
            }
        }
        oc('}');
        ++k;
    }
    oc(']'); oc('}');
    return 200;
}

// LINE answered into ob (from OHEAD): its status
static int answer(char *line) {
    int k, st;
    ostart();
    parse(line);
    if (perr) return fail(perr, pmsg, 0);
    nbuild = be->builds(bid, MAXB);
    if (!ustrcmp(verb, "PING")) {
        if (done()) return fail(perr, pmsg, 0);
        oc('{'); kn("cedb", 1); ks("backend", be->name); okey("build");
        if (nbuild) ou(bid[nbuild - 1]); else os("null");
        oc('}');
        return 200;
    }
    if (!ustrcmp(verb, "BUILDS")) { st = v_builds(); return st == 200 ? st : fail(st, pmsg, 0); }
    if (ustrcmp(verb, "IMAGES") && ustrcmp(verb, "FILES") && ustrcmp(verb, "FUNCS") && ustrcmp(verb, "FUNC") &&
        ustrcmp(verb, "SOURCE") && ustrcmp(verb, "LINE") && ustrcmp(verb, "AT") && ustrcmp(verb, "REFS") &&
        ustrcmp(verb, "XREF") && ustrcmp(verb, "SEARCH") && ustrcmp(verb, "STATS") && ustrcmp(verb, "MATCH") &&
        ustrcmp(verb, "CMP") && ustrcmp(verb, "OPS"))
        return fail(400, "no such request: ", verb);
    build = num("build", nbuild ? bid[nbuild - 1] : -1);
    if (perr) return fail(perr, pmsg, 0);
    k = 0;
    while (k < nbuild && bid[k] != build) ++k;
    if (k == nbuild) return fail(404, "no such build", 0);
    if (be->use(build) < 0) return fail(500, "the build cannot be read: ", ce_err);
    if (!ustrcmp(verb, "IMAGES")) st = v_images();
    else if (!ustrcmp(verb, "FILES")) st = v_files();
    else if (!ustrcmp(verb, "FUNCS")) st = v_funcs();
    else if (!ustrcmp(verb, "FUNC")) st = v_func();
    else if (!ustrcmp(verb, "SOURCE")) st = v_source();
    else if (!ustrcmp(verb, "LINE")) st = v_line();
    else if (!ustrcmp(verb, "AT")) st = v_at();
    else if (!ustrcmp(verb, "REFS")) st = v_refs();
    else if (!ustrcmp(verb, "XREF")) st = v_xref();
    else if (!ustrcmp(verb, "SEARCH")) st = v_search();
    else if (!ustrcmp(verb, "MATCH")) st = v_match();
    else if (!ustrcmp(verb, "CMP")) st = v_cmp();
    else if (!ustrcmp(verb, "OPS")) st = v_ops();
    else st = v_stats();
    if (st == 200 && ofull) return fail(500, "the answer is longer than 8 MB", 0);
    if (st != 200 && !ofail) return fail(st, pmsg, 0);
    return st;
}

// the answer's head, "STATUS LENGTH\n", put just before it: where the whole starts
static int head(int st) {
    char h[32];
    int n, k;
    n = 0;
    uitoa(st, h);
    n = ustrlen(h);
    h[n++] = ' ';
    uitoa(on_ - OHEAD, h + n);
    n = ustrlen(h);
    h[n++] = 10;
    k = OHEAD - n;
    memcpy(ob + k, h, n);
    return k;
}

// ---- serving ----------------------------------------------------------------------

// all of LEN bytes of BUF to FD, waiting (poll) for room, or give up after
// TIMEOUT with nothing moving
static int sendall(int fd, char *buf, int len) {
    int p[3], k, last;
    last = __time();
    while (len > 0) {
        k = write(fd, buf, len);
        if (k > 0) { buf = buf + k; len = len - k; last = __time(); continue; }
        if (__time() - last >= TIMEOUT) return -1;
        p[0] = fd; p[1] = POLL_OUT; p[2] = 0;
        if (upoll(p, 1, 1000) < 0 || (p[2] & (POLL_ERR | POLL_HUP | POLL_NVAL))) return -1;
    }
    return 0;
}

static int cfd[NCONN], clen[NCONN];
static char *cbuf;

static void drop(int c) { uclose(cfd[c]); cfd[c] = -1; clen[c] = 0; }

// connection C's whole lines answered, in order: 0, or -1 if it is to be dropped
static int lines(int c) {
    char *b;
    int k, s, st;
    b = cbuf + c * RQ;
    while (1) {
        k = 0;
        while (k < clen[c] && b[k] != 10) ++k;
        if (k == clen[c]) {
            if (clen[c] == RQ) {
                st = fail(400, "the request is longer than 4096 bytes", 0);
                s = head(st);
                sendall(cfd[c], ob + s, on_ - s);
                return -1;
            }
            return 0;
        }
        b[k] = 0;
        if (k > 0 && b[k - 1] == 13) b[k - 1] = 0;
        st = answer(b);
        s = head(st);
        if (sendall(cfd[c], ob + s, on_ - s) < 0) return -1;
        memcpy(b, b + k + 1, clen[c] - k - 1);
        clen[c] = clen[c] - k - 1;
    }
    return 0;
}

static int listenon(int port) {
    int fd;
    if ((fd = usocket(SOCK_TCP)) < 0) { ufprintf(STDERR, "%s: no socket (no network in this kernel?)\n", me); return -1; }
    if (ubind(fd, port) < 0) { ufprintf(STDERR, "%s: port %d is taken\n", me, port); uclose(fd); return -1; }
    if (ulisten(fd, 8) < 0) { ufprintf(STDERR, "%s: cannot listen on %d\n", me, port); uclose(fd); return -1; }
    return fd;
}

static int serve_forever(int lfd) {
    int p[3 * (NCONN + 1)], n, c, k, ip, port, fd, got;
    cbuf = (char *)malloc(NCONN * RQ);
    if (!cbuf) { ufprintf(STDERR, "%s: no memory\n", me); return 1; }
    c = 0;
    while (c < NCONN) { cfd[c] = -1; clen[c] = 0; ++c; }
    while (1) {
        p[0] = lfd; p[1] = POLL_IN; p[2] = 0;
        n = 1;
        c = 0;
        while (c < NCONN) { if (cfd[c] >= 0) { p[3 * n] = cfd[c]; p[3 * n + 1] = POLL_IN; p[3 * n + 2] = 0; ++n; } ++c; }
        if (upoll(p, n, -1) < 0) { ufprintf(STDERR, "%s: poll failed\n", me); return 1; }
        if (p[2] & POLL_IN) {
            if ((fd = uaccept4(lfd, &ip, &port, O_NONBLOCK)) >= 0) {
                c = 0;
                while (c < NCONN && cfd[c] >= 0) ++c;
                if (c == NCONN) uclose(fd);     // full: the client finds it closed
                else { cfd[c] = fd; clen[c] = 0; }
            }
        }
        k = 1;
        while (k < n) {
            if (p[3 * k + 2]) {
                c = 0;
                while (c < NCONN && cfd[c] != p[3 * k]) ++c;
                if (c < NCONN) {
                    got = uread(cfd[c], cbuf + c * RQ + clen[c], RQ - clen[c]);
                    if (got > 0) { clen[c] = clen[c] + got; if (lines(c) < 0) drop(c); }
                    else if (got == 0 || (p[3 * k + 2] & (POLL_ERR | POLL_HUP | POLL_NVAL))) drop(c);
                }
            }
            ++k;
        }
    }
    return 0;
}

// ---- on, off, and whether it is (c4exporter.c's) ---------------------------------

static int exists(char *path) {
    int st[4];
    return ustat(path, st) == 0 && st[0] == 2;
}
static int alive(int pid) {
    int info_[TASKINFO_WORDS], i;
    char *name;
    i = 0;
    while (utaskinfo(i, info_)) {
        if (info_[0] == pid) {
            if (info_[2] == TS_ZOMBIE) return 0;
            name = (char *)(info_ + 8);
            while (*name) { if (ustarts(name, "cedb")) return 1; ++name; }
            return 0;
        }
        ++i;
    }
    return 0;
}
static int running() {
    char buf[32];
    int pid;
    if (uslurp(PIDF, buf, 32) <= 0) return 0;
    pid = uatoi(buf);
    return pid > 0 && alive(pid) ? pid : 0;
}
static int nopt;
static char *opts[8];
static int start() {
    char *av[10], pt[12];
    int pid, fd, k;
    av[0] = "cedb"; av[1] = "-f";
    k = 0;
    while (k < nopt) { av[2 + k] = opts[k]; ++k; }
    if ((pid = spawn(BIN, 2 + nopt, av)) < 0) {
        ufprintf(STDERR, "%s: cannot start %s (%s)\n", me, BIN, pid == SPAWN_NOENT ? "not there" : pid == SPAWN_NOMEM ? "no memory" :
                 pid == SPAWN_ACCES ? "not allowed" : "it will not load: dmesg says why");
        return 0;
    }
    if ((fd = uopen(PIDF, O_WR | O_CREATE | O_TRUNCATE)) >= 0) {
        uitoa(pid, pt);
        write(fd, pt, ustrlen(pt));
        write(fd, "\n", 1);
        uclose(fd);
    }
    return pid;
}
static int stop() {
    int pid, k;
    if (!(pid = running())) { uunlink(PIDF); return 0; }
    ukill(pid, SIGTERM);
    k = 0;
    while (k < 100 && alive(pid)) { umsleep(50); ++k; }
    if (alive(pid)) ukill(pid, SIGKILL);
    uunlink(PIDF);
    uprintf("%s: stopped (task %d)\n", me, pid);
    return 1;
}
static int rc_line(char *line) {
    char buf[4096], *p, *q;
    line[0] = 0;
    if (uslurp(RC, buf, 4096) <= 0) return 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (ustarts(p, "cedb ")) {
            if (q - p < 200) { memcpy(line, p, q - p); line[q - p] = 0; }
            return 1;
        }
        p = *q ? q + 1 : q;
    }
    return 0;
}
static int rc_write(char *line) {
    char buf[4096], out[4400], *p, *q, *o;
    int fd, len, other;
    if (!line && !exists(RC)) return 0;
    if ((len = uslurp(RC, buf, 4096)) < 0) { buf[0] = 0; len = 0; }
    if (len == 0)
        ustrcpy(buf, "# /etc/rc: the boot script. sh runs it at every boot, once the system's\n"
                     "# files are there (persist.c, init.c). sshd on, c4exporter on and cedb on add\n"
                     "# their lines, off takes them out (docs/c4ix-ssh.md, docs/codeengine.md).\n");
    o = out;
    other = 0;
    p = buf;
    while (*p) {
        q = p;
        while (*q && *q != '\n') ++q;
        if (!ustarts(p, "cedb ")) {
            memcpy(o, p, q - p);
            o = o + (q - p);
            *o++ = '\n';
            if (q > p && *p != '#') ++other;
        }
        p = *q ? q + 1 : q;
    }
    if (line) { o = ustpcpy(o, line); *o++ = '\n'; ++other; }
    *o = 0;
    if (!other && uunlink(RC) == 0) return 0;
    if ((fd = uopen(RC, O_WR | O_CREATE | O_TRUNCATE)) < 0) { ufprintf(STDERR, "%s: cannot write %s\n", me, RC); return -1; }
    write(fd, out, o - out);
    uclose(fd);
    return 0;
}
static void keep() {
    char *av[2], buf[512], *p;
    int pid;
    av[0] = "sync";
    av[1] = 0;
    if ((pid = spawn("/bin/sync", 1, av)) >= 0 && uwait(pid) == 0) return;
    if ((pid = uslurp("/proc/mounts", buf, 511)) > 0) {
        buf[pid] = 0;
        p = buf;
        while (*p) {
            while (*p && *p != ' ' && *p != '\n') ++p;
            if (ustarts(p, " / ")) { uprintf("%s: kept on this machine's disk, which / is\n", me); return; }
            while (*p && *p != '\n') ++p;
            if (*p) ++p;
        }
    }
    uprintf("%s: NOTE: this machine keeps nothing from one boot to the next (no drive for persist, and / is\n", me);
    uprintf("  not on a disk): the boot script's line lasts until it stops\n");
}
static int status() {
    char line[256];
    int on, pid;
    on = rc_line(line);
    pid = running();
    if (on) uprintf("%s: on at boot (%s)\n", me, line); else uprintf("%s: off at boot\n", me);
    if (pid) uprintf("%s: running, task %d\n", me, pid); else uprintf("%s: not running\n", me);
    return 0;
}

static int openstore(char *db, char *bename) {
    if (ustrcmp(bename, ce_ces1.name)) { ufprintf(STDERR, "%s: no backend %s (there is ces1)\n", me, bename); return -1; }
    be = &ce_ces1;
    if (be->open(db) < 0) { ufprintf(STDERR, "%s: %s: %s\n", me, db, ce_err); return -1; }
    ocap = OB0;
    if (!(ob = (char *)malloc(ocap))) { ufprintf(STDERR, "%s: no memory\n", me); return -1; }
    return 0;
}

// PostgreSQL's address, user and database (cedb load, drop; -b pg)
static char *pghost = "127.0.0.1", *pguser = "cedb", *pgdb = "ce";
static int pgport = 5432;
static struct pgw pgc;
static int pgopen() {
    pgw_init(&pgc);
    if (pgw_open(&pgc, pghost, pgport, pguser, pgdb, "") < 0) {
        ufprintf(STDERR, "%s: PostgreSQL at %s:%d (user %s, database %s): %s\n", me, pghost, pgport, pguser, pgdb, pgc.err);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv) {
    int k, port, mode, fd, pid, st, s, build;
    char line[300], pt[12], *db, *bename, *c;
    port = PORT; db = DB; bename = "ces1"; build = 0;
    mode = 0;
    if (argc == 1 || (argc == 2 && !ustrcmp(argv[1], "status"))) return status();
    if (!ustrcmp(argv[1], "on")) mode = 'o';
    else if (!ustrcmp(argv[1], "off")) mode = 'x';
    else if (!ustrcmp(argv[1], "-d")) mode = 'd';
    else if (!ustrcmp(argv[1], "-f")) mode = 'f';
    else if (!ustrcmp(argv[1], "-1")) mode = '1';
    else if (!ustrcmp(argv[1], "load")) mode = 'L';
    else if (!ustrcmp(argv[1], "drop")) mode = 'X';
    else return usage();
    k = 2;
    if (mode == 'L' || mode == 'X') {
        if (argc < 3 || (build = uatoi(argv[2])) < 1) return usage();
        k = 3;
    }
    nopt = 0;
    while (k < argc && argv[k][0] == '-') {
        if (k + 1 >= argc || nopt > 6) return usage();
        if (!ustrcmp(argv[k], "-p")) port = uatoi(argv[k + 1]);
        else if (!ustrcmp(argv[k], "-D")) db = argv[k + 1];
        else if (!ustrcmp(argv[k], "-b")) bename = argv[k + 1];
        else if (!ustrcmp(argv[k], "-c")) ce_cache_kb = uatoi(argv[k + 1]);
        else if (!ustrcmp(argv[k], "-P")) {
            pghost = argv[k + 1];
            c = pghost; while (*c && *c != ':') ++c;
            if (*c) { *c = 0; pgport = uatoi(c + 1); }
        }
        else if (!ustrcmp(argv[k], "-U")) pguser = argv[k + 1];
        else if (!ustrcmp(argv[k], "-B")) pgdb = argv[k + 1];
        else return usage();
        opts[nopt++] = argv[k]; opts[nopt++] = argv[k + 1];
        k = k + 2;
    }
    if (port <= 0 || port > 65535 || ce_cache_kb < 64 || pgport <= 0 || pgport > 65535) return usage();
    if ((mode == 'L' || mode == 'X') && k != argc) return usage();
    if (mode == 'L') {
        if (openstore(db, "ces1") < 0 || pgopen() < 0) return 1;
        k = cepg_load(be, &pgc, build, 0);
        pgw_free(&pgc);
        return k < 0 ? 1 : 0;
    }
    if (mode == 'X') {
        if (pgopen() < 0) return 1;
        k = cepg_drop(&pgc, build, 0);
        pgw_free(&pgc);
        return k < 0 ? 1 : 0;
    }
    if (mode == '1') {
        if (k == argc) return usage();
        if (openstore(db, bename) < 0) return 1;
        while (k < argc) {
            st = answer(argv[k]);
            s = head(st);
            write(STDOUT, ob + s, on_ - s);
            write(STDOUT, "\n", 1);
            ++k;
        }
        return 0;
    }
    if (k != argc) return usage();
    if (mode == 'f') {
        // started by root (ce start, the boot's line): its own user before the
        // store is opened or the port taken (7070 is no port of root's), or
        // nobody where /etc/passwd has no cedb. It only reads the store, which
        // stays root's (ceimport writes it): a broken server cannot change it
        if (!ugeteuid() && udropto("cedb") < 0 && udropto("nobody") < 0) {
            ufprintf(STDERR, "%s: cannot stop being root (no cedb or nobody in /etc/passwd)\n", me);
            return 1;
        }
        if (openstore(db, bename) < 0) return 1;
        if ((fd = listenon(port)) < 0) return 1;
        return serve_forever(fd);
    }
    if (mode == 'd') {
        if ((pid = running())) { ufprintf(STDERR, "%s: already running, task %d\n", me, pid); return 0; }
        if (!(pid = start())) return 1;
        ufprintf(STDERR, "%s: serving %s on TCP port %d, task %d\n", me, db, port, pid);
        return 0;
    }
    if (mode == 'x') {
        k = stop();
        if (rc_line(line)) { rc_write(0); keep(); uprintf("%s: off; not started at boot\n", me); }
        else if (!k) uprintf("%s: was off\n", me);
        return 0;
    }
    // on: the boot script's line, and the server started now
    ustrcpy(line, "cedb -d");
    k = 0;
    while (k < nopt) { ustrcat(line, " "); ustrcat(line, opts[k]); ++k; }
    if (rc_write(line) < 0) return 1;
    stop();
    if (!(pid = start())) return 1;
    umsleep(500);
    if (!alive(pid)) { ufprintf(STDERR, "%s: the server stopped at once (port %d taken? no store in %s?)\n", me, port, db); return 1; }
    keep();
    uprintf("%s: on: %s on TCP port %d (task %d), and at every boot\n", me, db, port, pid);
    return 0;
}
