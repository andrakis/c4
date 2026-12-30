// ce_ces1.c -- cedb's first backend: a CES1 store (docs/codeengine.md, "A
// store"), the format tools/ce/ce-write-ces1.mjs writes.
//
// Nothing is read whole. A record is read where it lies, with lseek and
// read (C4IX has neither mmap nor pread: a disk's file is read a span at a
// time, vfs.c vfs_pread), through a block cache of ce_cache_kb (cedb -c,
// 4 MB by default). A build is a directory of fifteen files, each a 32-byte
// header and its payload; the headers are checked when the build is first
// used, the payloads' CRCs are not (tools/ce/ce-check.mjs checks a store
// before it is copied anywhere).

#include "ce_backend.h"

extern int ce_cache_kb;

enum { BS = 4096, WAYS = 4, HDR = 32, MAXB = 256 };
// the build's files: its tables (CE_*), then the blobs, then the image open
enum { F_STR = 12, F_TEXT = 13, F_LINES = 14, F_IMG = 15, F_N = 16 };
static char *fname[15] = { "images.rec", "files.rec", "imgfiles.rec", "funcs.rec", "syms.rec", "rows.rec", "refs.rec",
                           "patch.rec", "locals.rec", "rows-line.idx", "refs-to.idx", "names.idx",
                           "str.dat", "text.dat", "lines.idx" };
static char *ftag[15] = { "IMGS", "FILE", "IMGF", "FUNC", "SYMS", "ROWS", "REFS", "PTCH", "LOCL", "RLIX", "RTIX", "NAME",
                          "STRS", "TEXT", "LINE" };
static int ffields[15] = { 20, 9, 2, 10, 8, 4, 7, 4, 4, 1, 1, 2, 0, 0, 0 };

static char dbdir[160];
static int cur;                         // the build in use, or -1
static int fd[F_N], cnt[F_N], rsz[F_N];
static int imgopen;                     // the image fd[F_IMG] has open, or -1
static char bdir[240];                  // the build's directory
// the manifest's builds, as last read
static int nlive, live[MAXB];
static char ldir[MAXB * 40];

// ---- the block cache: WAYS-way sets, the least lately used block of a set
// read over. A block's key is its file's (the build's files by number, an
// image as F_N + its id); a new build empties it.
static int nb, *bkey, *bblk, *blen, *bstamp, stamp;
static char *bdata;

static int rd32(char *b) {
    int v;
    v = (b[0] & 255) | ((b[1] & 255) << 8) | ((b[2] & 255) << 16) | ((b[3] & 255) << 24);
    if (b[3] & 128) v = v | (-1 << 31);
    return v;
}

static void flush() {
    int s;
    s = 0;
    while (s < nb) { bkey[s] = -1; ++s; }
}

// block BLK of file KEY (descriptor F), and how much of it there is in blen[]: its slot, or -1
static int block(int key, int f, int blk) {
    int h, k, s, v, n, got;
    h = (key * 7919 + blk * 31) & (nb - 1);
    v = h;
    k = 0;
    while (k < WAYS) {
        s = (h + k) & (nb - 1);
        if (bkey[s] == key && bblk[s] == blk) { bstamp[s] = ++stamp; return s; }
        if (bstamp[s] < bstamp[v]) v = s;
        ++k;
    }
    if (ulseek(f, blk * BS, 0) < 0) return -1;
    got = 0;
    while (got < BS) {
        n = uread(f, bdata + v * BS + got, BS - got);
        if (n <= 0) break;
        got = got + n;
    }
    bkey[v] = key; bblk[v] = blk; blen[v] = got; bstamp[v] = ++stamp;
    return v;
}

// N bytes of file KEY (descriptor F) from OFF into BUF: how many there were
static int cread(int key, int f, int off, char *buf, int n) {
    int s, o, k, done;
    done = 0;
    while (done < n) {
        if ((s = block(key, f, off / BS)) < 0) break;
        o = off % BS;
        if (o >= blen[s]) break;
        k = blen[s] - o;
        if (k > n - done) k = n - done;
        memcpy(buf + done, bdata + s * BS + o, k);
        done = done + k; off = off + k;
    }
    return done;
}

