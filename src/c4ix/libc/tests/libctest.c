// libctest -- C4IX's libc, exercised. Compiled with -fno-builtin against
// src/c4ix/libc/include and linked with -l libc.c4s; its output is
// compared with libctest.txt (libjs/tests/test-libjs.sh). Every line
// says what it checks, so a difference names the function. Built -mlp64
// (plan-lp64 L5; test-c4ix-libc64's /bin/lp64-libctest) it has the lp64:
// lines too, and its reference is libctest.lp64.txt.
//
//   libctest -v -n 3 one two

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <unistd.h>
#include <dirent.h>
#include <glob.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <math.h>
#include <time.h>
#include <signal.h>
#include <net/if.h>
#include <crypt.h>
#include <pwd.h>
#include <shadow.h>
#include <grp.h>
#include <sys/statvfs.h>
#include <stdbool.h>
#include <locale.h>
#include <sys/resource.h>
#include <sys/mman.h>
#include <netinet/in.h>
#ifdef __c4_lp64__
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#endif
#include <dlfcn.h>
#include <sys/shm.h>

int by_value(int *a, int *b) { return *a - *b; }
static int dl_triple(int v) { return v * 3; }
static int handled;
static void on_usr(int sig) { handled = handled + 1; }
static int assert_with_ndebug(void);
static int assert_without_ndebug(void);
// K1: data words naming the shared libc's functions, which c4rlink keeps
// for the loader (link_dsyms): the calls through them, and each the same
// address as the function's taken in code
static int (*k1_abs)(int) = abs;
static int (*k1_tab[3])(const char *) = { atoi, 0, atoi };
static char *(*k1_chr)(const char *, int) = strchr;
static void *k1_addr[2] = { (void *) abs, (void *) strchr };
int by_name(char **a, char **b) { return strcmp(*a, *b); }

