// C4IX userland: ln -- links (docs/c4ix-files.md).
//
//   ln [-s] [-f] [-n] TARGET [NAME]    NAME made a link to TARGET; without
//                                      NAME, TARGET's last part, here
//   ln [-s] [-f] [-n] TARGET... DIR    one in DIR for each, by its last part
//
// -s makes a symbolic link: NAME holds TARGET's text, which need not name
// anything yet, and is read again each time NAME is used (a relative
// TARGET from NAME's own directory). Without -s, a hard link: a second
// name for the file TARGET, on the same filesystem, not for a directory.
// -f takes away a NAME that is there first. -n: a NAME that is a symbolic
// link to a directory is the NAME to replace, not a directory to put the
// link in.

#include "c4ix_user.h"

enum { PATHW = C4IX_PATH_MAX };

static int sym, force, nodir;

// is P a directory, a symbolic link to one too unless -n says not
static int isdir(char *p) {
    long st[4];
    if (nodir && ulstat2(p, st, 1) == 0 && st[0] == 4) return 0;
    return ustat(p, st) == 0 && st[0] == 1;
}
// is anything at P, a link that names nothing too
static int there(char *p) {
    long st[4];
    return ulstat2(p, st, 1) == 0;
}
// the last part of P, without a '/' after it
static char *base(char *p, char *out) {
    int n, e, b;
    n = ustrlen(p);
    e = n;
    while (e > 1 && p[e - 1] == '/') --e;
    b = e;
    while (b > 0 && p[b - 1] != '/') --b;
    n = 0;
    while (b < e && n < PATHW - 1) { out[n] = p[b]; ++n; ++b; }
    out[n] = 0;
    return out;
}

static int one(char *target, char *name) {
    int r;
    if (there(name)) {
        if (!force) { ufprintf(STDERR, "ln: %s is there already (ln -f takes it away first)\n", name); return 1; }
        if (uunlink(name) < 0) { ufprintf(STDERR, "ln: cannot take away %s\n", name); return 1; }
    }
    if (sym) {
        r = usymlink(target, name);
        if (r < 0) {
            if (r == 0 - 2) ufprintf(STDERR, "ln: %s: its folder is not there\n", name);
            else if (r == 0 - 28) ufprintf(STDERR, "ln: %s: no room (the disk is full, or memory)\n", name);
            else if (r == 0 - 30) ufprintf(STDERR, "ln: %s: the disk is read-only\n", name);
            else if (r == 0 - 1) ufprintf(STDERR, "ln: %s: no links can be made there\n", name);
            else ufprintf(STDERR, "ln: cannot make %s (error %d)\n", name, 0 - r);
            return 1;
        }
        return 0;
    }
    if (!there(target)) { ufprintf(STDERR, "ln: %s is not there\n", target); return 1; }
    if (isdir(target)) { ufprintf(STDERR, "ln: %s is a directory: only ln -s links one\n", target); return 1; }
    if (ulink(target, name) < 0) {
        ufprintf(STDERR, "ln: cannot link %s to %s (another filesystem? ln -s can)\n", name, target);
        return 1;
    }
    return 0;
}

static int usage() {
    ufprintf(STDERR, "usage: ln [-s] [-f] [-n] TARGET [NAME]\n       ln [-s] [-f] [-n] TARGET... DIR\n");
    return 1;
}

int main(int argc, char **argv) {
    char b[PATHW], d[PATHW];
    char *dst;
    int a, j, k, bad, n;
    a = 1;
    sym = 0; force = 0; nodir = 0;
    while (a < argc && argv[a][0] == '-' && argv[a][1]) {
        if (!ustrcmp(argv[a], "--")) { ++a; break; }
        j = 1;
        while (argv[a][j]) {
            if (argv[a][j] == 's') sym = 1;
            else if (argv[a][j] == 'f') force = 1;
            else if (argv[a][j] == 'n') nodir = 1;
            else return usage();
            ++j;
        }
        ++a;
    }
    n = argc - a;
    if (n < 1) return usage();
    // one TARGET: its last part, in the working directory
    if (n == 1) return one(argv[a], base(argv[a], b));
    dst = argv[argc - 1];
    if (n == 2 && !isdir(dst)) return one(argv[a], dst);
    if (!isdir(dst)) { ufprintf(STDERR, "ln: %s is not a directory\n", dst); return 1; }
    bad = 0;
    k = a;
    while (k < argc - 1) {
        if (upathjoin(d, PATHW, dst, base(argv[k], b)) < 0) { ufprintf(STDERR, "ln: %s/%s: too long\n", dst, b); ++bad; }
        else bad = bad + one(argv[k], d);
        ++k;
    }
    return bad != 0;
}
