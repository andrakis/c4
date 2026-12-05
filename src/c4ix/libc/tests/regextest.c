// regextest -- libc's regex, fnmatch and glob (musl 1.2.5's, musl/) and
// the wide characters they stand on (wchar.c), then the file calls
// Busybox's applets want (posix.c). Its output is compared with
// regextest.txt (libjs/tests/test-libjs.sh), and each line says what it
// checks. All but the "files:" lines are what the host's gcc and glibc
// print too: the cases keep to what POSIX says (no messages, which differ,
// and no bytes past ASCII, which glibc's C locale refuses) -- but for
// "a{1", which musl calls REG_BADBR (10) and glibc REG_EBRACE (9), as
// POSIX lets either. (Built without -conforming, as libc's tests are, c4lc
// reads "\t" and "\011" otherwise: the tab is put in at run time.)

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

int main(int argc, char **argv) {
    wchar_t w;
    char b[4];
    struct stat st;
    struct passwd *pw;
    int n, o, k, e;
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
    k = mknod("/tmp/regextest/f", 4534, 0);
    e = errno;
    n = utimes("/tmp/regextest/m", 0);
    printf(", mknod %d %s, utimes %d\n", k, e == ENOSYS ? "ENOSYS" : "?", n);
    pw = getpwnam("root");
    k = pw != 0;
    n = pw ? pw->pw_uid : -1;
    pw = getpwuid(0);
    printf("files: getpwnam root %d uid %d, getpwuid 0 %s", k, n, pw ? pw->pw_name : "-");
    printf(", getpwnam nobody %d\n", getpwnam("nobody") != 0);
    printf("regextest: done\n");
    return 0;
}
