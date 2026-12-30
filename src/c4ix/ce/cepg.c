// cepg.c -- the code engine's store in PostgreSQL (plan-cepg P2): the schema,
// a CES1 build copied into it (cedb load), and a build taken out (cedb drop).
// cedb -b pg (P3) answers from these tables as cedb -b ces1 answers from the
// files, so a build here is CES1's, record for record:
//   - every table has the build's id, and ids are CES1's positions;
//   - every number is CES1's u32 as the backend gives it, sign-extended from
//     32 bits (NONE is -1), in an int4;
//   - text is compared as bytes (COLLATE "C"), as CES1 sorts its strings;
//   - images, their patch tables and source texts are kept once across
//     builds, by kind, CRC and size (ce_blobs, ce_texts).
// The database is SQL_ASCII (cedb pg init makes it so), so a name's bytes
// past 127 are kept as they are.

#include "ce_backend.h"
#include "pgwire.h"

int cepg_schema(struct pgw *c);
int cepg_load(struct ce_be *be, struct pgw *c, int build, int quiet);
int cepg_drop(struct pgw *c, int build, int quiet);

// the tables and their indexes, made if not there (cedb load does this first)
static char *schema[] = {
    "CREATE TABLE IF NOT EXISTS ce_builds (id int4 PRIMARY KEY, info text NOT NULL, loaded timestamptz NOT NULL DEFAULT now())",
    "CREATE TABLE IF NOT EXISTS ce_blobs (id serial PRIMARY KEY, kind int4 NOT NULL, crc int4 NOT NULL, size int4 NOT NULL, bytes bytea NOT NULL)",
    "ALTER TABLE ce_blobs ALTER COLUMN bytes SET STORAGE EXTERNAL",
    "CREATE INDEX IF NOT EXISTS ce_blobs_key ON ce_blobs (kind, crc, size)",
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
    0 };

int cepg_schema(struct pgw *c) {
    int k;
    k = 0;
    while (schema[k]) {
        if (pgw_query(c, schema[k]) < 0) return -1;
        ++k;
    }
    return 0;
}

