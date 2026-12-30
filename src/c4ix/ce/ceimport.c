// ceimport.c -- a build's images into the code engine's store, inside C4IX
// (docs/codeengine.md, "ceimport"; plan-codeengine M2.1). The same build
// tools/ce/ce-import.mjs writes on the host, byte for byte but build.txt's
// source and tool lines: test-ce-importc imports the 64-bit disk's programs
// here and on the host and compares the two snapshots file for file.
//
//   ceimport --images DIR --db DB --id N [--src TREE] [--skip-games | --games]
//            [--label TEXT] [--rev REV] [--made TIME] [--img-g FLAG]
//            [--compiler TEXT] [--cflags TEXT] [--set NAME] [--skipped TEXT]...
//            [--skip PATH]... [-q]
//   ceimport --drop N --db DB  build N out of the manifest (--gc then removes it)
//   ceimport --gc --db DB      the build directories no manifest line names, removed
//
// --images  the images (.c4r .c4s .c4l, searched below DIR)
// --src     the tree the source maps' paths are relative to (/usr: the
//           root archive holds the repo there)
// --skip-games  skip, each with a line, images whose maps name games/ or
//           that are a private game's; without it they are refused
// --games   import the games too (build.txt: games: yes); a private game's
//           image is still never stored: skipped, with a line
// --label   what the build is, for people (build.txt: label: TEXT)
// --rev, --made, --img-g  what build.txt records ("unknown" if not given;
//           img_g TREE/.img_g's if there is one)
// --compiler, --cflags  what compiled the images, and how (build.txt:
//           compiler, cflags; plan-cegcc), 1 to 80 printable characters
// --set     the comparison set (build.txt: set), 1 to 40 of A-Z a-z 0-9 . _ -
// --skipped what was left out before the import (build.txt: skipped: A; B),
//           each 1 to 200 printable characters with no ";", 2,000 in all
// --skip    an image's path below --images, left out, with a line
//
// Each image is read and analysed as libjs/c4r.js's readC4r and analyse
// read it, and its rows made as tools/ce/ce-tables.mjs makes them: the
// same functions (the symbol table's, the map's, a body for every ENT and
// for the entry, <filler> before the first code), the same references,
// the same order and ids. Everything is held in memory as the u32 fields
// it is written as (about 60 MB for the 64-bit disk's 95 images), names
// and files by a number of their own until the end, when the strings and
// the files are sorted and the fields put to their final values.
//
// Writing (the store's rules): DB/LOCK, a directory made, is held for the
// whole write; DB/snap/ID.tmp/ is written, synced, renamed to DB/snap/ID;
// DB/MANIFEST is rewritten through MANIFEST.tmp. A build in the manifest is
// never written again. 64-bit C4IX only: its fields are the machine's words.

#include "c4ix_user.h"
#include "archive.h"
#include "ce_ops.h"

enum { HDR = 32, SC_FUN = 129, SC_GLO = 131, A_STATIC = 8, A_EXTERN = 16,
       P_CODE = -1, P_DATA = -2, P_DCODE = -3, P_DDATA = -4, P_DSYM = -5,
       OP_IMM = 1, OP_JMP = 2, OP_JSR = 3, OP_BZ = 4, OP_BNZ = 5, OP_ENT = 6, OP_ADJ = 7,
       FF_MADE = 1, FF_STATIC = 2, FF_MAPPED = 4,
       FL_TEXT = 1, FL_PSEUDO = 2, FL_MISSING = 4, FL_CHANGED = 8,
       R_CALL = 1, R_TAKEN = 2, R_GLOBAL = 3, R_STRING = 4, R_EXTERN = 5, R_DATA = 6, R_CODE = 7,
       R_DFUNC = 8, R_DDATA = 9, R_DEXTERN = 10, R_STUB = 11,
       NK_IMAGE = 1, NK_FILE = 2, NK_FUNC = 3, NK_GLOBAL = 4 };
// the tables, in CES1's order (ces1.mjs's TABLES)
enum { T_IMAGES, T_FILES, T_IMGF, T_FUNCS, T_SYMS, T_ROWS, T_REFS, T_PATCH, T_LOCALS, T_RLIX, T_RTIX, T_NAMES, T_N };
enum { IM_ID, IM_PATH, IM_SIZE, IM_CRC, IM_BITS, IM_CODE, IM_DATA, IM_MEMSZ, IM_ENTRY, IM_FUNC0, IM_NFUNC,
       IM_ROW0, IM_NROW, IM_SYM0, IM_NSYM, IM_REF0, IM_NREF, IM_PATCH0, IM_NPATCH, IM_NFILES, IM_N };
enum { FN_ID, FN_IMAGE, FN_START, FN_WORDS, FN_NAME, FN_FILE, FN_LINE, FN_ENDLINE, FN_FLAGS, FN_NTH, FN_N };
enum { SY_ID, SY_IMAGE, SY_NAME, SY_CLS, SY_ATTRS, SY_TYPE, SY_VALUE, SY_VALUEHI, SY_N };
enum { RW_IMAGE, RW_OFF, RW_FILE, RW_LINE, RW_N };
enum { RF_IMAGE, RF_FROM, RF_FROMSYM, RF_AT, RF_KIND, RF_TARGET, RF_DELTA, RF_N };

static char *tfile[12] = { "images.rec", "files.rec", "imgfiles.rec", "funcs.rec", "syms.rec", "rows.rec", "refs.rec",
                           "patch.rec", "locals.rec", "rows-line.idx", "refs-to.idx", "names.idx" };
static char *ttag[12] = { "IMGS", "FILE", "IMGF", "FUNC", "SYMS", "ROWS", "REFS", "PTCH", "LOCL", "RLIX", "RTIX", "NAME" };
static int tnf[12] = { 20, 9, 2, 10, 8, 4, 7, 4, 4, 1, 1, 2 };

static char *me = "ceimport";
static int NONE, M32;
static int quiet, skip_games, o_games, o_id;
static char *o_images, *o_db, *o_src, *o_rev, *o_made, *o_imgg, *o_label;
static char *o_compiler, *o_cflags, *o_set, *o_leave[64];
static char o_skipped[2004];
static int nleave, do_drop;
static char lockdir[300];
static int locked;

static void say(char *a, char *b, char *c) {
    if (!quiet) uprintf("%s: %s%s%s\n", me, a, b ? b : "", c ? c : "");
}
static void unlock() { if (locked) { uunlink(lockdir); locked = 0; } }
static void die(char *a, char *b, char *c) {
    ufprintf(STDERR, "%s: %s%s%s\n", me, a, b ? b : "", c ? c : "");
    unlock();
    exit(1);
}
static char *xalloc(int n) {
    char *p;
    if (n < 1) n = 1;
    if (!(p = (char *)malloc(n))) die("out of memory", 0, 0);
    return p;
}

