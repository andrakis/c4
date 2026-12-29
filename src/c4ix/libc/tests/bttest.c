// bttest -- what the build tools (GNU m4, flex, bison: helios
// ~/gate/plans/plan-buildtools.md, T0) and the gnulib they carry ask of
// libc: stdio_ext.h's look into a FILE, fflush of a FILE being read,
// tmpfile, long double (which is double to c4lc), strstr and memmem in
// linear time (T1), exit and fflush(0) flushing every FILE (T1), and
// posix_spawn with its
// file actions and attributes. Its output is compared with bttest.txt
// (libjs/tests/test-libjs.sh at 32 bits, test-c4ix-libc64.sh at 64), and
// the host's gcc and glibc print the same (gcc -m32 -D_GNU_SOURCE):
// nothing printed depends on the word, BUFSIZ or long double's size.

#include <stdio.h>
#include <stdio_ext.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <float.h>
#include <math.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <time.h>
#include <sys/stat.h>
#include <setjmp.h>

extern char **environ;

#ifdef __GLIBC__
// musl's __freadahead, which glibc lacks: what gnulib's freadahead does there
static size_t __freadahead(FILE *f) {
    if (f->_IO_write_ptr > f->_IO_write_base) return 0;
    return (f->_IO_read_end - f->_IO_read_ptr) + ((f->_flags & 0x100) ? f->_IO_save_end - f->_IO_save_base : 0);
}
// and Solaris's __fseterr: _IO_ERR_SEEN, as gnulib's fseterr sets it
#define __fseterr(f) ((f)->_flags |= 0x20)
#endif

static void put(char *path, char *text) {
    int fd;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 420);
    write(fd, text, strlen(text));
    close(fd);
}
static void show(char *path) {
    char buf[200];
    int fd, n;
    buf[0] = 0;
    n = 0;
    if ((fd = open(path, O_RDONLY)) >= 0) { n = read(fd, buf, 199); close(fd); }
    if (n < 0) n = 0;
    buf[n] = 0;
    if (n && buf[n - 1] == '\n') buf[n - 1] = 0;
    printf("[%s]\n", buf);
}

static void ext() {
    FILE *f;
    int c, n;
    f = fopen("/tmp/bt-ext", "w+");
    fputs("hello", f);
    printf("ext: pending %d writing %d reading %d readable %d writable %d bufsize %d\n",
           (int)__fpending(f), __fwriting(f) != 0, __freading(f) != 0, __freadable(f) != 0,
           __fwritable(f) != 0, __fbufsize(f) > 0);
    fflush(f);
    printf("ext: after fflush pending %d\n", (int)__fpending(f));
    rewind(f);
    c = fgetc(f);
    printf("ext: read %c, reading %d writing %d ahead %d\n", c, __freading(f) != 0, __fwriting(f) != 0, (int)__freadahead(f));
    __fpurge(f);
    n = (int)__freadahead(f);
    c = fgetc(f);
    printf("ext: purged, ahead %d, next %d\n", n, c);
    printf("ext: error %d", ferror(f) != 0);
    __fseterr(f);
    printf(", after __fseterr %d\n", ferror(f) != 0);
    fclose(f);
    f = fopen("/tmp/bt-ext", "r");
    printf("ext: \"r\" reading %d writing %d; locking %d\n", __freading(f) != 0, __fwriting(f) != 0,
           __fsetlocking(f, FSETLOCKING_QUERY));
    fclose(f);
    unlink("/tmp/bt-ext");
}

static void flushin() {
    FILE *f;
    char buf[8];
    int fds[2], n, r, at;
    put("/tmp/bt-in", "abcdefghij");
    f = fopen("/tmp/bt-in", "r");
    printf("fflush in: %c", fgetc(f));
    printf("%c", fgetc(f));
    r = fflush(f);
    at = (int)lseek(fileno(f), 0, SEEK_CUR);
    printf(", fflush %d, the descriptor at %d", r, at);
    n = read(fileno(f), buf, 3);
    buf[n < 0 ? 0 : n] = 0;
    printf(", read() %s", buf);
    printf(", then fgetc %c\n", fgetc(f));
    fclose(f);
    unlink("/tmp/bt-in");
    // a pipe can't go back: what was read ahead stays
    pipe(fds);
    write(fds[1], "xyz", 3);
    close(fds[1]);
    f = fdopen(fds[0], "r");
    printf("fflush pipe: %c", fgetc(f));
    printf(", fflush %d", fflush(f));
    printf(", then %c", fgetc(f));
    printf("%c\n", fgetc(f));
    fclose(f);
}

