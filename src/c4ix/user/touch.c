// C4IX userland: touch -- a file's times (docs/c4ix-files.md, F2).
//
//   touch [-c] [-a | -m] [-d DATE | -r FILE] FILE...
//
// Each FILE's access and modification times made now, or DATE's ("@SECS",
// "YYYY-MM-DD", "YYYY-MM-DD HH:MM[:SS]", UTC), or FILE's (-r); a FILE that
// is not there is made, empty, unless -c. -a sets the access time alone,
// -m the modification time alone. Its change time is now.

#include "c4ix_user.h"

int main(int argc, char **argv) {
    int a, j, nocreate, which, t;
    long tv[4], st[ST_WORDS];
    int bad, fd, r;
    char *ref, *date;
    nocreate = 0; which = 3; ref = 0; date = 0;
    a = 1;
    while (a < argc && argv[a][0] == '-' && argv[a][1]) {
        if (!ustrcmp(argv[a], "--")) { ++a; break; }
        if ((!ustrcmp(argv[a], "-d") || !ustrcmp(argv[a], "-r")) && a + 1 < argc) {
            if (argv[a][1] == 'd') date = argv[a + 1]; else ref = argv[a + 1];
            a = a + 2;
            continue;
        }
        j = 1;
        while (argv[a][j]) {
            if (argv[a][j] == 'c') nocreate = 1;
            else if (argv[a][j] == 'a') which = 1;
            else if (argv[a][j] == 'm') which = 2;
            else { ufprintf(STDERR, "usage: touch [-c] [-a | -m] [-d DATE | -r FILE] FILE...\n"); return 1; }
            ++j;
        }
        ++a;
    }
    if (a >= argc) { ufprintf(STDERR, "usage: touch [-c] [-a | -m] [-d DATE | -r FILE] FILE...\n"); return 1; }
    // the times: now, DATE's, or FILE's
    tv[0] = 0; tv[1] = UT_NOW; tv[2] = 0; tv[3] = UT_NOW;
    if (date) {
        if ((t = uparsedate(date)) < 0) { ufprintf(STDERR, "touch: %s: not a date (@SECS, YYYY-MM-DD, YYYY-MM-DD HH:MM[:SS])\n", date); return 1; }
        tv[0] = t; tv[1] = UT_SET; tv[2] = t; tv[3] = UT_SET;
    } else if (ref) {
        if (ustat2(ref, st, ST_WORDS) < 0) { ufprintf(STDERR, "touch: %s: no such file\n", ref); return 1; }
        tv[0] = st[ST_ATIME]; tv[1] = UT_SET; tv[2] = st[ST_WTIME]; tv[3] = UT_SET;
    }
    if (!(which & 1)) tv[1] = UT_OMIT;
    if (!(which & 2)) tv[3] = UT_OMIT;
    bad = 0;
    while (a < argc) {
        if (ustat(argv[a], st) < 0) {
            if (nocreate) { ++a; continue; }
            if ((fd = uopen(argv[a], O_WR + O_CREATE)) < 0) { ufprintf(STDERR, "touch: cannot make %s\n", argv[a]); bad = 1; ++a; continue; }
            uclose(fd);
        }
        if ((r = uutime(argv[a], tv, 0)) < 0) { ufprintf(STDERR, "touch: %s: its times could not be set (error %d)\n", argv[a], 0 - r); bad = 1; }
        ++a;
    }
    return bad;
}