int main(int argc, char **argv) {
    int nums[8];
    char *names[5];
    char buf[64];
    char *s, *end, *p;
    FILE *f;
    DIR *d;
    struct dirent *e;
    int i, c, n, verbose, seen, fd, pid;
    struct stat sb;
    double x;
    struct option lo[4];
    char *av[10];
    int flag;
    struct tm tm;
    time_t t;
    sigset_t ss;
    unsigned back;
    off_t pos;

    // printf: flags, widths, precisions, bases
    printf("printf: [%d] [%5d] [%-5d|] [%05d] [%+d] [% d]\n", 42, 42, 42, 42, 42, 42);
    printf("printf: [%x] [%X] [%#x] [%o] [%#o] [%u]\n", 255, 255, 255, 8, 8, 4000000000u);
    printf("printf: [%s] [%10s] [%-10s|] [%.3s] [%c%c]\n", "c4ix", "right", "left", "truncate", 'o', 'k');
    printf("printf: [%d] [%d] [%*d] [%.*s] [%%]\n", -2147483647 - 1, 0, 6, -7, 2, "precision");
    printf("printf: [%p] [%12p] [%-8p|] [%012p] [%.6p] [%p]\n", (char *)0xabcd0000, (char *)0x1234, (char *)0x1234, (char *)0x1234, (char *)0x1234, (char *)0);
    n = snprintf(buf, 8, "%s-%d", "overflowing", 123);
    printf("snprintf: \"%s\" wanted %d\n", buf, n);
    // called by its name in parentheses, as ncurses's tests write sprintf:
    // the extra arguments bundled as a call by name's are (c4lc 14.21)
    n = (snprintf)(buf, sizeof buf, "%s-%d", "paren", 7);
    printf("snprintf: (snprintf) \"%s\" %d\n", buf, n);

    // floating point: printf's conversions, strtod, math.h
    printf("float: [%f] [%.2f] [%10.3f] [%-8.1f|] [%+.0f] [%08.2f]\n", 3.14159265358979, 2.675, -1.5, 0.25, 2.5, -3.14159);
    printf("float: [%e] [%.3E] [%g] [%g] [%g] [%#g]\n", 123456.789, 0.000123456, 100000.0, 1000000.0, 0.0001, 1.0);
    printf("float: [%f] [%F] [%5.1f] [%-6e|] [%G]\n", 1.0 / 0.0, -1.0 / 0.0, strtod("nan", 0), 0.0, 1e-10);
    x = strtod("  -12.5e2xyz", &end);
    printf("strtod: %g rest \"%s\" %g %.9g\n", x, end, atof("0x1p-3"), strtof("0.1", 0));
    errno = 0;
    x = strtod("1e400", 0);
    printf("strtod: %f erange %d %.17g\n", x, errno == ERANGE, strtod("2.2250738585072011e-308", 0));
    printf("math: %.17g %.17g %.17g %.17g\n", sqrt(2.0), sin(1.0), exp(1.0), log(10.0));
    printf("math: %g %g %g %g %.17g %.17g\n", floor(-2.5), ceil(-2.5), round(2.5), fmod(7.5, 2), pow(2, 0.5), atan2(1, 1) * 4);
    printf("math: %.17g %.17g %g %g\n", cos(1e22), tan(0.5), cbrt(-27.0), hypot(3, 4));

    // string.h
    strcpy(buf, "hello");
    strcat(buf, ", world");
    printf("string: %s len %d cmp %d %d %d\n", buf, strlen(buf), strcmp("a", "b") < 0, strcmp("b", "a") > 0, strcmp("x", "x"));
    printf("string: chr %s rchr %s str %s spn %d cspn %d\n", strchr(buf, 'o'), strrchr(buf, 'o'), strstr(buf, "wor"), strspn("aabc", "a"), strcspn("abc,d", ","));
    strcpy(buf, "one two  three");
    s = strtok(buf, " ");
    printf("strtok:");
    while (s) { printf(" <%s>", s); s = strtok(0, " "); }
    printf("\n");
    printf("strcasecmp: %d ncmp %d dup %s\n", strcasecmp("HeLLo", "hello"), strncmp("abcd", "abcz", 3), strdup("copied"));
    memset(buf, 'x', 5); buf[5] = 0;
    memmove(buf + 1, buf, 3);
    printf("mem: %s cmp %d chr %d\n", buf, memcmp("abc", "abd", 3) < 0, memchr("abc", 'c', 3) != 0);

    // ctype.h
    printf("ctype: %d%d%d%d%d %c%c\n", isalpha('a') != 0, isdigit('7') != 0, isspace(9) != 0, isupper('a') != 0, isxdigit('F') != 0, toupper('q'), tolower('Q'));

    // stdlib.h
    printf("strtol: %d %d %d %d", strtol("  -123xyz", &end, 10), strtol("0x1F", 0, 0), strtol("777", 0, 8), atoi("42"));
    printf(" rest \"%s\" ul %u\n", end, strtoul("4294967295", 0, 10));
    nums[0] = 5; nums[1] = 3; nums[2] = 9; nums[3] = 1; nums[4] = 7;
    qsort((char *)nums, 5, sizeof(int), (int)&by_value);
    printf("qsort: %d %d %d %d %d\n", nums[0], nums[1], nums[2], nums[3], nums[4]);
    names[0] = "pear"; names[1] = "apple"; names[2] = "fig"; names[3] = "banana";
    qsort((char *)names, 4, sizeof(char *), (int)&by_name);
    printf("qsort: %s %s %s %s\n", names[0], names[1], names[2], names[3]);
    p = malloc(10);
    strcpy(p, "grow");
    p = realloc(p, 1000);
    strcat(p, "n");
    printf("malloc: %s calloc %d\n", p, ((int *)calloc(4, sizeof(int)))[3]);
    free(p);
    setenv("HOME", "/tmp", 1);
    printf("env: HOME=%s NONE=%s\n", getenv("HOME"), getenv("NONE") ? "set" : "unset");

    // files
    f = fopen("/tmp/libctest.txt", "w");
    fprintf(f, "line %d\n", 1);
    fputs("line 2\n", f);
    fclose(f);
    f = fopen("/tmp/libctest.txt", "a");
    fprintf(f, "line %d\n", 3);
    fclose(f);
    f = fopen("/tmp/libctest.txt", "r");
    n = 0;
    while (fgets(buf, 64, f)) { buf[strlen(buf) - 1] = 0; printf("file: %s\n", buf); ++n; }
    printf("file: %d lines, eof %d\n", n, feof(f));
    fclose(f);
    // "r+": read, seek, write over a byte, seek, read on. What was read
    // ahead is not written back (it was, at the seek, before stdio.c's
    // __F_DIRTY), and the write lands where the reader was.
    f = fopen("/tmp/libctest.txt", "r+");
    n = (int) fread(buf, 1, 4, f);
    fseek(f, 5, SEEK_SET);
    fputc('X', f);
    fseek(f, 0, SEEK_CUR);
    c = fgetc(f);
    printf("r+: read %d, then %d at %ld\n", n, c, ftell(f));
    fclose(f);
    f = fopen("/tmp/libctest.txt", "r");
    n = 0;
    while (fgets(buf, 64, f)) { buf[strlen(buf) - 1] = 0; printf("r+: %s\n", buf); ++n; }
    printf("r+: %d lines\n", n);
    fclose(f);
    // runs through stdio.c's file_write (fwrite, fputs) between fputc's:
    // 8007 bytes, eight buffers' worth, with newlines, fully buffered and
    // then line-buffered -- the same bytes back both ways
    {
        char big[5000];
        int i, k, sum, got, sums[2], gots[2];
        i = 0;
        while (i < 5000) { big[i] = (i % 61 == 60) ? 10 : 'a' + i % 26; ++i; }
        k = 0;
        while (k < 2) {
            f = fopen("/tmp/libctest.txt", "w");
            if (k) setvbuf(f, 0, _IOLBF, 0);
            fputc('<', f);
            fwrite(big, 1, 5000, f);
            fputs("|mid|", f);
            fwrite(big, 1, 3000, f);
            fputc('>', f);
            fclose(f);
            f = fopen("/tmp/libctest.txt", "r");
            sum = 0; got = 0;
            while ((c = fgetc(f)) != EOF) { sum = (sum * 31 + c) & 16777215; ++got; }
            fclose(f);
            sums[k] = sum; gots[k] = got;
            ++k;
        }
        printf("fwrite: %d bytes, sum %d, line-buffered the same %d\n", gots[0], sums[0], gots[1] == gots[0] && sums[1] == sums[0]);
    }
    f = fopen("/tmp/no/such/file", "r");
    printf("errno: %s fopen %d: %s\n", f ? "opened?" : "null", errno == ENOENT, strerror(errno));
    // an empty path names nothing: ENOENT, as glibc says
    {
        struct stat es;
        int eo, eo_e, es_r, ea_r, ed_r;
        errno = 0; eo = open("", O_RDONLY); eo_e = errno == ENOENT;
        errno = 0; es_r = stat("", &es) == -1 && errno == ENOENT;
        errno = 0; ea_r = access("", F_OK) == -1 && errno == ENOENT;
        errno = 0; ed_r = !opendir("") && errno == ENOENT;
        printf("errno: open \"\" %d %d, stat %d, access %d, opendir %d\n", eo, eo_e, es_r, ea_r, ed_r);
    }

    // getopt
    verbose = 0; n = 0;
    while ((c = getopt(argc, argv, "vn:")) != -1) {
        if (c == 'v') verbose = 1;
        else if (c == 'n') n = atoi(optarg);
    }
    printf("getopt: verbose %d n %d rest", verbose, n);
    while (optind < argc) printf(" %s", argv[optind++]);
    printf("\n");

    // dirent
    d = opendir("/tmp");
    seen = 0;
    while ((e = readdir(d))) if (!strcmp(e->d_name, "libctest.txt")) seen = e->d_type == DT_REG;
    closedir(d);
    printf("dirent: libctest.txt %s\n", seen ? "found" : "missing");
    {
        // "." and ".." first, directories, then the entries (K13); scandir
        // has them too; glob's * not, and its .* only by its pattern
        struct dirent **v;
        glob_t g;
        char got[64];
        int nv, g1, g2, fd3;
        mkdir("/tmp/ldots", 493);
        fd3 = open("/tmp/ldots/f", O_WRONLY | O_CREAT, 420);
        close(fd3);
        got[0] = 0;
        d = opendir("/tmp/ldots");
        while ((e = readdir(d))) {
            strcat(got, e->d_name);
            strcat(got, e->d_type == DT_DIR ? "/ " : " ");
        }
        closedir(d);
        nv = scandir("/tmp/ldots", &v, 0, (int) alphasort);
        g1 = glob("/tmp/ldots/*", 0, 0, &g) == 0 ? (int) g.gl_pathc : -1;
        if (g1 >= 0) globfree(&g);
        g2 = glob("/tmp/ldots/.*", 0, 0, &g) == 0 ? (int) g.gl_pathc : -1;
        if (g2 >= 0) globfree(&g);
        printf("dirent dots: %sscandir %d %s %s, glob * %d .* %d\n", got, nv, nv > 1 ? v[0]->d_name : "", nv > 1 ? v[1]->d_name : "", g1, g2);
        unlink("/tmp/ldots/f");
        rmdir("/tmp/ldots");
    }
    unlink("/tmp/libctest.txt");

    // the POSIX calls the kernel gained for Busybox (M7c; unixtest has
    // the rest)
    fd = open("/tmp/libctest.u", O_RDWR | O_CREAT | O_TRUNC, 420);
    write(fd, "hello world", 11);
    n = lseek(fd, 6, SEEK_SET);
    read(fd, buf, 5);
    buf[5] = 0;
    fstat(fd, &sb);
    // an unsigned int taken from an off_t can leave it below 0, whatever the
    // word (Busybox's tail -n, at 64 bits)
    pos = sb.st_size;
    back = 15;
    pos -= back * 65536;
    printf("unix: lseek %d %s fstat %d %o nlink %d", n, buf, (int)sb.st_size, sb.st_mode, sb.st_nlink);
    ftruncate(fd, 5);
    fstat(fd, &sb);
    close(fd);
    printf(" ftruncate %d", (int)sb.st_size);
    link("/tmp/libctest.u", "/tmp/libctest.v");
    stat("/tmp/libctest.u", &sb);
    printf(" link nlink %d", sb.st_nlink);
    unlink("/tmp/libctest.u");
    stat("/tmp/libctest.v", &sb);
    printf(" %d", sb.st_nlink);
    unlink("/tmp/libctest.v");
    printf(" excl %d back %d\n", open("/tmp", O_WRONLY | O_CREAT | O_EXCL, 420) < 0 && errno == EEXIST, pos < 0);
    fflush(stdout);
    if (!(pid = vfork())) _exit(7);
    printf("unix: vfork child %d waitpid status %d", pid > 0, waitpid(pid, &n, 0) == pid ? WEXITSTATUS(n) : -1);
    printf(" again %d\n", waitpid(pid, &n, WNOHANG));

    // what Busybox's network applets call besides (M7: string.c, stdlib.c,
    // stdio.c, unix.c's getopt_long, posix.c)
    strcpy(buf, "k=v;x");
    printf("string: strchrnul %d %d", strchrnul(buf, ';') - buf, *strchrnul(buf, '#') == 0);
    printf(" stpcpy %d", stpcpy(buf, "abc") - buf);
    printf(" mempcpy %d", mempcpy(buf, "xy", 2) - buf);
    printf(" %s strcasestr %s\n", buf, strcasestr("Content-Length: 5", "LENGTH"));
    strcpy(buf, "a,b,,c");
    p = buf;
    printf("string: strsep");
    while ((s = strsep(&p, ","))) printf(" [%s]", s);
    printf("\n");
    printf("stdlib: strtoll %lld %lld strtoull %llu atoll %lld\n", strtoll("-5000000000", 0, 10),
           strtoll("0x7fffffffffff", &end, 0), strtoull("18446744073709551615", 0, 10), atoll(" 42"));
    n = asprintf(&s, "%s-%d", "ab", 123);
    printf("stdio: asprintf %d %s\n", n, s);
    free(s);
    lo[0].name = "output"; lo[0].has_arg = required_argument; lo[0].flag = 0; lo[0].val = 'O';
    lo[1].name = "quiet"; lo[1].has_arg = no_argument; lo[1].flag = &flag; lo[1].val = 7;
    lo[2].name = "timeout"; lo[2].has_arg = required_argument; lo[2].flag = 0; lo[2].val = 'T';
    lo[3].name = 0;
    av[0] = "wget"; av[1] = "--output=f"; av[2] = "--qu"; av[3] = "-T"; av[4] = "5";
    av[5] = "--timeout"; av[6] = "9"; av[7] = "url"; av[8] = 0;
    optind = 0;
    flag = 0;
    printf("getopt_long:");
    while ((c = getopt_long(8, av, "+O:qT:", lo, &i)) != -1) printf(" %c=%s", c ? c : '0', optarg ? optarg : "-");
    printf(" flag %d rest %s\n", flag, av[optind]);
    t = 1733400000;
    gmtime_r(&t, &tm);
    strftime(buf, 64, "%a, %d %b %Y %H:%M:%S GMT", &tm);
    printf("time: %s", buf);
    strftime(buf, 64, "%F %T %j[%e] %I%p %u", &tm);
    printf(" | %s", buf);
    printf(" | short %d\n", strftime(buf, 5, "%Y-%m", &tm));
    strcpy(buf, "/tmp/lcXXXXXX");
    fd = mkstemp(buf);
    printf("unix: mkstemp %d %d", fd >= 0, !strncmp(buf, "/tmp/lc", 7) && strlen(buf) == 13 && strcmp(buf, "/tmp/lcXXXXXX") != 0);
    close(fd);
    unlink(buf);
    p = realpath("/tmp/../bin/./", 0);
    printf(" realpath %s", p ? p : "(null)");
    free(p);
    printf(" getppid %d euid %d\n", getppid() > 0, geteuid());
    sigemptyset(&ss);
    sigaddset(&ss, SIGALRM);
    printf("signal: member %d %d", sigismember(&ss, SIGALRM), sigismember(&ss, SIGINT));
    printf(" if_nametoindex %d %d\n", if_nametoindex("lo"), if_nametoindex("eth0"));

    // long is the word, and so are its limits (busybox-port.md 9, O3)
    printf("limits: ULONG_MAX %d LONG_MAX %d LONG_MIN %d bits %d\n",
        ULONG_MAX == (unsigned long)-1, LONG_MAX == (long)(ULONG_MAX >> 1),
        LONG_MIN == -LONG_MAX - 1, (LONG_MAX >> (sizeof(long) * CHAR_BIT - 2)) == 1);

    // crypt: musl's, each method against glibc's answer (cryptvec.pl,
    // cryptvec2.pl). SHA-512 at its fewest rounds: its 64-bit arithmetic is
    // software on 32-bit C4IX, 2.4 G cycles a hash at the default 5,000
    printf("crypt: des %d", !strcmp(crypt("secret", "ab"), "abNANd1rDfiNc"));
    printf(" md5 %d", !strcmp(crypt("secret", "$1$saltsalt$"), "$1$saltsalt$9xy1btjgzLYfb7hivXtC//"));
    printf(" sha256 %d", !strcmp(crypt("secret", "$5$saltsalt$"), "$5$saltsalt$0IyaXrmV7.sGNS6tirgqHLqX/G.FBvgkYA.lpPdS5sA"));
    printf(" sha512 %d", !strcmp(crypt("secret", "$6$rounds=1000$saltsalt$"),
        "$6$rounds=1000$saltsalt$LAV5VE5Y7w1d73x1mFNspYWUpazfmwv2SoepNXNKJ/otop/Zok96Hr8Q13LEv0DRY/x8v0/crpIjl8NJSAqXV/"));
    printf(" bcrypt %d", !strcmp(crypt("secret", "$2b$04$abcdefghijklmnopqrstuu"), "$2b$04$abcdefghijklmnopqrstuu2r9OfJnfCsdneAXAGHnS4UpFFP8WIrW"));
    printf(" empty %d", !strcmp(crypt("", "$5$x$"), "$5$x$yHbtfs4Y8t6X1xcJemNX.4JQRfUTafA2qQenWGLBee2"));
    printf(" long %d\n", !strcmp(crypt("a much longer password, with spaces", "$5$0123456789abcdef$"),
        "$5$0123456789abcdef$jmVrqBkT9hhiSeO2DPErcA0ovvIkBfA29Tp4CG7CVeA"));

    // users and groups: root, from /etc/passwd or built in; its shadow
    // line, as the disk has it (root locked); the group root
    {
        struct passwd *pw;
        struct spwd *sp;
        struct group *gr;
        pw = getpwnam("root");
        sp = getspnam("root");
        gr = getgrgid(0);
        printf("users: root %d uid %d shadow %s group %s %d nobody %d\n", pw != 0, pw ? pw->pw_uid : -1,
            sp ? sp->sp_pwdp : "(none)", gr ? gr->gr_name : "(none)", gr ? gr->gr_gid : -1, getpwnam("nobody") == 0);
    }

    // fchdir to a directory opened O_DIRECTORY; a file is not one; the
    // record locks are taken and found free
    {
        struct flock lk;
        char cwd[64];
        int d, f, r;
        d = open("/tmp", O_RDONLY | O_DIRECTORY);
        chdir("/");
        r = fchdir(d);
        getcwd(cwd, 64);
        printf("fchdir: %d %d cwd %s", d >= 0, r, cwd);
        close(d);
        chdir("/");
        f = open("/tmp/lcfile", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        write(f, "x", 1);
        close(f);
        errno = 0;
        d = open("/tmp/lcfile", O_RDONLY | O_DIRECTORY);
        printf(" file %d %d", d < 0, errno == ENOTDIR);
        f = open("/tmp/lcfile", O_RDWR);
        lk.l_type = F_WRLCK; lk.l_whence = 0; lk.l_start = 0; lk.l_len = 0;
        printf(" setlk %d", fcntl(f, F_SETLK, &lk));
        lk.l_type = F_WRLCK;
        printf(" getlk %d %d fsync %d\n", fcntl(f, F_GETLK, &lk), lk.l_type == F_UNLCK, fsync(f));
        close(f);
        unlink("/tmp/lcfile");
    }

    // an offset on another library's global: c4opt folds it into the
    // patch's value, and the loader has to add it
    printf("loader: &optind + 1 is %d on\n", (int)((&optind + 1) - &optind));

    {
        struct statvfs vs;
        double la[3];
        long long big = 17179869184ll;
        printf("statvfs: / %d getloadavg %d", statvfs("/", &vs), getloadavg(la, 3));
        printf(" lld %lld %llu %ld %llx %llu\n", -5000000000ll, (unsigned long long)big, (long)-3, big, (unsigned long long)big + 1);   // long is a word: %llx and %llu, the same at 32 and 64 bits
        {
            unsigned long long su;
            long long sn;
            su = 0; sn = 0;
            sscanf("17179869184 -5000000000", "%llu %lld", &su, &sn);
            printf("sscanf: ll %llu %lld\n", su, sn);
        }
        {
            // %lln stores one long long, and leaves the next alone
            long long nn[2];
            nn[0] = -1; nn[1] = 77;
            sscanf("abc", "abc%lln", &nn[0]);
            printf("sscanf: lln %lld %lld\n", nn[0], nn[1]);
        }
        {
            // /proc/net/dev (B2): Linux's form, its first line's start
            char nd[16];
            int fd, k;
            k = 0;
            if ((fd = open("/proc/net/dev", O_RDONLY)) >= 0) { k = read(fd, nd, 6); close(fd); }
            nd[k > 0 ? k : 0] = 0;
            printf("procnetdev: %s\n", nd);
        }
    }

    {
        // shm_open, ftruncate, a shared map, and the name again (POSIX shm)
        int fd, fd2, bad, un, gone;
        char *p, *q;
        char kept[8];
        fd = shm_open("/libctest", O_RDWR | O_CREAT | O_EXCL, 0600);
        ftruncate(fd, 8192);
        p = (char *) mmap(0, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        strcpy(p + 4096, "kept");
        munmap(p, 8192);
        close(fd);
        fd2 = shm_open("/libctest", O_RDWR, 0);
        q = (char *) mmap(0, 8192, PROT_READ, MAP_SHARED, fd2, 0);
        strcpy(kept, q != (char *) MAP_FAILED ? q + 4096 : "");
        munmap(q, 8192);
        close(fd2);
        bad = shm_open("/a/b", O_RDWR, 0) < 0;
        un = shm_unlink("/libctest");
        gone = shm_open("/libctest", O_RDWR, 0) < 0;
        printf("shm_open: made %d, again %d, kept '%s', bad name %d, unlink %d, gone %d\n", fd >= 0, fd2 >= 0,
            kept, bad, un, gone);
    }

    {
        // System V shared memory (K2): a private segment, a keyed one, two
        // attachments of it, its record, and IPC_RMID while attached
        int pid1, kid, k2, ex, again, rm, gone, nid, dt, bad;
        char *a, *b, *c;
        struct shmid_ds ds;
        pid1 = shmget(IPC_PRIVATE, 8192, IPC_CREAT | 0600);
        a = (char *) shmat(pid1, 0, 0);
        strcpy(a + 5000, "sysv");
        shmdt(a);
        a = (char *) shmat(pid1, 0, 0);
        kid = shmget(54321, 4096, IPC_CREAT | IPC_EXCL | 0600);
        ex = shmget(54321, 4096, IPC_CREAT | IPC_EXCL | 0600) < 0 && errno == EEXIST;
        again = shmget(54321, 1000, 0) == kid;
        b = (char *) shmat(kid, 0, 0);
        c = (char *) shmat(kid, 0, SHM_RDONLY);
        strcpy(b + 10, "both");
        shmctl(kid, IPC_STAT, &ds);
        rm = shmctl(kid, IPC_RMID, 0);
        gone = shmget(54321, 4096, 0) < 0 && errno == ENOENT;
        nid = shmget(54321, 4096, IPC_CREAT | IPC_EXCL | 0600);
        printf("sysv shm: private '%s', excl %d, again %d, two maps '%s', stat %d %o, rmid %d, gone %d, new %d\n",
            a + 5000, ex, again, c + 10, (int) ds.shm_segsz, ds.shm_perm.mode, rm, gone, nid == kid);
        dt = shmdt(b) + shmdt(c) + shmdt(a);
        bad = shmdt(a) < 0 && errno == EINVAL;
        printf("sysv shm: detached %d, again %d, removed %d %d\n", dt, bad, shmctl(nid, IPC_RMID, 0), shmctl(pid1, IPC_RMID, 0));
    }
    {
        // sigwait (L7): a blocked signal raised, then taken by sigwait, its
        // handler not run
        sigset_t ws, wold;
        int got, r;
        sigemptyset(&ws);
        sigaddset(&ws, SIGUSR2);
        sigprocmask(SIG_BLOCK, &ws, &wold);
        handled = 0;
        signal(SIGUSR2, on_usr);
        raise(SIGUSR2);
        got = 0;
        r = sigwait(&ws, &got);
        sigprocmask(SIG_SETMASK, &wold, 0);
        printf("sigwait: %d %s, handler run %d\n", r, got == SIGUSR2 ? "SIGUSR2" : "?", handled);
        signal(SIGUSR2, SIG_DFL);
    }
    {
        // dlopen (L9): a module the program registered, a symbol in it,
        // one not there, and a module not linked in
        static struct __c4ix_dlsym dsyms[] = { { "triple", (void *) dl_triple }, { 0, 0 } };
        static struct __c4ix_dlmod dmods[] = { { "mymod", dsyms }, { 0, 0 } };
        void *h, *nh;
        int (*f)(int);
        int reg, tr, miss, err1, err2;
        char *why;
        reg = __c4ix_dlregister(dmods);
        h = dlopen("/usr/lib/mymod.so", RTLD_NOW);
        f = h ? (int (*)(int)) dlsym(h, "triple") : 0;
        tr = f ? f(14) : -1;
        miss = dlsym(h, "nope") == 0;
        why = dlerror();
        printf("dlopen: register %d, handle %d, triple %d, missing %d '%s'", reg, h != 0, tr, miss, why ? why : "");
        nh = dlopen("other.so", RTLD_NOW);
        err1 = dlerror() != 0;
        err2 = dlerror() == 0;
        printf(", not linked %d, error %d, then none %d\n", nh == 0, err1, err2);
    }
    {
        // RLIMIT_STACK (K9): the task's own stack (the default's size
        // differs by word), the kernel's most, and what spawns get read back
        struct rlimit rl, r2;
        int own, mx, set, back;
        getrlimit(RLIMIT_STACK, &rl);
        own = rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur >= 262144;
        mx = rl.rlim_max == 16777216;
        r2.rlim_cur = 4194304;
        r2.rlim_max = rl.rlim_max;
        set = setrlimit(RLIMIT_STACK, &r2);
        r2.rlim_cur = 0;
        getrlimit(RLIMIT_STACK, &r2);
        back = r2.rlim_cur == 4194304;
        setrlimit(RLIMIT_STACK, &rl);
        printf("rlimit stack: own %d, most 16 MB %d, set %d, reads back %d\n", own, mx, set, back);
    }
    {
        // getopt, GNU's leading '-' and '::' (Busybox's ulimit)
        char *gv[] = { "p", "-a", "x", "-bval", "-c", "y", "-c", 0 };
        int gc;
        optind = 0;
        printf("getopt gnu:");
        while ((gc = getopt(7, gv, "-ab::c::")) != -1)
            printf(" %c%s", gc == 1 ? '1' : gc, optarg ? optarg : "-");
        printf(" end %d\n", optind);
        optind = 0;
    }
    // chroot, last: /tmp/jail the root -- a file in it by its new name,
    // /tmp beyond reach, ".." stopping at "/", and getcwd from there
    {
        char cwd[64];
        int f;
        mkdir("/tmp/jail", 0755);
        mkdir("/tmp/jail/sub", 0755);
        f = open("/tmp/jail/in.txt", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        write(f, "jailed", 6);
        close(f);
        chdir("/tmp/jail/sub");
        printf("chroot: %d", chroot("/tmp/jail"));
        getcwd(cwd, 64);
        printf(" cwd %s", cwd);
        chdir("/");
        f = open("/in.txt", O_RDONLY);
        printf(" in %d", f >= 0);
        close(f);
        printf(" out %d", open("/tmp/jail/in.txt", O_RDONLY) < 0);
        chdir("/sub/../../..");
        getcwd(cwd, 64);
        printf(" up %s", cwd);
        f = open("../../in.txt", O_RDONLY);
        printf(" dotdot %d\n", f >= 0);
        close(f);
    }
    {
        // stdbool.h: a byte, and 0 or 1 whatever is stored (F9)
        bool b1, b2, b3;
        unsigned long long m;
        int big;
        big = 0x100;
        m = 0x0000008000000000ULL;
        b1 = big;
        b2 = m;
        b3 = big & 0xff;
        printf("stdbool: sizeof %d, 0x100 %d, bit 39 %d, 0 %d, true %d\n", (int) sizeof(bool), (int) b1, (int) b2, (int) b3, true);
    }
    // assert.h: NDEBUG decides at each inclusion (L2); 0 when the
    // argument was not evaluated, 1 when it was
    printf("assert: with NDEBUG %d, without %d\n", assert_with_ndebug(), assert_without_ndebug());
    printf("k1: libc named in data: %d %d %s, as code's: %d %d %d\n", k1_abs(-7), k1_tab[2]("42"),
           k1_chr("pg-sqlite", 's'), k1_addr[0] == (void *) abs, k1_addr[1] == (void *) strchr, k1_tab[1] == 0);
    {
        // locale_t (L4): the C locale's, by any of its names
        locale_t lc, l2;
        char xb[8];
        lc = newlocale(LC_ALL_MASK, "C", 0);
        l2 = newlocale(LC_COLLATE_MASK, "xx_YY.UTF-8", 0);
        printf("locale_t: C %d, C.UTF-8 %d, xx_YY %d %s, uselocale %d\n", lc != 0,
            newlocale(LC_CTYPE_MASK, "C.UTF-8", 0) == lc, l2 == 0, errno == ENOENT ? "ENOENT" : "?", uselocale(lc) == LC_GLOBAL_LOCALE);
        printf("locale_t: isalpha_l %d %d, toupper_l %c, strcoll_l %d, strxfrm_l %d, iswspace_l %d\n",
            isalpha_l('a', lc) != 0, isalpha_l('1', lc) != 0, toupper_l('q', lc), strcoll_l("abc", "abd", lc) < 0,
            strxfrm_l(xb, "word", 8, lc), iswspace_l(' ', lc) != 0);
        freelocale(lc);
        // getrusage (L1)
        struct rusage ru;
        int r1, r2, r3;
        r1 = getrusage(RUSAGE_SELF, &ru);
        r2 = getrusage(RUSAGE_CHILDREN, &ru);
        r3 = getrusage(5, &ru);
        printf("getrusage: self %d, children %d, times %d, 5 %d %s\n", r1, r2,
            ru.ru_utime.tv_sec >= 0 && ru.ru_utime.tv_usec >= 0 && ru.ru_utime.tv_usec < 1000000, r3, errno == EINVAL ? "EINVAL" : "?");
        // IPv6's names (L6); an AF_INET6 socket is still refused
        struct sockaddr_in6 s6;
        struct in6_addr mapped;
        memset(&mapped, 0, sizeof mapped);
        mapped.s6_addr[10] = 0xff; mapped.s6_addr[11] = 0xff; mapped.s6_addr[15] = 7;
        s6.sin6_family = AF_INET6;
        printf("ipv6 names: any %d %d, loopback %d %d, v4mapped %d, linklocal %d, family %d, socket %d\n",
            IN6_IS_ADDR_UNSPECIFIED(&in6addr_any), IN6_IS_ADDR_UNSPECIFIED(&in6addr_loopback),
            IN6_IS_ADDR_LOOPBACK(&in6addr_loopback), IN6_IS_ADDR_LOOPBACK(&in6addr_any),
            IN6_IS_ADDR_V4MAPPED(&mapped), IN6_IS_ADDR_LINKLOCAL(&mapped), s6.sin6_family == AF_INET6,
            socket(AF_INET6, SOCK_STREAM, 0) < 0);
    }
#ifdef __c4_lp64__
    // LP64 (plan-lp64 L5): C's sizes, and what libc stores and reads by them
    {
        int two[4], gl[4], i, bad, nn; long lw[2]; size_t z; jmp_buf jb; char *q;
        static int jumps;
        printf("lp64: sizeof int %d long %d pointer %d size_t %d wchar_t %d jmp_buf %d NULL %d, offsetof %d, SIZE_MAX %d\n",
            (int)sizeof(int), (int)sizeof(long), (int)sizeof(char *), (int)sizeof(size_t), (int)sizeof(wchar_t),
            (int)sizeof(jmp_buf), (int)sizeof(NULL), (int)offsetof(struct tm, tm_year), SIZE_MAX == (size_t)-1);
        printf("lp64: printf %d %u %x %o %c %ld %lx %lu %zu %lld %hd [%5d] [%-4x]\n", -1, 4294967295u, -1, -1, 'q',
            -5000000000L, 0x123456789aL, 18446744073709551615UL, (size_t)7, -5000000001LL, -2, 42, 255);
        two[0] = -9; two[1] = -9; two[2] = -9; two[3] = -9; lw[0] = -9; lw[1] = -9; z = 0;
        nn = sscanf("5 -7 -5000000000 123 6000000000", "%d %d%n %ld %hd %zu", &two[0], &two[1], &two[3], &lw[0], (short *)&two[2], &z);
        printf("lp64: sscanf %d: %d %d, %%n %d, %ld, %d %d, %zu, next %ld\n", nn, two[0], two[1], two[3], lw[0],
            two[2] & 0xFFFF, (two[2] >> 16) & 0xFFFF, z, lw[1]);
        nn = -9; lw[0] = -9;
        printf("lp64: %%n%n %%ln%ln\n", &nn, &lw[0]);
        printf("lp64: stored %d %ld\n", nn, lw[0]);
        bad = 0;
        for (i = 1; i <= 200; i++) { q = malloc(i); if ((long)q & 7) ++bad; }
        q = malloc(5000); if ((long)q & 7) ++bad;
        printf("lp64: malloc 1 to 200 and 5000 bytes, on 8: %d off\n", bad);
        gl[0] = -9; gl[1] = -9; gl[2] = -9; gl[3] = -9;
        i = pipe(&gl[1]);
        printf("lp64: pipe %d, fds %d %d, neighbours %d %d\n", i, gl[1] >= 0 && gl[1] < 64, gl[2] > gl[1], gl[0], gl[3]);
        close(gl[1]); close(gl[2]);
        gl[0] = -9; gl[1] = -9; gl[2] = -9; gl[3] = -9;
        i = pipe2(&gl[1], O_CLOEXEC);
        printf("lp64: pipe2 %d, fds %d %d, neighbours %d %d\n", i, gl[1] >= 0 && gl[1] < 64, gl[2] > gl[1], gl[0], gl[3]);
        close(gl[1]); close(gl[2]);
        gl[3] = -9;
        i = getgroups(0, 0);
        printf("lp64: getgroups %d, again %d, neighbour %d\n", i >= 0, getgroups(3, gl) == i, i < 3 ? gl[3] : -9);
        if (setjmp(jb)) printf("lp64: longjmp back, %d\n", jumps);
        else { jumps = 1; longjmp(jb, 2); }
        // the function pointers libc takes as a word take a long here, the
        // whole address (plan-lp64 L6)
        {
            int ns[5]; char *nm[3]; struct dirent **dl; int k, nd, sorted;
            ns[0] = 4; ns[1] = -2; ns[2] = 9; ns[3] = 0; ns[4] = 7;
            qsort((char *)ns, 5, sizeof(int), (long)&by_value);
            k = 9;
            nm[0] = "b"; nm[1] = "c"; nm[2] = "a";
            qsort((char *)nm, 3, sizeof(char *), (long)&by_name);
            printf("lp64: qsort by long %d %d %d %d %d, %s%s%s, bsearch %d\n", ns[0], ns[1], ns[2], ns[3], ns[4],
                nm[0], nm[1], nm[2], (int *)bsearch((char *)&k, (char *)ns, 5, sizeof(int), (long)&by_value) == &ns[4]);
            nd = scandir("/", &dl, 0, (long)&alphasort);
            sorted = nd > 1;
            for (k = 1; k < nd; k++) if (strcmp(dl[k - 1]->d_name, dl[k]->d_name) > 0) sorted = 0;
            printf("lp64: scandir by long: entries %d, sorted %d\n", nd > 1, sorted);
        }
        // strtol, atol and labs give a long (plan-lp64 L7: as int they cut
        // PostgreSQL's strtoi64 of "2147483648" to -2147483648)
        {
            char *e, *s1 = "2147483648"; long v1, v2, v3; int r1, r2;
            errno = 0; v1 = strtol(s1, &e, 10); r1 = errno == ERANGE;
            errno = 0; v2 = strtol("-9223372036854775809", 0, 0); r2 = errno == ERANGE;
            v3 = strtol("0x7fffffffffffffff", 0, 16);
            printf("lp64: strtol %ld %d %ld %d %ld, end %d, atol %ld, labs %ld\n", v1, r1, v2, r2, v3,
                (int)(e - s1), atol("-5000000000"), labs(-5000000000L));
        }
    }
#endif
    printf("libctest: done\n");
    return 0;
}

#define NDEBUG
#include <assert.h>
static int assert_with_ndebug(void) { int n = 0; assert(n++ == 99); return n; }
#undef NDEBUG
#include <assert.h>
static int assert_without_ndebug(void) { int n = 0; assert(n++ == 0); return n; }
