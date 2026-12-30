// forkrun -- fork() when the heap has no run of memory for a copy of the
// program's code or stack (docs/c4ix-mmu.md, "fork"). Run by
// src/c4pc/tests/test-c4ix-forkrun.sh. Every line says what it checks; what is not
// as it should be starts with BAD.
//
//   forkrun evict         the heap is full of another program's pages, which
//                         can go out to swap: room is made, and the child runs
//   forkrun nofit         /tmp's files are in the way, which cannot: fork
//                         fails with ENOMEM, the parent goes on, nothing is
//                         leaked, and it works again once they are gone
//   forkrun fill, clear   nofit's files made and left, for the shell to run
//                         programs among; and removed
//   forkrun hold FD FD    (evict's other program)
//
// The program is mostly one long run of straight code, run() below: some
// opcode in it is the last word of a page, its operand the next one's first.
// A child whose code is in frames from here and there is killed there.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>

char *self;
int seed = 12345;
int bad;

#define S1(k) x = x * 5 + k; x = x ^ (x >> 7);
// (an odd one among them: were their length a power of two, the words at
// the pages' ends would all be the same one of it, and no operand's opcode)
#define S8(k) S1(k) S1(k + 1) S1(k + 2) if (x == k) ++x; S1(k + 4) S1(k + 5) x = ~x; S1(k + 7)
#define S64(k) S8(k) S8(k + 11) S8(k + 22) S8(k + 33) S8(k + 44) S8(k + 55) S8(k + 66) S8(k + 77)
#define S512(k) S64(k) S64(k + 101) S64(k + 202) S64(k + 303) S64(k + 404) S64(k + 505) S64(k + 606) S64(k + 707)

static int run(int x) {
    S512(1)
    S512(2000)
    S512(4000)
    S512(6000)
    return x;
}

// 160 KB of stack, each frame's own
static int deep(int n) {
    char a[1024];
    int i;
    memset(a, n, 1024);
    i = n ? deep(n - 1) : 0;
    return i + (a[0] == (char)n && a[1023] == (char)n);
}

