// cepg.c -- the code engine's store in PostgreSQL (plan-cepg P2): the schema,
// a CES1 build copied into it (cedb load), and a build taken out (cedb drop).
// cedb -b pg (P3) answers from these tables as cedb -b ces1 answers from the
// files, so a build here is CES1's, record for record:
//   - every table has the build's id, and ids are CES1's positions;
//   - every number is CES1's u32 as the backend gives it, sign-extended from
//     32 bits (NONE is -1), in an int4;
//   - text is compared as bytes (COLLATE "C"), as CES1 sorts its strings;
//   - images, their patch tables and source texts are kept once across
//     builds, by kind, CRC and size (ce_blobparts, ce_texts);
//   - an image or a patch table is kept in parts of cepg_part bytes (1 MB;
//     cedb load --part), a row each: a 32-bit PostgreSQL cannot take a
//     26 MB value in one COPY line, nor send it back, and a request reads
//     only the parts it needs.
// The database is SQL_ASCII (cedb pg init makes it so), so a name's bytes
// past 127 are kept as they are.

#include "ce_backend.h"
#include "pgwire.h"

int cepg_schema(struct pgw *c, int what);
int cepg_load(struct ce_be *be, struct pgw *c, int build, int quiet);
int cepg_drop(struct pgw *c, int build, int quiet);

// the tables and their indexes, made if not there (cedb load: the tables first, in its
// transaction; the indexes before the data, or after it on a first load)
static char *schema[] = {
    "CREATE TABLE IF NOT EXISTS ce_builds (id int4 PRIMARY KEY, info text NOT NULL, loaded timestamptz NOT NULL DEFAULT now())",
    // a blob's part PART of PSIZE bytes (the last shorter), each row with the blob's kind, CRC and size
    "CREATE SEQUENCE IF NOT EXISTS ce_blob_ids",
    "CREATE TABLE IF NOT EXISTS ce_blobparts (id int4 NOT NULL, part int4 NOT NULL, psize int4 NOT NULL, kind int4 NOT NULL, crc int4 NOT NULL, size int4 NOT NULL,"
        " bytes bytea NOT NULL, PRIMARY KEY (id, part))",
    "ALTER TABLE ce_blobparts ALTER COLUMN bytes SET STORAGE EXTERNAL",
    "CREATE INDEX IF NOT EXISTS ce_blobparts_key ON ce_blobparts (kind, crc, size) WHERE part = 0",
    "CREATE TABLE IF NOT EXISTS ce_texts (id serial PRIMARY KEY, crc int4 NOT NULL, size int4 NOT NULL, body text NOT NULL, lines int4[] NOT NULL)",
    "CREATE INDEX IF NOT EXISTS ce_texts_key ON ce_texts (crc, size)",
    "CREATE TABLE IF NOT EXISTS ce_images (build int4 NOT NULL, id int4 NOT NULL, path text COLLATE \"C\" NOT NULL, size int4, crc int4, bits int4, code int4, data int4, memsz int4, entry int4,"
        " func0 int4, nfunc int4, row0 int4, nrow int4, sym0 int4, nsym int4, ref0 int4, nref int4, patch0 int4, npatch int4, nfiles int4, blob int4, patches int4, PRIMARY KEY (build, id))",
    "CREATE INDEX IF NOT EXISTS ce_images_path ON ce_images (build, path)",
    "CREATE TABLE IF NOT EXISTS ce_files (build int4 NOT NULL, id int4 NOT NULL, path text COLLATE \"C\" NOT NULL, size int4, crc int4, flags int4, textid int4, textlen int4, nlines int4, PRIMARY KEY (build, id))",
    "CREATE INDEX IF NOT EXISTS ce_files_path ON ce_files (build, path)",
    "CREATE TABLE IF NOT EXISTS ce_imgfiles (build int4 NOT NULL, image int4 NOT NULL, file int4 NOT NULL)",
    "CREATE INDEX IF NOT EXISTS ce_imgfiles_image ON ce_imgfiles (build, image, file)",
    "CREATE TABLE IF NOT EXISTS ce_funcs (build int4 NOT NULL, id int4 NOT NULL, image int4, start int4, words int4, name text COLLATE \"C\" NOT NULL, file int4, line int4, endline int4,"
        " flags int4, nth int4, base text COLLATE \"C\" NOT NULL, PRIMARY KEY (build, id))",
    "CREATE INDEX IF NOT EXISTS ce_funcs_image ON ce_funcs (build, image, start)",
    "CREATE INDEX IF NOT EXISTS ce_funcs_name ON ce_funcs (build, name)",
    "CREATE INDEX IF NOT EXISTS ce_funcs_base ON ce_funcs (build, image, base, file)",
    "CREATE TABLE IF NOT EXISTS ce_syms (build int4 NOT NULL, id int4 NOT NULL, image int4, name text COLLATE \"C\" NOT NULL, cls int4, attrs int4, type int4, value int4, valuehi int4, PRIMARY KEY (build, id))",
    "CREATE INDEX IF NOT EXISTS ce_syms_name ON ce_syms (build, name)",
    "CREATE TABLE IF NOT EXISTS ce_rows (build int4 NOT NULL, pos int4 NOT NULL, image int4, off int4, file int4, line int4)",
    "CREATE INDEX IF NOT EXISTS ce_rows_off ON ce_rows (build, image, off)",
    "CREATE INDEX IF NOT EXISTS ce_rows_line ON ce_rows (build, file, line)",
    "CREATE TABLE IF NOT EXISTS ce_refs (build int4 NOT NULL, pos int4 NOT NULL, image int4, fromfunc int4, fromsym int4, at int4, kind int4, target int4, delta int4)",
    "CREATE INDEX IF NOT EXISTS ce_refs_from ON ce_refs (build, image, fromfunc)",
    "CREATE INDEX IF NOT EXISTS ce_refs_to ON ce_refs (build, kind, target)",
    "CREATE TABLE IF NOT EXISTS ce_locals (build int4 NOT NULL, func int4, name text COLLATE \"C\", bpoff int4, type int4)",
    "CREATE TABLE IF NOT EXISTS ce_names (build int4 NOT NULL, pos int4 NOT NULL, name text COLLATE \"C\" NOT NULL, what int4)",
    "CREATE INDEX IF NOT EXISTS ce_names_name ON ce_names (build, name)",
    // CES1's strings that are still handles here: a reference's target to an
    // external name, from code or data, or a stub's (kinds 5, 10, 11)
    "CREATE TABLE IF NOT EXISTS ce_strs (build int4 NOT NULL, s int4 NOT NULL, name text COLLATE \"C\" NOT NULL, PRIMARY KEY (build, s))",
    0 };

int cepg_part = 1048576;                  // a blob's part, bytes (cedb load --part)
int cepg_index_first;                     // cedb load --index-first: never after the data

// WHAT 1: the tables (their primary keys with them), 2: the other indexes, 3: both
int cepg_schema(struct pgw *c, int what) {
    int k, ix;
    k = 0;
    while (schema[k]) {
        ix = ustarts(schema[k], "CREATE INDEX");
        if ((ix ? 2 : 1) & what) { if (pgw_query(c, schema[k]) < 0) return -1; }
        ++k;
    }
    return 0;
}

