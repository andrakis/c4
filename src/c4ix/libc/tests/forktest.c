// forktest -- fork() under C4IX's MMU (docs/c4ix-mmu.md, "fork"): the
// child has a copy of all of the parent's memory at the same addresses --
// globals, its stack, small and big blocks, pages never touched -- and
// each side's changes are its own; descriptors are shared as after vfork.
// Its output is compared with forktest.txt (libjs/tests/test-libjs.sh,
// test-c4ix-smp.sh), and every line says what it checks. Without the MMU
// fork is ENOSYS, and forktest says so and stops.
//
//   forktest              the test
//   forktest exit N       what a child execs: exits N
//
// Before each fork stdout is flushed: the child has a copy of its buffer.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <signal.h>
#include <poll.h>

char *self = "/bin/forktest";
int g = 1;                       // a global
char *small;                     // a small block (a slab's)
char *big;                       // a big one, written
char *lazy;                      // a big one never touched before the fork

// Deep enough that the child's stack below the fork is used, as the
// parent's is: each has its own
static int churn(int n) {
    int a[16], i;
    i = 0;
    while (i < 16) { a[i] = n * 16 + i; ++i; }
    if (n > 0) return churn(n - 1) + a[3] - a[2];
    return 0;
}

// Every byte of N at P is C
static int all(char *p, int n, int c) {
    int i;
    i = 0;
    while (i < n) { if (p[i] != c) return 0; ++i; }
    return 1;
}

// meminfo's NAME, in KB, -1 if it has none
static int meminfo(char *name) {
    static char buf[1024];
    int fd, n, k;
    char *s;
    if ((fd = open("/proc/meminfo", O_RDONLY)) < 0) return 0 - 1;
    n = read(fd, buf, 1023);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    k = strlen(name);
    s = buf;
    while (*s) {
        if (!strncmp(s, name, k) && s[k] == ' ') return atoi(s + k + 1);
        while (*s && *s != '\n') ++s;
        if (*s) ++s;
    }
    return 0 - 1;
}

static int forked(int *e) {
    int pid;
    fflush(stdout);
    pid = fork();
    *e = errno;
    return pid;
}

// The copies: the child sees what the parent had, changes all of it, and
// the parent's are as they were
static void test_copies() {
    int pid, st, e, local, ok;
    local = 2;
    strcpy(small, "parent");
    memset(big, 'b', 65536);
    if (!(pid = forked(&e))) {
        ok = g == 1 && local == 2 && !strcmp(small, "parent") && all(big, 65536, 'b') && all(lazy, 262144, 0);
        g = 10; local = 20;
        strcpy(small, "child");
        memset(big, 'c', 65536);
        memset(lazy, 'z', 262144);
        ok = ok && churn(60) == 60;
        ok = ok && g == 10 && local == 20 && !strcmp(small, "child") && all(big, 65536, 'c') && all(lazy, 262144, 'z');
        printf("copies: the child saw the parent's %d, and has its own\n", ok);
        fflush(stdout);
        _exit(ok ? 0 : 1);
    }
    if (pid < 0) { printf("copies: fork failed %d\n", e); return; }
    waitpid(pid, &st, 0);
    printf("copies: the parent's are as they were %d %d %d %d %d, the child exited %d\n", g == 1, local == 2,
           !strcmp(small, "parent"), all(big, 65536, 'b'), all(lazy, 262144, 0), WEXITSTATUS(st));
}

// The kernel's writes for the child: read() into a block the child has of
// its parent's (the same frames, copy-on-write since plan-procspace P7) goes
// into the child's own, and the parent's is as it was
static void test_kwrite() {
    int pid, st, e, fds[2], ok;
    char buf[100];
    memset(big, 'k', 65536);
    if (pipe(fds) < 0) { printf("kwrite: pipe failed\n"); return; }
    if (!(pid = forked(&e))) {
        close(fds[1]);
        ok = read(fds[0], big + 4096, 100) == 100 && big[4096] == 'p' && big[4195] == 'p' && big[4196] == 'k' && big[0] == 'k' && all(big + 8192, 65536 - 8192, 'k');
        printf("kwrite: the child's read() went into its own copy %d\n", ok);
        fflush(stdout);
        _exit(ok ? 0 : 1);
    }
    close(fds[0]);
    if (pid < 0) { close(fds[1]); printf("kwrite: fork failed %d\n", e); return; }
    memset(buf, 'p', 100);
    write(fds[1], buf, 100);
    close(fds[1]);
    waitpid(pid, &st, 0);
    printf("kwrite: the parent's block is as it was %d, the child exited %d\n", all(big, 65536, 'k'), WEXITSTATUS(st));
}