static void say(int ok, char *what) {
    printf("%s%s\n", ok ? "ok " : "BAD ", what);
    if (!ok) bad = 1;
    fflush(stdout);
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

enum { FILEKB = 100, PLUGKB = 140, OWNKB = 2048, LEAVE = 1500, MAXF = 1000 };

// what is in the files: the program's data, not a block of its own, which
// would leave a run of memory behind it
char bytes[PLUGKB * 1024];

static void name(char *b, int k) { sprintf(b, "/tmp/forkrun.%d", k); }

static void clear() {
    char b[32];
    int k;
    k = 0;
    while (k < MAXF) { name(b, k); unlink(b); ++k; }
}

// A child that runs the code and uses its stack: 0 if it did both right and
// ended, 1 if not, -1 if there was no child (errno)
static int child(char *what) {
    int pid, st, want;
    want = run(seed);
    fflush(stdout);
    if (!(pid = fork())) _exit(run(seed) == want ? (deep(150) == 151 ? 0 : 2) : 1);
    if (pid < 0) return 0 - 1;
    if (waitpid(pid, &st, 0) != pid) { printf("  %s: no such child\n", what); return 1; }
    if (st) printf("  %s: the child's status 0x%x\n", what, st);
    return st != 0;
}

// The other program: the heap's size in pages of its own, all touched
static int hold(int rd, int wr) {
    int kb, k;
    char *p, x;
    kb = meminfo("heap");
    k = 0;
    while (k < kb) {
        if (!(p = malloc(262144))) break;
        memset(p, 'h', 262144);
        k = k + 256;
    }
    x = k < kb ? 'n' : 'y';
    write(wr, &x, 1);
    read(rd, &x, 1);
    return 0;
}

// A file of KB at PATH, P's bytes: 0, and why, if it could not be made
static int put(char *path, char *p, int kb) {
    int fd, n, e;
    if ((fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0) { printf("  open %s: %s\n", path, strerror(errno)); return 0; }
    n = write(fd, p, kb * 1024);
    e = errno;
    close(fd);
    if (n != kb * 1024) { printf("  write %s: %d, %s\n", path, n, strerror(e)); unlink(path); return 0; }
    return 1;
}

static int evict() {
    int to[2], from[2], pid, st, k, r;
    char a[16], b[16], f[32], x, *av[5];
    pipe(to);
    pipe(from);
    sprintf(a, "%d", to[0]);
    sprintf(b, "%d", from[1]);
    av[0] = "forkrun"; av[1] = "hold"; av[2] = a; av[3] = b; av[4] = 0;
    if (!(pid = fork())) { close(to[1]); close(from[0]); execv(self, av); _exit(127); }
    close(to[0]);
    close(from[1]);
    x = 0;
    read(from[0], &x, 1);
    say(x == 'y', "evict: another program has the heap's size in pages, all touched");
    // what runs the heap has left, files take
    k = 0;
    while (k < 100 && meminfo("largest") >= 160) { name(f, k); if (!put(f, bytes, FILEKB)) break; ++k; }
    printf("  free %d KB, the largest run %d KB\n", meminfo("free"), meminfo("largest"));
    say(meminfo("largest") < 160, "evict: no run of memory for the code");
    r = 0;
    k = 0;
    while (k < 10 && !r) { r = child("evict"); ++k; }
    say(!r, r < 0 ? "evict: fork failed" : "evict: 10 children run all the code and use their stacks");
    write(to[1], &x, 1);
    waitpid(pid, &st, 0);
    clear();
    return bad;
}

// Files in /tmp until the memory is nearly gone, then every other removed:
// half of it free, in pieces of FILEKB; and files a little bigger, which go
// in none of those, where there is still a run with room for the code
static int fill() {
    char b[32];
    int k, n, t;
    k = 0;
    while (k < MAXF && meminfo("free") > LEAVE) {
        name(b, k);
        if (!put(b, bytes, FILEKB)) break;
        ++k;
    }
    n = 1;
    while (n < k) { name(b, n); unlink(b); n = n + 2; }
    // (again a little later: the kernel gives back blocks it has done with)
    n = k;
    t = 0;
    while (t < 5) {
        while (n < MAXF && meminfo("largest") >= 160) { name(b, n); if (!put(b, bytes, PLUGKB)) break; ++n; }
        usleep(50000);
        ++t;
    }
    printf("  and %d of %d KB\n", n - k, PLUGKB);
    printf("  %d files; free %d KB, the largest run %d KB\n", k, meminfo("free"), meminfo("largest"));
    return k;
}

static int nofit() {
    int k, r, e, u0, u1, f;
    char *p;
    r = child("before");
    say(!r, "nofit: a child runs all the code before");
    fill();
    // and the frames free in blocks the kernel already has: a megabyte of them
    // in a row gave the code one run by luck, at 64 bits
    p = malloc(OWNKB * 1024);
    memset(p, 'p', OWNKB * 1024);
    f = meminfo("free");
    say(f > 4000 && meminfo("largest") < 160, "nofit: memory free, but no run of it for the code");
    r = child("nofit");
    e = errno;
    say(r < 0 && e == ENOMEM, r < 0 ? "nofit: fork fails with ENOMEM" : "nofit: fork gave a child, where there is no run for its code");
    u0 = meminfo("used");
    k = 0;
    while (k < 100 && r < 0) { r = child("nofit"); ++k; }
    u1 = meminfo("used");
    say(r < 0, "nofit: 100 more, the same");
    printf("  used %d KB before them, %d after\n", u0, u1);
    say(u1 - u0 < 16, "nofit: they leaked nothing");
    say(run(seed) == run(seed) && deep(150) == 151 && p[0] == 'p' && p[OWNKB * 1024 - 1] == 'p', "nofit: the parent goes on");
    clear();
    k = 0;
    r = 0;
    while (k < 10 && !r) { r = child("after"); ++k; }
    say(!r, "nofit: the files gone, 10 children run all the code");
    return bad;
}

int main(int argc, char **argv) {
    self = argv[0];
    if (argc == 4 && !strcmp(argv[1], "hold")) return hold(atoi(argv[2]), atoi(argv[3]));
    if (argc == 2 && !strcmp(argv[1], "evict")) return evict();
    if (argc == 2 && !strcmp(argv[1], "nofit")) return nofit();
    if (argc == 2 && !strcmp(argv[1], "fill")) return fill() < 10;
    if (argc == 2 && !strcmp(argv[1], "clear")) { clear(); return 0; }
    printf("usage: forkrun evict | nofit | fill | clear\n");
    return 2;
}