static void tmp() {
    FILE *f;
    fpos_t at;
    char line[40];
    int c1, c2;
    f = tmpfile();
    printf("tmpfile: %s", f ? "made" : "none");
    fputs("in the tmpfile\n", f);
    rewind(f);
    line[0] = 0;
    fgets(line, 40, f);
    printf(", read back: %s", line);
    // fgetpos and fsetpos: back to a place, and on from there (flex's tables)
    rewind(f);
    fgetc(f); fgetc(f); fgetc(f);
    c1 = fgetpos(f, &at);
    fgets(line, 40, f);
    c2 = fsetpos(f, &at);
    printf("fgetpos %d fsetpos %d, then: %c\n", c1, c2, fgetc(f));
    fclose(f);
}

static void ldbl() {
    long double x, ip;
    int e;
    printf("long double: LDBL_MANT_DIG >= DBL_MANT_DIG %d, LDBL_MAX >= DBL_MAX %d, LDBL_EPSILON <= DBL_EPSILON %d\n",
           LDBL_MANT_DIG >= DBL_MANT_DIG, LDBL_MAX >= DBL_MAX, LDBL_EPSILON <= DBL_EPSILON);
    x = strtold("2.5", 0);
    printf("strtold 2.5: %.3Lf; sqrtl 16 %Lg powl 2^10 %Lg fabsl -3 %Lg floorl -2.5 %Lg ceill 2.25 %Lg\n",
           x, sqrtl(16.0L), powl(2.0L, 10.0L), fabsl(-3.0L), floorl(-2.5L), ceill(2.25L));
    x = frexpl(8.0L, &e);
    printf("frexpl 8: %Lg %d; ldexpl 0.75 4: %Lg; fmodl 7 3: %Lg; ", x, e, ldexpl(0.75L, 4), fmodl(7.0L, 3.0L));
    x = modfl(3.75L, &ip);
    printf("modfl 3.75: %Lg %Lg; truncl -1.5 %Lg roundl 2.5 %Lg lroundl -2.5 %ld\n", x, ip, truncl(-1.5L), roundl(2.5L), lroundl(-2.5L));
    x = 0;
    sscanf("6.125", "%Lf", &x);
    printf("difftime 1000000123 1000000000: %g, 5 7: %g\n", difftime((time_t)1000000123, (time_t)1000000000), difftime((time_t)5, (time_t)7));
    printf("sscanf %%Lf: %Lg; logl 1 %Lg expl 0 %Lg; copysignl %Lg; fminl %Lg fmaxl %Lg\n",
           x, logl(1.0L), expl(0.0L), copysignl(2.0L, -1.0L), fminl(1.0L, 2.0L), fmaxl(1.0L, 2.0L));
}

static void status(char *what, int r, int pid) {
    int st;
    if (r) { printf("%s: error %d\n", what, r); return; }
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
    if (WIFEXITED(st)) printf("%s: exit %d\n", what, WEXITSTATUS(st));
    else if (WIFSIGNALED(st)) printf("%s: signal %d\n", what, WTERMSIG(st));
    else printf("%s: status %d\n", what, st);
}

