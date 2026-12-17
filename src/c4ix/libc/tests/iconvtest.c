// iconvtest -- libiconv (iconv.h), and what else glib and mc ask of libc
// (the editors' plan, E6): popen, aligned blocks, mkdtemp, strerror_r,
// strsignal. Its output is iconvtest.txt, which glibc writes too:
//   gcc -m32 -w -D_GNU_SOURCE iconvtest.c && ./a.out
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <iconv.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <stdarg.h>
#include <time.h>
#include <limits.h>

static char *err() {
    switch (errno) {
    case EILSEQ: return "EILSEQ";
    case EINVAL: return "EINVAL";
    case E2BIG: return "E2BIG";
    }
    return "other";
}

// N bytes of IN, FROM to TO, with ROOM for the result: what came, what is left
static void conv(char *from, char *to, char *in, int n, int room) {
    iconv_t cd;
    char out[256], *p, *q;
    size_t il, ol;
    int r, i;
    printf("%s>%s %d:", from, to, room);
    cd = iconv_open(to, from);
    if (cd == (iconv_t)-1) { printf(" no such: %s\n", err()); return; }
    p = in; il = n; q = out; ol = room;
    r = (int)iconv(cd, &p, &il, &q, &ol);
    if (r == -1) printf(" %s", err());
    else printf(" %d", r);
    printf(" left %d:", (int)il);
    for (i = 0; i < q - out; ++i) printf(" %02x", out[i] & 255);
    printf("\n");
    iconv_close(cd);
}

// every byte of PAGE as UTF-8, and back: a sum of what came, and how many have no character
static void page(char *name) {
    iconv_t cd, back;
    char in[2], out[8], b[8], *p, *q;
    size_t il, ol;
    unsigned int sum;
    int c, none, bad, i, n;
    cd = iconv_open("UTF-8", name);
    back = iconv_open(name, "UTF-8");
    if (cd == (iconv_t)-1 || back == (iconv_t)-1) { printf("%s: none\n", name); return; }
    sum = 0; none = 0; bad = 0;
    for (c = 0; c < 256; ++c) {
        in[0] = c;
        p = in; il = 1; q = out; ol = 8;
        if ((int)iconv(cd, &p, &il, &q, &ol) == -1) { ++none; iconv(cd, 0, 0, 0, 0); continue; }
        n = q - out;
        for (i = 0; i < n; ++i) sum = sum * 31 + (out[i] & 255);
        p = out; il = n; q = b; ol = 8;
        if ((int)iconv(back, &p, &il, &q, &ol) == -1 || q != b + 1 || (b[0] & 255) != c) ++bad;
    }
    printf("%s: %08x, %d with no character, %d not back\n", name, sum, none, bad);
    iconv_close(cd);
    iconv_close(back);
}

// a variadic's doubles and long longs among its ints and pointers, read by
// va_arg: two words each on a 32-bit machine
static void wide(char *what, ...) {
    va_list ap, again;
    char *t;
    va_start(ap, what);
    va_copy(again, ap);
    for (t = what; *t; ++t) {
        if (*t == 'i') printf(" %d", va_arg(ap, int));
        else if (*t == 'd') printf(" %.6f", va_arg(ap, double));
        else if (*t == 'l') printf(" %lld", va_arg(ap, long long));
        else printf(" %s", va_arg(ap, char *));
    }
    if (what[0] == 'd') printf(", again %.6f", va_arg(again, double));
    va_end(ap);
    printf("\n");
}

static void number(char *s, int base) {
    int w32;
    char *e;
    long v;
    long long w;
    w32 = strlen(s) < 21 && strlen(s) > 10;
    errno = 0;
    v = strtol(s, &e, base);
    printf("%s/%d:", s, base);
    // a long is the word: its limits by name, and not what one size has and the other has not
    if (w32 && (v > 2147483646 || v < -2147483647)) printf(" -"); else if (v == LONG_MAX) printf(" max"); else if (v == LONG_MIN) printf(" min"); else printf(" %d", (int)v);
    if (!w32) {
        printf(" %d %d,", errno == ERANGE, (int)(e - s));
        errno = 0;
        printf(" %d", strtoul(s, 0, base) == ULONG_MAX);
        printf(" %d,", errno == ERANGE);
    }
    errno = 0;
    w = strtoll(s, &e, base);
    printf(" %lld", w);
    printf(" %d,", errno == ERANGE);
    errno = 0;
    w = strtoull(s, &e, base);
    printf(" %llu", w);
    printf(" %d\n", errno == ERANGE);
}