// ---- COPY lines, made in a buffer and sent 32 KB at a time ----
static char *cb;
static int cn, cfail;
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
// a number, signed, then the column's end (a tab, or the line's newline)
static void cnum(struct pgw *c, int v, int end) {
    char t[24], o[26];
    int n, k, neg;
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
// bytes as a bytea's text in COPY ("\\x" then hex: COPY reads the backslash escaped)
static void chex(struct pgw *c, char *s, int n) {
    char h[64];
    int k, j;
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
// the database's error, said; the transaction rolled back if the connection is still there
static int failed(struct pgw *c, char *what) {
    ufprintf(STDERR, "cedb: %s: %s\n", what, c->err);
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
// a CRC-32 (IEEE) of N bytes, for a patch table's key (an image's is its record's)
static int crc32_(char *s, int n) {
    int c, k, j, m;
    m = ((1 << 16) << 16) - 1;
    c = m;
    k = 0;
    while (k < n) {
        c = (c ^ (s[k] & 255)) & m;
        j = 0;
        while (j < 8) { if (c & 1) c = ((c >> 1) & 0x7fffffff) ^ (0xedb8 << 16 | 0x8320); else c = (c >> 1) & 0x7fffffff; c = c & m; ++j; }
        ++k;
    }
    c = (c ^ m) & m;
    if (c & (1 << 31)) c = c | (-1 << 31);
    return c;
}

// the plain tables: build, (a position,) then each field, a name's handle as its text
static char *tq[7] = { "COPY ce_imgfiles FROM STDIN", "COPY ce_funcs FROM STDIN", "COPY ce_syms FROM STDIN",
                       "COPY ce_rows FROM STDIN", "COPY ce_refs FROM STDIN", "COPY ce_locals FROM STDIN", "COPY ce_names FROM STDIN" };
static char *tn[7] = { "imgfiles: ", "funcs: ", "syms: ", "rows: ", "refs: ", "locals: ", "names: " };
static int tt[7] = { CE_IMGFILES, CE_FUNCS, CE_SYMS, CE_ROWS, CE_REFS, CE_LOCALS, CE_NAMES };
static int tf[7] = { IF_N, FN_N, SY_N, RW_N, RF_N, 4, NM_N };

int cepg_load(struct ce_be *be, struct pgw *c, int build, int quiet) {
    int n, k, j, t, f, r[CE_MAXFIELDS], p[CE_MAXFIELDS], w, x, pos, nn, *imblob, *impatch, *ftext, nim, nfi, id, size, crc, a, b, nl;
    char *info, *buf, *pb;
    if (be->use(build) < 0) { ufprintf(STDERR, "cedb: build %d: %s\n", build, ce_err); return -1; }
    info = (char *)malloc(4096);
    cb = (char *)malloc(CB);
    if (!info || !cb) { ufprintf(STDERR, "cedb: no memory\n"); return -1; }
    if (be->info(build, info, 4096) < 0) { ufprintf(STDERR, "cedb: build %d: no build.txt\n", build); return -1; }
    if (cepg_schema(c) < 0) return failed(c, "the schema");
    if (q1(c, "SELECT 1 FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    if (c->nr) { ufprintf(STDERR, "cedb: build %d is in the database already; builds are never rewritten (cedb drop it first)\n", build); return -1; }
    if (pgw_query(c, "BEGIN") < 0) return failed(c, "BEGIN");
    // the blobs and texts there already, by key
    nkeys = 0;
    if (pgw_query(c, "SELECT kind, crc, size, id FROM ce_blobs") < 0) return failed(c, "ce_blobs");
    k = 0; while (k < c->nr) { addkey(uatoi(pgw_val(c, k, 0)), uatoi(pgw_val(c, k, 1)), uatoi(pgw_val(c, k, 2)), uatoi(pgw_val(c, k, 3))); ++k; }
    if (pgw_query(c, "SELECT 2, crc, size, id FROM ce_texts") < 0) return failed(c, "ce_texts");
    k = 0; while (k < c->nr) { addkey(2, uatoi(pgw_val(c, k, 1)), uatoi(pgw_val(c, k, 2)), uatoi(pgw_val(c, k, 3))); ++k; }
    nim = be->count(CE_IMAGES); nfi = be->count(CE_FILES);
    imblob = (int *)malloc((nim + 1) * sizeof(int)); impatch = (int *)malloc((nim + 1) * sizeof(int));
    ftext = (int *)malloc((nfi + 1) * sizeof(int));
    buf = (char *)malloc(65536);
    if (!imblob || !impatch || !ftext || !buf) { ufprintf(STDERR, "cedb: no memory\n"); return failed(c, "memory"); }

    // each image, and its patch table, as a blob (or the one there already)
    k = 0;
    while (k < nim) {
        be->rec(CE_IMAGES, k, r);
        size = r[IM_SIZE]; crc = r[IM_CRC];
        if ((id = haveblob(0, crc, size)) < 0) {
            if ((id = nextid(c, "ce_blobs_id_seq")) < 0) return failed(c, "ce_blobs' id");
            if (pgw_copyin(c, "COPY ce_blobs (id, kind, crc, size, bytes) FROM STDIN") < 0) return failed(c, "COPY ce_blobs");
            cn = 0; cfail = 0;
            cnum(c, id, '\t'); cnum(c, 0, '\t'); cnum(c, crc, '\t'); cnum(c, size, '\t'); cput(c, "\\\\x", 3);
            j = 0;
            while (j < size) {
                t = be->image(k, j, buf, size - j < 32768 ? size - j : 32768);
                if (t <= 0) { ufprintf(STDERR, "cedb: image %d cannot be read\n", k); return failed(c, "an image"); }
                chex(c, buf, t);
                j = j + t;
            }
            cch(c, '\n'); cflush(c);
            if (cfail || pgw_copyend(c) < 0) return failed(c, "an image's blob");
            addkey(0, crc, size, id);
        }
        imblob[k] = id;
        // the patch table: the image's run of patch.rec, 3 u32s (addr, type, val), little-endian
        n = r[IM_NPATCH];
        pb = (char *)malloc(n * 12 + 4);
        if (!pb) return failed(c, "memory");
        j = 0;
        while (j < n) {
            be->rec(CE_PATCHES, r[IM_PATCH0] + j, p);
            w = 0;
            while (w < 3) {
                t = p[PT_ADDR + w];
                pb[12 * j + 4 * w] = t & 255; pb[12 * j + 4 * w + 1] = (t >> 8) & 255;
                pb[12 * j + 4 * w + 2] = (t >> 16) & 255; pb[12 * j + 4 * w + 3] = (t >> 24) & 255;
                ++w;
            }
            ++j;
        }
        crc = crc32_(pb, n * 12);
        if ((id = haveblob(1, crc, n * 12)) < 0) {
            if ((id = nextid(c, "ce_blobs_id_seq")) < 0) return failed(c, "ce_blobs' id");
            if (pgw_copyin(c, "COPY ce_blobs (id, kind, crc, size, bytes) FROM STDIN") < 0) return failed(c, "COPY ce_blobs");
            cn = 0; cfail = 0;
            cnum(c, id, '\t'); cnum(c, 1, '\t'); cnum(c, crc, '\t'); cnum(c, n * 12, '\t'); cput(c, "\\\\x", 3);
            chex(c, pb, n * 12); cch(c, '\n'); cflush(c);
            if (cfail || pgw_copyend(c) < 0) return failed(c, "a patch table's blob");
            addkey(1, crc, n * 12, id);
        }
        free(pb);
        impatch[k] = id;
        ++k;
    }
    say_(quiet, "images: ", uitoa(nim, num));

    // each stored source text, once (its line starts beside it)
    k = 0;
    while (k < nfi) {
        be->rec(CE_FILES, k, r);
        ftext[k] = -1;
        if (r[FI_FLAGS] & FF_TEXT) {
            if ((id = haveblob(2, r[FI_CRC], r[FI_TEXTLEN])) < 0) {
                if ((id = nextid(c, "ce_texts_id_seq")) < 0) return failed(c, "ce_texts' id");
                if (pgw_copyin(c, "COPY ce_texts (id, crc, size, body, lines) FROM STDIN") < 0) return failed(c, "COPY ce_texts");
                cn = 0; cfail = 0;
                cnum(c, id, '\t'); cnum(c, r[FI_CRC], '\t'); cnum(c, r[FI_TEXTLEN], '\t');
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
                cch(c, '\n'); cflush(c);
                if (cfail || pgw_copyend(c) < 0) return failed(c, "a source text");
                addkey(2, r[FI_CRC], r[FI_TEXTLEN], id);
            }
            ftext[k] = id;
        }
        ++k;
    }
    say_(quiet, "files: ", uitoa(nfi, num));

    // the tables, a COPY each
    if (pgw_copyin(c, "COPY ce_images FROM STDIN") < 0) return failed(c, "COPY ce_images");
    cn = 0; cfail = 0;
    k = 0;
    while (k < nim) {
        be->rec(CE_IMAGES, k, r);
        cnum(c, build, '\t'); cnum(c, r[IM_ID], '\t');
        n = be->str(r[IM_PATH], sb, 1100); cstr(c, sb, n, '\t');
        j = IM_SIZE; while (j < IM_N) { cnum(c, r[j], '\t'); ++j; }
        cnum(c, imblob[k], '\t'); cnum(c, impatch[k], '\n');
        ++k;
    }
    cflush(c);
    if (cfail || pgw_copyend(c) < 0) return failed(c, "ce_images");

    if (pgw_copyin(c, "COPY ce_files FROM STDIN") < 0) return failed(c, "COPY ce_files");
    cn = 0; cfail = 0;
    k = 0;
    while (k < nfi) {
        be->rec(CE_FILES, k, r);
        cnum(c, build, '\t'); cnum(c, r[FI_ID], '\t');
        n = be->str(r[FI_PATH], sb, 1100); cstr(c, sb, n, '\t');
        cnum(c, r[FI_SIZE], '\t'); cnum(c, r[FI_CRC], '\t'); cnum(c, r[FI_FLAGS], '\t');
        if (ftext[k] < 0) cput(c, "\\N\t", 3); else cnum(c, ftext[k], '\t');
        cnum(c, r[FI_TEXTLEN], '\t'); cnum(c, r[FI_NLINES], '\n');
        ++k;
    }
    cflush(c);
    if (cfail || pgw_copyend(c) < 0) return failed(c, "ce_files");

    // the plain tables
    {
        x = 0;
        while (x < 7) {
            if (pgw_copyin(c, tq[x]) < 0) return failed(c, tq[x]);
            cn = 0; cfail = 0;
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
            cflush(c);
            if (cfail || pgw_copyend(c) < 0) return failed(c, tq[x]);
            say_(quiet, tn[x], uitoa(nn, num));
            ++x;
        }
    }

    // the build, last: it is loaded when this row is there and the transaction ends
    if (pgw_copyin(c, "COPY ce_builds (id, info) FROM STDIN") < 0) return failed(c, "COPY ce_builds");
    cn = 0; cfail = 0;
    cnum(c, build, '\t'); cstr(c, info, ustrlen(info), '\n'); cflush(c);
    if (cfail || pgw_copyend(c) < 0) return failed(c, "ce_builds");
    if (pgw_query(c, "COMMIT") < 0) return failed(c, "COMMIT");
    if (pgw_query(c, "ANALYZE") < 0) ufprintf(STDERR, "cedb: ANALYZE: %s\n", c->err);
    free(info); free(buf); free((char *)imblob); free((char *)impatch); free((char *)ftext);
    say_(quiet, "loaded build ", uitoa(build, num));
    return 0;
}

int cepg_drop(struct pgw *c, int build, int quiet) {
    static char *t[9] = { "ce_images", "ce_files", "ce_imgfiles", "ce_funcs", "ce_syms", "ce_rows", "ce_refs", "ce_locals", "ce_names" };
    char q[120];
    int k;
    if (q1(c, "SELECT 1 FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    if (!c->nr) { ufprintf(STDERR, "cedb: build %d is not in the database\n", build); return -1; }
    if (pgw_query(c, "BEGIN") < 0) return failed(c, "BEGIN");
    if (q1(c, "DELETE FROM ce_builds WHERE id = ", build, "") < 0) return failed(c, "ce_builds");
    k = 0;
    while (k < 9) {
        ustrcpy(q, "DELETE FROM "); ustrcat(q, t[k]); ustrcat(q, " WHERE build = ");
        if (q1(c, q, build, "") < 0) return failed(c, t[k]);
        ++k;
    }
    // what no build uses now
    if (pgw_query(c, "DELETE FROM ce_blobs b WHERE NOT EXISTS (SELECT 1 FROM ce_images i WHERE i.blob = b.id OR i.patches = b.id)") < 0) return failed(c, "ce_blobs");
    if (pgw_query(c, "DELETE FROM ce_texts t WHERE NOT EXISTS (SELECT 1 FROM ce_files f WHERE f.textid = t.id)") < 0) return failed(c, "ce_texts");
    if (pgw_query(c, "COMMIT") < 0) return failed(c, "COMMIT");
    if (!quiet) uprintf("cedb drop: build %d taken out\n", build);
    return 0;
}