// ---- COPY lines, made in a buffer and sent 32 KB at a time ----
static char *cb;
static int cn, cfail, cin;                // CIN: a COPY begun and not ended (failed() gives it up)
enum { CB = 32768 };
static void cflush(struct pgw *c) {
    if (cn && !cfail && pgw_copydata(c, cb, cn) < 0) cfail = 1;
    cn = 0;
}
static void cput(struct pgw *c, char *s, int n) {
    int k;
    while (n > 0) {
        if (cn == CB) cflush(c);
        k = CB - cn < n ? CB - cn : n;
        memcpy(cb + cn, s, k);
        cn = cn + k; s = s + k; n = n - k;
    }
}
static void cch(struct pgw *c, int ch) { char b[1]; b[0] = ch; cput(c, b, 1); }
// COPY's binary format (cedb load --copy binary): each row its field count, each field its
// length and bytes (an int4 4 bytes, big-endian; text and bytea as they are), so that
// PostgreSQL parses no text. CBIN: this COPY's; CNF: its fields a row; CFRESH: at a row's start
int cepg_binary = 1;                      // (binary: 13% faster to load than text, test-ce-pg64's measure)
static int cbin, cnf, cfresh;
static void b32(struct pgw *c, int v) { char b[4]; b[0] = (v >> 24) & 255; b[1] = (v >> 16) & 255; b[2] = (v >> 8) & 255; b[3] = v & 255; cput(c, b, 4); }
static void b16(struct pgw *c, int v) { char b[2]; b[0] = (v >> 8) & 255; b[1] = v & 255; cput(c, b, 2); }
static void crow(struct pgw *c) { if (cfresh) { b16(c, cnf); cfresh = 0; } }
// a COPY begun: SQL (binary where ALLOWBIN and --copy binary), NF fields a row: 0, or -1
static int cbegin(struct pgw *c, char *sql, int nf, int allowbin) {
    char q[200];
    cbin = allowbin && cepg_binary; cnf = nf; cfresh = 1;
    ustrcpy(q, sql);
    if (cbin) ustrcat(q, " (FORMAT binary)");
    if (pgw_copyin(c, q) < 0) return -1;
    cn = 0; cfail = 0; cin = 1;
    if (cbin) { cput(c, "PGCOPY\n\377\r\n\0", 11); b32(c, 0); b32(c, 0); }
    return 0;
}
// and ended: 0, or -1
static int cend(struct pgw *c) {
    if (cbin) b16(c, -1);
    cflush(c);
    if (cfail) return -1;                 // (cin still set: failed() gives the COPY up)
    cin = 0;
    return pgw_copyend(c) < 0 ? -1 : 0;
}
// a number, signed, then the column's end (a tab, or the line's newline)
static void cnum(struct pgw *c, int v, int end) {
    char t[24], o[26];
    int n, k, neg;
    if (cbin) { crow(c); b32(c, 4); b32(c, v); if (end == '\n') cfresh = 1; return; }
    neg = v < 0; n = 0;
    if (neg) v = 0 - v;
    do { t[n++] = '0' + v % 10; v = v / 10; } while (v > 0);
    k = 0;
    if (neg) o[k++] = '-';
    while (n > 0) o[k++] = t[--n];
    o[k++] = end;
    cput(c, o, k);
}
// text, escaped for COPY's text format (backslash, tab, newline, return), then END
static void cstr(struct pgw *c, char *s, int n, int end) {
    int k;
    if (cbin) { crow(c); b32(c, n); cput(c, s, n); if (end == '\n') cfresh = 1; return; }
    k = 0;
    while (k < n) {
        if (s[k] == '\\') cput(c, "\\\\", 2);
        else if (s[k] == '\t') cput(c, "\\t", 2);
        else if (s[k] == '\n') cput(c, "\\n", 2);
        else if (s[k] == '\r') cput(c, "\\r", 2);
        else cput(c, s + k, 1);
        ++k;
    }
    cch(c, end);
}
// a NULL, then END
static void cnull(struct pgw *c, int end) {
    if (cbin) { crow(c); b32(c, -1); if (end == '\n') cfresh = 1; return; }
    cput(c, "\\N", 2); cch(c, end);
}
// a bytea field of N bytes, the row's last, begun (its bytes by chex, then cbend)
static void cbbegin(struct pgw *c, int n) { if (cbin) { crow(c); b32(c, n); } else cput(c, "\\\\x", 3); }
static void cbend(struct pgw *c) { if (cbin) cfresh = 1; else cch(c, '\n'); }
// bytes as a bytea's text in COPY ("\\x" then hex: COPY reads the backslash escaped), or as they are
static void chex(struct pgw *c, char *s, int n) {
    char h[64];
    int k, j;
    if (cbin) { cput(c, s, n); return; }
    k = 0;
    while (k < n) {
        j = 0;
        while (j < 64 && k < n) { h[j++] = "0123456789abcdef"[(s[k] >> 4) & 15]; h[j++] = "0123456789abcdef"[s[k] & 15]; ++k; }
        cput(c, h, j);
    }
}

static int say_(int quiet, char *a, char *b) {
    if (!quiet) uprintf("cedb load: %s%s\n", a, b ? b : "");
    return 0;
}
static char sb[1100];
static char num[24];
// the database's error (if any), said; a COPY begun given up (CopyFail: a query in its
// middle would end the connection), and the transaction rolled back, if the connection is
// still there
static int failed(struct pgw *c, char *what) {
    if (c->err[0]) ufprintf(STDERR, "cedb: %s: %s\n", what, c->err);
    else ufprintf(STDERR, "cedb: %s\n", what);
    if (cin && c->fd >= 0) pgw_copyfail(c, what);
    cin = 0;
    if (c->fd >= 0) pgw_query(c, "ROLLBACK");
    return -1;
}
// a query with one number in it: A N B
static int q1(struct pgw *c, char *a, int n, char *b) {
    char *s;
    int r;
    s = (char *)malloc(ustrlen(a) + ustrlen(b) + 24);
    if (!s) return -1;
    ustrcpy(s, a); uitoa(n, s + ustrlen(s)); ustrcat(s, b);
    r = pgw_query(c, s);
    free(s);
    return r;
}

// a blob of KIND (0 an image, 1 its patches) with CRC and SIZE: its id, an old one if
// the database has one; BYTES(i, buf, n) gives its bytes. KEYS: the blobs there, as
// kind crc size id quadruples, NKEYS of them
static int *keys, nkeys, keycap;
static int haveblob(int kind, int crc, int size) {
    int k;
    k = 0;
    while (k < nkeys) {
        if (keys[4 * k] == kind && keys[4 * k + 1] == crc && keys[4 * k + 2] == size) return keys[4 * k + 3];
        ++k;
    }
    return -1;
}
static int addkey(int kind, int crc, int size, int id) {
    int *n;
    if (nkeys == keycap) {
        n = (int *)malloc((keycap * 2 + 64) * 4 * sizeof(int));
        if (!n) return -1;
        if (nkeys) memcpy((char *)n, (char *)keys, nkeys * 4 * sizeof(int));
        if (keys) free((char *)keys);
        keys = n; keycap = keycap * 2 + 64;
    }
    keys[4 * nkeys] = kind; keys[4 * nkeys + 1] = crc; keys[4 * nkeys + 2] = size; keys[4 * nkeys + 3] = id;
    ++nkeys;
    return 0;
}
// the next id of SEQ: or -1
static int nextid(struct pgw *c, char *seq) {
    char q[100];
    ustrcpy(q, "SELECT nextval('"); ustrcat(q, seq); ustrcat(q, "')");
    if (pgw_query(c, q) < 0 || c->nr != 1) return -1;
    return uatoi(pgw_val(c, 0, 0));
}
// a CRC-32 (IEEE), for a patch table's key (an image's is its record's), a piece at a
// time: crc_on(crc_on(crc_on(-1 ...), S, N) ..., crc_end of it
static int crc_on(int c, char *s, int n) {
    int k, j, m;
    m = ((1 << 16) << 16) - 1;
    c = c & m;
    k = 0;
    while (k < n) {
        c = (c ^ (s[k] & 255)) & m;
        j = 0;
        while (j < 8) { if (c & 1) c = ((c >> 1) & 0x7fffffff) ^ (0xedb8 << 16 | 0x8320); else c = (c >> 1) & 0x7fffffff; c = c & m; ++j; }
        ++k;
    }
    return c;
}
static int crc_end(int c) {
    int m;
    m = ((1 << 16) << 16) - 1;
    c = (c ^ m) & m;
    if (c & (1 << 31)) c = c | (-1 << 31);
    return c;
}

// N ints ascending, in place (a shell sort, as cedb's)
static void sortints(int *a, int n) {
    int gap, i, j, t;
    gap = n / 2;
    while (gap > 0) {
        i = gap;
        while (i < n) {
            t = a[i]; j = i;
            while (j >= gap && a[j - gap] > t) { a[j] = a[j - gap]; j = j - gap; }
            a[j] = t;
            ++i;
        }
        gap = gap / 2;
    }
}

