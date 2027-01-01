// C4IX userland: cp -- copy files.
//
//   cp SRC DST          a file to DST, or into DST if it is a directory
//   cp SRC... DIR       each into DIR
//   cp -r SRC... DST    a directory and everything in it too
//   cp -P SRC... DST    a symbolic link copied as a link, not what it names
//
// With -r, symbolic links are copied as links too (GNU's cp -R does the
// same): a link to a directory is not gone into, and a link to itself
// cannot make the copy go round for ever.
//
// It copies up to 1 MB a call (plan-fastdisk D1), fewer with less memory
// free: each read() or write() of a disk's file costs disk commands of its
// own, and a call past 128 KB is the kernel's steps with one metadata
// commit for the call.
//
// A copy is a RAM file like any other (persist keeps it at the next
// save), or on a mounted disk's file system written to the disk; copied
// off a mounted disc (mount.c) it is read from the drive as it is copied,
// a buffer at a time. A short write is a full disk, or no memory left for
// a RAM file: cp says how much went in, and leaves that much.

#include "c4ix_user.h"

enum { BUF = 1048576, BUF_MID = 131072, BUF_SMALL = 32768, NAME_MAX = UNAME_BUF, PATHW = C4IX_PATH_MAX };

static char *buf;
static int bufn;
static int rec, nofollow;

static int isdir(char *p) {
    long st[4];
    return ustat(p, st) == 0 && st[0] == 1;
}
// the last component of P
static char *base(char *p) {
    char *b;
    b = p;
    while (*p) { if (*p == '/' && p[1]) b = p + 1; ++p; }
    return b;
}
// A/B into out: 0, or -1 when it does not fit
static int join(char *out, char *a, char *b) { return upathjoin(out, PATHW, a, b); }

static int copy_file(char *src, char *dst) {
    int in, out, n, w, bad, kb, rem;
    if ((in = uopen(src, O_RD)) < 0) { ufprintf(STDERR, "cp: cannot read %s\n", src); return 1; }
    if ((out = uopen(dst, O_WR + O_CREATE + O_TRUNCATE)) < 0) {
        uclose(in);
        ufprintf(STDERR, "cp: cannot write %s\n", dst);
        return 1;
    }
    bad = 0;
    kb = 0;     // KB written, kept apart from the bytes over so 2 GB fits
    rem = 0;
    while ((n = uread(in, buf, bufn)) > 0) {
        w = write(out, buf, n);
        if (w > 0) { rem = rem + w; kb = kb + (rem >> 10); rem = rem & 1023; }
        if (w != n) {
            ufprintf(STDERR, "cp: %s: no room after %d KB (the disk is full, or memory for a RAM file)\n", dst, kb);
            bad = 1;
            break;
        }
    }
    if (n < 0) { ufprintf(STDERR, "cp: %s: a read failed\n", src); bad = 1; }
    uclose(in);
    // a disk's file is written back at the close: that can find it full
    if (uclose(out) < 0 && !bad) { ufprintf(STDERR, "cp: %s: could not be written to its disk (full?)\n", dst); bad = 1; }
    return bad;
}
static int copy(char *src, char *dst);
// is P a symbolic link
static int islink(char *p) {
    long st[4];
    return ulstat2(p, st, 1) == 0 && st[0] == 4;
}
// the link SRC made again at DST, holding the same path; what DST was goes
static int copy_link(char *src, char *dst) {
    char t[PATHW];
    int n;
    long st[4];
    if ((n = ureadlink(src, t, PATHW - 1)) < 0) { ufprintf(STDERR, "cp: cannot read the link %s\n", src); return 1; }
    t[n] = 0;
    // a file or a link there goes; a directory stays, and the link fails
    if (ulstat2(dst, st, 1) == 0 && st[0] != 1) uunlink(dst);
    if (usymlink(t, dst) < 0) { ufprintf(STDERR, "cp: cannot make the link %s\n", dst); return 1; }
    return 0;
}
static int copy_dir(char *src, char *dst) {
    char name[NAME_MAX], s[PATHW], d[PATHW];
    int i, bad;
    if (!rec) { ufprintf(STDERR, "cp: %s is a directory: cp -r\n", src); return 1; }
    if (!isdir(dst) && umkdir(dst) < 0) { ufprintf(STDERR, "cp: cannot make %s\n", dst); return 1; }
    bad = 0;
    i = 0;
    while (udirent(src, i, name) >= 0) {
        if (join(s, src, name) < 0 || join(d, dst, name) < 0) { ++bad; ++i; continue; }
        bad = bad + copy(s, d);
        ++i;
    }
    return bad;
}
// is P a FIFO (F6)
static int isfifo(char *p) {
    long st[ST_WORDS];
    return ustat2(p, st, ST_WORDS) == 0 && (st[ST_MODE] & 61440) == 4096;
}
static int copy(char *src, char *dst) {
    long st[ST_WORDS];
    if ((rec || nofollow) && islink(src)) return copy_link(src, dst);
    // a FIFO: reading it would wait for a writer. Under -r it is made again
    if (isfifo(src)) {
        if (!rec) { ufprintf(STDERR, "cp: %s is a FIFO: cp -r makes one\n", src); return 1; }
        ustat2(src, st, ST_WORDS);
        if (umkfifo(dst, st[ST_MODE] & 4095) < 0) { ufprintf(STDERR, "cp: cannot make the FIFO %s\n", dst); return 1; }
        return 0;
    }
    if (isdir(src)) return copy_dir(src, dst);
    return copy_file(src, dst);
}

int main(int argc, char **argv) {
    char d[PATHW];
    char *dst;
    int a, k, bad, todir;
    a = 1;
    rec = 0; nofollow = 0;
    while (a < argc && argv[a][0] == '-' && argv[a][1]) {
        if (!ustrcmp(argv[a], "-r") || !ustrcmp(argv[a], "-R")) rec = 1;
        else if (!ustrcmp(argv[a], "-P")) nofollow = 1;
        else if (!ustrcmp(argv[a], "-rP") || !ustrcmp(argv[a], "-Pr") || !ustrcmp(argv[a], "-a")) { rec = 1; nofollow = 1; }
        else { ufprintf(STDERR, "usage: cp [-r] [-P] SRC... DST\n"); return 1; }
        ++a;
    }
    if (argc - a < 2) { ufprintf(STDERR, "usage: cp [-r] [-P] SRC... DST\n"); return 1; }
    dst = argv[argc - 1];
    todir = isdir(dst);
    if (argc - a > 2 && !todir) { ufprintf(STDERR, "cp: %s is not a directory\n", dst); return 1; }
    bufn = BUF;
    if (!(buf = (char *)ualloc(bufn))) { bufn = BUF_MID; buf = (char *)ualloc(bufn); }
    if (!buf) { bufn = BUF_SMALL; buf = (char *)ualloc(bufn); }
    if (!buf) { ufprintf(STDERR, "cp: no memory\n"); return 1; }
    bad = 0;
    k = a;
    while (k < argc - 1) {
        if (todir) {
            if (join(d, dst, base(argv[k])) < 0) { ++bad; ++k; continue; }
            bad = bad + copy(argv[k], d);
        } else bad = bad + copy(argv[k], dst);
        ++k;
    }
    return bad != 0;
}