static void spawn() {
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    sigset_t s;
    short fl;
    char *echo1[3], *echo2[3], *echo3[3], *sh1[4], *sh2[4], buf[40];
    pid_t pid;
    int fds[2], r, n;
    echo1[0] = "echo"; echo1[1] = "spawned by posix_spawnp"; echo1[2] = 0;
    fflush(stdout);
    r = posix_spawnp(&pid, "echo", 0, 0, echo1, environ);
    status("spawnp echo", r, pid);
    // stdout a pipe's end, the other end closed
    pipe(fds);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    posix_spawn_file_actions_addclose(&fa, fds[1]);
    echo2[0] = "echo"; echo2[1] = "through the pipe"; echo2[2] = 0;
    fflush(stdout);
    r = posix_spawnp(&pid, "echo", &fa, 0, echo2, environ);
    close(fds[1]);
    n = read(fds[0], buf, 39);
    buf[n < 0 ? 0 : n] = 0;
    if (n > 0 && buf[n - 1] == '\n') buf[n - 1] = 0;
    close(fds[0]);
    printf("pipe read: %s\n", buf);
    status("dup2 and close", r, pid);
    posix_spawn_file_actions_destroy(&fa);
    // stdout a file it opens
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/tmp/bt-out", O_WRONLY | O_CREAT | O_TRUNC, 420);
    echo3[0] = "echo"; echo3[1] = "into a file"; echo3[2] = 0;
    fflush(stdout);
    r = posix_spawnp(&pid, "echo", &fa, 0, echo3, environ);
    status("addopen", r, pid);
    printf("the file: ");
    show("/tmp/bt-out");
    unlink("/tmp/bt-out");
    posix_spawn_file_actions_destroy(&fa);
    // in another directory
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addchdir_np(&fa, "/tmp");
    sh1[0] = "sh"; sh1[1] = "-c"; sh1[2] = "pwd"; sh1[3] = 0;
    fflush(stdout);
    r = posix_spawn(&pid, "/bin/sh", &fa, 0, sh1, environ);
    status("addchdir_np", r, pid);
    posix_spawn_file_actions_destroy(&fa);
    // what can't be run, and descriptors there can't be
    r = posix_spawn(&pid, "/no/such/program", 0, 0, echo1, environ);
    printf("posix_spawn of nothing: %d\n", r);
    r = posix_spawnp(&pid, "no-such-program-bttest", 0, 0, echo1, environ);
    printf("posix_spawnp of nothing: %d\n", r);
    posix_spawn_file_actions_init(&fa);
    printf("addclose -1: %d, adddup2 0 to 100000: %d, addopen -1: %d\n",
           posix_spawn_file_actions_addclose(&fa, -1), posix_spawn_file_actions_adddup2(&fa, 0, 100000),
           posix_spawn_file_actions_addopen(&fa, -1, "/dev/null", O_RDONLY, 0));
    posix_spawn_file_actions_destroy(&fa);
    // attributes
    posix_spawnattr_init(&at);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
    fl = 0;
    posix_spawnattr_getflags(&at, &fl);
    printf("attr flags: %d (SETSIGDEF %d SETSIGMASK %d)\n", fl, POSIX_SPAWN_SETSIGDEF, POSIX_SPAWN_SETSIGMASK);
    // SIGTERM ignored here, so in a child too -- but for SETSIGDEF's
    signal(SIGTERM, SIG_IGN);
    sh2[0] = "sh"; sh2[1] = "-c"; sh2[2] = "kill -TERM $$; echo still here"; sh2[3] = 0;
    fflush(stdout);
    r = posix_spawn(&pid, "/bin/sh", 0, 0, sh2, environ);
    status("SIGTERM ignored", r, pid);
    sigemptyset(&s);
    sigaddset(&s, SIGTERM);
    posix_spawnattr_setsigdefault(&at, &s);
    sigemptyset(&s);
    posix_spawnattr_setsigmask(&at, &s);
    fflush(stdout);
    r = posix_spawn(&pid, "/bin/sh", 0, &at, sh2, environ);
    status("SETSIGDEF SIGTERM", r, pid);
    kill(getpid(), SIGTERM);
    printf("this one still ignores SIGTERM\n");
    signal(SIGTERM, SIG_DFL);
    posix_spawnattr_destroy(&at);
}

// strstr and memmem (musl's Two-Way, T1): the places, against glibc's, and
// a haystack that a quadratic search takes 32 M steps over: what gnulib's
// "strstr works in linear time" asks, with alarm as its watchdog
static int at(char *h, char *p) { return p ? (int)(p - h) : -1; }
static void strs() {
    char *h, *n, *a, *b, *c;
    int i;
    h = "the quick brown fox jumps over the lazy dog, the quick brown fox";
    printf("strstr: %d %d %d %d %d %d\n", at(h, strstr(h, "quick")), at(h, strstr(h, "fox")),
           at(h, strstr(h, "")), at(h, strstr(h, "dog, the")), at(h, strstr(h, "cat")), at(h, strstr(h, "x")));
    // each haystack one string: gcc keeps one copy of equal literals, c4lc one each
    a = "abababababc"; b = "aaaaab"; c = "abcabcabd";
    printf("strstr periodic: %d %d %d\n", at(a, strstr(a, "ababc")), at(b, strstr(b, "aab")), at(c, strstr(c, "abcabd")));
    a = "a\0b\0c";
    printf("memmem: %d %d %d %d\n", at(h, memmem(h, 64, "lazy", 4)), at(h, memmem(h, 10, "brown", 5)),
           at(h, memmem(h, 64, "", 0)), at(a, memmem(a, 5, "\0c", 2)));
    h = malloc(65537);
    n = malloc(1026);
    i = 0;
    while (i < 65536) { h[i] = 'a'; ++i; }
    h[65536] = 0;
    i = 0;
    while (i < 1024) { n[i] = 'a'; ++i; }
    n[1024] = 'b';
    n[1025] = 0;
    printf("strstr 64 KB of a, 1 KB of a then b: %d", at(h, strstr(h, n)));
    h[65535] = 'b';
    printf(", with b at the end: %d; memmem %d\n", at(h, strstr(h, n)), at(h, memmem(h, 65536, n, 1025)));
    free(h);
    free(n);
}

