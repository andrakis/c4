// regextest -- libc's regex, fnmatch and glob (musl 1.2.5's, musl/) and
// the wide characters they stand on (wchar.c), then the file calls
// Busybox's applets want (posix.c), then what the editors' ports asked for
// (vi, ncurses, nano: the editors' plan's E2). Its output is compared with
// regextest.txt (libjs/tests/test-libjs.sh), and each line says what it
// checks. All but the "files:" and "c4ix:" lines are what the host's gcc
// and glibc print too (gcc -m32 -D_GNU_SOURCE): the cases keep to what
// POSIX says (no messages, which differ, and no bytes past ASCII, which
// glibc's C locale refuses) -- but for "a{1", which musl calls REG_BADBR
// (10) and glibc REG_EBRACE (9), as POSIX lets either.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <regex.h>
#include <fnmatch.h>
#include <glob.h>
#include <wchar.h>
#include <wctype.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <pwd.h>
#include <dirent.h>
#include <ctype.h>
#include <signal.h>
#include <time.h>
#include <termios.h>
#include <locale.h>
#include <sched.h>
#include <langinfo.h>
#include <search.h>
#include <utime.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <err.h>
#include <features.h>
#include <sys/cdefs.h>
#include <sys/poll.h>
#include <sys/resource.h>
#include <strings.h>

static void re(char *pat, int cflags, char *s, int eflags) {
    regex_t r;
    regmatch_t m[4];
    int e, k;
    char buf[80];
    printf("re %s %s%s%s \"", cflags & REG_EXTENDED ? "ERE" : "BRE", cflags & REG_ICASE ? "icase " : "",
           cflags & REG_NEWLINE ? "newline " : "", eflags & REG_NOTBOL ? "notbol " : "");
    k = 0;
    while (pat[k]) { if (pat[k] == '\n') printf("\\n"); else putchar(pat[k]); ++k; }
    printf("\" on \"");
    k = 0;
    while (s[k]) { if (s[k] == '\n') printf("\\n"); else putchar(s[k]); ++k; }
    printf("\":");
    if ((e = regcomp(&r, pat, cflags))) {
        printf(" error %d, a message %d\n", e, regerror(e, &r, buf, sizeof buf) > 1);
        return;
    }
    if ((e = regexec(&r, s, 4, m, eflags))) printf(" no match (%d)", e);
    else {
        k = 0;
        while (k < 4 && k <= (int)r.re_nsub) {
            printf(" %d-%d", (int)m[k].rm_so, (int)m[k].rm_eo);
            ++k;
        }
    }
    printf(", %d groups\n", (int)r.re_nsub);
    regfree(&r);
}

static void fm(char *pat, char *s, int flags) {
    printf("fnmatch \"%s\" \"%s\" %d: %s\n", pat, s, flags, fnmatch(pat, s, flags) ? "no" : "yes");
}

static void touch(char *path) {
    int fd;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 420);
    write(fd, "x", 1);
    close(fd);
}

static void gl(char *pat, int flags) {
    glob_t g;
    int r, k;
    r = glob(pat, flags, 0, &g);
    printf("glob %s %d: %d,", pat, flags, r);
    if (!r) {
        k = 0;
        printf(" %d:", (int)g.gl_pathc);
        while (k < (int)g.gl_pathc) { printf(" %s", g.gl_pathv[k]); ++k; }
        globfree(&g);
    }
    printf("\n");
}

// ---- what the editors asked for (docs/c4ix-design.md; the editors' plan, E2) ----

// regexec with REG_STARTEND: PAT's match in S's SO to EO
static void rse(char *pat, int cflags, char *s, int so, int eo, int eflags) {
    regex_t r;
    regmatch_t m[3];
    int e, k;
    printf("startend %s \"%s\" on \"", cflags & REG_EXTENDED ? "ERE" : "BRE", pat);
    k = 0;
    while (s[k]) { if (s[k] == '\n') printf("\\n"); else putchar(s[k]); ++k; }
    printf("\" %d-%d%s%s:", so, eo, eflags & REG_NOTBOL ? " notbol" : "", eflags & REG_NOTEOL ? " noteol" : "");
    if (regcomp(&r, pat, cflags)) { printf(" no regcomp\n"); return; }
    m[0].rm_so = so;
    m[0].rm_eo = eo;
    m[1].rm_so = m[1].rm_eo = m[2].rm_so = m[2].rm_eo = -9;
    e = regexec(&r, s, 3, m, eflags | REG_STARTEND);
    if (e) printf(" no match (%d)\n", e);
    else printf(" %d-%d, %d-%d, %d-%d\n", (int)m[0].rm_so, (int)m[0].rm_eo, (int)m[1].rm_so, (int)m[1].rm_eo,
                (int)m[2].rm_so, (int)m[2].rm_eo);
    regfree(&r);
}

