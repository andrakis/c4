// C4IX userland: ls. Asks the kernel for one directory entry at a
// time, since the directory tree is kernel memory. Directories are
// marked with a trailing '/', symbolic links with '@'.
//
// ls [-l] [PATH...]: the files named first, then each directory named,
// under its name when there are several -- the shell expands ls *.c into
// the names, as sh does. -l: a line each, its type and mode, names, its
// owner and group (their names, or a number no name is for: c4ix_pw.h), size,
// when it last changed (UTC: "Dec 13 14:02", or the year for a date more
// than six months from now; "-" where it is not known), and for a
// symbolic link the path it holds (NAME -> TARGET). A symbolic
// link named on the line is listed as the directory or file it names, as
// ls does, unless -l: then it is the link.
//
// A PATH that cannot be looked at is said on stderr, and ls ends with 1
// (BusyBox's ls's status, the ls beside it in C4IX; GNU's says 2), so
// `ls FILE > /dev/null 2>&1 || ...` sees a file not there.

#include "c4ix_user.h"
#include "c4ix_pw.h"

static int longf;
static int bad;               // a PATH not looked at: ls ends with 1
static int now;              // the date, for -l's: 0 with none
static char *mons[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

// V's two digits at O, the first PAD where V < 10: past them
static char *two(char *o, int v, int pad) {
    o[0] = v < 10 ? pad : '0' + v / 10;
    o[1] = '0' + v % 10;
    return o + 2;
}
// ls -l's date of S into OUT (13 bytes): "Dec 13 14:02", "Dec 13  2025"
static void datestr(int s, char *out) {
    int f[7], d;
    char *o;
    if (!s) { ustrcpy(out, "           -"); return; }
    ucivil(s, f);
    d = now - s;
    o = ustrcpy(out, mons[f[1] - 1]) - 1;
    *o++ = ' ';
    o = two(o, f[2], ' ');
    *o++ = ' ';
    if (now && d < 15724800 && d > 0 - 15724800) { o = two(o, f[3], '0'); *o++ = ':'; o = two(o, f[4], '0'); }
    else { *o++ = ' '; o = two(o, f[0] / 100, '0'); o = two(o, f[0] % 100, '0'); }
    *o = 0;
}

// MODE's ten letters, ls -l's: the type, then rwx three times
static void modestr(int mode, char *s) {
    int t, i;
    char *rwx;
    t = mode & 61440;
    s[0] = t == 16384 ? 'd' : t == 40960 ? 'l' : t == 4096 ? 'p' : t == 8192 ? 'c' : t == 24576 ? 'b' : '-';
    rwx = "rwxrwxrwx";
    i = 0;
    while (i < 9) { s[1 + i] = (mode & (256 >> i)) ? rwx[i] : '-'; ++i; }
    // setuid, setgid and sticky, over the execute letters as ls shows them
    if (mode & 2048) s[3] = (mode & 64) ? 's' : 'S';
    if (mode & 1024) s[6] = (mode & 8) ? 's' : 'S';
    if (mode & 512) s[9] = (mode & 1) ? 't' : 'T';
    s[10] = 0;
}

// PATH not looked at, R the -errno why: said on stderr, and counted
static void nopath(char *path, int r) {
    ufprintf(STDERR, "ls: %s: %s\n", path, r == 0 - 13 ? "permission denied" : "no such file or directory");
    bad = 1;
}

// a line of ls -l for PATH, shown as NAME
static void ls_long(char *path, char *name) {
    char m[12], t[C4IX_PATH_MAX], d[24];
    long st[ST_WORDS]; int n, r;
    if ((r = ulstat2(path, st, ST_WORDS)) < 0) { nopath(path, r); return; }
    modestr(st[ST_MODE], m);
    datestr(st[ST_WTIME], d);
    uprintf("%s %3d %-5s ", m, st[ST_NLINK], pw_nameof(st[ST_UID], 0));
    uprintf("%-5s %9d %s %s", pw_nameof(st[ST_GID], 1), st[ST_SIZE], d, name);
    if (st[ST_TYPE] == 4 && (n = ureadlink(path, t, C4IX_PATH_MAX - 1)) >= 0) { t[n] = 0; uprintf(" -> %s", t); }
    uprintf("\n");
}

static void ls_dir(char *path, char *shown) {
    char name[UNAME_BUF];      // a whole name (udirent)
    char cwd[C4IX_PATH_MAX], full[C4IX_PATH_MAX];
    int i, kind, n;

    n = 0;
    i = 0;
    while ((kind = udirent(path, i | UREADDIR_KINDS, name)) >= 0) {
        if (longf) {
            if (upathjoin(full, C4IX_PATH_MAX, path, name) < 0) uprintf("%s\n", name);
            else ls_long(full, name);
        } else uprintf("%s%s\n", name, kind == 1 ? "/" : kind == 2 ? "@" : "");
        ++n;
        ++i;
    }
    if (!n) {
        if (shown) uprintf("(%s is empty)\n", shown);
        else if (ugetcwd(cwd, C4IX_PATH_MAX) > 0) uprintf("(%s is empty)\n", cwd);
        else uprintf("(empty)\n");
    }
}

// a directory ls lists inside, not as a line of its own (with -l, a link
// to one is a line)
static int listed_inside(char *p) {
    long st[4];
    if (longf && ulstat2(p, st, 1) == 0 && st[0] == 4) return 0;
    return ustat(p, st) == 0 && st[0] == 1;
}

int main(int argc, char **argv) {
    int k; long st[4]; int many, a, r; long ts[2];

    a = 1;
    longf = 0;
    bad = 0;
    now = uclock(0, ts) < 0 ? 0 : ts[0];
    while (a < argc && argv[a][0] == '-' && argv[a][1]) {
        if (!ustrcmp(argv[a], "-l")) longf = 1;
        else { ufprintf(STDERR, "usage: ls [-l] [PATH...]\n"); return 1; }
        ++a;
    }
    if (argc - a < 1) { ls_dir(".", 0); return bad; }
    k = a;
    while (k < argc) {
        if ((r = ulstat2(argv[k], st, 1)) < 0) nopath(argv[k], r);
        else if (!listed_inside(argv[k])) {
            if (longf) ls_long(argv[k], argv[k]);
            else uprintf("%s\n", argv[k]);
        }
        ++k;
    }
    many = argc - a > 1;
    k = a;
    while (k < argc) {
        if (listed_inside(argv[k])) {
            if (many) uprintf("%s:\n", argv[k]);
            ls_dir(argv[k], argv[k]);
        }
        ++k;
    }
    return bad;
}