static int ptbytes(struct ce_be *be, int *r, int at, char *buf, int n);
// blob ID (KIND, CRC, SIZE bytes) into the COPY of ce_blobparts begun, a row a part of
// cepg_part bytes (one row, empty, for an empty blob): its bytes the patch table of the
// image whose record is PR, or (PR 0) image K's, made or read through BE into BUF (32 KB
// at a time). 0, or -2 (the image cannot be read)
static int putparts(struct ce_be *be, struct pgw *c, int id, int kind, int crc, int size, int k, int *pr, char *buf) {
    int part, at, n, j, t;
    part = 0; at = 0;
    do {
        n = size - at < cepg_part ? size - at : cepg_part;
        cnum(c, id, '\t'); cnum(c, part, '\t'); cnum(c, cepg_part, '\t'); cnum(c, kind, '\t'); cnum(c, crc, '\t'); cnum(c, size, '\t');
        cbbegin(c, n);
        j = 0;
        while (j < n) {
            t = n - j < 32768 ? n - j : 32768;
            t = pr ? ptbytes(be, pr, at + j, buf, t) : be->image(k, at + j, buf, t);
            if (t <= 0) return -2;
            chex(c, buf, t);
            j = j + t;
        }
        cbend(c);
        at = at + n; ++part;
    } while (at < size);
    return 0;
}
// the patch table of the image whose record is R (its run of patch.rec, 3 u32s each: addr,
// type, val, little-endian; r[IM_NPATCH] * 12 bytes): N bytes of it from byte AT (a record's
// middle, at a part's edge) into BUF, made from the records as they are asked for. How many.
// (Never the whole table in one block: 32-bit cedb on db32 failed to get one, 2.9 MB for
// build 1's biggest, in the middle of a load with most of the guest's memory free, "cedb:
// memory" -- likely the one 256 MB user window every task shares, PostgreSQL's too)
static int ptbytes(struct ce_be *be, int *r, int at, char *buf, int n) {
    char t[12];
    int j, o, k, w, v, got, p[CE_MAXFIELDS];
    if (n > r[IM_NPATCH] * 12 - at) n = r[IM_NPATCH] * 12 - at;
    got = 0;
    j = at / 12; o = at - j * 12;
    while (got < n) {
        be->rec(CE_PATCHES, r[IM_PATCH0] + j, p);
        w = 0;
        while (w < 3) {
            v = p[PT_ADDR + w];
            t[4 * w] = v & 255; t[4 * w + 1] = (v >> 8) & 255; t[4 * w + 2] = (v >> 16) & 255; t[4 * w + 3] = (v >> 24) & 255;
            ++w;
        }
        k = 12 - o < n - got ? 12 - o : n - got;
        memcpy(buf + got, t + o, k);
        got = got + k; o = 0; ++j;
    }
    return got;
}
// ... and its CRC-32, made the same way into BUF (32 KB at a time)
static int ptcrc(struct ce_be *be, int *r, char *buf) {
    int crc, at, n, t;
    n = r[IM_NPATCH] * 12;
    crc = -1;
    at = 0;
    while (at < n) {
        t = ptbytes(be, r, at, buf, n - at < 32768 ? n - at : 32768);
        crc = crc_on(crc, buf, t);
        at = at + t;
    }
    return crc_end(crc);
}
// N new ids from SEQ, in one query, into IDS: 0, or -1
static int newids(struct pgw *c, char *seq, int n, int *ids) {
    char q[160];
    int k;
    if (!n) return 0;
    ustrcpy(q, "SELECT nextval('"); ustrcat(q, seq); ustrcat(q, "') FROM generate_series(1, "); uitoa(n, q + ustrlen(q)); ustrcat(q, ")");
    if (pgw_query(c, q) < 0 || c->nr != n) return -1;
    k = 0; while (k < n) { ids[k] = uatoi(pgw_val(c, k, 0)); ++k; }
    return 0;
}
// a key's id: the database's, or (a new one's, -2 and below) the Nth of NEW's
static int realid(int id, int *nw) { return id < -1 ? nw[-2 - id] : id; }

// the plain tables: build, (a position,) then each field, a name's handle as its text
static char *tq[7] = { "COPY ce_imgfiles FROM STDIN", "COPY ce_funcs FROM STDIN", "COPY ce_syms FROM STDIN",
                       "COPY ce_rows FROM STDIN", "COPY ce_refs FROM STDIN", "COPY ce_locals FROM STDIN", "COPY ce_names FROM STDIN" };
static char *tn[7] = { "imgfiles: ", "funcs: ", "syms: ", "rows: ", "refs: ", "locals: ", "names: " };
static int tt[7] = { CE_IMGFILES, CE_FUNCS, CE_SYMS, CE_ROWS, CE_REFS, CE_LOCALS, CE_NAMES };
static int tf[7] = { IF_N, FN_N, SY_N, RW_N, RF_N, 4, NM_N };