// ---- the manifest and the builds ---------------------------------------------

static char mf[16384];
static int ces1_builds(int *ids, int max) {
    char path[200], *p, *q;
    int n, k, id;
    ustrcpy(path, dbdir); ustrcat(path, "/MANIFEST");
    nlive = 0;
    if ((n = uslurp(path, mf, 16383)) < 4) return 0;
    mf[n] = 0;
    if (!ustarts(mf, "CES1\n")) return 0;
    p = mf + 5;
    while (*p) {
        q = p;
        while (*q && *q != 10) ++q;
        if (ustarts(p, "build ") && nlive < MAXB) {
            p = p + 6;
            id = 0;
            while (*p >= '0' && *p <= '9') { id = id * 10 + (*p - '0'); ++p; }
            if (*p == ' ') {
                ++p;
                k = 0;
                while (p < q && k < 39) { ldir[nlive * 40 + k] = *p; ++k; ++p; }
                ldir[nlive * 40 + k] = 0;
                live[nlive] = id;
                ++nlive;
            }
        }
        p = *q ? q + 1 : q;
    }
    k = 0;
    while (k < nlive && k < max) { ids[k] = live[k]; ++k; }
    return k;
}

static int builddir(int build, char *out) {
    int k, ids[1];
    ces1_builds(ids, 0);
    k = 0;
    while (k < nlive) {
        if (live[k] == build) { ustrcpy(out, dbdir); ustrcat(out, "/"); ustrcat(out, ldir + k * 40); return 0; }
        ++k;
    }
    return -1;
}

static int ces1_info(int build, char *buf, int max) {
    char path[260];
    int n;
    if (builddir(build, path) < 0) return -1;
    ustrcat(path, "/build.txt");
    if ((n = uslurp(path, buf, max - 1)) < 0) return -1;
    buf[n] = 0;
    return n;
}

static void closeall() {
    int k;
    k = 0;
    while (k < F_N) { if (fd[k] >= 0) uclose(fd[k]); fd[k] = -1; ++k; }
    imgopen = -1;
}

static int ces1_use(int build) {
    char path[300], h[HDR], *m;
    int k;
    long st[4];
    if (build == cur) return 0;
    closeall();
    cur = -1;
    flush();
    if (builddir(build, bdir) < 0) { ustrcpy(ce_err, "no such build"); return -1; }
    k = 0;
    while (k < 15) {
        ustrcpy(path, bdir); ustrcat(path, "/"); ustrcat(path, fname[k]);
        m = 0;
        if ((fd[k] = uopen(path, O_RD)) < 0) m = "cannot be opened";
        else if (uread(fd[k], h, HDR) != HDR) m = "is shorter than its header";
        else if (!ustarts(h, "CES1") || h[4] != ftag[k][0] || h[5] != ftag[k][1] || h[6] != ftag[k][2] || h[7] != ftag[k][3])
            m = "is not the CES1 file it should be (its magic or tag)";
        else if (rd32(h + 8) != 1) m = "is not version 1";
        else if (rd32(h + 24) != ffields[k] || (ffields[k] && rd32(h + 12) != 4 * ffields[k]) ||
                 (!ffields[k] && rd32(h + 12) != (k == F_LINES ? 4 : 1))) m = "has records of another size";
        else if (ustat(path, st) < 0 || st[1] != HDR + rd32(h + 12) * rd32(h + 16)) m = "is not as long as its header says";
        if (m) {
            ustrcpy(ce_err, fname[k]); ustrcat(ce_err, " "); ustrcat(ce_err, m);
            closeall();
            return -1;
        }
        rsz[k] = rd32(h + 12);
        cnt[k] = rd32(h + 16);
        ++k;
    }
    cur = build;
    return 0;
}

// ---- records ---------------------------------------------------------------------

static int ces1_count(int t) { return t >= 0 && t < CE_NTABLES && cur >= 0 ? cnt[t] : 0; }