int main() {
    char *pages[40], line[128], *p;
    void *v;
    FILE *f, *g;
    int i, n, st;
    struct stat sb;
    conv("UTF-8", "ISO-8859-1", "na\303\257ve caf\303\251", 12, 100);
    conv("ISO-8859-1", "UTF-8", "na\357ve caf\351", 10, 100);
    conv("latin1", "utf8", "\351\351\351", 3, 5);
    conv("UTF-8", "ASCII", "a\303\251b", 4, 100);
    conv("UTF-8", "ASCII//TRANSLIT", "a\342\202\243b", 5, 100);
    conv("UTF-8", "UTF-8", "ab\303", 3, 100);
    conv("UTF-8", "UTF-8", "ab\303(", 4, 100);
    conv("UTF-8", "UTF-8", "\300\200", 2, 100);
    conv("UTF-8", "UTF-8", "\355\240\200", 3, 100);
    conv("UTF-8", "UTF-8", "\364\217\277\277", 4, 100);
    conv("UTF-8", "UTF-16LE", "a\342\202\254\360\237\230\200", 8, 100);
    conv("UTF-8", "UTF-16BE", "a\342\202\254\360\237\230\200", 8, 100);
    conv("UTF-8", "UTF-16", "a\342\202\254", 4, 100);
    conv("UTF-8", "UTF-32", "a\342\202\254", 4, 100);
    conv("UTF-8", "UCS-4LE", "a\342\202\254", 4, 100);
    conv("UTF-8", "UCS-4BE", "a\342\202\254", 4, 100);
    conv("UTF-16", "UTF-8", "\376\377\000a\040\254", 6, 100);
    conv("UTF-16", "UTF-8", "\377\376a\000\254\040", 6, 100);
    conv("UTF-16LE", "UTF-8", "\075\330\000\336", 4, 100);
    conv("UTF-16LE", "UTF-8", "\075\330", 2, 100);
    conv("UTF-16LE", "UTF-8", "\000\336", 2, 100);
    conv("KOI8-R", "UTF-8", "\355\303", 2, 100);
    conv("UTF-8", "CP1251", "\320\274\321\206", 4, 100);
    conv("UTF-8", "no-such-encoding", "", 0, 0);
    n = 0;
    pages[n++] = "ISO-8859-1"; pages[n++] = "ISO-8859-2"; pages[n++] = "ISO-8859-5"; pages[n++] = "ISO-8859-7";
    pages[n++] = "ISO-8859-9"; pages[n++] = "ISO-8859-15"; pages[n++] = "ISO-8859-16"; pages[n++] = "CP437";
    pages[n++] = "CP850"; pages[n++] = "CP866"; pages[n++] = "CP1250"; pages[n++] = "CP1251";
    pages[n++] = "CP1252"; pages[n++] = "KOI8-R"; pages[n++] = "KOI8-U";
    for (i = 0; i < n; ++i) page(pages[i]);

    fflush(stdout);
    // popen, both ways, two at once, and the status
    f = popen("echo one two; exit 3", "r");
    while (f && fgets(line, sizeof line, f)) printf("popen r: %s", line);
    st = pclose(f);
    printf("pclose: exited %d with %d\n", WIFEXITED(st) != 0, WEXITSTATUS(st));
    fflush(stdout);
    f = popen("cat", "w");
    {
        g = popen("cat", "w");
        fprintf(f, "popen w: first\n");
        st = pclose(f);             // the second one's child must not hold the first's pipe
        printf("pclose: %d\n", st); fflush(stdout);
        fprintf(g, "popen w: second\n");
        printf("pclose: %d\n", pclose(g));
    }
    errno = 0;
    i = popen("echo", "x") == 0;
    printf("popen mode: %d %s\n", i, err());

    // aligned blocks
    n = 1;
    for (i = 16; i <= 4096; i = i * 2) {
        if (posix_memalign(&v, i, 100) || ((size_t)v & (i - 1))) n = 0;
        memset(v, 5, 100);
        if (!(p = realloc(v, 5000)) || p[99] != 5) n = 0;
        free(p);
    }
    printf("posix_memalign: %d %d\n", n, posix_memalign(&v, 24, 10) == EINVAL);
    v = aligned_alloc(64, 128);
    printf("aligned_alloc: %d\n", v && !((size_t)v & 63));
    free(v);

    strcpy(line, "/tmp/iconvtXXXXXX");
    p = mkdtemp(line);
    printf("mkdtemp: %d %d %o\n", p == line, strncmp(line, "/tmp/iconvt", 11) == 0 && strcmp(line + 11, "XXXXXX") != 0,
           stat(line, &sb) == 0 && S_ISDIR(sb.st_mode) ? sb.st_mode & 0777 : 0);
    rmdir(line);
    strcpy(line, "/tmp/iconvt");
    errno = 0;
    i = mkdtemp(line) == 0;
    printf("mkdtemp: %d %s\n", i, err());
    for (i = 1; i < 16; ++i) if (i != 16) printf("%d %s\n", i, strsignal(i));
    printf("%d %s\n%d %s\n", SIGWINCH, strsignal(SIGWINCH), 99, strsignal(99));
    wide("didslid", 1.3456, 7, -76532.456, "text", 5000000000LL, 8, 0.25);
    wide("ilsl", 1, -1LL, "x", 1234567890123LL);
    // printf's positions, over wide arguments and narrow, and as widths
    printf("%2$s %1$s\n", "world", "hello");
    printf("%3$s %1$.2f %2$lld %1$.1f\n", 2.25, 6000000000LL, "wide");
    printf("[%1$*2$d] [%1$-*2$d] [%3$.*4$s] %%\n", 42, 6, "abcdef", 3);
    // strftime's, the weeks about new year among them
    for (i = 0; i < 16; ++i) {
        time_t when;
        when = 1230681600 + i * 86400 * (i > 7 ? 183 : 1);       // from 2008-12-31
        strftime(line, 128, "%x %X %P %a %U %W %V %G %g %OB %Ey", gmtime(&when));
        printf("%s\n", line);
    }
    number("0x7fffffffffffffffffff", 0);
    number("-99999999999999999999999", 10);
    number("18446744073709551615", 10);
    number("9223372036854775807", 10);
    number("-9223372036854775808", 10);
    number("77", 8);
    number("zz", 36);
    number("-12abc", 10);
    f = fopen("/tmp/iconvt1", "w");
    fputs("one\n", f);
    i = fileno(f);
    g = freopen("/tmp/iconvt2", "w", f);
    fputs("two\n", f);
    printf("freopen: %d %d", g == f, fileno(f) == i);
    g = freopen("/tmp/iconvt1", "r", f);
    printf(" %s", fgets(line, sizeof line, f));
    fclose(f);
    unlink("/tmp/iconvt1");
    unlink("/tmp/iconvt2");
    printf("iconvtest: done\n");
    return 0;
}