// exit and fflush(0) write out every FILE (T1): a child that never closes
// the file it wrote (as Busybox sed's w FILE), and fflush(0) of a FILE
static int fsize(char *path) {
    int fd, n, k;
    char b[512];
    n = 0;
    if ((fd = open(path, O_RDONLY)) < 0) return -1;
    while ((k = read(fd, b, 512)) > 0) n = n + k;
    close(fd);
    return n;
}
static void flushall(char *self) {
    FILE *f;
    char *av[4];
    pid_t pid;
    int r;
    av[0] = self; av[1] = "noclose"; av[2] = "/tmp/bt-noclose"; av[3] = 0;
    fflush(stdout);
    r = posix_spawnp(&pid, self, 0, 0, av, environ);
    status("a child that never closes its file", r, pid);
    printf("its file: %d bytes\n", fsize("/tmp/bt-noclose"));
    unlink("/tmp/bt-noclose");
    f = fopen("/tmp/bt-flush0", "w");
    fputs("abc", f);
    r = fflush(0);
    printf("fflush(0): %d, the file %d bytes\n", r, fsize("/tmp/bt-flush0"));
    fclose(f);
    unlink("/tmp/bt-flush0");
}

// A path ending in '/' names a directory or nothing (POSIX; T1): gnulib's
// configure checks stat, lstat, open, rename, rmdir, link, symlink,
// readlink and mkfifo for it, and replaces each that does not. Each
// call's result and errno, as Linux gives them
static void sl(char *what, int r) { printf(" %s %d", what, r < 0 ? errno : 0); }
static void slashes() {
    struct stat st;
    char buf[16];
    int fd;
    mkdir("/tmp/bt-sl", 493);
    chdir("/tmp/bt-sl");
    put("f", "x");
    mkdir("d", 493);
    symlink("f", "l2f");
    symlink("d", "l2d");
    printf("slash stat:");
    sl("f/", stat("f/", &st)); sl("d/", stat("d/", &st)); sl("l2f/", stat("l2f/", &st)); sl("l2d/", stat("l2d/", &st));
    sl("lstat l2f/", lstat("l2f/", &st));
    printf(" lstat l2d/ dir %d", lstat("l2d/", &st) == 0 && S_ISDIR(st.st_mode));
    printf("\nslash open:");
    sl("f/", fd = open("f/", O_RDONLY)); if (fd >= 0) close(fd);
    sl("d/", fd = open("d/", O_RDONLY)); if (fd >= 0) close(fd);
    sl("new/ creat", fd = open("new/", O_CREAT | O_WRONLY, 420)); if (fd >= 0) close(fd);
    printf(" fopen f/ %d", fopen("f/", "r") ? 0 : errno);
    printf("\nslash rename:");
    sl("f/ x", rename("f/", "x")); sl("l2f/ x", rename("l2f/", "x")); sl("f x/", rename("f", "x/"));
    sl("d/ d2", rename("d/", "d2")); sl("d2 d/", rename("d2", "d/"));
    printf("\nslash rmdir:");
    mkdir("e", 493);
    sl("f/", rmdir("f/")); sl("e/./", rmdir("e/./")); sl("e/.", rmdir("e/.")); sl("e/", rmdir("e/"));
    printf("\nslash link:");
    sl("f nf/", link("f", "nf/")); sl("l2f/ nf", link("l2f/", "nf")); sl("f l2f", link("f", "l2f"));
    printf("\nslash symlink:");
    sl("a nl/", symlink("a", "nl/")); sl("a l2f/", symlink("a", "l2f/")); sl("a d/", symlink("a", "d/"));
    printf("\nslash readlink:");
    sl("l2f/", (int)readlink("l2f/", buf, 16)); sl("l2d/", (int)readlink("l2d/", buf, 16)); sl("l2f", (int)readlink("l2f", buf, 16) == 1 ? 0 : -1);
    printf("\nslash mkfifo:");
    sl("np/", mkfifo("np/", 384)); sl("f/", mkfifo("f/", 384)); sl("d/", mkfifo("d/", 384));
    printf("\n");
    unlink("l2f"); unlink("l2d"); unlink("f"); unlink("nf"); unlink("np"); rmdir("d"); rmdir("e"); rmdir("new");
    chdir("/");
    rmdir("/tmp/bt-sl");
}