// A pipe each way: the descriptors are shared, the memory is not
static void test_pipes() {
    int to[2], from[2], pid, st, e, n, k;
    char b[32];
    pipe(to);
    pipe(from);
    if (!(pid = forked(&e))) {
        close(to[1]);
        close(from[0]);
        n = read(to[0], b, 31);
        b[n > 0 ? n : 0] = 0;
        write(from[1], "pong:", 5);
        write(from[1], b, strlen(b));
        _exit(0);
    }
    close(to[0]);
    close(from[1]);
    write(to[1], "ping", 4);
    close(to[1]);
    // to the end: the child's two writes may come as two reads
    n = 0;
    while (n < 31 && (k = read(from[0], b + n, 31 - n)) > 0) n = n + k;
    b[n] = 0;
    close(from[0]);
    waitpid(pid, &st, 0);
    printf("pipes: the child answered %s\n", b);
}

// waitpid's status, the child's pid and parent, and exec from a fork
static void test_wait() {
    int pid, st, e, me, r;
    char *av[4];
    me = getpid();
    if (!(pid = forked(&e))) _exit(getpid() != me && getppid() == me ? 42 : 1);
    r = waitpid(pid, &st, 0);
    printf("wait: the child %d (its own pid, and we its parent) exited %d status %d\n", r == pid && pid != me,
           WIFEXITED(st) != 0, WEXITSTATUS(st));
    av[0] = "forktest"; av[1] = "exit"; av[2] = "13"; av[3] = 0;
    if (!(pid = forked(&e))) { execve(self, av, 0); _exit(127); }
    waitpid(pid, &st, 0);
    printf("exec: a forked child execs, and exits %d\n", WEXITSTATUS(st));
}

// A child forks too: its children are its copies, of its memory
static void test_grandchildren() {
    int pid, st, e, k, p[3], s[3];
    g = 5;
    if (!(pid = forked(&e))) {
        g = 7;
        k = 0;
        while (k < 3) {
            if (!(p[k] = forked(&e))) _exit(g + k);
            ++k;
        }
        k = 0;
        while (k < 3) { waitpid(p[k], &st, 0); s[k] = WEXITSTATUS(st); ++k; }
        printf("grandchildren: %d %d %d\n", s[0], s[1], s[2]);
        fflush(stdout);
        _exit(g);
    }
    waitpid(pid, &st, 0);
    printf("grandchildren: the child exited %d, ours is still %d\n", WEXITSTATUS(st), g);
    g = 1;
}

// The parent frees a block the child still has, and reuses the memory;
// then the child frees its own, and the parent's next block is whole
static void test_free() {
    int pid, st, e, p[2], q[2];
    char *b, *c, x;
    b = malloc(16384);
    memset(b, 'k', 16384);
    pipe(p);
    pipe(q);
    if (!(pid = forked(&e))) {
        read(p[0], &x, 1);
        x = all(b, 16384, 'k') ? 'y' : 'n';
        free(b);
        write(q[1], &x, 1);
        _exit(0);
    }
    free(b);
    c = malloc(16384);
    memset(c, 'p', 16384);
    write(p[1], "g", 1);
    read(q[0], &x, 1);
    waitpid(pid, &st, 0);
    printf("free: the child's block whole after the parent freed its own %c, the parent's new one %d\n", x,
           all(c, 16384, 'p'));
    free(c);
    close(p[0]); close(p[1]); close(q[0]); close(q[1]);
}