static int ces1_rec(int t, int i, int *out) {
    char b[CE_MAXFIELDS * 4];
    int k, n;
    if (cur < 0 || t < 0 || t >= CE_NTABLES || i < 0 || i >= cnt[t]) return -1;
    n = rsz[t];
    if (cread(t, fd[t], HDR + i * n, b, n) != n) return -1;
    k = 0;
    while (k < ffields[t]) { out[k] = rd32(b + 4 * k); ++k; }
    return 0;
}

static int ces1_str(int s, char *buf, int max) {
    int n, k, got;
    n = 0;
    buf[0] = 0;
    if (cur < 0 || s < 0 || s >= cnt[F_STR]) return 0;
    while (n < max - 1) {
        k = max - 1 - n;
        if (k > 64) k = 64;
        got = cread(F_STR, fd[F_STR], HDR + s + n, buf + n, k);
        if (got <= 0) break;
        k = 0;
        while (k < got && buf[n + k]) ++k;
        n = n + k;
        if (k < got) break;
    }
    buf[n] = 0;
    return n;
}

static int ces1_text(int off, char *buf, int n) {
    if (cur < 0 || off < 0 || off >= cnt[F_TEXT]) return 0;
    if (n > cnt[F_TEXT] - off) n = cnt[F_TEXT] - off;
    return cread(F_TEXT, fd[F_TEXT], HDR + off, buf, n);
}

static int ces1_line(int i) {
    char b[4];
    if (cur < 0 || i < 0 || i >= cnt[F_LINES]) return 0;
    if (cread(F_LINES, fd[F_LINES], HDR + 4 * i, b, 4) != 4) return 0;
    return rd32(b);
}

static int ces1_image(int image, int off, char *buf, int n) {
    char path[300], num[16];
    int k;
    if (cur < 0 || image < 0 || image >= cnt[CE_IMAGES]) return 0;
    if (imgopen != image) {
        if (fd[F_IMG] >= 0) uclose(fd[F_IMG]);
        imgopen = -1;
        uitoa(image, num);
        ustrcpy(path, bdir); ustrcat(path, "/img/");
        k = ustrlen(num);
        while (k < 4) { ustrcat(path, "0"); ++k; }
        ustrcat(path, num); ustrcat(path, ".c4r");
        if ((fd[F_IMG] = uopen(path, O_RD)) < 0) return 0;
        imgopen = image;
    }
    return cread(F_N + image, fd[F_IMG], off, buf, n);
}

static void ces1_close() { closeall(); cur = -1; }

static int ces1_open(char *db) {
    int k, ids[1];
    if (ustrlen(db) > 150) { ustrcpy(ce_err, "the store's path is too long"); return -1; }
    ustrcpy(dbdir, db);
    cur = -1; imgopen = -1;
    k = 0;
    while (k < F_N) { fd[k] = -1; ++k; }
    nb = 16;
    while (nb * 2 * (BS / 1024) <= ce_cache_kb) nb = nb * 2;
    bdata = (char *)malloc(nb * BS);
    bkey = (int *)malloc(nb * sizeof(int)); bblk = (int *)malloc(nb * sizeof(int));
    blen = (int *)malloc(nb * sizeof(int)); bstamp = (int *)malloc(nb * sizeof(int));
    if (!bdata || !bkey || !bblk || !blen || !bstamp) { ustrcpy(ce_err, "no memory for the block cache"); return -1; }
    k = 0;
    while (k < nb) { bkey[k] = -1; bstamp[k] = 0; ++k; }
    stamp = 0;
    ces1_builds(ids, 0);
    if (!ustarts(mf, "CES1\n")) { ustrcpy(ce_err, "no CES1 MANIFEST in "); ustrcat(ce_err, db); return -1; }
    return 0;
}

struct ce_be ce_ces1 = { "ces1", ces1_open, ces1_builds, ces1_info, ces1_use, ces1_count, ces1_rec,
                         ces1_str, ces1_text, ces1_line, ces1_image, ces1_close };