// setjmp where it is no whole condition (plan-perl P1: perl's JMPENV_PUSH
// is `cur_env.je_ret = setjmp(...)`), and sigsetjmp's mask
static jmp_buf sjb;
static sigjmp_buf sjs;
struct sjenv { int ret; int pad; jmp_buf buf; };
static volatile int sjcalls;
static int sjdeep(struct sjenv *e, int n) {
    ++sjcalls;
    if (n == 0) longjmp(e->buf, 9);
    return sjdeep(e, n - 1) + 1;
}
static void sj() {
    volatile int r, k, n;
    struct sjenv env;
    sigset_t s, o;
    r = setjmp(sjb);
    if (r == 0) longjmp(sjb, 3);
    printf("setjmp: r = setjmp(b): %d\n", r);
    k = 0;
    switch (setjmp(sjb)) {
    case 0: k = 1; longjmp(sjb, 0);
    case 1: printf("setjmp: switch, longjmp(b, 0) comes back as 1, k %d\n", k); break;
    default: printf("setjmp: switch: wrong\n");
    }
    sjcalls = 0;
    env.pad = 77;
    env.ret = setjmp(env.buf);
    if (env.ret == 0) sjdeep(&env, 50);
    printf("setjmp: a member, from 51 calls deep: %d, %d calls, pad %d\n", env.ret, sjcalls, env.pad);
    n = (setjmp(sjb) == 0) ? 10 : 20;
    if (n == 10) longjmp(sjb, 5);
    printf("setjmp: inside ?: %d\n", n);
    k = !setjmp(sjb);
    if (k) longjmp(sjb, 1);
    printf("setjmp: !setjmp in an assignment: %d\n", k);
    k = 0;
    r = (k = 4, setjmp(sjb));
    if (r == 0) { k = 6; longjmp(sjb, 8); }
    printf("setjmp: a comma's last: %d, k %d\n", r, k);
    sigemptyset(&s);
    sigaddset(&s, SIGUSR1);
    r = sigsetjmp(sjs, 1);
    if (r == 0) { sigprocmask(SIG_BLOCK, &s, 0); siglongjmp(sjs, 4); }
    sigprocmask(SIG_BLOCK, 0, &o);
    printf("setjmp: sigsetjmp(b, 1): %d, SIGUSR1 blocked %d\n", r, sigismember(&o, SIGUSR1));
    r = sigsetjmp(sjs, 0);
    if (r == 0) { sigprocmask(SIG_BLOCK, &s, 0); siglongjmp(sjs, 2); }
    sigprocmask(SIG_BLOCK, 0, &o);
    printf("setjmp: sigsetjmp(b, 0): %d, SIGUSR1 blocked %d\n", r, sigismember(&o, SIGUSR1));
    sigprocmask(SIG_UNBLOCK, &s, 0);
    if (sigsetjmp(sjs, 1)) printf("setjmp: sigsetjmp as a condition, back\n");
    else siglongjmp(sjs, 1);
}

int main(int argc, char **argv) {
    FILE *f;
    int i;
    // the child of flushall: 2,500 bytes, the file never closed, main returns
    if (argc == 3 && !strcmp(argv[1], "noclose")) {
        f = fopen(argv[2], "w");
        i = 0;
        while (i < 2496) { fputc('a' + i % 26, f); ++i; }
        fputs("end\n", f);
        return 0;
    }
    printf("bttest: start\n");
    ext();
    flushin();
    tmp();
    ldbl();
    strs();
    spawn();
    flushall(argv[0]);
    slashes();
    sj();
    printf("bttest: done\n");
    return 0;
}