// Many forks leak nothing: the heap is used as much after as before
static void test_many() {
    int pid, st, e, k, bad, u0, u1;
    k = 0;
    while (k < 10) {
        if (!(pid = forked(&e))) _exit(0);
        waitpid(pid, &st, 0);
        ++k;
    }
    u0 = meminfo("used");
    k = 0;
    bad = 0;
    while (k < 200) {
        if (!(pid = forked(&e))) _exit(0);
        if (pid < 0 || waitpid(pid, &st, 0) != pid || WEXITSTATUS(st)) ++bad;
        ++k;
    }
    u1 = meminfo("used");
    printf("200 forks: failed %d, the heap's use flat %d\n", bad, u1 - u0 < 32);
    if (u1 - u0 >= 32) printf("  used %d KB before, %d after\n", u0, u1);
}

// A child killed while it sleeps lets its descriptors go as it dies, not
// when it is waited for: here a child forks a sleeper holding a pipe's
// write end, kills it and ends without waiting for it (perl's test.pl and
// its watchdog), and the zombie's parent, a zombie too, is ours to wait
// for, which we do only after the pipe's end of file -- as perl's TEST
// does, which waited for ever (plan-perl P5, op/sub.t). Before that the
// pipe stayed open, and poll's 20 s ran out.
static void test_killedpipe() {
    struct pollfd q;
    int p[2], mid, s, st, e, n, r;
    char c;
    if (pipe(p) < 0) { printf("killed: no pipe\n"); return; }
    if (!(mid = forked(&e))) {
        close(p[0]);
        if (!(s = fork())) { sleep(60); _exit(0); }
        usleep(300000);                   // (it is asleep by now)
        kill(s, SIGKILL);
        _exit(0);
    }
    close(p[1]);
    q.fd = p[0];
    q.events = POLLIN;
    q.revents = 0;
    r = poll(&q, 1, 20000);
    n = r > 0 ? read(p[0], &c, 1) : 0 - 1;
    close(p[0]);
    waitpid(mid, &st, 0);
    printf("killed: a sleeper killed and not waited for lets its pipe go: read %d%s, its parent exited %d\n",
           n, r == 0 ? " (poll's 20 s ran out: still held)" : "", WEXITSTATUS(st));
}

// SIGCHLD ignored: children that end leave no zombies (POSIX), so none
// to wait for, and the memory each had is free again
static void test_nocldwait() {
    int pid, st, e, k, bad, u0, u1, r;
    signal(SIGCHLD, SIG_IGN);
    u0 = meminfo("used");
    k = 0;
    bad = 0;
    while (k < 50) {
        if (!(pid = forked(&e))) _exit(0);
        if (pid < 0) ++bad;
        ++k;
    }
    usleep(200000);                       // (they end meanwhile)
    r = waitpid(-1, &st, WNOHANG);
    e = errno;
    u1 = meminfo("used");
    signal(SIGCHLD, SIG_DFL);
    printf("SIGCHLD ignored: 50 children unwaited, failed %d, waitpid then %d %s, the heap's use flat %d\n", bad, r,
           e == ECHILD ? "ECHILD" : "?", u1 - u0 < 32);
    if (u1 - u0 >= 32) printf("  used %d KB before, %d after\n", u0, u1);
}

int main(int argc, char **argv) {
    int pid, e;
    if (argc >= 3 && !strcmp(argv[1], "exit")) return atoi(argv[2]);
    small = malloc(32);
    big = malloc(65536);
    lazy = malloc(262144);
    fflush(stdout);
    pid = fork();
    e = errno;
    if (pid < 0) {
        printf("fork: %s without the MMU\n", e == ENOSYS ? "ENOSYS" : "?");
        printf("forktest: done\n");
        return 0;
    }
    if (!pid) _exit(0);
    waitpid(pid, &e, 0);
    test_copies();
    test_kwrite();
    test_pipes();
    test_wait();
    test_grandchildren();
    test_free();
    test_many();
    test_killedpipe();
    test_nocldwait();
    printf("forktest: done\n");
    return 0;
}