// ---- numbers ----
static int rd32u(char *b) { return (b[0] & 255) | ((b[1] & 255) << 8) | ((b[2] & 255) << 16) | ((b[3] & 255) << 24); }
static void wr32(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static int sx32(int v) { v = v & M32; if (v & 0x80000000L) v = v - M32 - 1; return v; }
// a signed number's digits, NUL-ended, at P: its end
static char *num(char *p, int v) {
    char t[24];
    int n, neg;
    neg = v < 0; n = 0;
    if (neg) v = 0 - v;
    do { t[n++] = '0' + v % 10; v = v / 10; } while (v > 0);
    if (neg) *p++ = '-';
    while (n > 0) *p++ = t[--n];
    *p = 0;
    return p;
}
static char *hexn(char *p, int v) {
    char t[20];
    int n;
    v = v & M32; n = 0;
    do { t[n++] = "0123456789abcdef"[v & 15]; v = v >> 4; } while (v > 0);
    *p++ = '0'; *p++ = 'x';
    while (n > 0) *p++ = t[--n];
    *p = 0;
    return p;
}

// ---- tables: records of u32 fields, packed as they are written ----
struct tab { int nf, n, cap; char *b; };
static struct tab *tb[T_N];
static struct tab *tabnew(int nf) {
    struct tab *t;
    t = (struct tab *)xalloc(sizeof(struct tab));
    t->nf = nf; t->n = 0; t->cap = 0; t->b = 0;
    return t;
}
static int trec(struct tab *t) {
    char *b;
    int c;
    if (t->n == t->cap) {
        c = t->cap ? t->cap + t->cap / 2 : 256;
        b = xalloc(c * t->nf * 4);
        if (t->n) memcpy(b, t->b, t->n * t->nf * 4);
        if (t->b) free(t->b);
        t->b = b; t->cap = c;
    }
    memset(t->b + t->n * t->nf * 4, 0, t->nf * 4);
    return t->n++;
}
static void tset(struct tab *t, int i, int f, int v) { wr32(t->b + (i * t->nf + f) * 4, v); }
static int tget(struct tab *t, int i, int f) { return rd32u(t->b + (i * t->nf + f) * 4); }

// ints that grow
struct vec { int n, cap, *a; };
static void vput(struct vec *v, int x) {
    int *b, c;
    if (v->n == v->cap) {
        c = v->cap ? v->cap * 2 : 64;
        b = (int *)xalloc(c * sizeof(int));
        if (v->n) memcpy(b, v->a, v->n * sizeof(int));
        if (v->a) free(v->a);
        v->a = b; v->cap = c;
    }
    v->a[v->n++] = x;
}
static void vfree(struct vec *v) { if (v->a) free(v->a); v->a = 0; v->n = 0; v->cap = 0; }

// ---- a stable merge sort of N ints by CMP (an index's tie is its order) ----
static int *mtmp;
static void msort_(int *a, int lo, int hi, int (*cmp)(int, int)) {
    int mid, i, j, k;
    if (hi - lo < 2) return;
    mid = (lo + hi) / 2;
    msort_(a, lo, mid, cmp); msort_(a, mid, hi, cmp);
    if (cmp(a[mid - 1], a[mid]) <= 0) return;
    i = lo; j = mid; k = lo;
    while (i < mid && j < hi) { if (cmp(a[j], a[i]) < 0) mtmp[k++] = a[j++]; else mtmp[k++] = a[i++]; }
    while (i < mid) mtmp[k++] = a[i++];
    while (j < hi) mtmp[k++] = a[j++];
    memcpy(a + lo, mtmp + lo, (hi - lo) * sizeof(int));
}
static void msort(int *a, int n, int (*cmp)(int, int)) {
    if (n < 2) return;
    mtmp = (int *)xalloc(n * sizeof(int));
    msort_(a, 0, n, cmp);
    free(mtmp);
}
static int *iota(int n) {
    int *a, i;
    a = (int *)xalloc(n * sizeof(int));
    i = 0; while (i < n) { a[i] = i; ++i; }
    return a;
}
static int ucmp(int a, int b) { return a < b ? -1 : a > b; }
// an opcode takes an operand (c4m.js's hasOperand: a negative one does too)
static int hasop(int op) { return op < 0 || (op < CE_NOPS && ce_opmask[op] == '1'); }

// ---- strings: every name and path, each a number (sid) until the end ----
static char *sa; static int sa_n, sa_cap;      // their bytes
static struct vec s_off, s_len;
static int *sh, sh_cap;                         // hash slots: sid + 1, or 0
static int *s_final;                            // sid -> its offset in str.dat
static int shash(char *p, int n) {
    int h;
    h = 2166136261;
    while (n-- > 0) h = ((h ^ (*p++ & 255)) * 16777619) & M32;
    return h;
}
static int intern(char *p, int n) {
    int h, s, k, *nh, nc, i;
    char *b;
    if ((s_off.n + 1) * 2 > sh_cap) {
        nc = sh_cap ? sh_cap * 2 : 65536;
        nh = (int *)xalloc(nc * sizeof(int));
        memset((char *)nh, 0, nc * sizeof(int));
        i = 0;
        while (i < s_off.n) {
            k = shash(sa + s_off.a[i], s_len.a[i]) & (nc - 1);
            while (nh[k]) k = (k + 1) & (nc - 1);
            nh[k] = i + 1;
            ++i;
        }
        if (sh) free((char *)sh);
        sh = nh; sh_cap = nc;
    }
    k = shash(p, n) & (sh_cap - 1);
    while ((s = sh[k])) {
        --s;
        if (s_len.a[s] == n && !memcmp(sa + s_off.a[s], p, n)) return s;
        k = (k + 1) & (sh_cap - 1);
    }
    if (sa_n + n > sa_cap) {
        nc = sa_cap ? sa_cap * 2 : 1 << 20;
        while (sa_n + n > nc) nc = nc * 2;
        b = xalloc(nc);
        if (sa_n) memcpy(b, sa, sa_n);
        if (sa) free(sa);
        sa = b; sa_cap = nc;
    }
    if (n) memcpy(sa + sa_n, p, n);
    vput(&s_off, sa_n); vput(&s_len, n);
    sa_n = sa_n + n;
    sh[k] = s_off.n;
    return s_off.n - 1;
}
static int internz(char *p) { return intern(p, ustrlen(p)); }
// two strings' bytes, unsigned, a prefix first
static int scmp(int a, int b) {
    char *p, *q;
    int n, m, k, c;
    if (a == b) return 0;
    p = sa + s_off.a[a]; q = sa + s_off.a[b]; n = s_len.a[a]; m = s_len.a[b];
    k = 0;
    while (k < n && k < m) { if ((c = (p[k] & 255) - (q[k] & 255))) return c; ++k; }
    return n - m;
}
static int sorder(int a, int b) { return scmp(a, b); }

// ---- source files, by (path, crc): a number (fe) each until the end ----
static struct vec fe_path, fe_crc, fe_has, fe_size;   // the first image's size
static int *fe_final;
static int fe_get(int path, int has, int crc, int size) {
    int i;
    i = 0;
    // few (1,231 in build 1) and asked once per image's map entry: a scan
    while (i < fe_path.n) {
        if (fe_path.a[i] == path && fe_has.a[i] == has && (!has || fe_crc.a[i] == crc)) return i;
        ++i;
    }
    vput(&fe_path, path); vput(&fe_has, has); vput(&fe_crc, has ? crc : 0); vput(&fe_size, size);
    return fe_path.n - 1;
}
// files' order: path bytes, then crc (none first); -1 (no file) last
static int fecmp(int a, int b) {
    int c, x, y;
    if (a == b) return 0;
    if (a < 0) return 1;
    if (b < 0) return -1;
    if ((c = scmp(fe_path.a[a], fe_path.a[b]))) return c;
    x = fe_has.a[a] ? fe_crc.a[a] : -1; y = fe_has.a[b] ? fe_crc.a[b] : -1;
    return ucmp(x, y);
}
static int feorder(int a, int b) { return fecmp(a, b); }

// ---- files on this machine ----
static char *slurp(char *path, int *len) {
    long st[4];
    int n;
    char *b;
    if (ustat(path, st) < 0 || st[0] != 2) return 0;
    b = xalloc(st[1] + 1);
    if ((n = uslurp(path, b, st[1] + 1)) != st[1]) { free(b); return 0; }
    *len = n;
    return b;
}
static void put_all(int fd, char *b, int n, char *path) {
    int w;
    while (n > 0) {
        if ((w = write(fd, b, n > 65536 ? 65536 : n)) <= 0) die("cannot write ", path, 0);
        b = b + w; n = n - w;
    }
}
static void write_file2(char *path, char *a, int an, char *b, int bn) {
    int fd;
    if ((fd = uopen(path, O_WR | O_CREATE | O_TRUNCATE)) < 0) die("cannot make ", path, 0);
    if (an) put_all(fd, a, an, path);
    if (bn) put_all(fd, b, bn, path);
    uclose(fd);
}
static void join(char *out, char *a, char *b) {
    int n;
    ustrcpy(out, a);
    n = ustrlen(out);
    if (n && out[n - 1] != '/') { out[n] = '/'; out[n + 1] = 0; }
    ustrcat(out, b);
}
static void rmtree(char *path) {
    char name[256], sub[512];
    int k;
    while ((k = ureaddir(path, 0, name)) >= 0) {
        join(sub, path, name);
        if (k == 1) rmtree(sub); else uunlink(sub);
    }
    uunlink(path);
}
static void sync_all() { __c4_opcode(0, 0, 0, 252); }

// ---- the images below --images, by path bytes ----
static char *ip; static int ip_n, ip_cap;      // their relative paths, NUL-ended
static struct vec ip_at;
static void ip_add(char *rel) {
    int n, c;
    char *b;
    n = ustrlen(rel) + 1;
    if (ip_n + n > ip_cap) {
        c = ip_cap ? ip_cap * 2 : 16384;
        while (ip_n + n > c) c = c * 2;
        b = xalloc(c);
        if (ip_n) memcpy(b, ip, ip_n);
        if (ip) free(ip);
        ip = b; ip_cap = c;
    }
    memcpy(ip + ip_n, rel, n);
    vput(&ip_at, ip_n);
    ip_n = ip_n + n;
}
static void walk(char *dir, char *rel) {
    char name[256], sub[512], r[512];
    int i, k, n;
    i = 0;
    while ((k = ureaddir(dir, i, name)) >= 0) {
        ++i;
        join(sub, dir, name);
        if (rel[0]) join(r, rel, name); else ustrcpy(r, name);
        if (k == 1) { walk(sub, r); continue; }
        n = ustrlen(name);
        if (n >= 4 && name[n - 4] == '.' && name[n - 3] == 'c' && name[n - 2] == '4' &&
            (name[n - 1] == 'r' || name[n - 1] == 's' || name[n - 1] == 'l')) ip_add(r);
    }
}
static int pcmp(int a, int b) {
    char *p, *q;
    p = ip + ip_at.a[a]; q = ip + ip_at.a[b];
    while (*p && *p == *q) { ++p; ++q; }
    return (*p & 255) - (*q & 255);
}
// a private game's image, by name (ces1.mjs's PRIVATE: bloodreg, rottreg, any case)
static int private_(char *p) {
    char *w, *q;
    int k;
    while (*p) {
        k = 0;
        while (k < 2) {
            w = k ? "rottreg" : "bloodreg";
            q = p;
            while (*w && (*q | 32) == *w) { ++q; ++w; }
            if (!*w) return 1;
            ++k;
        }
        ++p;
    }
    return 0;
}

// ---- one image, read as c4r.js's readC4r reads it ----
static char *ib; static int ilen, p_;
static char rerr[160];
static int iver, iW, imemsz, ientry, icode, icodeoff, idata, idataoff, ipat, isym, icons, ides;
static int *pt_type, *pt_addr, *pt_val, *cons_, *des_;
static int *sy_id, *sy_type, *sy_cls, *sy_attrs, *sy_noff, *sy_nlen, *sy_val;
static int smoff, smlen, stoff, stlen;
static int fail_(char *m) { if (!rerr[0]) ustrcpy(rerr, m); return -1; }
static int need(int n) { if (n < 0 || p_ + n > ilen) return fail_("truncated"); return 0; }
static int w_() {
    int v;
    if (need(iW) < 0) return 0;
    if (iW == 4) v = sx32(rd32u(ib + p_));
    else v = rd32u(ib + p_) | (rd32u(ib + p_ + 4) << 32);
    p_ = p_ + iW;
    return v;
}
static int marker(int ch) {
    if (need(iW) < 0) return -1;
    if (ib[p_] != ch) return fail_("a segment's marker missing");
    p_ = p_ + iW;
    return 0;
}
static int *words(int n) {
    int *a, i;
    a = (int *)xalloc(n * sizeof(int));
    i = 0; while (i < n && !rerr[0]) a[i++] = w_();
    return a;
}
static int readc4r() {
    int mw, i, n, tag, len;
    rerr[0] = 0; smoff = -1; smlen = 0; stoff = -1; stlen = 0;
    pt_type = pt_addr = pt_val = cons_ = des_ = 0;
    sy_id = sy_type = sy_cls = sy_attrs = sy_noff = sy_nlen = sy_val = 0;
    if (ilen < 13 || ib[0] != 'C' || ib[1] != '4' || ib[2] != 'R') return fail_("not a C4R file (no \"C4R\" magic)");
    iver = ib[3] & 255;
    if ((ib[4] & 255) != 32 && (ib[4] & 255) != 64) return fail_("only 32- and 64-bit images are read");
    iW = (ib[4] & 255) / 8;
    p_ = 5;
    mw = w_(); if (iW == 4) w_();
    ientry = w_(); icode = w_(); idata = w_(); ipat = w_(); isym = w_(); icons = w_(); ides = w_();
    if (rerr[0]) return -1;
    imemsz = iver >= 3 && mw > idata ? mw : idata;
    if (icode < 0 || idata < 0 || ipat < 0 || icons < 0 || ides < 0 || isym < 0) return fail_("a negative count");
    if (marker('C') < 0) return -1;
    if (need(icode * iW) < 0) return -1;
    icodeoff = p_; p_ = p_ + icode * iW;
    if (marker('D') < 0 || need(idata) < 0) return -1;
    idataoff = p_; p_ = p_ + idata;
    if (marker('P') < 0 || need(ipat * 3 * iW) < 0) return -1;
    pt_type = (int *)xalloc(ipat * sizeof(int)); pt_addr = (int *)xalloc(ipat * sizeof(int)); pt_val = (int *)xalloc(ipat * sizeof(int));
    i = 0; while (i < ipat) { pt_type[i] = w_(); pt_addr[i] = w_(); pt_val[i] = w_(); ++i; }
    if (marker('c') < 0) return -1;
    if (need(icons * iW) < 0) return -1;
    cons_ = words(icons);
    if (marker('d') < 0) return -1;
    if (need(ides * iW) < 0) return -1;
    des_ = words(ides);
    n = 0;
    if (p_ < ilen) {
        if (marker('S') < 0) return -1;
        n = isym;
        sy_id = (int *)xalloc(n * sizeof(int)); sy_type = (int *)xalloc(n * sizeof(int)); sy_cls = (int *)xalloc(n * sizeof(int));
        sy_attrs = (int *)xalloc(n * sizeof(int)); sy_noff = (int *)xalloc(n * sizeof(int)); sy_nlen = (int *)xalloc(n * sizeof(int));
        sy_val = (int *)xalloc(n * sizeof(int));
        i = 0;
        while (i < n) {
            sy_id[i] = w_(); sy_type[i] = w_(); sy_cls[i] = w_(); sy_attrs[i] = w_();
            if (need(1) < 0) return -1;
            sy_nlen[i] = ib[p_++] & 255;
            if (need(sy_nlen[i]) < 0) return -1;
            sy_noff[i] = p_; p_ = p_ + sy_nlen[i];
            sy_val[i] = w_();
            if (rerr[0]) return -1;
            ++i;
        }
    }
    isym = n;
    // the extension trailer: 'X', then chunks of tag, length and payload,
    // padded to a word, until a 0 tag; the first SMAP is the map, the
    // first STUB the calls c4rlink left out
    if (p_ + iW <= ilen && ib[p_] == 'X') {
        p_ = p_ + iW;
        while (1) {
            tag = w_();
            if (rerr[0]) return -1;
            if (tag == 0) break;
            len = w_();
            if (rerr[0] || need(len) < 0) return -1;
            if (smoff < 0 && (tag & M32) == ('S' | ('M' << 8) | ('A' << 16) | ('P' << 24))) { smoff = p_; smlen = len; }
            if (stoff < 0 && (tag & M32) == ('S' | ('T' << 8) | ('U' << 16) | ('B' << 24))) { stoff = p_; stlen = len; }
            p_ = p_ + ((len + iW - 1) & ~(iW - 1));
        }
    }
    return 0;
}
static void img_free() {
    free((char *)pt_type); free((char *)pt_addr); free((char *)pt_val); free((char *)cons_); free((char *)des_);
    if (sy_id) { free((char *)sy_id); free((char *)sy_type); free((char *)sy_cls); free((char *)sy_attrs);
                 free((char *)sy_noff); free((char *)sy_nlen); free((char *)sy_val); }
}
// code word I's opcode: its low 32 bits, signed (c4r.js keeps them in an Int32Array)
static int opw(int i) { return sx32(rd32u(ib + icodeoff + i * iW)); }

// ---- the source map (SMAP version 1, docs/c4-explorer.md 2.2) ----
static int mp, mend;
static int sm_ok, sm_flags, sm_nf, sm_nfn, sm_nr;
static int *sf_poff, *sf_plen, *sf_size, *sf_crc, *sf_fe;
static int *mf_start, *mf_noff, *mf_nlen, *mf_file, *mf_line;
static int *mr_off, *mr_file, *mr_line;
static int mbyte() { int c; c = mp < mend ? ib[mp] & 255 : 0; ++mp; return c; }
static int mu() { int v, s, c; v = 0; s = 0; do { c = mbyte(); v = v + ((c & 127) << s); s = s + 7; } while (c & 128); return v; }
static int ms() {
    int v, s, c;
    v = 0; s = 0;
    do { c = mbyte(); v = v + ((c & 127) << s); s = s + 7; } while (c & 128);
    if (c & 64) v = v - (1 << s);
    return v;
}
// a name's bytes in the map: where they start, clipped to the payload as subarray clips
static int mstr(int n, int *len) {
    int at;
    at = mp;
    *len = at >= mend ? 0 : (at + n > mend ? mend - at : n);
    mp = mp + n;
    return at;
}
static void readsmap() {
    int i, start, off, file, line, x, n;
    sm_ok = 0; sm_nf = sm_nfn = sm_nr = 0;
    sf_poff = sf_plen = sf_size = sf_crc = sf_fe = 0;
    mf_start = mf_noff = mf_nlen = mf_file = mf_line = 0;
    mr_off = mr_file = mr_line = 0;
    if (smoff < 0) return;
    mp = smoff; mend = smoff + smlen;
    if (mbyte() != 1) return;
    sm_flags = mbyte();
    sm_ok = 1;
    n = sm_nf = mu();
    sf_poff = (int *)xalloc(n * sizeof(int)); sf_plen = (int *)xalloc(n * sizeof(int)); sf_size = (int *)xalloc(n * sizeof(int));
    sf_crc = (int *)xalloc(n * sizeof(int)); sf_fe = (int *)xalloc(n * sizeof(int));
    i = 0;
    while (i < n) {
        sf_poff[i] = mstr(mu(), &sf_plen[i]);
        sf_size[i] = mu();
        sf_crc[i] = -1;
        if (sm_flags & 1) { sf_crc[i] = mbyte() | (mbyte() << 8) | (mbyte() << 16) | (mbyte() << 24); }
        ++i;
    }
    n = sm_nfn = mu();
    mf_start = (int *)xalloc(n * sizeof(int)); mf_noff = (int *)xalloc(n * sizeof(int)); mf_nlen = (int *)xalloc(n * sizeof(int));
    mf_file = (int *)xalloc(n * sizeof(int)); mf_line = (int *)xalloc(n * sizeof(int));
    start = 0; i = 0;
    while (i < n) {
        start = start + mu();
        mf_start[i] = start;
        mu();                                   // its length: unused, as in c4r.js
        mf_noff[i] = mstr(mu(), &mf_nlen[i]);
        mf_file[i] = mu(); mf_line[i] = mu();
        ++i;
    }
    n = sm_nr = mu();
    mr_off = (int *)xalloc(n * sizeof(int)); mr_file = (int *)xalloc(n * sizeof(int)); mr_line = (int *)xalloc(n * sizeof(int));
    off = 0; file = 0; line = 0; i = 0;
    while (i < n) {
        x = mu();
        off = off + x / 2;
        if (x & 1) file = mu();
        line = line + ms();
        mr_off[i] = off; mr_file[i] = file; mr_line[i] = line;
        ++i;
    }
}
// ---- the calls c4rlink left out (STUB version 1, docs/c4-explorer.md 2.7) ----
// as c4r.js's readStub: by code word, the name's bytes in the image
static int st_n, *st_at, *st_noff, *st_nlen;
static void readstub() {
    int i, n, at;
    st_n = 0; st_at = st_noff = st_nlen = 0;
    if (stoff < 0) return;
    mp = stoff; mend = stoff + stlen;
    if (mbyte() != 1) return;
    n = mu();
    if (n < 0 || n > stlen) n = stlen;
    st_at = (int *)xalloc((n + 1) * sizeof(int)); st_noff = (int *)xalloc((n + 1) * sizeof(int)); st_nlen = (int *)xalloc((n + 1) * sizeof(int));
    i = 0; at = 0;
    while (i < n && mp < mend) {
        at = at + mu();
        st_at[i] = at;
        st_noff[i] = mstr(mu(), &st_nlen[i]);
        ++i;
    }
    st_n = i;
}
static void stub_free() {
    if (st_at) { free((char *)st_at); free((char *)st_noff); free((char *)st_nlen); }
    st_at = st_noff = st_nlen = 0; st_n = 0;
}
static void smap_free() {
    if (sf_poff) { free((char *)sf_poff); free((char *)sf_plen); free((char *)sf_size); free((char *)sf_crc); free((char *)sf_fe); }
    if (mf_start) { free((char *)mf_start); free((char *)mf_noff); free((char *)mf_nlen); free((char *)mf_file); free((char *)mf_line); }
    if (mr_off) { free((char *)mr_off); free((char *)mr_file); free((char *)mr_line); }
}
// a map's file number as a source file (fe), or -1
static int fid(int i) { return i >= 0 && i < sm_nf ? sf_fe[i] : -1; }

// ---- analyse, as c4r.js's ----
// decoded code: each instruction's offset * 4 + its kind (0 a .word, 1 no operand, 2 an operand)
static struct vec ins;
// functions, by start: start, name (sid), made, symbol index or -1, the map's function or -1
static int nfn, *fn_start, *fn_name, *fn_made, *fn_sym, *fn_nth;
// candidates before the first at each start is kept
static struct vec c_start, c_kind, c_ref;       // kind: 0 symbol, 1 map, 2 an ENT's or order's (ref: its start), 3 <entry>, 4 <filler>
static int cstart(int a, int b) { return ucmp(c_start.a[a], c_start.a[b]); }
static int *sorti_a;
static int numcmp(int a, int b) { return ucmp(sorti_a[a], sorti_a[b]); }
static int ksort_n(int a, int b) { return ucmp(a, b); }
static int defined(int i) { return !(sy_attrs[i] & A_EXTERN); }

// the function holding code word OFF (its index), or -1 outside the code
static int funcof(int off) {
    int lo, hi, m, r;
    if (off < 0 || off >= icode) return -1;
    lo = 0; hi = nfn - 1; r = -1;
    while (lo <= hi) { m = (lo + hi) / 2; if (fn_start[m] <= off) { r = m; lo = m + 1; } else hi = m - 1; }
    return r < 0 ? 0 : r;
}
static int fnend(int k) { return k + 1 < nfn ? fn_start[k + 1] : icode; }

// globals by data offset: symbol indices, and each one's size
static int ng, *g_sym, *g_size;
static int gorder(int a, int b) { return ucmp(sy_val[a], sy_val[b]); }
static int globalat(int off) {
    int lo, hi, m, r, sz;
    lo = 0; hi = ng - 1; r = -1;
    while (lo <= hi) { m = (lo + hi) / 2; if (sy_val[g_sym[m]] <= off) { r = m; lo = m + 1; } else hi = m - 1; }
    if (r < 0) return -1;
    sz = g_size[r] > 1 ? g_size[r] : 1;
    return off < sy_val[g_sym[r]] + sz ? r : -1;
}
// c4r.js's cString: the printable NUL-ended string at data offset OFF:
// its length (203 for one cut at 200 characters), or -1 for none
static int cslen(int off) {
    int i, c, n;
    if (off < 0 || off >= idata) return -1;
    n = 0; i = off;
    while (i < idata) {
        c = ib[idataoff + i] & 255;
        if (c == 0) return n;
        if ((c < 32 && c != 9 && c != 10 && c != 13 && c != 27) || c > 126) return -1;
        ++n;
        if (n >= 200) return 203;
        ++i;
    }
    return n;
}

// patches by address: code ones (all but data-resident types) and data ones, the last at an address its own
static int ncp, *cp_ix, ndp, *dp_ix;
static int cp_key(int a, int b) { return ucmp(pt_addr[a], pt_addr[b]); }
static int patch_at(int *ix, int n, int addr) {
    int lo, hi, m, r;
    lo = 0; hi = n - 1; r = -1;
    while (lo <= hi) { m = (lo + hi) / 2; if (pt_addr[ix[m]] <= addr) { r = m; lo = m + 1; } else hi = m - 1; }
    return r >= 0 && pt_addr[ix[r]] == addr ? ix[r] : -1;
}
// symbols by id, the last of an id its own (c4r.js's byId map)
static int *byid;
static int idkey(int a, int b) { return ucmp(sy_id[a], sy_id[b]); }
static int sym_byid(int id) {
    int lo, hi, m, r;
    lo = 0; hi = isym - 1; r = -1;
    while (lo <= hi) { m = (lo + hi) / 2; if (sy_id[byid[m]] <= id) { r = m; lo = m + 1; } else hi = m - 1; }
    return r >= 0 && sy_id[byid[r]] == id ? byid[r] : -1;
}
static int sym_sid(int i) { return intern(ib + sy_noff[i], sy_nlen[i]); }
// "symbol N" for a symbol id no symbol has (c4r.js's), with "+V" when V
static int noname(int id, int v) {
    char b[64], *p;
    p = b; ustrcpy(p, "symbol "); p = num(p + 7, id);
    if (v) { *p++ = '+'; num(p, v); }
    return internz(b);
}

// symbols sorted for syms.rec: by (name bytes, valuehi, value, cls, attrs, type)
static int *sy_sid, *sy_rank;
static int symorder(int a, int b) {
    int c, x, y;
    if ((c = scmp(sy_sid[a], sy_sid[b]))) return c;
    x = (sy_val[a] >> 32) & M32; y = (sy_val[b] >> 32) & M32;
    if (x != y) return ucmp(x, y);
    x = sy_val[a] & M32; y = sy_val[b] & M32;
    if (x != y) return ucmp(x, y);
    if (sy_cls[a] != sy_cls[b]) return ucmp(sy_cls[a], sy_cls[b]);
    x = sy_attrs[a] & M32; y = sy_attrs[b] & M32;
    if (x != y) return ucmp(x, y);
    return ucmp(sy_type[a] & M32, sy_type[b] & M32);
}
// rows sorted by (off, file, line)
static int rbase;
static int roworder(int a, int b) {
    int c;
    if ((c = ucmp(mr_off[a], mr_off[b]))) return c;
    if ((c = fecmp(fid(mr_file[a]), fid(mr_file[b])))) return c;
    return ucmp(mr_line[a], mr_line[b]);
}
// a function's name, as c4r.js makes it for one with no symbol
static int madename(int start) {
    char b[40], *p;
    p = b; ustrcpy(p, "<code@"); p = hexn(p + 6, start);
    *p++ = '>'; *p = 0;
    return internz(b);
}
static int *dups_name;
static int nameorder(int a, int b) { return ucmp(dups_name[a], dups_name[b]); }
static int *pfield;
static int patchorder(int a, int b) {
    int c;
    if ((c = ucmp(pt_addr[a] & M32, pt_addr[b] & M32))) return c;
    if ((c = ucmp(pt_type[a] & M32, pt_type[b] & M32))) return c;
    return ucmp(pt_val[a] & M32, pt_val[b] & M32);
}
// a ref's sort (from, fromsym, at, kind, target, delta) over this image's
static int refbase;
static int reforder(int a, int b) {
    int f, c;
    f = 1;
    while (f < RF_N) {
        if ((c = ucmp(tget(tb[T_REFS], refbase + a, f), tget(tb[T_REFS], refbase + b, f)))) return c;
        ++f;
    }
    return 0;
}

static int nimg, bits32, bits64, firstbits;
static int ref_add(int image, int from, int fromsym, int at, int kind, int target, int delta) {
    int r;
    r = trec(tb[T_REFS]);
    tset(tb[T_REFS], r, RF_IMAGE, image); tset(tb[T_REFS], r, RF_FROM, from); tset(tb[T_REFS], r, RF_FROMSYM, fromsym);
    tset(tb[T_REFS], r, RF_AT, at); tset(tb[T_REFS], r, RF_KIND, kind); tset(tb[T_REFS], r, RF_TARGET, target);
    tset(tb[T_REFS], r, RF_DELTA, delta);
    return r;
}

// image ID (path sid PSID), read and its map read: everything into the tables
static void analyse(int id, int psid) {
    int i, k, j, n, o, op, kind, off, s, m, start, *a, *ord, nord, has0, f, t, pt, g, cl, rk, file, line, end,
        fbase, sbase, *rows, nrw, *smf, im, flags, prev, *fileset, nfs, r, from, pv, lo, hi, md;
    struct tab *T;
    char *buf;

    // where code starts: the entry, constructors and destructors, defined
    // functions' symbols, the map's functions; word 1 if nothing starts at 0
    struct vec st;
    st.n = st.cap = 0; st.a = 0;
    vput(&st, ientry);
    i = 0; while (i < icons) vput(&st, cons_[i++]);
    i = 0; while (i < ides) vput(&st, des_[i++]);
    i = 0; while (i < isym) { if (sy_cls[i] == SC_FUN && defined(i)) vput(&st, sy_val[i]); ++i; }
    i = 0; while (i < sm_nfn) vput(&st, mf_start[i++]);
    has0 = 0; i = 0; while (i < st.n) { if (st.a[i] == 0) has0 = 1; ++i; }
    if (!has0) vput(&st, 1);
    sorti_a = st.a;
    ord = iota(st.n);
    msort(ord, st.n, numcmp);
    a = (int *)xalloc((st.n + 1) * sizeof(int));
    nord = 0; i = 0;
    while (i < st.n) {
        o = st.a[ord[i]];
        if (o >= 0 && o < icode && (!nord || a[nord - 1] != o)) a[nord++] = o;
        ++i;
    }
    free((char *)ord); vfree(&st);

    // decode from each start up to the next; before the first, .words
    ins.n = 0;
    end = nord ? a[0] : icode;
    i = 0; while (i < end) { vput(&ins, i * 4); ++i; }
    k = 0;
    while (k < nord) {
        end = k + 1 < nord ? a[k + 1] : icode;
        i = a[k];
        while (i < end) {
            op = opw(i);
            if (hasop(op) && i + 1 >= end) { vput(&ins, i * 4); break; }
            if (hasop(op)) { vput(&ins, i * 4 + 2); i = i + 2; }
            else { vput(&ins, i * 4 + 1); i = i + 1; }
        }
        ++k;
    }

    // functions: the first to claim a start keeps it -- the symbol table's
    // (aliases after), the map's, an ENT's body, the entry's and the other
    // starts', and <filler> at word 0
    c_start.n = c_kind.n = c_ref.n = 0;
    i = 0;
    while (i < isym) {
        if (sy_cls[i] == SC_FUN && defined(i) && sy_val[i] >= 0 && sy_val[i] < icode) { vput(&c_start, sy_val[i]); vput(&c_kind, 0); vput(&c_ref, i); }
        ++i;
    }
    i = 0; while (i < sm_nfn) { vput(&c_start, mf_start[i]); vput(&c_kind, 1); vput(&c_ref, i); ++i; }
    i = 0;
    while (i < ins.n) {
        if ((ins.a[i] & 3) && opw(ins.a[i] >> 2) == OP_ENT) { vput(&c_start, ins.a[i] >> 2); vput(&c_kind, 2); vput(&c_ref, 0); }
        ++i;
    }
    i = 0; while (i < nord) { vput(&c_start, a[i]); vput(&c_kind, a[i] == ientry ? 3 : 2); vput(&c_ref, 0); ++i; }
    if (icode) { vput(&c_start, 0); vput(&c_kind, 4); vput(&c_ref, 0); }
    ord = iota(c_start.n);
    msort(ord, c_start.n, cstart);
    n = 0; i = 0;
    fn_start = (int *)xalloc((c_start.n + 1) * sizeof(int)); fn_name = (int *)xalloc((c_start.n + 1) * sizeof(int));
    fn_made = (int *)xalloc((c_start.n + 1) * sizeof(int)); fn_sym = (int *)xalloc((c_start.n + 1) * sizeof(int));
    fn_nth = (int *)xalloc((c_start.n + 1) * sizeof(int));
    while (i < c_start.n) {
        j = ord[i];
        s = c_start.a[j];
        if (!n || fn_start[n - 1] != s) {
            fn_start[n] = s; fn_sym[n] = -1; fn_made[n] = 1; fn_nth[n] = 0;
            kind = c_kind.a[j];
            if (kind == 0) { fn_sym[n] = c_ref.a[j]; fn_made[n] = 0; fn_name[n] = sym_sid(c_ref.a[j]); }
            else if (kind == 1) fn_name[n] = intern(ib + mf_noff[c_ref.a[j]], mf_nlen[c_ref.a[j]]);
            else if (kind == 3) fn_name[n] = internz("<entry>");
            else if (kind == 4) fn_name[n] = internz("<filler>");
            else fn_name[n] = madename(s);
            ++n;
        }
        ++i;
    }
    nfn = n;
    free((char *)ord); free((char *)a);
    // static functions share names across units: which is which (nth, by start)
    dups_name = fn_name;
    ord = iota(nfn);
    msort(ord, nfn, nameorder);
    i = 0;
    while (i < nfn) {
        j = i; while (j < nfn && fn_name[ord[j]] == fn_name[ord[i]]) ++j;
        if (j - i > 1) { k = i; while (k < j) { fn_nth[ord[k]] = k - i + 1; ++k; } }
        i = j;
    }
    free((char *)ord);

    // globals by data offset, each one's size up to the next
    g_sym = (int *)xalloc((isym + 1) * sizeof(int)); g_size = (int *)xalloc((isym + 1) * sizeof(int));
    ng = 0; i = 0;
    while (i < isym) { if (sy_cls[i] == SC_GLO && defined(i)) g_sym[ng++] = i; ++i; }
    msort(g_sym, ng, gorder);
    i = 0;
    while (i < ng) {
        j = i + 1; while (j < ng && sy_val[g_sym[j]] <= sy_val[g_sym[i]]) ++j;
        g_size[i] = (j < ng ? sy_val[g_sym[j]] : imemsz) - sy_val[g_sym[i]];
        ++i;
    }
    // patches by address: code ones and data ones
    cp_ix = (int *)xalloc((ipat + 1) * sizeof(int)); dp_ix = (int *)xalloc((ipat + 1) * sizeof(int));
    ncp = ndp = 0; i = 0;
    while (i < ipat) {
        if (pt_type[i] == P_DCODE || pt_type[i] == P_DDATA || pt_type[i] == P_DSYM) dp_ix[ndp++] = i; else cp_ix[ncp++] = i;
        ++i;
    }
    msort(cp_ix, ncp, cp_key); msort(dp_ix, ndp, cp_key);
    byid = iota(isym); msort(byid, isym, idkey);

    // ---- the image's rows into the tables ----
    T = tb[T_IMAGES];
    im = trec(T);
    tset(T, im, IM_ID, id); tset(T, im, IM_PATH, psid); tset(T, im, IM_SIZE, ilen);
    tset(T, im, IM_CRC, arc_crc32(0, ib, ilen) & M32); tset(T, im, IM_BITS, iW * 8);
    tset(T, im, IM_CODE, icode); tset(T, im, IM_DATA, idata); tset(T, im, IM_MEMSZ, imemsz); tset(T, im, IM_ENTRY, ientry & M32);

    // the files the map names
    fileset = (int *)xalloc((sm_nf + 1) * sizeof(int));
    nfs = 0; i = 0;
    while (i < sm_nf) {
        f = sf_fe[i];
        k = 0; while (k < nfs && fileset[k] != f) ++k;
        if (k == nfs) fileset[nfs++] = f;
        ++i;
    }
    msort(fileset, nfs, feorder);
    i = 0;
    while (i < nfs) { r = trec(tb[T_IMGF]); tset(tb[T_IMGF], r, 0, id); tset(tb[T_IMGF], r, 1, fileset[i]); ++i; }
    tset(T, im, IM_NFILES, nfs);
    free((char *)fileset);

    // rows, by (off, file, line); their file a source file's number (fe), -1 none
    rows = iota(sm_nr);
    msort(rows, sm_nr, roworder);
    rbase = tb[T_ROWS]->n;
    nrw = sm_nr;
    i = 0;
    while (i < nrw) {
        r = trec(tb[T_ROWS]);
        tset(tb[T_ROWS], r, RW_IMAGE, id); tset(tb[T_ROWS], r, RW_OFF, mr_off[rows[i]]);
        tset(tb[T_ROWS], r, RW_FILE, fid(mr_file[rows[i]])); tset(tb[T_ROWS], r, RW_LINE, mr_line[rows[i]]);
        ++i;
    }
    tset(T, im, IM_ROW0, rbase); tset(T, im, IM_NROW, nrw);

    // functions, with the map's file and line (its last function at a start),
    // else the first row's with a line; the end line, the last row's of that file
    smf = iota(sm_nfn);
    sorti_a = mf_start;
    msort(smf, sm_nfn, numcmp);
    fbase = tb[T_FUNCS]->n;
    rk = 0; k = 0;
    while (k < nfn) {
        start = fn_start[k]; end = fnend(k);
        while (rk < nrw && mr_off[rows[rk]] < start) ++rk;
        file = -1; line = 0; m = -1;
        // the last map function at START
        lo = 0; hi = sm_nfn - 1;
        while (lo <= hi) { md = (lo + hi) / 2; if (mf_start[smf[md]] <= start) { m = md; lo = md + 1; } else hi = md - 1; }
        if (m >= 0 && mf_start[smf[m]] == start) m = smf[m]; else m = -1;
        if (m >= 0) { file = fid(mf_file[m]); line = mf_line[m]; }
        prev = 0;
        j = rk;
        while (j < nrw && mr_off[rows[j]] < end) {
            r = rows[j];
            if (file < 0 && mr_line[r] > 0) { file = fid(mr_file[r]); line = mr_line[r]; }
            if (fid(mr_file[r]) == file && mr_line[r] > prev) prev = mr_line[r];
            ++j;
        }
        if (prev < line) prev = line;
        flags = (fn_made[k] ? FF_MADE : 0) | (fn_sym[k] >= 0 && (sy_attrs[fn_sym[k]] & A_STATIC) ? FF_STATIC : 0) | (m >= 0 ? FF_MAPPED : 0);
        r = trec(tb[T_FUNCS]);
        tset(tb[T_FUNCS], r, FN_ID, fbase + k); tset(tb[T_FUNCS], r, FN_IMAGE, id); tset(tb[T_FUNCS], r, FN_START, start);
        tset(tb[T_FUNCS], r, FN_WORDS, end - start); tset(tb[T_FUNCS], r, FN_NAME, fn_name[k]);
        tset(tb[T_FUNCS], r, FN_FILE, file); tset(tb[T_FUNCS], r, FN_LINE, line); tset(tb[T_FUNCS], r, FN_ENDLINE, prev);
        tset(tb[T_FUNCS], r, FN_FLAGS, flags); tset(tb[T_FUNCS], r, FN_NTH, fn_nth[k]);
        ++k;
    }
    tset(T, im, IM_FUNC0, fbase); tset(T, im, IM_NFUNC, nfn);
    free((char *)smf); free((char *)rows);

    // symbols, by (name, value, class, ...); a symbol's id is its place
    sy_sid = (int *)xalloc((isym + 1) * sizeof(int)); sy_rank = (int *)xalloc((isym + 1) * sizeof(int));
    i = 0; while (i < isym) { sy_sid[i] = sym_sid(i); ++i; }
    ord = iota(isym);
    msort(ord, isym, symorder);
    sbase = tb[T_SYMS]->n;
    i = 0;
    while (i < isym) {
        s = ord[i]; sy_rank[s] = sbase + i;
        r = trec(tb[T_SYMS]);
        tset(tb[T_SYMS], r, SY_ID, sbase + i); tset(tb[T_SYMS], r, SY_IMAGE, id); tset(tb[T_SYMS], r, SY_NAME, sy_sid[s]);
        tset(tb[T_SYMS], r, SY_CLS, sy_cls[s]); tset(tb[T_SYMS], r, SY_ATTRS, sy_attrs[s] & M32); tset(tb[T_SYMS], r, SY_TYPE, sy_type[s] & M32);
        tset(tb[T_SYMS], r, SY_VALUE, sy_val[s] & M32); tset(tb[T_SYMS], r, SY_VALUEHI, (sy_val[s] >> 32) & M32);
        ++i;
    }
    tset(T, im, IM_SYM0, sbase); tset(T, im, IM_NSYM, isym);
    free((char *)ord);

    // references: every operand that names something, every pointer in initialised data
    refbase = tb[T_REFS]->n;
    i = 0; j = 0;
    while (i < ins.n) {
        if ((ins.a[i] & 3) != 2) { ++i; continue; }
        off = ins.a[i] >> 2; op = opw(off);
        pt = patch_at(cp_ix, ncp, off + 1);
        ++i;
        // a call c4rlink left out: the ADJ 0 or IMM it became, and the
        // name it called (the last of a word's, as c4r.js's loop leaves it)
        while (j < st_n && st_at[j] < off) ++j;
        if (j < st_n && st_at[j] == off && (op == OP_ADJ || op == OP_IMM)) {
            while (j + 1 < st_n && st_at[j + 1] == off) ++j;
            f = funcof(off);
            ref_add(id, fbase + f, NONE, off, R_STUB, intern(ib + st_noff[j], st_nlen[j]), 0);
            continue;
        }
        if (pt < 0) continue;
        f = funcof(off); from = fbase + f;
        pv = pt_val[pt];
        if (pt_type[pt] == P_CODE) {
            t = funcof(pv);
            if ((op == OP_JMP || op == OP_BZ || op == OP_BNZ) && t == f) continue;          // a label
            if (t >= 0 && fn_start[t] == pv) ref_add(id, from, NONE, off, op == OP_JSR ? R_CALL : R_TAKEN, fbase + t, 0);
            else ref_add(id, from, NONE, off, R_CODE, t >= 0 ? fbase + t : NONE, (t >= 0 ? pv - fn_start[t] : pv) & M32);
        } else if (pt_type[pt] == P_DATA) {
            g = globalat(pv);
            cl = cslen(pv);
            // a unit's string literals follow its globals with no symbol: one
            // past a global's first word, after a NUL, is a literal
            if (g >= 0 && cl >= 2 && pv - sy_val[g_sym[g]] >= iW && pv >= 1 && pv - 1 < idata && ib[idataoff + pv - 1] == 0) g = -1;
            if (g >= 0) ref_add(id, from, NONE, off, R_GLOBAL, sy_rank[g_sym[g]], (pv - sy_val[g_sym[g]]) & M32);
            else if (cl >= 0) ref_add(id, from, NONE, off, R_STRING, pv & M32, 0);
            else ref_add(id, from, NONE, off, R_DATA, pv & M32, 0);
        } else if (pt_type[pt] > 0) {
            s = sym_byid(pt_type[pt]);
            // c4r.js's name, "+V" taken off again where V is digits
            ref_add(id, from, NONE, off, R_EXTERN, s >= 0 ? sy_sid[s] : noname(pt_type[pt], pv > 0 ? 0 : pv), pv & M32);
        }
    }
    i = 0;
    while (i < ndp) {
        pt = dp_ix[i];
        // the last data patch at an address is that address's
        if (i + 1 < ndp && pt_addr[dp_ix[i + 1]] == pt_addr[pt]) { ++i; continue; }
        g = globalat(pt_addr[pt]);
        s = g >= 0 ? sy_rank[g_sym[g]] : NONE;
        pv = pt_val[pt];
        if (pt_type[pt] == P_DCODE) {
            t = funcof(pv);
            ref_add(id, NONE, s, pt_addr[pt] & M32, R_DFUNC, t >= 0 ? fbase + t : NONE, (t >= 0 ? pv - fn_start[t] : pv) & M32);
        } else if (pt_type[pt] == P_DDATA) ref_add(id, NONE, s, pt_addr[pt] & M32, R_DDATA, pv & M32, 0);
        else { k = sym_byid(pv); ref_add(id, NONE, s, pt_addr[pt] & M32, R_DEXTERN, k >= 0 ? sy_sid[k] : noname(pv, 0), 0); }
        ++i;
    }
    // sorted in place: this image's refs, by their fields
    n = tb[T_REFS]->n - refbase;
    ord = iota(n);
    msort(ord, n, reforder);
    buf = xalloc(n * RF_N * 4 + 4);
    i = 0; while (i < n) { memcpy(buf + i * RF_N * 4, tb[T_REFS]->b + (refbase + ord[i]) * RF_N * 4, RF_N * 4); ++i; }
    if (n) memcpy(tb[T_REFS]->b + refbase * RF_N * 4, buf, n * RF_N * 4);
    free(buf); free((char *)ord);
    tset(T, im, IM_REF0, refbase); tset(T, im, IM_NREF, n);

    // the patch table, by (addr, type, val)
    ord = iota(ipat);
    msort(ord, ipat, patchorder);
    tset(T, im, IM_PATCH0, tb[T_PATCH]->n); tset(T, im, IM_NPATCH, ipat);
    i = 0;
    while (i < ipat) {
        j = ord[i];
        r = trec(tb[T_PATCH]);
        tset(tb[T_PATCH], r, 0, id); tset(tb[T_PATCH], r, 1, pt_addr[j] & M32);
        tset(tb[T_PATCH], r, 2, pt_type[j] & M32); tset(tb[T_PATCH], r, 3, pt_val[j] & M32);
        ++i;
    }
    free((char *)ord);

    free((char *)fn_start); free((char *)fn_name); free((char *)fn_made); free((char *)fn_sym); free((char *)fn_nth);
    free((char *)g_sym); free((char *)g_size); free((char *)cp_ix); free((char *)dp_ix); free((char *)byid);
    free((char *)sy_sid); free((char *)sy_rank);
}

// ---- the manifest ----
static int nlive, live[257];
static char ldir[257 * 48];
static void read_manifest() {
    char path[300], *b, *p, *q;
    int n, k;
    nlive = 0;
    join(path, o_db, "MANIFEST");
    if (!(b = slurp(path, &n))) return;
    b[n] = 0;
    if (!ustarts(b, "CES1\n")) die(path, ": not a CES1 manifest", 0);
    p = b + 5;
    while (*p) {
        q = p; while (*q && *q != '\n') ++q;
        if (q > p) {
            if (!ustarts(p, "build ") || nlive >= 256) die(path, ": a bad line", 0);
            live[nlive] = uatoi(p + 6);
            p = p + 6; while (*p >= '0' && *p <= '9') ++p;
            if (*p != ' ' || q - p > 47) die(path, ": a bad line", 0);
            ++p;
            k = q - p; memcpy(ldir + nlive * 48, p, k); ldir[nlive * 48 + k] = 0;
            ++nlive;
        }
        p = *q ? q + 1 : q;
    }
    free(b);
}

// remove the build directories under DB/snap that no manifest line names
static int gc() {
    char snap[300], name[256], sub[600], d[300];
    int i, k, j, keep, n;
    read_manifest();
    join(snap, o_db, "snap");
    n = 0; i = 0;
    while ((k = ureaddir(snap, i, name)) >= 0) {
        ++i;
        if (k != 1) continue;
        ustrcpy(d, "snap/"); ustrcat(d, name);
        keep = 0; j = 0;
        while (j < nlive) { if (!ustrcmp(ldir + j * 48, d)) keep = 1; ++j; }
        if (keep) continue;
        join(sub, snap, name);
        rmtree(sub);
        say("removed ", sub, " (no manifest line names it)");
        ++n; i = 0;
    }
    if (!n) say("nothing to remove in ", snap, 0);
    return 0;
}

// a table to FILE: the header (magic, tag, version, record bytes, count, payload CRC, fields, 0) and its records
static void put_table(char *dir, char *file, char *tag, int recsize, int count, char *payload, int len, int nf) {
    char h[HDR], path[400];
    memset(h, 0, HDR);
    memcpy(h, "CES1", 4); memcpy(h + 4, tag, 4);
    wr32(h + 8, 1); wr32(h + 12, recsize); wr32(h + 16, count);
    wr32(h + 20, arc_crc32(0, payload, len) & M32); wr32(h + 24, nf);
    join(path, dir, file);
    write_file2(path, h, HDR, payload, len);
}

static int *fe_rank;
static int rowsline(int a, int b) {
    struct tab *t;
    int c;
    t = tb[T_ROWS];
    if ((c = ucmp(tget(t, a, RW_FILE), tget(t, b, RW_FILE)))) return c;
    if ((c = ucmp(tget(t, a, RW_LINE), tget(t, b, RW_LINE)))) return c;
    if ((c = ucmp(tget(t, a, RW_IMAGE), tget(t, b, RW_IMAGE)))) return c;
    return ucmp(tget(t, a, RW_OFF), tget(t, b, RW_OFF));
}
static int refsto(int a, int b) {
    struct tab *t;
    int c;
    t = tb[T_REFS];
    if ((c = ucmp(tget(t, a, RF_KIND), tget(t, b, RF_KIND)))) return c;
    if ((c = ucmp(tget(t, a, RF_TARGET), tget(t, b, RF_TARGET)))) return c;
    if ((c = ucmp(tget(t, a, RF_IMAGE), tget(t, b, RF_IMAGE)))) return c;
    if ((c = ucmp(tget(t, a, RF_FROM), tget(t, b, RF_FROM)))) return c;
    if ((c = ucmp(tget(t, a, RF_FROMSYM), tget(t, b, RF_FROMSYM)))) return c;
    return ucmp(tget(t, a, RF_AT), tget(t, b, RF_AT));
}
static int namesorder(int a, int b) {
    struct tab *t;
    int c;
    t = tb[T_NAMES];
    if ((c = ucmp(tget(t, a, 0), tget(t, b, 0)))) return c;
    return ucmp(tget(t, a, 1), tget(t, b, 1));
}
static void name_add(int name, int kind, int id) {
    int r;
    r = trec(tb[T_NAMES]);
    tset(tb[T_NAMES], r, 0, name); tset(tb[T_NAMES], r, 1, ((kind << 28) | id) & M32);
}
// field F of every record of table T, a sid (or with FE a file's number, -1 none) put to its final value
static void remap(int t, int f, int fe, int kind_only) {
    struct tab *x;
    int i, v;
    x = tb[t];
    i = 0;
    while (i < x->n) {
        if (kind_only && tget(x, i, RF_KIND) != R_EXTERN && tget(x, i, RF_KIND) != R_DEXTERN && tget(x, i, RF_KIND) != R_STUB) { ++i; continue; }
        v = tget(x, i, f);
        if (fe) tset(x, i, f, v == M32 ? NONE : fe_rank[v]);
        else tset(x, i, f, s_final[v]);
        ++i;
    }
}

// build DO_DROP out of the manifest, under the lock; its directory stays for --gc
static int drop() {
    char path[300], line[300], *b, *p;
    int i, f;
    join(lockdir, o_db, "LOCK");
    if (umkdir(lockdir) < 0) die(lockdir, ": another writer has the store (or one stopped: remove it)", 0);
    locked = 1;
    read_manifest();
    num(line, do_drop);
    f = -1; i = 0;
    while (i < nlive) { if (live[i] == do_drop) f = i; ++i; }
    if (f < 0) die("build ", line, " is not in the manifest");
    b = xalloc(256 * 64 + 64);
    ustrcpy(b, "CES1\n");
    i = 0;
    while (i < nlive) {
        if (i != f) {
            p = b + ustrlen(b);
            ustrcpy(p, "build "); p = num(p + 6, live[i]); *p++ = ' '; *p = 0;
            ustrcat(p, ldir + i * 48); ustrcat(p, "\n");
        }
        ++i;
    }
    join(path, o_db, "MANIFEST.tmp");
    write_file2(path, b, ustrlen(b), 0, 0);
    sync_all();
    p = xalloc(300);
    join(p, o_db, "MANIFEST");
    if (urename(path, p) < 0) die("cannot rename ", path, 0);
    sync_all();
    free(b); free(p);
    unlock();
    say("build ", line, " out of the manifest (--gc removes its directory)");
    return 0;
}

// S is 1 to MAX printable ASCII characters
static int printable(char *s, int max) {
    int i;
    i = 0;
    while (s[i] >= ' ' && s[i] <= '~') ++i;
    return i > 0 && i <= max && !s[i];
}

static int usage() {
    ufprintf(STDERR, "usage: ceimport --images DIR --db DB --id N [--src TREE] [--skip-games | --games] [--label TEXT] [--rev REV] [--made TIME] [--img-g FLAG]\n");
    ufprintf(STDERR, "                [--compiler TEXT] [--cflags TEXT] [--set NAME] [--skipped TEXT]... [--skip PATH]... [-q]\n");
    ufprintf(STDERR, "       ceimport --drop N --db DB\n");
    ufprintf(STDERR, "       ceimport --gc --db DB\n");
    return 1;
}

int main(int argc, char **argv) {
    char path[600], tmp[400], fin[400], snap[400], line[600], bits[32], *b, *p, *q, *lines, *bt, *tb_;
    int i, k, n, *ord, len, psid, nskip, do_gc, ntext;
    long st[4];
    int f, sid, nls, tlen, tcap, *mid;
    struct vec tx;
    struct tab *x;

    NONE = 0xFFFFFFFFL; M32 = 0xFFFFFFFFL;
    if (sizeof(int) != 8) { ufprintf(STDERR, "%s: 64-bit C4IX only\n", me); return 1; }
    o_src = "/usr"; o_rev = "unknown"; o_made = "unknown"; o_imgg = 0; o_id = 0; do_gc = 0;
    k = 1;
    while (k < argc) {
        p = argv[k];
        if (!ustrcmp(p, "--skip-games")) { skip_games = 1; ++k; continue; }
        if (!ustrcmp(p, "--games")) { o_games = 1; ++k; continue; }
        if (!ustrcmp(p, "-q")) { quiet = 1; ++k; continue; }
        if (!ustrcmp(p, "--gc")) { do_gc = 1; ++k; continue; }
        if (k + 1 >= argc) return usage();
        if (!ustrcmp(p, "--images")) o_images = argv[k + 1];
        else if (!ustrcmp(p, "--db")) o_db = argv[k + 1];
        else if (!ustrcmp(p, "--id")) o_id = uatoi(argv[k + 1]);
        else if (!ustrcmp(p, "--src")) o_src = argv[k + 1];
        else if (!ustrcmp(p, "--rev")) o_rev = argv[k + 1];
        else if (!ustrcmp(p, "--made")) o_made = argv[k + 1];
        else if (!ustrcmp(p, "--img-g")) o_imgg = argv[k + 1];
        else if (!ustrcmp(p, "--label")) o_label = argv[k + 1];
        else if (!ustrcmp(p, "--compiler")) o_compiler = argv[k + 1];
        else if (!ustrcmp(p, "--cflags")) o_cflags = argv[k + 1];
        else if (!ustrcmp(p, "--set")) o_set = argv[k + 1];
        else if (!ustrcmp(p, "--drop")) { do_drop = uatoi(argv[k + 1]); if (do_drop < 1) die("--drop N: N >= 1", 0, 0); }
        else if (!ustrcmp(p, "--skip")) { if (nleave >= 64) die("--skip: 64 at most", 0, 0); o_leave[nleave++] = argv[k + 1]; }
        else if (!ustrcmp(p, "--skipped")) {
            q = argv[k + 1];
            if (!printable(q, 200)) die("--skipped: 1 to 200 printable ASCII characters, no \";\"", 0, 0);
            i = 0; while (q[i]) { if (q[i] == ';') die("--skipped: 1 to 200 printable ASCII characters, no \";\"", 0, 0); ++i; }
            if (ustrlen(o_skipped) + ustrlen(q) + 2 > 2000) die("--skipped: 2,000 characters at most in all", 0, 0);
            if (o_skipped[0]) ustrcat(o_skipped, "; ");
            ustrcat(o_skipped, q);
        }
        else return usage();
        k = k + 2;
    }
    if (do_gc) { if (!o_db || do_drop) return usage(); return gc(); }
    if (do_drop) { if (!o_db) return usage(); return drop(); }
    if (!o_images || !o_db || o_id < 1) return usage();
    if (o_games && skip_games) die("--games or --skip-games, not both", 0, 0);
    if (o_label) {
        i = 0;
        while (o_label[i] >= ' ' && o_label[i] <= '~') ++i;
        if (!i || i > 80 || o_label[i]) die("--label: 1 to 80 printable ASCII characters", 0, 0);
    }
    if (o_compiler && !printable(o_compiler, 80)) die("--compiler: 1 to 80 printable ASCII characters", 0, 0);
    if (o_cflags && !printable(o_cflags, 80)) die("--cflags: 1 to 80 printable ASCII characters", 0, 0);
    if (o_set) {
        i = 0;
        while ((o_set[i] >= 'A' && o_set[i] <= 'Z') || (o_set[i] >= 'a' && o_set[i] <= 'z') || (o_set[i] >= '0' && o_set[i] <= '9') ||
               o_set[i] == '.' || o_set[i] == '_' || o_set[i] == '-') ++i;
        if (!i || i > 40 || o_set[i]) die("--set: 1 to 40 of A-Z a-z 0-9 . _ -", 0, 0);
    }
    if (ustrlen(o_db) > 200 || ustrlen(o_images) > 200 || ustrlen(o_src) > 200) die("a path too long", 0, 0);
    if (!o_imgg) {
        join(path, o_src, ".img_g");
        o_imgg = "unknown";
        if ((b = slurp(path, &n))) {
            b[n] = 0;
            while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == ' ' || b[n - 1] == '\r' || b[n - 1] == '\t')) b[--n] = 0;
            p = b; while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
            o_imgg = p;
        }
    }
    i = 0; while (i < T_N) { tb[i] = tabnew(tnf[i]); ++i; }

    // ---- the store: its lock, its manifest, the build's directory ----
    umkdir(o_db);
    join(snap, o_db, "snap"); umkdir(snap);
    join(lockdir, o_db, "LOCK");
    if (umkdir(lockdir) < 0) die(lockdir, ": another writer has the store (or one stopped: remove it)", 0);
    locked = 1;
    read_manifest();
    i = 0; while (i < nlive) { if (live[i] == o_id) { num(line, o_id); die("build ", line, " is in the manifest already; builds are never rewritten"); } ++i; }
    num(line, o_id);
    join(fin, snap, line);
    ustrcpy(tmp, fin); ustrcat(tmp, ".tmp");
    if (ustat(tmp, st) >= 0) rmtree(tmp);
    if (ustat(fin, st) >= 0) rmtree(fin);          // not live: an earlier write cut short
    if (umkdir(tmp) < 0) die("cannot make ", tmp, 0);
    join(path, tmp, "img");
    if (umkdir(path) < 0) die("cannot make ", path, 0);

    // ---- the images, each read, refused, skipped or analysed ----
    walk(o_images, "");
    i = 0;
    while (i < nleave) {
        k = 0;
        while (k < ip_at.n && ustrcmp(ip + ip_at.a[k], o_leave[i])) ++k;
        if (k == ip_at.n) die("--skip ", o_leave[i], ": no such image below --images");
        ++i;
    }
    ord = iota(ip_at.n);
    msort(ord, ip_at.n, pcmp);
    internz("");
    nimg = 0; nskip = 0; bits[0] = 0;
    k = 0;
    while (k < ip_at.n) {
        p = ip + ip_at.a[ord[k]];
        ++k;
        i = 0;
        while (i < nleave && ustrcmp(p, o_leave[i])) ++i;
        if (i < nleave) { say("skip ", p, ": left out (--skip)"); ++nskip; continue; }
        if (private_(p)) {
            if (!skip_games && !o_games) die(p, ": a private game's image; refused", 0);
            say("skip ", p, ": a private game"); ++nskip; continue;
        }
        join(path, o_images, p);
        if (!(ib = slurp(path, &ilen))) die("cannot read ", path, 0);
        if (readc4r() < 0) { say("skip ", p, ": not read"); ++nskip; img_free(); free(ib); continue; }
        readsmap();
        readstub();
        if (!sm_ok) { say("skip ", p, ": no source map"); ++nskip; img_free(); smap_free(); stub_free(); free(ib); continue; }
        i = 0;
        while (i < sm_nf) {
            if (!o_games && sf_plen[i] >= 6 && !memcmp(ib + sf_poff[i], "games/", 6)) {
                n = sf_plen[i] < 200 ? sf_plen[i] : 200;
                memcpy(line, ib + sf_poff[i], n); line[n] = 0;
                if (!skip_games) { ufprintf(STDERR, "%s: %s: its map names %s; games are refused\n", me, p, line); unlock(); exit(1); }
                if (!quiet) uprintf("%s: skip %s: a game (its map names %s)\n", me, p, line);
                break;
            }
            ++i;
        }
        if (i < sm_nf) { ++nskip; img_free(); smap_free(); stub_free(); free(ib); continue; }
        // kept: its strings and files known, analysed into the tables
        psid = internz(p);
        i = 0;
        while (i < sm_nf) {
            sid = intern(ib + sf_poff[i], sf_plen[i]);
            sf_fe[i] = fe_get(sid, sm_flags & 1, sf_crc[i] & M32, sf_size[i]);
            ++i;
        }
        analyse(nimg, psid);
        // the image itself, whole
        ustrcpy(line, "img/");
        n = nimg; line[4] = '0' + n / 1000 % 10; line[5] = '0' + n / 100 % 10; line[6] = '0' + n / 10 % 10; line[7] = '0' + n % 10;
        ustrcpy(line + 8, ".c4r");
        join(path, tmp, line);
        write_file2(path, ib, ilen, 0, 0);
        if (iW == 4 && !bits32) { bits32 = 1; ustrcat(bits, bits[0] ? ",32" : "32"); }
        if (iW == 8 && !bits64) { bits64 = 1; ustrcat(bits, bits[0] ? ",64" : "64"); }
        ++nimg;
        img_free(); smap_free(); stub_free(); free(ib);
    }
    vfree(&ins);
    if (!nimg) die("no images to import in ", o_images, 0);

    // ---- the strings sorted: str.dat, and each sid's offset ----
    ord = iota(s_off.n);
    msort(ord, s_off.n, sorder);
    s_final = (int *)xalloc(s_off.n * sizeof(int));
    b = xalloc(sa_n + s_off.n);
    n = 0; i = 0;
    while (i < s_off.n) {
        s_final[ord[i]] = n;
        memcpy(b + n, sa + s_off.a[ord[i]], s_len.a[ord[i]]);
        n = n + s_len.a[ord[i]];
        b[n++] = 0;
        ++i;
    }
    put_table(tmp, "str.dat", "STRS", 1, n, b, n, 0);
    free(b); free((char *)ord);

    // ---- the source files, by (path, crc): their text and line starts ----
    ord = iota(fe_path.n);
    msort(ord, fe_path.n, feorder);
    fe_rank = (int *)xalloc((fe_path.n + 1) * sizeof(int));
    ntext = 0; nls = 0;
    // the text first measured, then gathered
    i = 0;
    while (i < fe_path.n) {
        f = ord[i];
        fe_rank[f] = i;
        ++i;
    }
    x = tb[T_FILES];
      tx.n = tx.cap = 0; tx.a = 0;
      tb_ = 0; tlen = 0; tcap = 0;
      i = 0;
      while (i < fe_path.n) {
          f = ord[i];
          k = trec(x);
          sid = fe_path.a[f];
          tset(x, k, 0, i); tset(x, k, 1, s_final[sid]); tset(x, k, 2, fe_size.a[f]);
          tset(x, k, 3, fe_has.a[f] ? fe_crc.a[f] : 0);
          tset(x, k, 5, 0); tset(x, k, 6, 0); tset(x, k, 7, nls); tset(x, k, 8, 0);
          n = s_len.a[sid] < 400 ? s_len.a[sid] : 400;
          memcpy(line, sa + s_off.a[sid], n); line[n] = 0;
          if (line[0] == '<') { tset(x, k, 4, FL_PSEUDO); ++i; continue; }
          join(path, o_src, line);
          if (ustat(path, st) < 0) {
              tset(x, k, 4, FL_MISSING);
              if (!quiet) uprintf("%s: file %s: not under %s\n", me, line, o_src);
              ++i; continue;
          }
          if (st[0] != 2 || !(bt = slurp(path, &len))) die("cannot read ", path, 0);
          if (fe_has.a[f] && (arc_crc32(0, bt, len) & M32) != fe_crc.a[f]) {
              tset(x, k, 4, FL_CHANGED);
              if (!quiet) uprintf("%s: file %s: changed since it was compiled\n", me, line);
              free(bt); ++i; continue;
          }
          tset(x, k, 4, FL_TEXT); tset(x, k, 5, tlen); tset(x, k, 6, len);
          // appended to the text
          if (tlen + len > tcap) {
              n = tcap ? tcap * 2 : 1 << 22;
              while (tlen + len > n) n = n * 2;
              p = xalloc(n);
              if (tlen) memcpy(p, tb_, tlen);
              if (tb_) free(tb_);
              tb_ = p; tcap = n;
          }
          memcpy(tb_ + tlen, bt, len);
          if (len) {
              vput(&tx, 0);
              n = 0; while (n < len - 1) { if (bt[n] == 10) vput(&tx, n + 1); ++n; }
          }
          tlen = tlen + len;
          tset(x, k, 8, tx.n - nls);
          nls = tx.n;
          free(bt);
          ++i;
      }
      // tx.n is the count of line starts so far, kept in nls; the starts themselves in tx.a
      put_table(tmp, "text.dat", "TEXT", 1, tlen, tb_ ? tb_ : "", tlen, 0);
      lines = xalloc(tx.n * 4 + 4);
      i = 0; while (i < tx.n) { wr32(lines + i * 4, tx.a[i]); ++i; }
      put_table(tmp, "lines.idx", "LINE", 4, tx.n, lines, tx.n * 4, 0);
      free(lines);
      ntext = tlen;
      if (tb_) free(tb_);
      vfree(&tx);
    free((char *)ord);

    // ---- every name and file put to its final value ----
    remap(T_IMAGES, IM_PATH, 0, 0);
    remap(T_FUNCS, FN_NAME, 0, 0);
    remap(T_FUNCS, FN_FILE, 1, 0);
    remap(T_SYMS, SY_NAME, 0, 0);
    remap(T_ROWS, RW_FILE, 1, 0);
    remap(T_IMGF, 1, 1, 0);
    remap(T_REFS, RF_TARGET, 0, 1);

    // ---- the indexes ----
    n = tb[T_ROWS]->n; ord = iota(n); msort(ord, n, rowsline);
    i = 0; while (i < n) { k = trec(tb[T_RLIX]); tset(tb[T_RLIX], k, 0, ord[i]); ++i; }
    free((char *)ord);
    n = tb[T_REFS]->n; ord = iota(n); msort(ord, n, refsto);
    i = 0; while (i < n) { k = trec(tb[T_RTIX]); tset(tb[T_RTIX], k, 0, ord[i]); ++i; }
    free((char *)ord);
    if (tb[T_FUNCS]->n >= 1 << 28 || tb[T_SYMS]->n >= 1 << 28) die("too many functions or symbols for names.idx", 0, 0);
    x = tb[T_IMAGES]; i = 0; while (i < x->n) { name_add(tget(x, i, IM_PATH), NK_IMAGE, i); ++i; }
    x = tb[T_FILES]; i = 0; while (i < x->n) { name_add(tget(x, i, 1), NK_FILE, i); ++i; }
    x = tb[T_FUNCS]; i = 0; while (i < x->n) { name_add(tget(x, i, FN_NAME), NK_FUNC, i); ++i; }
    x = tb[T_SYMS]; i = 0;
    while (i < x->n) {
        if (tget(x, i, SY_CLS) == SC_GLO && !(tget(x, i, SY_ATTRS) & A_EXTERN)) name_add(tget(x, i, SY_NAME), NK_GLOBAL, i);
        ++i;
    }
    x = tb[T_NAMES]; n = x->n; ord = iota(n); msort(ord, n, namesorder);
    b = xalloc(n * 8 + 8);
    i = 0; while (i < n) { memcpy(b + i * 8, x->b + ord[i] * 8, 8); ++i; }
    if (n) memcpy(x->b, b, n * 8);
    free(b); free((char *)ord);

    // ---- written: build.txt, the tables ----
    b = xalloc(8192);
    p = b;
    ustrcpy(p, "id: "); p = num(p + 4, o_id); *p++ = '\n';
    *p = 0; ustrcat(p, "rev: "); ustrcat(p, o_rev); ustrcat(p, "\nmade: "); ustrcat(p, o_made);
    ustrcat(p, "\nimg_g: "); ustrcat(p, o_imgg); ustrcat(p, "\nbits: "); ustrcat(p, bits);
    ustrcat(p, "\nsource: "); ustrcat(p, o_images); ustrcat(p, "\ntool: ceimport 1\n");
    if (o_label) { ustrcat(p, "label: "); ustrcat(p, o_label); ustrcat(p, "\n"); }
    if (o_games) ustrcat(p, "games: yes\n");
    if (o_compiler) { ustrcat(p, "compiler: "); ustrcat(p, o_compiler); ustrcat(p, "\n"); }
    if (o_cflags) { ustrcat(p, "cflags: "); ustrcat(p, o_cflags); ustrcat(p, "\n"); }
    if (o_set) { ustrcat(p, "set: "); ustrcat(p, o_set); ustrcat(p, "\n"); }
    if (o_skipped[0]) { ustrcat(p, "skipped: "); ustrcat(p, o_skipped); ustrcat(p, "\n"); }
    ustrcat(p, "images: ");
    p = p + ustrlen(p); p = num(p, nimg); *p++ = '\n'; *p = 0;
    join(path, tmp, "build.txt");
    write_file2(path, b, ustrlen(b), 0, 0);
    free(b);
    i = 0;
    while (i < T_N) {
        x = tb[i];
        put_table(tmp, tfile[i], ttag[i], x->nf * 4, x->n, x->b ? x->b : "", x->n * x->nf * 4, x->nf);
        ++i;
    }

    // ---- made live: synced, renamed, the manifest rewritten ----
    sync_all();
    if (urename(tmp, fin) < 0) die("cannot rename ", tmp, " to its build's name");
    sync_all();
    b = xalloc(256 * 64 + 64);
    ustrcpy(b, "CES1\n");
    live[nlive] = o_id;
    ustrcpy(ldir + nlive * 48, "snap/"); num(ldir + nlive * 48 + 5, o_id);
    ++nlive;
    sorti_a = live;
    mid = iota(nlive);
    msort(mid, nlive, numcmp);
    i = 0;
    while (i < nlive) {
        p = b + ustrlen(b);
        ustrcpy(p, "build "); p = num(p + 6, live[mid[i]]); *p++ = ' '; *p = 0;
        ustrcat(p, ldir + mid[i] * 48); ustrcat(p, "\n");
        ++i;
    }
    join(path, o_db, "MANIFEST.tmp");
    write_file2(path, b, ustrlen(b), 0, 0);
    sync_all();
    join(line, o_db, "MANIFEST");
    if (urename(path, line) < 0) die("cannot rename ", path, 0);
    sync_all();
    free(b);
    unlock();

    {
        uprintf("%s: build %d in %s: %d images, %d files (%d bytes of text), %d functions, %d symbols, %d rows, %d references, %d patches; %d skipped\n",
                me, o_id, fin, nimg, tb[T_FILES]->n, ntext, tb[T_FUNCS]->n, tb[T_SYMS]->n, tb[T_ROWS]->n, tb[T_REFS]->n, tb[T_PATCH]->n, nskip);
    }
    return 0;
}