int cepg_load(struct ce_be *be, struct pgw *c, int build, int quiet) {
    int n, k, j, t, f, r[CE_MAXFIELDS], x, pos, nn, *imblob, *impatch, *ftext, nim, nfi, id, crc, a, b, nl, *hs, later;
    int nb, *bk, *bkind, *bcrc, *bsize, *bid, nt, *tk, *tid;
    char *info, *buf;
    if (be->use(build) < 0) { ufprintf(STDERR, "cedb: build %d: %s\n", build, ce_err); return -1; }
    info = (char *)malloc(4096);
    cb = (char *)malloc(CB);
    if (!info || !cb) { ufprintf(STDERR, "cedb: no memory\n"); return -1; }
    cin = 0;
    if (be->info(build, info, 4096) < 0) { ufprintf(STDERR, "cedb: build %d: no build.txt\n", build); return -1; }
    // the tables in the load's own transaction: a table it makes, with wal_level minimal,
    // is filled with no WAL
    if (pgw_query(c, "BEGIN") < 0) return failed(c, "BEGIN");
    // (made only when one is missing: each statement is dear)
    if (pgw_query(c, "SELECT count(*) FROM pg_tables WHERE tablename IN ('ce_builds', 'ce_blobparts', 'ce_texts', 'ce_images', 'ce_files', 'ce_imgfiles',"
                     " 'ce_funcs', 'ce_syms', 'ce_rows', 'ce_refs', 'ce_locals', 'ce_names', 'ce_strs')") < 0) return failed(c, "the tables");
    if (uatoi(pgw_val(c, 0, 0)) != 13 && cepg_schema(c, 1) < 0) return failed(c, "the schema");
    if (q1(c, "SELECT 1 FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    if (c->nr) {
        ufprintf(STDERR, "cedb: build %d is in the database already; builds are never rewritten (cedb drop it first)\n", build);
        pgw_query(c, "ROLLBACK");
        return -1;
    }
    // the indexes: when they are not there yet (a first load), made after the data, a sort
    // each, not kept up row by row (cedb load --index-first: before it, as later loads)
    if (pgw_query(c, "SELECT count(*) FROM pg_indexes WHERE indexname = 'ce_rows_off'") < 0) return failed(c, "the indexes");
    later = !cepg_index_first && uatoi(pgw_val(c, 0, 0)) == 0;
    if (!later && cepg_schema(c, 2) < 0) return failed(c, "the indexes");
    // the blobs and texts there already, by key
    nkeys = 0;
    if (pgw_query(c, "SELECT kind, crc, size, id FROM ce_blobparts WHERE part = 0") < 0) return failed(c, "ce_blobparts");
    k = 0; while (k < c->nr) { addkey(uatoi(pgw_val(c, k, 0)), uatoi(pgw_val(c, k, 1)), uatoi(pgw_val(c, k, 2)), uatoi(pgw_val(c, k, 3))); ++k; }
    if (pgw_query(c, "SELECT 2, crc, size, id FROM ce_texts") < 0) return failed(c, "ce_texts");
    k = 0; while (k < c->nr) { addkey(2, uatoi(pgw_val(c, k, 1)), uatoi(pgw_val(c, k, 2)), uatoi(pgw_val(c, k, 3))); ++k; }
    nim = be->count(CE_IMAGES); nfi = be->count(CE_FILES);
    imblob = (int *)malloc((nim + 1) * sizeof(int)); impatch = (int *)malloc((nim + 1) * sizeof(int));
    ftext = (int *)malloc((nfi + 1) * sizeof(int));
    buf = (char *)malloc(65536);
    // the new blobs (two an image at most) and texts: which image or file, kind, CRC, size, id
    bk = (int *)malloc((2 * nim + 1) * sizeof(int)); bkind = (int *)malloc((2 * nim + 1) * sizeof(int));
    bcrc = (int *)malloc((2 * nim + 1) * sizeof(int)); bsize = (int *)malloc((2 * nim + 1) * sizeof(int));
    bid = (int *)malloc((2 * nim + 1) * sizeof(int));
    tk = (int *)malloc((nfi + 1) * sizeof(int)); tid = (int *)malloc((nfi + 1) * sizeof(int));
    if (!imblob || !impatch || !ftext || !buf || !bk || !bkind || !bcrc || !bsize || !bid || !tk || !tid) return failed(c, "no memory");

    // each image, and its patch table, as a blob (or the one there already): first which are
    // new (a key of its own, -2 and below, until the ids come), then their ids in one query,
    // then all of them in one COPY. A statement costs PostgreSQL far more than a row here
    nb = 0;
    k = 0;
    while (k < nim) {
        be->rec(CE_IMAGES, k, r);
        if ((id = haveblob(0, r[IM_CRC], r[IM_SIZE])) == -1) {
            id = -2 - nb; addkey(0, r[IM_CRC], r[IM_SIZE], id);
            bk[nb] = k; bkind[nb] = 0; bcrc[nb] = r[IM_CRC]; bsize[nb] = r[IM_SIZE]; ++nb;
        }
        imblob[k] = id;
        n = r[IM_NPATCH] * 12;
        crc = ptcrc(be, r, buf);
        if ((id = haveblob(1, crc, n)) == -1) {
            id = -2 - nb; addkey(1, crc, n, id);
            bk[nb] = k; bkind[nb] = 1; bcrc[nb] = crc; bsize[nb] = n; ++nb;
        }
        impatch[k] = id;
        ++k;
    }
    if (newids(c, "ce_blob_ids", nb, bid) < 0) return failed(c, "the blobs' ids");
    if (nb) {
        if (cbegin(c, "COPY ce_blobparts (id, part, psize, kind, crc, size, bytes) FROM STDIN", 7, 1) < 0) return failed(c, "COPY ce_blobparts");
        j = 0;
        while (j < nb) {
            be->rec(CE_IMAGES, bk[j], r);
            if (bkind[j] == 0) {
                if (putparts(be, c, bid[j], 0, bcrc[j], bsize[j], bk[j], 0, buf) < 0) { ufprintf(STDERR, "cedb: image %d cannot be read\n", bk[j]); return failed(c, "an image"); }
            } else putparts(be, c, bid[j], 1, bcrc[j], bsize[j], 0, r, buf);
            ++j;
        }
        if (cend(c) < 0) return failed(c, "ce_blobparts");
    }
    k = 0; while (k < nim) { imblob[k] = realid(imblob[k], bid); impatch[k] = realid(impatch[k], bid); ++k; }
    say_(quiet, "images: ", uitoa(nim, num));

    // each stored source text, once (its line starts beside it): which are new, their ids, one COPY
    nt = 0;
    k = 0;
    while (k < nfi) {
        be->rec(CE_FILES, k, r);
        ftext[k] = -1;
        if (r[FI_FLAGS] & FF_TEXT) {
            if ((id = haveblob(2, r[FI_CRC], r[FI_TEXTLEN])) == -1) { id = -2 - nt; addkey(2, r[FI_CRC], r[FI_TEXTLEN], id); tk[nt++] = k; }
            ftext[k] = id;
        }
        ++k;
    }
    if (newids(c, "ce_texts_id_seq", nt, tid) < 0) return failed(c, "the texts' ids");
    if (nt) {
        // (text always: its lines are an int4[], whose binary form is PostgreSQL's array's)
        if (cbegin(c, "COPY ce_texts (id, crc, size, body, lines) FROM STDIN", 5, 0) < 0) return failed(c, "COPY ce_texts");
        x = 0;
        while (x < nt) {
            be->rec(CE_FILES, tk[x], r);
            cnum(c, tid[x], '\t'); cnum(c, r[FI_CRC], '\t'); cnum(c, r[FI_TEXTLEN], '\t');
            j = 0;
            while (j < r[FI_TEXTLEN]) {
                t = be->text(r[FI_TEXT] + j, buf, r[FI_TEXTLEN] - j < 32768 ? r[FI_TEXTLEN] - j : 32768);
                if (t <= 0) break;
                a = 0;
                while (a < t) {                                  // escaped as cstr does, without its end
                    if (buf[a] == '\\') cput(c, "\\\\", 2);
                    else if (buf[a] == '\t') cput(c, "\\t", 2);
                    else if (buf[a] == '\n') cput(c, "\\n", 2);
                    else if (buf[a] == '\r') cput(c, "\\r", 2);
                    else cput(c, buf + a, 1);
                    ++a;
                }
                j = j + t;
            }
            cch(c, '\t'); cch(c, '{');
            nl = r[FI_NLINES];
            b = 0;
            while (b < nl) { cnum(c, be->line(r[FI_LINE0] + b), b + 1 < nl ? ',' : '}'); ++b; }
            if (!nl) cch(c, '}');
            cch(c, '\n');
            ++x;
        }
        if (cend(c) < 0) return failed(c, "ce_texts");
    }
    k = 0; while (k < nfi) { if (ftext[k] != -1) ftext[k] = realid(ftext[k], tid); ++k; }
    say_(quiet, "files: ", uitoa(nfi, num));

    // the tables, a COPY each
    if (cbegin(c, "COPY ce_images FROM STDIN", 3 + (IM_N - IM_SIZE) + 2, 1) < 0) return failed(c, "COPY ce_images");
    k = 0;
    while (k < nim) {
        be->rec(CE_IMAGES, k, r);
        cnum(c, build, '\t'); cnum(c, r[IM_ID], '\t');
        n = be->str(r[IM_PATH], sb, 1100); cstr(c, sb, n, '\t');
        j = IM_SIZE; while (j < IM_N) { cnum(c, r[j], '\t'); ++j; }
        cnum(c, imblob[k], '\t'); cnum(c, impatch[k], '\n');
        ++k;
    }
    if (cend(c) < 0) return failed(c, "ce_images");

    if (cbegin(c, "COPY ce_files FROM STDIN", 9, 1) < 0) return failed(c, "COPY ce_files");
    k = 0;
    while (k < nfi) {
        be->rec(CE_FILES, k, r);
        cnum(c, build, '\t'); cnum(c, r[FI_ID], '\t');
        n = be->str(r[FI_PATH], sb, 1100); cstr(c, sb, n, '\t');
        cnum(c, r[FI_SIZE], '\t'); cnum(c, r[FI_CRC], '\t'); cnum(c, r[FI_FLAGS], '\t');
        if (ftext[k] < 0) cnull(c, '\t'); else cnum(c, ftext[k], '\t');
        cnum(c, r[FI_TEXTLEN], '\t'); cnum(c, r[FI_NLINES], '\n');
        ++k;
    }
    if (cend(c) < 0) return failed(c, "ce_files");

    // the plain tables
    {
        x = 0;
        while (x < 7) {
            pos = tt[x] == CE_ROWS || tt[x] == CE_REFS || tt[x] == CE_NAMES;
            if (cbegin(c, tq[x], 1 + pos + tf[x] + (tt[x] == CE_FUNCS), 1) < 0) return failed(c, tq[x]);
            nn = be->count(tt[x]);
            k = 0;
            while (k < nn && !cfail) {
                be->rec(tt[x], k, r);
                cnum(c, build, '\t');
                pos = tt[x] == CE_ROWS || tt[x] == CE_REFS || tt[x] == CE_NAMES;
                if (pos) cnum(c, k, '\t');
                f = 0;
                while (f < tf[x]) {
                    // a name's handle as its text: funcs' and syms' name, locals', names'
                    if ((tt[x] == CE_FUNCS && f == FN_NAME) || (tt[x] == CE_SYMS && f == SY_NAME) || (tt[x] == CE_LOCALS && f == 1) ||
                        (tt[x] == CE_NAMES && f == NM_NAME)) {
                        n = be->str(r[f], sb, 1100);
                        cstr(c, sb, n, f + 1 < tf[x] || tt[x] == CE_FUNCS ? '\t' : '\n');
                    } else cnum(c, r[f], f + 1 < tf[x] || tt[x] == CE_FUNCS ? '\t' : '\n');
                    ++f;
                }
                // funcs: the base name, up to its first dot (gcc's clones are their function's)
                if (tt[x] == CE_FUNCS) {
                    n = be->str(r[FN_NAME], sb, 1100);
                    j = 0; while (j < n && sb[j] != '.') ++j;
                    cstr(c, sb, j, '\n');
                }
                ++k;
            }
            if (cend(c) < 0) return failed(c, tq[x]);
            say_(quiet, tn[x], uitoa(nn, num));
            ++x;
        }
    }

    // the strings references name by handle, each once
    nn = be->count(CE_REFS);
    if (!(hs = (int *)malloc((nn + 1) * sizeof(int)))) return failed(c, "no memory");
    n = 0;
    k = 0;
    while (k < nn) {
        be->rec(CE_REFS, k, r);
        if (r[RF_KIND] == R_EXTERN || r[RF_KIND] == R_DEXTERN || r[RF_KIND] == R_STUB) hs[n++] = r[RF_TARGET];
        ++k;
    }
    sortints(hs, n);
    if (cbegin(c, "COPY ce_strs (build, s, name) FROM STDIN", 3, 1) < 0) return failed(c, "COPY ce_strs");
    k = 0; j = 0;
    while (k < n) {
        if (!k || hs[k] != hs[k - 1]) {
            cnum(c, build, '\t'); cnum(c, hs[k], '\t');
            t = be->str(hs[k], sb, 1100); cstr(c, sb, t, '\n');
            ++j;
        }
        ++k;
    }
    free((char *)hs);
    if (cend(c) < 0) return failed(c, "ce_strs");
    say_(quiet, "strs: ", uitoa(j, num));

    // the build, last: it is loaded when this row is there and the transaction ends
    if (later) {
        if (cepg_schema(c, 2) < 0) return failed(c, "the indexes");
        say_(quiet, "indexes: made after the data", 0);
    }
    if (cbegin(c, "COPY ce_builds (id, info) FROM STDIN", 2, 1) < 0) return failed(c, "COPY ce_builds");
    cnum(c, build, '\t'); cstr(c, info, ustrlen(info), '\n');
    if (cend(c) < 0) return failed(c, "ce_builds");
    if (pgw_query(c, "COMMIT") < 0) return failed(c, "COMMIT");
    if (pgw_query(c, "ANALYZE") < 0) ufprintf(STDERR, "cedb: ANALYZE: %s\n", c->err);
    free(info); free(buf); free((char *)imblob); free((char *)impatch); free((char *)ftext);
    say_(quiet, "loaded build ", uitoa(build, num));
    return 0;
}

int cepg_drop(struct pgw *c, int build, int quiet) {
    static char *t[10] = { "ce_images", "ce_files", "ce_imgfiles", "ce_funcs", "ce_syms", "ce_rows", "ce_refs", "ce_locals", "ce_names", "ce_strs" };
    char q[120];
    int k;
    if (q1(c, "SELECT 1 FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    if (!c->nr) { ufprintf(STDERR, "cedb: build %d is not in the database\n", build); return -1; }
    if (pgw_query(c, "BEGIN") < 0) return failed(c, "BEGIN");
    if (q1(c, "DELETE FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    k = 0;
    while (k < 10) {
        ustrcpy(q, "DELETE FROM "); ustrcat(q, t[k]); ustrcat(q, " WHERE build = ");
        if (q1(c, q, build, "") < 0) return failed(c, t[k]);
        ++k;
    }
    // what no build uses now
    if (pgw_query(c, "DELETE FROM ce_blobparts b WHERE NOT EXISTS (SELECT 1 FROM ce_images i WHERE i.blob = b.id OR i.patches = b.id)") < 0) return failed(c, "ce_blobparts");
    if (pgw_query(c, "DELETE FROM ce_texts t WHERE NOT EXISTS (SELECT 1 FROM ce_files f WHERE f.textid = t.id)") < 0) return failed(c, "ce_texts");
    if (pgw_query(c, "COMMIT") < 0) return failed(c, "COMMIT");
    if (!quiet) uprintf("cedb drop: build %d taken out\n", build);
    return 0;
}

// ---- cedb -b pg (plan-cepg P3): the backend interface over these tables ------
//
// cedb asks PostgreSQL itself, in SQL, whatever searches a whole build
// (cedb.c's pg_ requests: IMAGES, FILES, FUNCS, SOURCE, LINE, AT, REFS, XREF,
// SEARCH), and leaves the rest -- a function's code decoded and named, STATS,
// OPS, CMP's and MATCH's sides -- to the code it shares with CES1, over this
// backend. That reads records by id as CES1's does, from what one query put
// here first:
//   - records (images, functions, files, symbols, strings), kept by build,
//     table and id, and fetched one at a time when not there;
//   - the references of the function c4rx decodes (c4rx_prep), and the rows
//     of the span cedb lists, as a window: a position before it reads as a
//     record that sorts before what is asked for, one after it as one that
//     sorts after, so that the binary searches over them find the window and
//     stop at its end;
//   - an image's bytes and its patch table, kept whole, by blob, in an LRU
//     cache of ce_cache_kb KB (cedb -c) across builds.
// A name read here is kept in this file's pool: its handle is -2 or below.
// CES1's handles (0 and up) are still what a reference to an external name
// or a stub has as its target, and ce_strs has their text.

extern int ce_cache_kb;
int pgx_connect(struct pgw *c, char *host, int port, char *user, char *db);
int pgx_query(char *sql);
struct pgw *pgx_conn();
int pgx_int(int row, int field);
void pq_start();
void pq_s(char *s);
void pq_n(int v);
void pq_q(char *s);
void pq_like(char *q);
char *pq_sql();
int pgx_prep(struct ce_be *be, int func, int *im);
int pgx_names(struct c4rx *x);
int pgx_rows(int *im, int from, int to);
int pgx_rowsupto(int *im, int off0, int last);
int pgx_imgfuncs(int *im);
int pgx_imagebypath(char *path);

static struct pgw *pxc;
static char *pxhost, *pxuser, *pxdb;
static int pxport, pxbuild = -1;

// ---- a query made a piece at a time ----
static char *qb;
static int qlen, qcap;
static void qput(char *s, int n) {
    char *nb;
    int c;
    if (qlen + n + 1 > qcap) {
        c = qcap * 2 + n + 1024;
        if (!(nb = (char *)malloc(c))) return;
        if (qlen) memcpy(nb, qb, qlen);
        if (qb) free(qb);
        qb = nb; qcap = c;
    }
    memcpy(qb + qlen, s, n);
    qlen = qlen + n;
    qb[qlen] = 0;
}
void pq_start() { qlen = 0; qput("", 0); }
void pq_s(char *s) { qput(s, ustrlen(s)); }
void pq_n(int v) {
    char t[24], o[26];
    int n, k;
    n = 0; k = 0;
    if (v < 0) { o[k++] = '-'; do { t[n++] = '0' - v % 10; v = v / 10; } while (v); }
    else do { t[n++] = '0' + v % 10; v = v / 10; } while (v);
    while (n) o[k++] = t[--n];
    qput(o, k);
}
// a string literal (E'...')
void pq_q(char *s) {
    char *t;
    int n;
    n = ustrlen(s) * 2 + 8;
    if (!(t = (char *)malloc(n))) return;
    pgw_quote(t, n, s);
    pq_s(t);
    free(t);
}
// a LIKE pattern as cedb's match() reads a filter: "^abc" a prefix, else a part anywhere
void pq_like(char *q) {
    char *t, *o;
    int pre;
    pre = q[0] == '^';
    if (pre) ++q;
    if (!(t = (char *)malloc(ustrlen(q) * 2 + 4))) return;
    o = t;
    if (!pre) *o++ = '%';
    while (*q) { if (*q == '%' || *q == '_' || *q == '\\') *o++ = '\\'; *o++ = *q++; }
    *o++ = '%'; *o = 0;
    pq_q(t);
    free(t);
}
char *pq_sql() { return qb; }

// a query; once more after making the connection again if it was lost. 0, or -1 (ce_err)
int pgx_query(char *sql) {
    if (pgw_query(pxc, sql) == 0) return 0;
    if (pxc->fd < 0 && pgw_open(pxc, pxhost, pxport, pxuser, pxdb, "") == 0 && pgw_query(pxc, sql) == 0) return 0;
    ustrcpy(ce_err, "PostgreSQL: ");
    if (ustrlen(pxc->err) < 240) ustrcat(ce_err, pxc->err);
    return -1;
}
static int pqrun() { return pgx_query(qb); }
struct pgw *pgx_conn() { return pxc; }
// a value as the int CES1 gives (sign-extended u32s fit int4); NULL is NONE
int pgx_int(int row, int field) {
    char *s;
    int v, neg;
    if (!(s = pgw_val(pxc, row, field))) return CE_NONE;
    neg = *s == '-';
    if (neg) ++s;
    v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; }
    return neg ? 0 - v : v;
}

// ---- the records kept: (build, table, id) to RS ints; names in a pool ----
enum { RS = 24, PX_STRS = CE_NTABLES, PX_MAXREC = 60000, PX_MAXPOOL = 4194304 };
static int *hb, *ht, *hid, *hv, hcap, hn;
static int *rv, rvn, rvcap;
static char *pool;
static int pooln, poolcap;

static int hslot(int b, int t, int i) { return ((b * 131 + t) * 65599 + i) & (hcap - 1); }
static int *px_find(int b, int t, int i) {
    int h;
    if (!hcap) return 0;
    h = hslot(b, t, i);
    while (hv[h] >= 0) {
        if (hid[h] == i && ht[h] == t && hb[h] == b) return rv + hv[h] * RS;
        h = (h + 1) & (hcap - 1);
    }
    return 0;
}
static void px_reset() {
    int k;
    k = 0; while (k < hcap) { hv[k] = -1; ++k; }
    hn = 0; rvn = 0; pooln = 0;
}
static int hgrow() {
    int *ob, *ot, *oi, *ov, oc, k, h, nc;
    ob = hb; ot = ht; oi = hid; ov = hv; oc = hcap;
    nc = hcap ? hcap * 2 : 4096;
    hb = (int *)malloc(nc * sizeof(int)); ht = (int *)malloc(nc * sizeof(int));
    hid = (int *)malloc(nc * sizeof(int)); hv = (int *)malloc(nc * sizeof(int));
    if (!hb || !ht || !hid || !hv) return -1;
    hcap = nc;
    k = 0; while (k < nc) { hv[k] = -1; ++k; }
    k = 0;
    while (k < oc) {
        if (ov[k] >= 0) {
            h = hslot(ob[k], ot[k], oi[k]);
            while (hv[h] >= 0) h = (h + 1) & (hcap - 1);
            hb[h] = ob[k]; ht[h] = ot[k]; hid[h] = oi[k]; hv[h] = ov[k];
        }
        ++k;
    }
    if (oc) { free((char *)ob); free((char *)ot); free((char *)oi); free((char *)ov); }
    return 0;
}
// a record kept for (B, T, I), zeroed (the one there if there is one): or 0
static int *px_add(int b, int t, int i) {
    int *r, *nr, h, k, c;
    if ((r = px_find(b, t, i))) return r;
    if ((hn + 1) * 4 > hcap * 3 && hgrow() < 0) return 0;
    if (rvn == rvcap) {
        c = rvcap * 2 + 1024;
        if (!(nr = (int *)malloc(c * RS * sizeof(int)))) return 0;
        if (rvn) memcpy((char *)nr, (char *)rv, rvn * RS * sizeof(int));
        if (rv) free((char *)rv);
        rv = nr; rvcap = c;
    }
    h = hslot(b, t, i);
    while (hv[h] >= 0) h = (h + 1) & (hcap - 1);
    hb[h] = b; ht[h] = t; hid[h] = i; hv[h] = rvn;
    ++hn;
    r = rv + rvn * RS;
    ++rvn;
    k = 0; while (k < RS) { r[k] = 0; ++k; }
    return r;
}
// S into the pool: its handle (-2 and below), or NONE
static int px_pstr(char *s) {
    char *np;
    int n, c, at;
    if (!s) s = "";
    n = ustrlen(s);
    if (pooln + n + 1 > poolcap) {
        c = poolcap * 2 + n + 65536;
        if (!(np = (char *)malloc(c))) return CE_NONE;
        if (pooln) memcpy(np, pool, pooln);
        if (pool) free(pool);
        pool = np; poolcap = c;
    }
    at = pooln;
    memcpy(pool + at, s, n + 1);
    pooln = pooln + n + 1;
    return -2 - at;
}

// a result's row as a record of table T, kept; its columns from F on in the
// order of the table's fields, a name or path as its text (the pool's handle)
static char *imcols = "id, path, size, crc, bits, code, data, memsz, entry, func0, nfunc, row0, nrow, sym0, nsym, ref0, nref, patch0, npatch, nfiles, blob, patches";
static char *fncols = "id, image, start, words, name, file, line, endline, flags, nth";
static char *ficols = "id, path, size, crc, flags, textlen, nlines";
static char *sycols = "id, image, name, cls, attrs, type, value, valuehi";
static int *px_put(int t, int row, int f) {
    int *r, k, id;
    id = pgx_int(row, f);
    if (!(r = px_add(pxbuild, t, id))) return 0;
    if (t == CE_IMAGES) {
        // IM_N fields, then (internally) its blob and its patches' blob
        k = 0;
        while (k < IM_N + 2) { r[k] = k == IM_PATH ? px_pstr(pgw_val(pxc, row, f + k)) : pgx_int(row, f + k); ++k; }
    } else if (t == CE_FUNCS) {
        k = 0;
        while (k < FN_N) { r[k] = k == FN_NAME ? px_pstr(pgw_val(pxc, row, f + k)) : pgx_int(row, f + k); ++k; }
    } else if (t == CE_FILES) {
        r[FI_ID] = id; r[FI_PATH] = px_pstr(pgw_val(pxc, row, f + 1)); r[FI_SIZE] = pgx_int(row, f + 2);
        r[FI_CRC] = pgx_int(row, f + 3); r[FI_FLAGS] = pgx_int(row, f + 4); r[FI_TEXT] = 0;
        r[FI_TEXTLEN] = pgx_int(row, f + 5); r[FI_LINE0] = 0; r[FI_NLINES] = pgx_int(row, f + 6);
    } else if (t == CE_SYMS) {
        k = 0;
        while (k < SY_N) { r[k] = k == SY_NAME ? px_pstr(pgw_val(pxc, row, f + k)) : pgx_int(row, f + k); ++k; }
    } else if (t == PX_STRS) r[0] = px_pstr(pgw_val(pxc, row, f + 1));
    return r;
}
// record I of T, of the build in use, fetched if it is not kept: or 0
static int *px_get(int t, int i) {
    int *r;
    char *cols, *tab;
    if ((r = px_find(pxbuild, t, i))) return r;
    if (t == CE_IMAGES) { cols = imcols; tab = " FROM ce_images WHERE build = "; }
    else if (t == CE_FUNCS) { cols = fncols; tab = " FROM ce_funcs WHERE build = "; }
    else if (t == CE_FILES) { cols = ficols; tab = " FROM ce_files WHERE build = "; }
    else if (t == CE_SYMS) { cols = sycols; tab = " FROM ce_syms WHERE build = "; }
    else if (t == PX_STRS) { cols = "s, name"; tab = " FROM ce_strs WHERE build = "; }
    else return 0;
    pq_start(); pq_s("SELECT "); pq_s(cols); pq_s(tab); pq_n(pxbuild);
    pq_s(t == PX_STRS ? " AND s = " : " AND id = "); pq_n(i);
    if (pqrun() < 0 || pxc->nr != 1) return 0;
    return px_put(t, 0, 0);
}

// ---- the windows: a function's references, a span's rows ----
static int *fwv, fwcap, fwa, fwn, fwless, fwmore;     // RF_N ints a reference
static int *rwv, rwcap, rwa, rwn, rwless, rwmore;     // RW_N ints a row
static int wgrow(int **v, int *cap, int n, int w) {
    if (n <= *cap) return 0;
    if (*v) free((char *)*v);
    *cap = n + 256;
    *v = (int *)malloc(*cap * w * sizeof(int));
    return *v ? 0 : -1;
}
int pgx_prep(struct ce_be *be, int func, int *im) {
    int k, f;
    pq_start(); pq_s("SELECT pos, image, fromfunc, fromsym, at, kind, target, delta FROM ce_refs WHERE build = "); pq_n(pxbuild);
    pq_s(" AND image = "); pq_n(im[IM_ID]); pq_s(" AND fromfunc = "); pq_n(func); pq_s(" ORDER BY pos");
    if (pqrun() < 0 || wgrow(&fwv, &fwcap, pxc->nr, RF_N) < 0) return -1;
    fwn = pxc->nr;
    fwa = fwn ? pgx_int(0, 0) : im[IM_REF0];
    fwless = func > 0 ? func - 1 : 0; fwmore = func + 1;
    k = 0;
    while (k < fwn) { f = 0; while (f < RF_N) { fwv[k * RF_N + f] = pgx_int(k, f + 1); ++f; } ++k; }
    return 0;
}
static int rowswin(int *im) {
    int k, f;
    if (pqrun() < 0 || wgrow(&rwv, &rwcap, pxc->nr, RW_N) < 0) return -1;
    rwn = pxc->nr;
    rwa = rwn ? pgx_int(0, 0) : im[IM_ROW0];
    k = 0;
    while (k < rwn) { f = 0; while (f < RW_N) { rwv[k * RW_N + f] = pgx_int(k, f + 1); ++f; } ++k; }
    return 0;
}
// image IM's rows from offset FROM to before TO (FUNC's)
int pgx_rows(int *im, int from, int to) {
    pq_start(); pq_s("SELECT pos, image, off, file, line FROM ce_rows WHERE build = "); pq_n(pxbuild);
    pq_s(" AND image = "); pq_n(im[IM_ID]); pq_s(" AND off >= "); pq_n(from); pq_s(" AND off < "); pq_n(to);
    pq_s(" ORDER BY pos");
    rwless = from > 0 ? from - 1 : 0; rwmore = to;
    return rowswin(im);
}
// image IM's rows from its last at or before OFF0, up to those at LAST (STATS func=)
int pgx_rowsupto(int *im, int off0, int last) {
    pq_start(); pq_s("SELECT pos, image, off, file, line FROM ce_rows WHERE build = "); pq_n(pxbuild);
    pq_s(" AND image = "); pq_n(im[IM_ID]); pq_s(" AND off <= "); pq_n(last);
    pq_s(" AND pos >= coalesce((SELECT pos FROM ce_rows WHERE build = "); pq_n(pxbuild);
    pq_s(" AND image = "); pq_n(im[IM_ID]); pq_s(" AND off <= "); pq_n(off0);
    pq_s(" ORDER BY off DESC, pos DESC LIMIT 1), -1) ORDER BY pos");
    rwless = 0; rwmore = last + 1;
    return rowswin(im);
}

// every function of image IM, with its file: kept (STATS image=, CMP, MATCH)
int pgx_imgfuncs(int *im) {
    int k;
    pq_start(); pq_s("SELECT f.id, f.image, f.start, f.words, f.name, f.file, f.line, f.endline, f.flags, f.nth,"
                     " fi.id, fi.path, fi.size, fi.crc, fi.flags, fi.textlen, fi.nlines"
                     " FROM ce_funcs f LEFT JOIN ce_files fi ON fi.build = f.build AND fi.id = f.file WHERE f.build = ");
    pq_n(pxbuild); pq_s(" AND f.id >= "); pq_n(im[IM_FUNC0]); pq_s(" AND f.id < "); pq_n(im[IM_FUNC0] + im[IM_NFUNC]);
    if (pqrun() < 0) return -1;
    k = 0;
    while (k < pxc->nr) {
        if (!px_find(pxbuild, CE_FUNCS, pgx_int(k, 0)) && !px_put(CE_FUNCS, k, 0)) return -1;
        if (pgw_val(pxc, k, 10) && !px_find(pxbuild, CE_FILES, pgx_int(k, 10)) && !px_put(CE_FILES, k, 10)) return -1;
        ++k;
    }
    return 0;
}

// what a decoded function's operands name -- functions, symbols, strings --
// fetched in one query, so that c4rx_text finds them kept
static int *nl;
static int nlcap;
static int idlist(struct c4rx *x, int want, int t) {
    int k, n, kind, j, tg;
    n = 0;
    k = 0;
    while (k < x->n) {
        kind = x->kind[k]; tg = x->target[k];
        j = (kind == R_CALL || kind == R_TAKEN || kind == R_CODE) ? CE_FUNCS : kind == R_GLOBAL ? CE_SYMS :
            (kind == R_EXTERN || kind == R_STUB) ? PX_STRS : -1;
        if (j == want && tg != CE_NONE && !px_find(pxbuild, t, tg)) nl[n++] = tg;
        ++k;
    }
    sortints(nl, n);
    if (!n) return 0;
    pq_s(" = ANY ('{");
    k = 0;
    while (k < n) { if (!k || nl[k] != nl[k - 1]) { if (k) pq_s(","); pq_n(nl[k]); } ++k; }
    pq_s("}')");
    return n;
}
int pgx_names(struct c4rx *x) {
    int k, any, at, t, f, *r;
    if (wgrow(&nl, &nlcap, x->n, 1) < 0) return -1;
    pq_start();
    any = 0;
    // funcs, syms and strs, as (table, id, name, then their fields) with as many columns each
    at = qlen;
    pq_s("SELECT 0, id, name, image, start, words, file, line, endline, flags, nth FROM ce_funcs WHERE build = "); pq_n(pxbuild); pq_s(" AND id");
    if (idlist(x, CE_FUNCS, CE_FUNCS)) any = 1; else { qlen = at; qb[qlen] = 0; }
    at = qlen;
    if (any) pq_s(" UNION ALL ");
    pq_s("SELECT 1, id, name, image, cls, attrs, type, value, valuehi, 0, 0 FROM ce_syms WHERE build = "); pq_n(pxbuild); pq_s(" AND id");
    if (idlist(x, CE_SYMS, CE_SYMS)) any = 1; else { qlen = at; qb[qlen] = 0; }
    at = qlen;
    if (any) pq_s(" UNION ALL ");
    pq_s("SELECT 2, s, name, 0, 0, 0, 0, 0, 0, 0, 0 FROM ce_strs WHERE build = "); pq_n(pxbuild); pq_s(" AND s");
    if (idlist(x, PX_STRS, PX_STRS)) any = 1; else { qlen = at; qb[qlen] = 0; }
    if (!any) return 0;
    if (pqrun() < 0) return -1;
    k = 0;
    while (k < pxc->nr) {
        t = pgx_int(k, 0);
        if (t == 0) {
            // the columns in fncols' order: id, image, start, words, name, ...
            if (!(r = px_add(pxbuild, CE_FUNCS, pgx_int(k, 1)))) return -1;
            r[FN_ID] = pgx_int(k, 1); r[FN_NAME] = px_pstr(pgw_val(pxc, k, 2)); r[FN_IMAGE] = pgx_int(k, 3);
            r[FN_START] = pgx_int(k, 4); r[FN_WORDS] = pgx_int(k, 5); r[FN_FILE] = pgx_int(k, 6); r[FN_LINE] = pgx_int(k, 7);
            r[FN_ENDLINE] = pgx_int(k, 8); r[FN_FLAGS] = pgx_int(k, 9); r[FN_NTH] = pgx_int(k, 10);
        } else if (t == 1) {
            if (!(r = px_add(pxbuild, CE_SYMS, pgx_int(k, 1)))) return -1;
            r[SY_ID] = pgx_int(k, 1); r[SY_NAME] = px_pstr(pgw_val(pxc, k, 2));
            f = 3; while (f < 9) { r[f == 3 ? SY_IMAGE : f - 1] = pgx_int(k, f); ++f; }
        } else {
            if (!(r = px_add(pxbuild, PX_STRS, pgx_int(k, 1)))) return -1;
            r[0] = px_pstr(pgw_val(pxc, k, 2));
        }
        ++k;
    }
    return 0;
}

// the image of the build in use whose path is PATH: its id, or -1
int pgx_imagebypath(char *path) {
    pq_start(); pq_s("SELECT "); pq_s(imcols); pq_s(" FROM ce_images WHERE build = "); pq_n(pxbuild);
    pq_s(" AND path = "); pq_q(path); pq_s(" ORDER BY id LIMIT 1");
    if (pqrun() < 0 || pxc->nr != 1) return -1;
    px_put(CE_IMAGES, 0, 0);
    return pgx_int(0, 0);
}

// ---- the blobs: images and patch tables, a slice at a time, LRU ----
// A slice kept is (blob, its start in the blob, its bytes): SLICE bytes of a part, from a
// multiple of SLICE in it (all of a part smaller). A blob's part size is its rows' psize, which
// the query divides by, so that the part holding any offset is one row, and substring takes
// the slice from it (cheap: STORAGE EXTERNAL). A function's code is a few hundred bytes; a
// whole 1 MB part was 2 MB of hex to send and decode, and four of them filled the cache.
enum { SLICE = 65536 };
enum { NBLOB = 256 };
static int blid[NBLOB], blat[NBLOB], blsz[NBLOB], bltick[NBLOB], nblob, btick, btotal;
static char *bldat[NBLOB];
// the part of blob ID holding byte OFF: its bytes, *AT its start in the blob, *LEN them: or 0
static char *px_part(int id, int off, int *at, int *len) {
    int k, old, n, l;
    char *v, *d;
    k = 0;
    while (k < nblob) {
        if (blid[k] == id && off >= blat[k] && (off < blat[k] + blsz[k] || (off == 0 && blsz[k] == 0))) {
            bltick[k] = ++btick; *at = blat[k]; *len = blsz[k]; return bldat[k];
        }
        ++k;
    }
    pq_start(); pq_s("SELECT part * psize + ("); pq_n(off); pq_s(" - part * psize) / "); pq_n(SLICE); pq_s(" * "); pq_n(SLICE);
    pq_s(", substring(bytes FROM ("); pq_n(off); pq_s(" - part * psize) / "); pq_n(SLICE); pq_s(" * "); pq_n(SLICE); pq_s(" + 1 FOR "); pq_n(SLICE);
    pq_s(") FROM ce_blobparts WHERE id = "); pq_n(id); pq_s(" AND part = "); pq_n(off); pq_s(" / psize");
    if (pqrun() < 0 || pxc->nr != 1 || !(v = pgw_val(pxc, 0, 1))) return 0;
    l = pgw_len(pxc, 0, 1);
    n = (l - 2) / 2;
    // room: the least lately used given back (all of them, for a part bigger than the cache)
    while (nblob && (nblob == NBLOB || btotal + n > ce_cache_kb * 1024)) {
        old = 0; k = 1;
        while (k < nblob) { if (bltick[k] < bltick[old]) old = k; ++k; }
        free(bldat[old]); btotal = btotal - blsz[old];
        --nblob;
        blid[old] = blid[nblob]; blat[old] = blat[nblob]; blsz[old] = blsz[nblob]; bltick[old] = bltick[nblob]; bldat[old] = bldat[nblob];
    }
    if (!(d = (char *)malloc(n + 1))) return 0;
    if (pgw_unhex(v, l, d) != n) { free(d); return 0; }
    blid[nblob] = id; blat[nblob] = pgx_int(0, 0); blsz[nblob] = n; bltick[nblob] = ++btick; bldat[nblob] = d;
    ++nblob;
    btotal = btotal + n;
    *at = blat[nblob - 1]; *len = n;
    return d;
}
// N bytes of blob ID (SIZE bytes) from OFF into BUF, across its parts: how many
static int px_bytes(int id, int size, int off, char *buf, int n) {
    int got, at, len, k;
    char *b;
    if (off < 0) return 0;
    if (n > size - off) n = size - off;
    got = 0;
    while (got < n) {
        if (!(b = px_part(id, off + got, &at, &len))) break;
        k = at + len - (off + got);
        if (k <= 0) break;
        if (k > n - got) k = n - got;
        memcpy(buf + got, b + (off + got - at), k);
        got = got + k;
    }
    return got;
}

// ---- the builds ----
enum { PB = 256 };
static int pbid[PB], pbcnt[PB], npb;
static char pbstamp[PB * 40];
static int *pbcounts;                     // CE_NTABLES each
static char *pbinfo[PB];
static int pbat(int b) { int k; k = 0; while (k < npb && pbid[k] != b) ++k; return k < npb ? k : -1; }

static int pgx_open(char *db) {
    if (!pxc || pxc->fd < 0) { ustrcpy(ce_err, "no connection to PostgreSQL"); return -1; }
    if (pgx_query("SELECT 1 FROM ce_builds, ce_strs WHERE false") < 0) {
        ustrcpy(ce_err, "no code engine tables of plan-cepg P3 in the database: cedb load makes them");
        return -1;
    }
    if (!pbcounts && !(pbcounts = (int *)malloc(PB * CE_NTABLES * sizeof(int)))) { ustrcpy(ce_err, "no memory"); return -1; }
    return 0;
}
int pgx_connect(struct pgw *c, char *host, int port, char *user, char *db) {
    pxc = c; pxhost = host; pxport = port; pxuser = user; pxdb = db;
    c4rx_prep = pgx_prep;
    return 0;
}
// the builds, with when each was loaded: one dropped, or loaded again, and what is kept goes
static int pgx_builds(int *ids, int max) {
    int k, n, j, changed;
    char *s;
    // the database not there: the builds it had, so that requests say why they fail
    if (pgx_query("SELECT id, loaded FROM ce_builds ORDER BY id") < 0) {
        k = 0; while (k < npb && k < max) { ids[k] = pbid[k]; ++k; }
        return k;
    }
    n = pxc->nr < max ? pxc->nr : max;
    changed = n != npb;
    k = 0;
    while (k < n && !changed) {
        s = pgw_val(pxc, k, 1);
        if (pbid[k] != pgx_int(k, 0) || ustrlen(s) > 38 || ustrcmp(pbstamp + k * 40, s)) changed = 1;
        ++k;
    }
    if (changed) {
        j = 0; while (j < npb) { if (pbinfo[j]) free(pbinfo[j]); pbinfo[j] = 0; ++j; }
        k = 0;
        while (k < n) {
            pbid[k] = pgx_int(k, 0); pbcnt[k] = 0; pbinfo[k] = 0;
            s = pgw_val(pxc, k, 1);
            if (ustrlen(s) > 38) s = "";
            ustrcpy(pbstamp + k * 40, s);
            ++k;
        }
        npb = n;
        px_reset();
        ++ce_gen;
    }
    k = 0; while (k < n) { ids[k] = pbid[k]; ++k; }
    // what is kept, kept to a size: given back between requests (this is at each one's start)
    if (rvn > PX_MAXREC || pooln > PX_MAXPOOL) px_reset();
    return n;
}
static int pgx_info(int build, char *buf, int max) {
    int k, n;
    char *v;
    if ((k = pbat(build)) < 0) return -1;
    if (!pbinfo[k]) {
        pq_start(); pq_s("SELECT info FROM ce_builds WHERE id = "); pq_n(build);
        if (pqrun() < 0 || pxc->nr != 1 || !(v = pgw_val(pxc, 0, 0))) return -1;
        if (!(pbinfo[k] = (char *)malloc(ustrlen(v) + 1))) return -1;
        ustrcpy(pbinfo[k], v);
    }
    n = ustrlen(pbinfo[k]);
    if (n > max - 1) n = max - 1;
    memcpy(buf, pbinfo[k], n);
    buf[n] = 0;
    return n;
}
static int pgx_use(int build) {
    int k, *c;
    if ((k = pbat(build)) < 0) { ustrcpy(ce_err, "no such build in the database"); return -1; }
    pxbuild = build;
    if (pbcnt[k]) return 0;
    pq_start();
    pq_s("SELECT (SELECT count(*) FROM ce_images WHERE build = "); pq_n(build);
    pq_s("), (SELECT count(*) FROM ce_files WHERE build = "); pq_n(build);
    pq_s("), (SELECT count(*) FROM ce_imgfiles WHERE build = "); pq_n(build);
    pq_s("), sum(nfunc), sum(nsym), sum(nrow), sum(nref), sum(npatch), (SELECT count(*) FROM ce_locals WHERE build = "); pq_n(build);
    pq_s("), (SELECT count(*) FROM ce_names WHERE build = "); pq_n(build);
    pq_s(") FROM ce_images WHERE build = "); pq_n(build);
    if (pqrun() < 0 || pxc->nr != 1) return -1;
    c = pbcounts + k * CE_NTABLES;
    c[CE_IMAGES] = pgx_int(0, 0); c[CE_FILES] = pgx_int(0, 1); c[CE_IMGFILES] = pgx_int(0, 2);
    c[CE_FUNCS] = pgx_int(0, 3); c[CE_SYMS] = pgx_int(0, 4); c[CE_ROWS] = pgx_int(0, 5); c[CE_REFS] = pgx_int(0, 6);
    c[CE_PATCHES] = pgx_int(0, 7); c[CE_LOCALS] = pgx_int(0, 8); c[CE_NAMES] = pgx_int(0, 9);
    c[CE_ROWSLINE] = c[CE_ROWS]; c[CE_REFSTO] = c[CE_REFS];
    k = 0; while (k < CE_NTABLES) { if (c[k] == CE_NONE) c[k] = 0; ++k; }
    pbcnt[pbat(build)] = 1;
    return 0;
}
static int pgx_count(int table) {
    int k;
    if (table < 0 || table >= CE_NTABLES || (k = pbat(pxbuild)) < 0 || !pbcnt[k]) return 0;
    return pbcounts[k * CE_NTABLES + table];
}
// the image kept whose patch run holds position I: its record, or 0
static int lastim[4], nlastim;
static char pt12[12];
static int pgx_rec(int table, int i, int *out) {
    int *r, n, k, j, sz;
    char *b;
    if (table == CE_REFS) {
        if (i >= fwa && i < fwa + fwn) { k = 0; while (k < RF_N) { out[k] = fwv[(i - fwa) * RF_N + k]; ++k; } return 0; }
        k = 0; while (k < RF_N) { out[k] = 0; ++k; }
        out[RF_FROM] = i < fwa ? fwless : fwmore;
        return 0;
    }
    if (table == CE_ROWS) {
        if (i >= rwa && i < rwa + rwn) { k = 0; while (k < RW_N) { out[k] = rwv[(i - rwa) * RW_N + k]; ++k; } return 0; }
        k = 0; while (k < RW_N) { out[k] = 0; ++k; }
        out[RW_OFF] = i < rwa ? rwless : rwmore;
        return 0;
    }
    if (table == CE_PATCHES) {
        k = 0;
        while (k < nlastim) {
            r = px_find(pxbuild, CE_IMAGES, lastim[k]);
            if (r && i >= r[IM_PATCH0] && i < r[IM_PATCH0] + r[IM_NPATCH]) {
                if (px_bytes(r[IM_N + 1], r[IM_NPATCH] * 12, (i - r[IM_PATCH0]) * 12, pt12, 12) != 12) return -1;
                b = pt12;
                out[PT_IMAGE] = r[IM_ID];
                j = 0;
                while (j < 3) {
                    n = (b[4 * j] & 255) | ((b[4 * j + 1] & 255) << 8) | ((b[4 * j + 2] & 255) << 16) | ((b[4 * j + 3] & 255) << 24);
                    if (b[4 * j + 3] & 128) n = n | (-1 << 31);
                    out[PT_ADDR + j] = n;
                    ++j;
                }
                return 0;
            }
            ++k;
        }
        return -1;
    }
    if (table != CE_IMAGES && table != CE_FUNCS && table != CE_FILES && table != CE_SYMS) return -1;
    if (!(r = px_get(table, i))) return -1;
    n = table == CE_IMAGES ? IM_N : table == CE_FUNCS ? FN_N : table == CE_FILES ? FI_N : SY_N;
    k = 0; while (k < n) { out[k] = r[k]; ++k; }
    if (table == CE_IMAGES) {
        k = 0; while (k < nlastim && lastim[k] != i) ++k;
        if (k == nlastim) { if (nlastim == 4) { lastim[0] = lastim[1]; lastim[1] = lastim[2]; lastim[2] = lastim[3]; nlastim = 3; } lastim[nlastim++] = i; }
    }
    return 0;
}
static int pgx_str(int s, char *buf, int max) {
    char *p;
    int *r, n;
    p = "";
    if (s < -1) p = pool + (-2 - s);
    else if (s >= 0 && (r = px_get(PX_STRS, s))) p = pool + (-2 - r[0]);
    n = ustrlen(p);
    if (n > max - 1) n = max - 1;
    memcpy(buf, p, n);
    buf[n] = 0;
    return n;
}
static int pgx_text(int off, char *buf, int n) { return 0; }
static int pgx_line(int i) { return 0; }
static int pgx_image(int image, int off, char *buf, int n) {
    int *r, sz;
    char *b;
    if (!(r = px_get(CE_IMAGES, image))) return 0;
    return px_bytes(r[IM_N], r[IM_SIZE], off, buf, n);
}
static void pgx_close() { if (pxc) pgw_close(pxc); }

struct ce_be ce_pgx = { "pg", pgx_open, pgx_builds, pgx_info, pgx_use, pgx_count, pgx_rec,
                        pgx_str, pgx_text, pgx_line, pgx_image, pgx_close };