static int t_cmp(const void *a, const void *b) { return strcmp((char *)a, (char *)b); }
static char t_seen[64];
static void t_walk(const void *node, VISIT v, int depth) {
    // in order: the keys at postorder and leaf (an AVL tree, musl's, and glibc's red-black
    // one have other shapes, so preorder, endorder and the depths are not compared)
    if (v == postorder || v == leaf) { strcat(t_seen, " "); strcat(t_seen, *(char **)node); }
}

static int no_dots(const struct dirent *e) { return e->d_name[0] != '.'; }
static int by_version(const struct dirent **a, const struct dirent **b) { return strverscmp((*a)->d_name, (*b)->d_name); }

static int sign(int v) { return v < 0 ? -1 : v > 0; }

static void editors() {
    char *names[7];
    void *root, *p;
    char *mine[3], *line;
    struct lconv *lc;
    struct dirent **list;
    struct tm tm;
    time_t t;
    struct termios tio;
    wchar_t ws[4];
    char tmpl[40], hay[16];
    FILE *f;
    DIR *d;
    struct stat st;
    int k, n, e, fd, cap, len[5];

    // errno's codes are macros, which #if sees
#if defined(EINTR) && defined(EAGAIN) && defined(ENOENT) && EINTR == 4 && EAGAIN == 11
    printf("errno: macros EINTR %d EAGAIN %d ENOENT %d EWOULDBLOCK %d\n", EINTR, EAGAIN, ENOENT, EWOULDBLOCK);
#else
    printf("errno: no macros\n");
#endif

    // environ: libc's, following setenv, and a vector of the program's own
    setenv("E2VAR", "one", 1);
    k = 0;
    n = -1;
    while (environ[k]) { if (!strcmp(environ[k], "E2VAR=one")) n = k; ++k; }
    printf("environ: E2VAR=one %s", n >= 0 ? "there" : "missing");
    unsetenv("E2VAR");
    k = 0;
    n = -1;
    while (environ[k]) { if (!strncmp(environ[k], "E2VAR=", 6)) n = k; ++k; }
    printf(", unset %s", n >= 0 ? "there" : "gone");
    mine[0] = "E2A=x";
    mine[1] = "E2C=z";
    mine[2] = 0;
    environ = mine;
    printf("; own vector: E2A %s E2B %s", getenv("E2A"), getenv("E2B") ? getenv("E2B") : "-");
    setenv("E2B", "y", 1);
    unsetenv("E2C");
    printf(", setenv E2B: %s %s %s, mine[0] %s", environ[0], environ[1], environ[2] ? environ[2] : "-", mine[0]);
    // (environ stays the library's copy of mine: glibc's setenv reallocs the
    // vector it had before, so the one the program had is no longer anyone's)
    printf("; E2A %s\n", getenv("E2A") ? getenv("E2A") : "-");

    // the locale: C's
    unsetenv("LC_ALL");
    unsetenv("LC_CTYPE");
    unsetenv("LANG");
    printf("locale: %s", setlocale(LC_ALL, "C"));
    printf(" %s", setlocale(LC_CTYPE, 0));
    printf(" %s", setlocale(LC_ALL, ""));
    printf(" %s", setlocale(LC_NUMERIC, "POSIX"));
    printf(" %s", setlocale(LC_ALL, "xx_YY.UTF-8") ? "xx" : "none");
    lc = localeconv();
    printf("; lconv [%s] [%s] [%s] %d %d\n", lc->decimal_point, lc->thousands_sep, lc->currency_symbol,
           (int)lc->frac_digits, (int)lc->n_sign_posn);
    printf("langinfo: [%s] [%s] [%s] [%s] [%s] [%s]", nl_langinfo(CODESET), nl_langinfo(RADIXCHAR),
           nl_langinfo(THOUSEP), nl_langinfo(D_T_FMT), nl_langinfo(D_FMT), nl_langinfo(T_FMT));
    printf(" [%s] [%s] [%s] [%s]", nl_langinfo(DAY_3), nl_langinfo(ABDAY_7), nl_langinfo(MON_12), nl_langinfo(ABMON_5));
    printf(" [%s] [%s] [%s] [%s] [%s]\n", nl_langinfo(AM_STR), nl_langinfo(T_FMT_AMPM), nl_langinfo(YESEXPR),
           nl_langinfo(NOEXPR), nl_langinfo(ERA));

    // wcwidth: this locale's 0 to 255 as glibc's C locale has them
    ws[0] = 'a'; ws[1] = 'b'; ws[2] = 'c'; ws[3] = 0;
    printf("wcwidth: %d %d %d %d %d %d %d", wcwidth('a'), wcwidth(' '), wcwidth(0), wcwidth(10), wcwidth(127),
           wcwidth(128 + 31), wcwidth(233));
    k = wcswidth(ws, 3);
    n = wcswidth(ws, 2);
    ws[1] = 9;
    e = wcswidth(ws, 3);
    printf("; wcswidth %d %d %d\n", k, n, e);

    // search.h
    names[0] = "m"; names[1] = "c"; names[2] = "x"; names[3] = "a"; names[4] = "e"; names[5] = "z"; names[6] = "c";
    root = 0;
    k = 0;
    while (k < 6) { tsearch(names[k], &root, t_cmp); ++k; }
    p = tsearch(names[6], &root, t_cmp);
    printf("tsearch: again %s", p && *(char **)p == names[1] ? "the first" : "?");
    p = tfind("e", &root, t_cmp);
    printf(", tfind e %s q %s", p ? *(char **)p : "-", tfind("q", &root, t_cmp) ? "?" : "-");
    printf(", tdelete c %d q %d", tdelete("c", &root, t_cmp) != 0, tdelete("q", &root, t_cmp) != 0);
    t_seen[0] = 0;
    twalk(root, t_walk);
    printf(", walk%s", t_seen);
    tdelete("a", &root, t_cmp);
    tdelete("m", &root, t_cmp);
    tdelete("x", &root, t_cmp);
    tdelete("e", &root, t_cmp);
    t_seen[0] = 0;
    twalk(root, t_walk);
    printf(", then%s", t_seen);
    tdelete("z", &root, t_cmp);
    printf(", empty %d\n", root == 0);

    // REG_STARTEND
    rse("bb*", 0, "abbbc", 1, 3, 0);
    rse("^b", 0, "ab", 1, 2, 0);
    rse("^b", REG_NEWLINE, "a\nb", 2, 3, 0);
    rse("^a", 0, "abc", 0, 3, 0);
    rse("^a", 0, "abc", 0, 3, REG_NOTBOL);
    rse("c$", 0, "abcd", 0, 3, 0);
    rse("c$", 0, "abcd", 0, 3, REG_NOTEOL);
    rse("d", 0, "abcd", 0, 3, 0);
    rse("\\<b", 0, "ab b", 1, 4, 0);
    rse("\\(b\\)\\1", 0, "xbbx", 1, 3, 0);
    rse("\\(b\\)\\1", 0, "xbbx", 2, 4, 0);
    rse("(a|b)c", REG_EXTENDED, "zacbc", 2, 5, 0);
    rse("x*", REG_EXTENDED, "abc", 1, 1, 0);

    // the small functions
    printf("strverscmp: %d %d %d %d %d %d\n", sign(strverscmp("a9", "a10")), sign(strverscmp("1.2", "1.10")),
           sign(strverscmp("000", "00")), sign(strverscmp("abc", "abc")), sign(strverscmp("jan1", "jan01")),
           sign(strverscmp("item010", "item9")));
    strcpy(hay, "abcabcd");
    p = memmem(hay, 7, "cd", 2);
    k = p ? (char *)p - hay : -1;
    p = memmem(hay, 7, "ca", 2);
    n = p ? (char *)p - hay : -1;
    p = memmem(hay, 7, "", 0);
    e = p ? (char *)p - hay : -1;
    printf("memmem: %d %d %d %d", k, n, e, memmem(hay, 7, "abd", 3) != 0);
    printf("; isascii %d %d %d %d\n", isascii('A') != 0, isascii(127) != 0, isascii(128) != 0, isascii(-1) != 0);

    mkdir("/tmp/edtest", 493);
    strcpy(tmpl, "/tmp/edtest/tXXXXXX.txt");
    fd = mkstemps(tmpl, 4);
    k = strlen(tmpl);
    printf("mkstemps: %d %d %s %s", fd >= 0, k, tmpl + k - 4, strstr(tmpl, "XXXXXX") ? "X's" : "named");
    if (fd >= 0) { close(fd); unlink(tmpl); }
    strcpy(tmpl, "/tmp/edtest/tXXXXX.txt");
    fd = mkstemps(tmpl, 4);
    printf(", short %d %s\n", fd, errno == EINVAL ? "EINVAL" : "?");
    strcpy(tmpl, "/tmp/edtest/dXXXXXX");
    k = mkdtemp(tmpl) == tmpl && !rmdir(tmpl);
    printf("mkdtemp: %d %s", k, strstr(tmpl, "XXXXXX") ? "X's" : "named");
    strcpy(tmpl, "/tmp/edtest/none/dXXXXXX");
    printf(", nowhere %d\n", mkdtemp(tmpl) != 0);

    f = fopen("/tmp/edtest/delim", "w");
    fputs("ab:cde::f\nlast", f);
    fclose(f);
    f = fopen("/tmp/edtest/delim", "r");
    line = 0;
    cap = 0;
    k = 0;
    while (k < 5) { len[k] = getdelim(&line, &cap, ':', f); ++k; }
    printf("getdelim: %d %d %d %d %d", len[0], len[1], len[2], len[3], len[4]);
    fseeko(f, 3, SEEK_SET);
    k = (int)ftello(f);
    n = fgetc(f);
    fseeko(f, -2, SEEK_END);
    e = (int)ftello(f);
    printf("; fseeko %d %c, from the end %d %c\n", k, n, e, fgetc(f));
    fclose(f);
    free(line);

    setenv("TZ", "UTC0", 1);
    tzset();
    printf("tzset: %s %ld %d", tzname[0], (long)timezone, daylight);
    memset((char *)&tm, 0, sizeof(tm));
    tm.tm_year = 126; tm.tm_mon = 11; tm.tm_mday = 11; tm.tm_hour = 7; tm.tm_min = 30;
    t = timegm(&tm);
    printf("; timegm %ld wday %d yday %d", (long)t, tm.tm_wday, tm.tm_yday);
    tm.tm_mon = 13; tm.tm_mday = 31; tm.tm_hour = 25; tm.tm_min = -5;
    t = timegm(&tm);
    printf(", %ld: %d-%d-%d %d:%d wday %d yday %d", (long)t, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_wday, tm.tm_yday);
    tm.tm_year = 70; tm.tm_mon = -1; tm.tm_mday = 1; tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0;
    t = timegm(&tm);
    printf(", %ld: %d-%d-%d\n", (long)t, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);

    k = killpg(-1, 0);
    e = errno;
    printf("killpg: -1 %d %s", k, e == EINVAL ? "EINVAL" : "?");
    printf("; sysconf %ld %ld %ld %d", sysconf(_SC_PAGESIZE), sysconf(_SC_CLK_TCK), sysconf(_SC_VERSION),
           sysconf(_SC_NPROCESSORS_ONLN) >= 1);
    k = (int)sysconf(9999);
    printf(", 9999 %d %s", k, errno == EINVAL ? "EINVAL" : "?");
    // confstr (make's sh is the first in _CS_PATH): the size, the string,
    // cut to 5 bytes, and a name it has not got
    {
        char cs[32];
        int n = (int)confstr(_CS_PATH, 0, 0);
        confstr(_CS_PATH, cs, sizeof cs);
        printf("; confstr %d %s", n, cs);
        confstr(_CS_PATH, cs, 5);
        errno = 0;
        k = (int)confstr(9999, cs + 10, 4);
        printf(" %s, 9999 %d %s", cs, k, errno == EINVAL ? "EINVAL" : "?");
    }
    // system: a shell there, and its exit codes (make runs its commands by it)
    k = system("exit 3");
    printf("; system %d %d %d %d", system(0) != 0, WIFEXITED(k), WEXITSTATUS(k), system("true"));
    // err.h: warn and warnx into a file, then err in a child, which exits
    // with its code; the program's name; sys/cdefs.h's macros; sig_t
    {
        char eb[256];
        int efd, save, pid, n;
        sig_t oldh;
        fflush(stderr);
        save = dup(2);
        efd = open("/tmp/edtest/errh", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        dup2(efd, 2);
        close(efd);
        errno = ENOENT;
        warn("w%d", 1);
        warnx("x%d", 2);
        fflush(stderr);
        fflush(stdout);
        if (!(pid = fork())) { errno = EACCES; err(3, "e%d", 4); }
        waitpid(pid, &k, 0);
        dup2(save, 2);
        close(save);
        efd = open("/tmp/edtest/errh", O_RDONLY);
        n = efd < 0 ? 0 : (int)read(efd, eb, sizeof(eb) - 1);
        if (efd >= 0) close(efd);
        eb[n < 0 ? 0 : n] = 0;
        for (n = 0; eb[n]; n++) if (eb[n] == '\n') eb[n] = '|';
        unlink("/tmp/edtest/errh");
        oldh = signal(SIGUSR1, SIG_IGN);
        signal(SIGUSR1, oldh);
        printf("; err.h %s, %s err %d; cdefs %s %d", getprogname(), eb, WEXITSTATUS(k), __STRING(abc), __CONCAT(1, 2));
    }
    // random: glibc's numbers for the same seeds (unseeded is srandom(1)),
    // one past 2^31; getw and putw
    {
        long r1, r2, r3;
        FILE *wf;
        int w1, w2, w3;
        r1 = random(); r2 = random(); r3 = random();
        printf("; random %ld %ld %ld", r1, r2, r3);
        srandom(42); r1 = random(); r2 = random();
        srandom(3735928559u); r3 = random();
        printf(" %ld %ld %ld", r1, r2, r3);
        srandom(0); r1 = random();
        printf(" %ld", r1);
        wf = fopen("/tmp/edtest/getw", "w+");
        putw(12345, wf); putw(-7, wf);
        rewind(wf);
        w1 = getw(wf); w2 = getw(wf); w3 = getw(wf);
        printf("; getw %d %d %d %d", w1, w2, w3 == EOF, feof(wf) != 0);
        fclose(wf);
        unlink("/tmp/edtest/getw");
    }
    // wait3, wait4; index and rindex
    {
        struct rusage ru;
        int pid, r, st;
        fflush(stdout);
        if (!(pid = fork())) _exit(5);
        r = wait3(&st, 0, &ru);
        printf("; wait3 %d %d", r == pid, WEXITSTATUS(st));
        fflush(stdout);
        if (!(pid = fork())) _exit(6);
        r = wait4(pid, &st, 0, 0);
        printf(" %d %d", r == pid, WEXITSTATUS(st));
        printf("; rindex %s %s %d", rindex("a/b/c", '/'), index("a/b/c", '/'), rindex("abc", 'z') == 0);
    }
    k = (int)pathconf("/tmp/edtest/none", _PC_NAME_MAX);
    printf("; pathconf missing %d %s\n", k, errno == ENOENT ? "ENOENT" : "?");

    unlink("/tmp/edtest/b10");
    unlink("/tmp/edtest/b9");
    unlink("/tmp/edtest/a");
    unlink("/tmp/edtest/.dot");
    touch("/tmp/edtest/b10");
    touch("/tmp/edtest/b9");
    touch("/tmp/edtest/a");
    touch("/tmp/edtest/.dot");
    unlink("/tmp/edtest/delim");
    n = scandir("/tmp/edtest", &list, no_dots, alphasort);
    printf("scandir: %d:", n);
    k = 0;
    while (k < n) { printf(" %s", list[k]->d_name); free((char *)list[k]); ++k; }
    if (n >= 0) free((char *)list);
    n = scandir("/tmp/edtest", &list, no_dots, by_version);
    printf(", by version %d:", n);
    k = 0;
    while (k < n) { printf(" %s", list[k]->d_name); free((char *)list[k]); ++k; }
    if (n >= 0) free((char *)list);
    printf(", missing %d", scandir("/tmp/edtest/none", &list, 0, alphasort));
    d = opendir("/tmp/edtest");
    fd = dirfd(d);
    k = fstat(fd, &st) == 0 && S_ISDIR(st.st_mode);
    closedir(d);
    fd = open("/tmp/edtest", O_RDONLY | O_DIRECTORY);
    d = fdopendir(fd);
    n = 0;
    while (d && readdir(d)) ++n;     // glibc's . and .. too: not printed
    e = d && dirfd(d) == fd;
    if (d) closedir(d);
    printf("; dirfd a directory %d, fdopendir %d %d", k, d != 0, e);
    fd = open("/tmp/edtest/a", O_RDONLY);
    d = fdopendir(fd);
    printf(", of a file %d %s\n", d != 0, errno == ENOTDIR ? "ENOTDIR" : "?");
    close(fd);

    printf("constants: %s %d %d", P_tmpdir, FNDELAY == O_NONBLOCK, O_NDELAY == O_NONBLOCK);
    memset((char *)&tio, 0, sizeof(tio));
    cfsetospeed(&tio, B1800);
    k = cfgetospeed(&tio) == B1800;
    printf(", B1800 %d, below B38400 %d", k, B50 < B75 && B75 < B110 && B110 < B134 && B134 < B150 && B150 < B200 &&
           B200 < B300 && B300 < B600 && B600 < B1200 && B1200 < B1800 && B1800 < B2400 && B2400 < B38400);
    fd = open("/tmp/edtest/a", O_RDWR);
    k = flock(fd, LOCK_EX | LOCK_NB);
    n = flock(fd, LOCK_UN);
    e = flock(fd, LOCK_SH | LOCK_EX);
    printf("; flock %d %d %d %s", k, n, e, errno == EINVAL ? "EINVAL" : "?");
    close(fd);
    k = flock(fd, LOCK_SH);
    printf(", closed %d %s\n", k, errno == EBADF ? "EBADF" : "?");
}

int main(int argc, char **argv) {
    wchar_t w;
    char b[4];
    struct stat st;
    struct passwd *pw;
    struct timespec ts[2];
    int n, o, k, e, fd;
    char sp[8];

    // basic
    re("a*b", 0, "xaaab", 0);
    re("\\(ab\\)*c", 0, "ababc", 0);
    re("^abc$", 0, "abc", 0);
    re("^abc$", 0, "abcd", 0);
    re("a\\{2,3\\}", 0, "caaaa", 0);
    re("\\(a\\)\\1", 0, "xaa", 0);
    re("\\([a-c]\\)x\\1", 0, "axb bxb", 0);
    re("[[:digit:]][[:digit:]]*", 0, "ab123c", 0);
    re("[^a-c]", 0, "abcd", 0);
    re("a.c", 0, "a\nc", 0);
    re("[]x]", 0, "a]", 0);
    re("a\\.c", 0, "abc a.c", 0);
    // extended
    re("(foo|bar)+", REG_EXTENDED, "xfoobarz", 0);
    re("a{2}", REG_EXTENDED, "aaa", 0);
    re("^[a-z]+@[a-z]+\\.com$", REG_EXTENDED, "me@x.com", 0);
    re("colou?r", REG_EXTENDED, "my color", 0);
    re("(a|ab)(c|bcd)(d*)", REG_EXTENDED, "abcd", 0);
    re("x(y(z))", REG_EXTENDED, "wxyz", 0);
    re("[[:alpha:]_][[:alnum:]_]*", REG_EXTENDED, "12 ab_3 c", 0);
    strcpy(sp, "a x b");
    sp[2] = 9;                           // a tab (see the top)
    re("[[:space:]]+", REG_EXTENDED, sp, 0);
    // flags
    re("HeLLo", REG_ICASE, "say hello", 0);
    re("[A-Z]+", REG_EXTENDED | REG_ICASE, "xyz", 0);
    re("^b", 0, "a\nb", 0);
    re("^b", REG_NEWLINE, "a\nb", 0);
    re("a.b", REG_NEWLINE, "a\nb", 0);
    re("^a", 0, "a", REG_NOTBOL);
    re("b$", REG_EXTENDED, "ab", REG_NOTEOL);
    re("a", REG_NOSUB, "cat", 0);
    // errors
    re("a(", REG_EXTENDED, "a", 0);
    re("[a", 0, "a", 0);
    re("a{1", REG_EXTENDED, "a", 0);
    re("a\\", 0, "a", 0);
    re("\\(a", 0, "a", 0);
    re("[[:nope:]]", 0, "a", 0);
    re("a\\{2,1\\}", 0, "a", 0);
    re("\\(a\\)\\2", 0, "aa", 0);

    fm("*.c", "main.c", 0);
    fm("*.c", "dir/main.c", FNM_PATHNAME);
    fm("*.c", "dir/main.c", 0);
    fm("?at", "cat", 0);
    fm("?at", "at", 0);
    fm("[a-c]x", "bx", 0);
    fm("[!a-c]x", "dx", 0);
    fm("[!a-c]x", "ax", 0);
    fm("\\*", "*", 0);
    fm("\\*", "x", 0);
    fm("\\*", "\\*", FNM_NOESCAPE);
    fm("*", "foo/bar", FNM_PATHNAME);
    fm("*/*", "foo/bar", FNM_PATHNAME);
    fm("*", ".hidden", FNM_PERIOD);
    fm(".*", ".hidden", FNM_PERIOD);
    fm("a/*", "a/.b", FNM_PATHNAME | FNM_PERIOD);
    fm("[[:upper:]]*", "Abc", 0);
    fm("[[:upper:]]*", "abc", 0);
    fm("*[0-9]", "file7", 0);

    // a fresh directory each run (the host's /tmp keeps the last one's)
    unlink("/tmp/regextest/m");
    unlink("/tmp/regextest/f");
    mkdir("/tmp/regextest", 493);
    mkdir("/tmp/regextest/sub", 493);
    touch("/tmp/regextest/b.c");
    touch("/tmp/regextest/a.c");
    touch("/tmp/regextest/c.h");
    touch("/tmp/regextest/sub/d.c");
    touch("/tmp/regextest/.e.c");
    gl("/tmp/regextest/*.c", 0);
    gl("/tmp/regextest/*", 0);
    gl("/tmp/regextest/*/*.c", 0);
    gl("/tmp/regextest/s*", GLOB_MARK);
    gl("/tmp/regextest/?.h", 0);
    gl("/tmp/regextest/[ab].c", 0);
    gl("/tmp/regextest/*.x", 0);
    gl("/tmp/regextest/*.x", GLOB_NOCHECK);
    gl("/tmp/regextest/.*.c", 0);

    // (each call before the printf that says it: the order arguments are
    // evaluated in is the compiler's)
    n = mbtowc(&w, "A", 1);
    o = w;
    k = mbtowc(&w, "", 1);
    e = wctomb(b, 'z');
    printf("wchar: mbtowc %d %d, then %d; wctomb %d %d", n, o, k, e, b[0]);
    printf("; classes %d %d %d %d, case %c %c\n", iswctype('a', wctype("alpha")) != 0, iswctype('1', wctype("alpha")) != 0,
           iswctype('7', wctype("digit")) != 0, wctype("nope") == 0, (int)towupper('q'), (int)towlower('Q'));

    editors();

    // C4IX's own (the host's differ): modes, owners, nodes, root
    touch("/tmp/regextest/m");
    k = chmod("/tmp/regextest/m", 384);
    stat("/tmp/regextest/m", &st);
    n = chmod("/tmp/regextest/none", 420);
    e = errno;
    printf("files: chmod %d mode %o, missing %d %s", k, st.st_mode & 511, n, e == ENOENT ? "ENOENT" : "?");
    o = umask(63);
    n = umask(o);
    printf("; umask %o then %o\n", o, n);
    k = chown("/tmp/regextest/m", 0, 0);
    n = lchown("/tmp/regextest/none", 0, 0);
    printf("files: chown %d, lchown missing %d", k, n);
    // mknod of a FIFO (010666): C4IX has them (plan-basics F6)
    k = mknod("/tmp/regextest/f", 4534, 0);
    e = stat("/tmp/regextest/f", &st) == 0 && S_ISFIFO(st.st_mode);
    unlink("/tmp/regextest/f");
    n = utimes("/tmp/regextest/m", 0);
    printf(", mknod %d %s, utimes %d\n", k, e ? "fifo" : "?", n);
    pw = getpwnam("root");
    k = pw != 0;
    n = pw ? pw->pw_uid : -1;
    pw = getpwuid(0);
    printf("files: getpwnam root %d uid %d, getpwuid 0 %s", k, n, pw ? pw->pw_name : "-");
    printf(", getpwnam nobody %d\n", getpwnam("nobody") != 0);

    // the editors' (E2): a file's times (C4IX's own since plan-basics F2,
    // their nanoseconds within a second), and C4IX's own limits and widths
    stat("/tmp/regextest/m", &st);
    printf("files: st_mtim %d %d, atim %d, ctim %d", st.st_mtim.tv_sec == st.st_mtime,
           st.st_mtim.tv_nsec >= 0 && st.st_mtim.tv_nsec < 1000000000,
           st.st_atim.tv_sec == st.st_atime, st.st_ctim.tv_sec == st.st_ctime);
    k = utime("/tmp/regextest/m", 0);
    n = utime("/tmp/regextest/none", 0);
    e = errno;
    printf("; utime %d, missing %d %s", k, n, e == ENOENT ? "ENOENT" : "?");
    ts[0].tv_sec = 0;
    ts[0].tv_nsec = UTIME_OMIT;
    ts[1].tv_sec = 5;
    ts[1].tv_nsec = UTIME_NOW;
    k = utimensat(AT_FDCWD, "/tmp/regextest/m", ts, 0);
    ts[1].tv_nsec = 1000000000;
    n = utimensat(AT_FDCWD, "/tmp/regextest/m", ts, 0);
    e = errno;
    printf(", utimensat %d, bad %d %s", k, n, e == EINVAL ? "EINVAL" : "?");
    fd = open("/tmp/regextest/m", O_RDONLY);
    k = futimens(fd, 0);
    close(fd);
    n = futimens(fd, 0);
    e = errno;
    printf(", futimens %d, closed %d %s\n", k, n, e == EBADF ? "EBADF" : "?");
    setenv("LOGNAME", "e2user", 1);
    printf("c4ix: getlogin %s, NAME_MAX %d, sysconf open %ld, pathconf name %ld", getlogin(), NAME_MAX,
           sysconf(_SC_OPEN_MAX), pathconf("/tmp", _PC_NAME_MAX));
    printf("; wcwidth %d %d %d %d %d\n", wcwidth(0x4e00), wcwidth(0x301), wcwidth(0xfffe), wcwidth(0x1f600), wcwidth(0x100));
    // getlogin_r and sched_getaffinity (Busybox's logname and nproc, plan-shtools)
    {
        char lb[16];
        unsigned char am[8];
        int a, b, c, bits;
        a = getlogin_r(lb, sizeof(lb));
        b = getlogin_r(lb + 8, 3);
        c = sched_getaffinity(0, sizeof(am), am);
        bits = 0;
        k = 0;
        while (k < 64) { if (am[k / 8] & (1 << (k % 8))) ++bits; ++k; }
        printf("c4ix: getlogin_r %d %s, a short buffer %s; sched_getaffinity %d, its processors sysconf's %d\n",
               a, a ? "?" : lb, b == ERANGE ? "ERANGE" : "?", c, bits == sysconf(_SC_NPROCESSORS_ONLN));
    }
    // musl's macros for control characters, libc's own table of which was
    // built wrong while c4lc read \r as 10 and \f as 'f'
    {
        regex_t r;
        k = regcomp(&r, "^\\t\\r\\n\\f\\a\\e$", REG_EXTENDED);
        printf("c4ix: regex \\t\\r\\n\\f\\a\\e: compiled %d, matched %d", k, regexec(&r, "\t\r\n\f\a\033", 0, 0, 0));
        printf(", bytes 9 13 10 12 7 27 %d, letters %d\n", regexec(&r, "\x09\x0d\x0a\x0c\x07\x1b", 0, 0, 0),
               regexec(&r, "\t\n\nfa\033", 0, 0, 0));
        regfree(&r);
    }
    printf("regextest: done\n");
    return 0;
}
