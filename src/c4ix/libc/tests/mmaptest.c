// mmaptest -- mmap, munmap, mprotect, msync and madvise (plan-mmap.md;
// docs/c4ix-mmu.md, "mmap"). Its output is compared with mmaptest.txt
// (src/c4pc/tests/test-c4ix-mmap.sh), which is what it prints under Linux: every
// line says what it checks, and the same program built with gcc prints the
// same file. Where C4IX's mmap differs from Linux's (two maps of one range
// of a file at one address, EINVAL for pages not mapped, MAP_FIXED only
// over the caller's own maps, zeros and no SIGBUS past a file's end, no
// PROT_EXEC), boundtest has the cases, not this.
//
//   mmaptest DIR          the test, its files in DIR
//   mmaptest DIR nofork   ... the cases that need a child left out
//   mmaptest DIR noshare  ... those where two processes share a map left out
//   mmaptest bigpriv FILE, bigshared FILE, bigreaders FILE, bigwrite FILE,
//   bigviews FILE, bigrace FILE
//                         maps of a file bigger than the memory
//                         (test-c4ix-mmapswap.sh): each says one line
//   mmaptest space MB N   N anonymous maps of MB each, kept, each's first and
//                         last page written and read back, and where they
//                         are: a 32-bit program's end below 2 GB, a 64-bit
//                         one's past it (test-c4ix-space.sh, plan-procspace P6)
//   mmaptest room MB      /proc/meminfo's space and spacerun, with a map of MB
//                         and after it (test-c4ix-space.sh)
//   mmaptest peer FILE    what the "procs" case runs: another program with
//                         FILE mapped, which waits for the first's store
//                         and answers it
//
// Without fork (C4IX without the MMU, or an MMU without a window: mmap
// copies in and writes back, plan-mmap.md section 5), the cases that need
// a child -- every line starting "prot:", "fork:" or "procs:" -- are left
// out, and the test compares the rest. Before each fork stdout is flushed:
// the child has a copy of its buffer.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/stat.h>

enum { PG = 4096 };
char *self;
char *tdir;                      // DIR
static char path[256];
static char buf[4 * 4096];
int forks;                       // fork works
int shares = 1;                  // and two processes share what they map shared

static char *ename(int e) {
    static char other[32];
    if (e == EINVAL) return "EINVAL";
    if (e == EBADF) return "EBADF";
    if (e == EACCES) return "EACCES";
    if (e == ENODEV) return "ENODEV";
    if (e == ENOMEM) return "ENOMEM";
    if (e == EFAULT) return "EFAULT";
    if (e == EEXIST) return "EEXIST";
    if (e == ESPIPE) return "ESPIPE";
    if (e == ENOSYS) return "ENOSYS";
    if (e == EIO) return "EIO";
    sprintf(other, "errno %d", e);
    return other;
}

// a child's end, as waitpid says it
static char *how(int st) {
    static char s[48];
    if (WIFSIGNALED(st)) {
        if (WTERMSIG(st) == SIGSEGV) return "killed by SIGSEGV";
        if (WTERMSIG(st) == SIGBUS) return "killed by SIGBUS";
        sprintf(s, "killed by signal %d", WTERMSIG(st));
        return s;
    }
    sprintf(s, "exit %d", WEXITSTATUS(st));
    return s;
}

static void say(char *what, int ok) { printf("%s: %s\n", what, ok ? "yes" : "NO"); }
// R is -1 and errno, or it isn't
static void sayerr(char *what, long r) {
    if (r == -1) printf("%s: %s\n", what, ename(errno));
    else printf("%s: no error\n", what);
}
static void saymap(char *what, char *p) {
    if (p == MAP_FAILED) printf("%s: %s\n", what, ename(errno));
    else printf("%s: no error\n", what);
    if (p != MAP_FAILED) munmap(p, PG);
}

// the test file's byte at I
static int pat(long i) { return 'a' + (int)((i + i / PG) % 26); }

// every byte of N at P is C
static int all(char *p, long n, int c) {
    long i;
    i = 0;
    while (i < n) { if ((p[i] & 255) != c) return 0; ++i; }
    return 1;
}
// N bytes at P are the test file's from OFF
static int same(char *p, long off, long n) {
    long i;
    i = 0;
    while (i < n) { if ((p[i] & 255) != pat(off + i)) return 0; ++i; }
    return 1;
}

// the test file, N bytes of pat
static void mkfile(char *name, long n) {
    long i, j, k;
    int fd;
    unlink(name);
    if ((fd = open(name, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0) { printf("mmaptest: cannot make %s\n", name); exit(1); }
    i = 0;
    while (i < n) {
        k = n - i < (long)sizeof(buf) ? n - i : (long)sizeof(buf);
        j = 0;
        while (j < k) { buf[j] = (char)pat(i + j); ++j; }
        if (write(fd, buf, k) != k) { printf("mmaptest: cannot write %s\n", name); exit(1); }
        i = i + k;
    }
    close(fd);
}

// the byte of the file at OFF, by pread on FD
static int fbyte(int fd, long off) {
    char c;
    if (pread(fd, &c, 1, off) != 1) return -1;
    return c & 255;
}

// what a child does: 1 a load at P, 2 a store at P
enum { K_LOAD = 1, K_STORE = 2 };
static int sink;
static char *kid(int what, char *p) {
    int pid, st;
    fflush(stdout);
    if ((pid = fork()) == 0) {
        if (what == K_LOAD) sink = p[0];
        if (what == K_STORE) p[0] = 'z';
        _exit(0);
    }
    if (pid < 0) return "fork failed";
    if (waitpid(pid, &st, 0) != pid) return "waitpid failed";
    return how(st);
}

static void anon() {
    char *p;
    long i, ok;
    p = mmap(0, 3 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    say("anon: 3 pages mapped", p != MAP_FAILED);
    if (p == MAP_FAILED) return;
    say("anon: on a page", ((long)p & (PG - 1)) == 0);
    say("anon: zeros", all(p, 3 * PG, 0));
    memset(p, 'x', 3 * PG);
    say("anon: written and read back", all(p, 3 * PG, 'x'));
    say("anon: munmap", munmap(p, 3 * PG) == 0);
    // a megabyte, each page its own
    p = mmap(0, 256 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { say("anon: 1 MB, each page its own", 0); return; }
    i = 0;
    while (i < 256) { p[i * PG + i % PG] = (char)(i + 1); ++i; }
    ok = 1;
    i = 0;
    while (i < 256) { if (p[i * PG + i % PG] != (char)(i + 1) || p[i * PG + (i + 1) % PG] != 0) ok = 0; ++i; }
    say("anon: 1 MB, each page its own", ok);
    munmap(p, 256 * PG);
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    say("anon: MAP_SHARED|MAP_ANONYMOUS mapped", p != MAP_FAILED);
    if (p == MAP_FAILED) return;
    say("anon: ... zeros", all(p, 2 * PG, 0));
    memset(p + PG, 's', PG);
    say("anon: ... written and read back", all(p + PG, PG, 's') && all(p, PG, 0));
    munmap(p, 2 * PG);
}

static void unmap() {
    char *p;
    int i;
    p = mmap(0, 5 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { say("unmap: 5 pages mapped", 0); return; }
    i = 0;
    while (i < 5) { memset(p + i * PG, '0' + i, PG); ++i; }
    say("unmap: the first page", munmap(p, PG) == 0);
    say("unmap: the last page", munmap(p + 4 * PG, PG) == 0);
    say("unmap: the middle page", munmap(p + 2 * PG, PG) == 0);
    say("unmap: pages 1 and 3 kept", all(p + PG, PG, '1') && all(p + 3 * PG, PG, '3'));
    sayerr("unmap: an address not on a page", munmap(p + PG + 1, PG));
    say("unmap: page 1", munmap(p + PG, PG) == 0);
    say("unmap: page 3, the last of them", munmap(p + 3 * PG, PG) == 0);
}

static void prot() {
    char *p, *q;
    int fd;
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { say("prot: 2 pages mapped", 0); return; }
    memset(p, 'r', 2 * PG);
    say("prot: the first page read-only", mprotect(p, PG, PROT_READ) == 0);
    say("prot: ... it reads", p[0] == 'r' && p[PG - 1] == 'r');
    printf("prot: a store to it, in a child: %s\n", kid(K_STORE, p));
    printf("prot: a store to the page beside it, in a child: %s\n", kid(K_STORE, p + PG));
    say("prot: the first page PROT_NONE", mprotect(p, PG, PROT_NONE) == 0);
    printf("prot: a load from it, in a child: %s\n", kid(K_LOAD, p));
    sprintf(path, "%s/mt-prot", tdir);
    fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);
    sayerr("prot: write() from it", write(fd, p, 10));
    close(fd);
    unlink(path);
    say("prot: read-write again", mprotect(p, 2 * PG, PROT_READ | PROT_WRITE) == 0);
    say("prot: ... its bytes kept", all(p, 2 * PG, 'r'));
    p[0] = 'w';
    say("prot: ... a store", p[0] == 'w');
    munmap(p, 2 * PG);
    q = mmap(0, 3 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (q == MAP_FAILED) { say("prot: 3 pages mapped", 0); return; }
    munmap(q + PG, PG);
    printf("prot: a load from an unmapped page in the middle, in a child: %s\n", kid(K_LOAD, q + PG));
    printf("prot: a load from the page before it, in a child: %s\n", kid(K_LOAD, q));
    munmap(q, PG);
    munmap(q + 2 * PG, PG);
}

static void private(char *dir) {
    char *p, *q;
    int fd;
    sprintf(path, "%s/mt-private", dir);
    mkfile(path, 3 * PG + 100);
    fd = open(path, O_RDONLY);
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    say("private: 3 pages and 100 bytes mapped, read-write, from a read-only fd", p != MAP_FAILED);
    if (p == MAP_FAILED) { close(fd); return; }
    say("private: the file's bytes", same(p, 0, 3 * PG + 100));
    say("private: the rest of the last page is zeros", all(p + 3 * PG + 100, PG - 100, 0));
    q = mmap(0, PG, PROT_READ, MAP_PRIVATE, fd, 2 * PG);
    say("private: at offset 8192, the file's bytes there", q != MAP_FAILED && same(q, 2 * PG, PG));
    if (q != MAP_FAILED) munmap(q, PG);
    p[5] = '#';
    p[2 * PG + 5] = '#';
    say("private: a store is the map's", p[5] == '#');
    say("private: ... and not the file's", fbyte(fd, 5) == pat(5) && fbyte(fd, 2 * PG + 5) == pat(2 * PG + 5));
    q = mmap(0, PG, PROT_READ, MAP_PRIVATE, fd, 0);
    say("private: ... and not another map's", q != MAP_FAILED && same(q, 0, PG));
    if (q != MAP_FAILED) munmap(q, PG);
    munmap(p, 4 * PG);
    close(fd);
    unlink(path);
}

static void shared(char *dir) {
    char *p;
    int fd;
    sprintf(path, "%s/mt-shared", dir);
    mkfile(path, 4 * PG);
    fd = open(path, O_RDWR);
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    say("shared: 4 pages mapped", p != MAP_FAILED);
    if (p == MAP_FAILED) { close(fd); return; }
    say("shared: the file's bytes", same(p, 0, 4 * PG));
    p[10] = 'S';
    say("shared: msync", msync(p, 4 * PG, MS_SYNC) == 0);
    say("shared: a store, msync, and read() has it", fbyte(fd, 10) == 'S');
    p[PG + 10] = 'T';
    say("shared: a store, no msync, and read() has it", fbyte(fd, PG + 10) == 'T');
    pwrite(fd, "W", 1, 2 * PG + 10);
    say("shared: pwrite(), and the map has it", p[2 * PG + 10] == 'W');
    lseek(fd, 3 * PG + 5, SEEK_SET);
    write(fd, "V", 1);
    say("shared: write(), and the map has it", p[3 * PG + 5] == 'V');
    say("shared: MS_ASYNC", msync(p, PG, MS_ASYNC) == 0);
    say("shared: MS_INVALIDATE", msync(p, PG, MS_INVALIDATE) == 0);
    p[3 * PG + 20] = 'U';
    say("shared: munmap", munmap(p, 4 * PG) == 0);
    say("shared: a store, munmap, and the file has it", fbyte(fd, 3 * PG + 20) == 'U');
    // the fd closed
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) { say("shared: mapped again", 0); return; }
    p[30] = 'C';
    say("shared: the fd closed, the map works", p[30] == 'C' && p[10] == 'S' && p[3 * PG + 20] == 'U');
    munmap(p, 4 * PG);
    fd = open(path, O_RDWR);
    say("shared: ... and its store reached the file", fbyte(fd, 30) == 'C');
    // the file unlinked
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    unlink(path);
    if (p == MAP_FAILED) { say("shared: mapped again", 0); close(fd); return; }
    p[40] = 'D';
    say("shared: the file unlinked, the map works", p[40] == 'D' && p[30] == 'C');
    say("shared: ... and read() on its fd has the store", fbyte(fd, 40) == 'D');
    munmap(p, 4 * PG);
    close(fd);
    // ftruncate
    mkfile(path, 2 * PG);
    fd = open(path, O_RDWR);
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { say("shared: mapped again", 0); close(fd); return; }
    say("shared: ftruncate to 4196", ftruncate(fd, PG + 100) == 0);
    say("shared: ... the first page kept", same(p, 0, PG));
    say("shared: ... 100 bytes of the second kept", same(p + PG, PG, 100));
    say("shared: ... the rest of the second page reads as zeros", all(p + PG + 100, PG - 100, 0));
    p[50] = 'F';
    say("shared: fsync", fsync(fd) == 0);
    munmap(p, 2 * PG);
    close(fd);
    unlink(path);
}

static void preads(char *dir) {
    int fd, fds[2];
    char b[8];
    sprintf(path, "%s/mt-pread", dir);
    mkfile(path, 4 * PG);
    fd = open(path, O_RDWR);
    lseek(fd, 100, SEEK_SET);
    say("pread: 5 bytes at 200", pread(fd, b, 5, 200) == 5 && same(b, 200, 5));
    say("pread: ... the position stays at 100", lseek(fd, 0, SEEK_CUR) == 100);
    say("pwrite: 5 bytes at 300", pwrite(fd, "hello", 5, 300) == 5);
    say("pwrite: ... the position stays at 100", lseek(fd, 0, SEEK_CUR) == 100);
    say("pwrite: ... and they are there", pread(fd, b, 5, 300) == 5 && !memcmp(b, "hello", 5));
    say("pread: at the end: 0", pread(fd, b, 5, 4 * PG) == 0);
    say("pread: 5 bytes from 2 before the end: 2", pread(fd, b, 5, 4 * PG - 2) == 2);
    sayerr("pread: at -1", pread(fd, b, 5, -1));
    close(fd);
    unlink(path);
    pipe(fds);
    write(fds[1], "abc", 3);
    sayerr("pread: a pipe", pread(fds[0], b, 1, 0));
    sayerr("pwrite: a pipe", pwrite(fds[1], b, 1, 0));
    close(fds[0]);
    close(fds[1]);
}

static void forked(char *dir) {
    char *p;
    int *n;
    int fd, pid, st, i, a[2], b[2];
    char c;
    // MAP_SHARED|MAP_ANONYMOUS: one counter
    if (shares) {
        n = (int *)mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
        if ((char *)n == MAP_FAILED) { say("fork: a shared anonymous page", 0); return; }
        *n = 0;
        fflush(stdout);
        if ((pid = fork()) == 0) { i = 0; while (i < 1000) { *n = *n + 1; ++i; } _exit(0); }
        waitpid(pid, &st, 0);
        printf("fork: MAP_SHARED|MAP_ANONYMOUS: the child's 1000: %d\n", *n);
        i = 0; while (i < 1000) { *n = *n + 1; ++i; }
        printf("fork: ... and the parent's: %d\n", *n);
        munmap((char *)n, PG);
    }
    // MAP_PRIVATE, both ways
    p = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    p[0] = 'P';
    pipe(a);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        read(a[0], &c, 1);
        st = p[1] == 0 && p[0] == 'P';
        p[0] = 'c';
        _exit(st ? 0 : 1);
    }
    p[1] = 'q';
    write(a[1], "g", 1);
    waitpid(pid, &st, 0);
    printf("fork: MAP_PRIVATE: the parent's store isn't the child's: %s\n", how(st));
    say("fork: MAP_PRIVATE: the child's store isn't the parent's", p[0] == 'P' && p[1] == 'q');
    close(a[0]); close(a[1]);
    munmap(p, PG);
    // a private file map's pages not read before the fork
    sprintf(path, "%s/mt-fork", dir);
    mkfile(path, 3 * PG);
    fd = open(path, O_RDONLY);
    p = mmap(0, 3 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) { say("fork: a private file map", 0); close(fd); return; }
    sink = p[0];
    pipe(a); pipe(b);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        st = same(p + PG, PG, PG) ? 0 : 1;
        write(a[1], "1", 1);
        read(b[0], &c, 1);
        if (!same(p + 2 * PG, 2 * PG, PG)) st = st | 2;
        _exit(st);
    }
    read(a[0], &c, 1);
    say("fork: an unread page, the parent first: the file's, in the parent", same(p + 2 * PG, 2 * PG, PG));
    write(b[1], "2", 1);
    waitpid(pid, &st, 0);
    say("fork: ... then the child: the file's", WIFEXITED(st) && !(WEXITSTATUS(st) & 2));
    say("fork: an unread page, the child first: the file's, in the child", WIFEXITED(st) && !(WEXITSTATUS(st) & 1));
    say("fork: ... then the parent: the file's", same(p + PG, PG, PG));
    say("fork: the page read before it", same(p, 0, PG));
    close(a[0]); close(a[1]); close(b[0]); close(b[1]);
    munmap(p, 3 * PG);
    close(fd);
    if (!shares) { unlink(path); return; }
    // a shared file map, the parent's and the child's
    mkfile(path, 2 * PG);
    fd = open(path, O_RDWR);
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { say("fork: a shared file map", 0); close(fd); return; }
    fflush(stdout);
    if ((pid = fork()) == 0) { p[PG + 7] = 'K'; _exit(same(p, 0, PG) ? 0 : 1); }
    waitpid(pid, &st, 0);
    printf("fork: a shared file map: the child has the file's bytes: %s\n", how(st));
    say("fork: ... the child's store is the parent's", p[PG + 7] == 'K');
    say("fork: ... and read()'s", fbyte(fd, PG + 7) == 'K');
    // a child's own shared map, then _exit
    fflush(stdout);
    if ((pid = fork()) == 0) {
        char *q;
        q = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (q == MAP_FAILED) _exit(1);
        q[9] = 'E';
        _exit(0);
    }
    waitpid(pid, &st, 0);
    printf("fork: a child maps the file itself, stores and exits: %s\n", how(st));
    say("fork: ... read() has its store", fbyte(fd, 9) == 'E');
    say("fork: ... and the parent's map", p[9] == 'E');
    munmap(p, 2 * PG);
    close(fd);
    unlink(path);
}

// "mmaptest peer FILE": FILE's first page mapped shared; the first program's
// store of 'b' at 0 awaited, then 'c' stored at 1
static int peer(char *name) {
    char *p;
    int fd, i;
    if ((fd = open(name, O_RDWR)) < 0) return 4;
    p = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) return 5;
    i = 0;
    while (p[0] != 'b' && i < 6000) { usleep(10000); ++i; }
    if (p[0] != 'b') return 3;
    p[1] = 'c';
    munmap(p, PG);
    close(fd);
    return 0;
}

static void procs(char *dir) {
    char *p, *argv[4];
    int fd, pid, st, i;
    sprintf(path, "%s/mt-procs", dir);
    mkfile(path, PG);
    fd = open(path, O_RDWR);
    p = mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { say("procs: a shared file map", 0); close(fd); return; }
    fflush(stdout);
    if ((pid = fork()) == 0) {
        argv[0] = self; argv[1] = "peer"; argv[2] = path; argv[3] = 0;
        execv(self, argv);
        _exit(6);
    }
    p[0] = 'b';
    i = 0;
    while (p[1] != 'c' && i < 6000) { usleep(10000); ++i; }
    say("procs: another program's store, seen through the map", p[1] == 'c');
    waitpid(pid, &st, 0);
    printf("procs: ... and it saw ours: %s\n", how(st));
    munmap(p, PG);
    close(fd);
    unlink(path);
}

static void zero() {
    char *p;
    int fd;
    fd = open("/dev/zero", O_RDWR);
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    close(fd);
    say("zero: /dev/zero mapped", p != MAP_FAILED);
    if (p == MAP_FAILED) return;
    say("zero: ... zeros", all(p, 2 * PG, 0));
    memset(p, 'z', 2 * PG);
    say("zero: ... written and read back", all(p, 2 * PG, 'z'));
    munmap(p, 2 * PG);
}

static void fixed(char *dir) {
    char *p, *q;
    int fd;
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { say("fixed: 4 pages mapped", 0); return; }
    memset(p, 'x', 4 * PG);
    q = mmap(p + PG, PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    say("fixed: MAP_FIXED over a page of its own map: at that address", q == p + PG);
    say("fixed: ... the new page is zeros", all(p + PG, PG, 0));
    say("fixed: ... the pages beside it kept", all(p, PG, 'x') && all(p + 2 * PG, 2 * PG, 'x'));
    sprintf(path, "%s/mt-fixed", dir);
    mkfile(path, 2 * PG);
    fd = open(path, O_RDONLY);
    q = mmap(p + 2 * PG, 2 * PG, PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, 0);
    close(fd);
    unlink(path);
    say("fixed: a file over its last 2 pages: at that address", q == p + 2 * PG);
    say("fixed: ... the file's bytes", same(p + 2 * PG, 0, 2 * PG));
    say("fixed: ... the first page kept", all(p, PG, 'x'));
    say("fixed: munmap of all 4", munmap(p, 4 * PG) == 0);
}

// MAP_FIXED of shared maps into a PROT_NONE reservation of the caller's
static void fixshared(char *dir) {
    char *res, *p;
    int fd;
    sprintf(path, "%s/mt-fixsh", dir);
    mkfile(path, 2 * PG);
    fd = open(path, O_RDWR);
    res = mmap(0, 8 * PG, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (res == MAP_FAILED) { say("fixed: a PROT_NONE reservation of 8 pages", 0); close(fd); return; }
    p = mmap(res + 2 * PG, 2 * PG, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0);
    say("fixed: a shared file map into a reservation, MAP_FIXED: at that address", p == res + 2 * PG);
    if (p == res + 2 * PG) {
        say("fixed: ... the file's bytes", same(p, 0, 2 * PG));
        p[PG + 3] = 'F';
        say("fixed: ... a store, msync, and read() has it", msync(p, 2 * PG, MS_SYNC) == 0 && fbyte(fd, PG + 3) == 'F');
    }
    say("fixed: ... the reservation beside it its own still", mprotect(res, 2 * PG, PROT_READ) == 0 && mprotect(res + 4 * PG, 4 * PG, PROT_READ) == 0 &&
        res[0] == 0 && res[4 * PG] == 0);
    p = mmap(res + 6 * PG, PG, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    say("fixed: a shared anonymous map into it too: at that address, zeros", p == res + 6 * PG && all(p, PG, 0));
    say("fixed: munmap of all 8 pages", munmap(res, 8 * PG) == 0);
    close(fd);
    unlink(path);
}

// a shared map of a file that has grown, longer than the first
static void grow(char *dir) {
    char *p, *q;
    int fd;
    long mb3;
    mb3 = 3 * 1048576;
    sprintf(path, "%s/mt-grow", dir);
    mkfile(path, 4 * PG);
    fd = open(path, O_RDWR);
    p = mmap(0, 4 * PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (p == MAP_FAILED) { say("grow: a shared map of 4 pages", 0); close(fd); return; }
    pwrite(fd, "M", 1, mb3 - 7);
    q = mmap(0, mb3, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    say("grow: the file grown to 3 MB, mapped whole while the first map is there", q != MAP_FAILED);
    if (q != MAP_FAILED) {
        say("grow: ... its first bytes, and what was written at its end", same(q, 0, 4 * PG) && q[mb3 - 7] == 'M');
        q[5] = 'g';
        if (forks) say("share: ... a store through it is the first map's", p[5] == 'g');
        munmap(q, mb3);
    }
    munmap(p, 4 * PG);
    close(fd);
    unlink(path);
}

static void advise() {
    char *p;
    p = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { say("advise: 2 pages mapped", 0); return; }
    memset(p, 'm', 2 * PG);
    say("advise: MADV_DONTNEED", madvise(p, PG, MADV_DONTNEED) == 0);
    say("advise: ... the page reads as zeros", all(p, PG, 0));
    say("advise: ... the other kept", all(p + PG, PG, 'm'));
    say("advise: MADV_WILLNEED", madvise(p, 2 * PG, MADV_WILLNEED) == 0);
    say("advise: MADV_SEQUENTIAL", madvise(p, 2 * PG, MADV_SEQUENTIAL) == 0);
    say("advise: posix_madvise", posix_madvise(p, 2 * PG, POSIX_MADV_NORMAL) == 0);
    say("advise: mlock", mlock(p, PG) == 0);
    say("advise: munlock", munlock(p, PG) == 0);
    munmap(p, 2 * PG);
}

static void errors(char *dir) {
    char *p;
    int fd, fds[2];
    saymap("errors: length 0", mmap(0, 0, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    saymap("errors: neither MAP_SHARED nor MAP_PRIVATE", mmap(0, PG, PROT_READ, MAP_ANONYMOUS, -1, 0));
    saymap("errors: no fd", mmap(0, PG, PROT_READ, MAP_PRIVATE, -1, 0));
    sprintf(path, "%s/mt-errors", dir);
    mkfile(path, 2 * PG);
    fd = open(path, O_RDONLY);
    saymap("errors: an offset not on a page", mmap(0, PG, PROT_READ, MAP_PRIVATE, fd, 100));
    saymap("errors: MAP_SHARED and PROT_WRITE, the fd read-only", mmap(0, PG, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0));
    p = mmap(0, PG, PROT_READ, MAP_SHARED, fd, 0);
    say("errors: MAP_SHARED and PROT_READ, the fd read-only", p != MAP_FAILED);
    if (p != MAP_FAILED) {
        sayerr("errors: ... mprotect to write", mprotect(p, PG, PROT_READ | PROT_WRITE));
        sayerr("errors: mprotect, an address not on a page", mprotect(p + 1, PG, PROT_READ));
        sayerr("errors: msync, an address not on a page", msync(p + 1, PG, MS_SYNC));
        munmap(p, PG);
    }
    close(fd);
    fd = open(path, O_WRONLY);
    saymap("errors: the fd write-only", mmap(0, PG, PROT_READ, MAP_PRIVATE, fd, 0));
    close(fd);
    unlink(path);
    pipe(fds);
    saymap("errors: a pipe", mmap(0, PG, PROT_READ, MAP_PRIVATE, fds[0], 0));
    close(fds[0]);
    close(fds[1]);
}

// /proc/self/maps has a line for the map at P, its start-end around P,
// and NAME on it if NAME
static int listed(char *p, char *name) {
    static char m[16384];
    int fd, n, k;
    char *s, *e;
    unsigned long a, z;
    if ((fd = open("/proc/self/maps", O_RDONLY)) < 0) return 0;
    n = 0;
    while (n < (int)sizeof(m) - 1 && (k = read(fd, m + n, sizeof(m) - 1 - n)) > 0) n = n + k;
    close(fd);
    m[n] = 0;
    s = m;
    while (*s) {
        e = s;
        while (*e && *e != '\n') ++e;
        a = strtoul(s, 0, 16);
        k = 0;
        while (s + k < e && s[k] != '-') ++k;
        z = strtoul(s + k + 1, 0, 16);
        if (a <= (unsigned long)p && (unsigned long)p < z) {
            if (!name) return 1;
            k = strlen(name);
            while (s + k <= e) { if (!strncmp(s, name, k)) return 1; ++s; }
            return 0;
        }
        s = *e ? e + 1 : e;
    }
    return 0;
}

static void maps(char *dir) {
    char *p, *q;
    int fd;
    sprintf(path, "%s/mt-maps", dir);
    mkfile(path, PG);
    fd = open(path, O_RDONLY);
    p = mmap(0, PG, PROT_READ, MAP_SHARED, fd, 0);
    q = mmap(0, 2 * PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    close(fd);
    say("maps: /proc/self/maps has the file's map, with its name", p != MAP_FAILED && listed(p, path));
    say("maps: ... and the anonymous one", q != MAP_FAILED && listed(q, 0));
    if (p != MAP_FAILED) munmap(p, PG);
    if (q != MAP_FAILED) munmap(q, 2 * PG);
    unlink(path);
}

// ---- maps bigger than the memory (test-c4ix-mmapswap.sh) ----

static int msum(int h, char *p, long n) {
    int *w;
    long i;
    w = (int *)p;
    i = 0;
    while (i < n / (long)sizeof(int)) { h = h * 31 + w[i]; ++i; }
    return h;
}
// FILE's sum as read() has it
static int readsum(char *name) {
    int fd, h;
    long k;
    h = 0;
    if ((fd = open(name, O_RDONLY)) < 0) return 0;
    while ((k = read(fd, buf, sizeof(buf))) > 0) h = msum(h, buf, k);
    close(fd);
    return h;
}
// ... a byte at a time, for what comes through a pipe in any sizes
static int bsum(int h, char *p, long n) {
    long i;
    i = 0;
    while (i < n) { h = h * 31 + (p[i] & 255); ++i; }
    return h;
}
// FILE's bytes twice over, as read() has them
static int readbsum2(char *name) {
    int fd, h, k2;
    long k;
    h = 0;
    k2 = 0;
    while (k2 < 2) {
        if ((fd = open(name, O_RDONLY)) < 0) return 0;
        while ((k = read(fd, buf, sizeof(buf))) > 0) h = bsum(h, buf, k);
        close(fd);
        ++k2;
    }
    return h;
}
// N bytes of a private anonymous map, every page written: the pages others' go out for
static void squeeze(long n) {
    char *q;
    long i;
    q = mmap(0, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (q == MAP_FAILED) { printf("bigmap: squeeze: no map\n"); return; }
    i = 0;
    while (i < n) { q[i] = (char)(i >> 12); i = i + PG; }
    munmap(q, n);
}
static char fb[16384];
static int big(char *mode, char *name) {
    struct stat st;
    char *p;
    int fd, want, a, b, pid, st1, st2, k, ok, pa[2], pb[2], ffd;
    long n, i, j, at, bad, nbad, m;
    char c;
    if ((fd = open(name, O_RDWR)) < 0 || fstat(fd, &st) < 0) { printf("bigmap: no %s\n", name); return 1; }
    n = st.st_size;
    if (!strcmp(mode, "bigpriv") || !strcmp(mode, "bigshared")) {
        want = readsum(name);
        p = mmap(0, n, PROT_READ, !strcmp(mode, "bigpriv") ? MAP_PRIVATE : MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) { printf("bigmap: %s: %s\n", mode, ename(errno)); return 1; }
        a = msum(0, p, n); b = msum(0, p, n);
        printf("bigmap: a %s map of %ld MB: as read() has it, twice: %s\n", !strcmp(mode, "bigpriv") ? "private" : "shared", n >> 20, a == want && b == want ? "yes" : "NO");
        munmap(p, n);
    } else if (!strcmp(mode, "bigreaders")) {
        // two readers of one shared map, while the third fills memory
        want = readsum(name);
        fflush(stdout);
        k = 0; pid = 0;
        while (k < 2) {
            if ((pid = fork()) == 0) {
                p = mmap(0, n, PROT_READ, MAP_SHARED, fd, 0);
                if (p == MAP_FAILED) _exit(2);
                _exit(msum(0, p, n) == want && msum(0, p, n) == want ? 0 : 1);
            }
            if (pid < 0) { printf("bigmap: two readers: fork: %s\n", ename(errno)); return 1; }
            if (!k) st1 = pid;
            ++k;
        }
        squeeze(n / 2);
        waitpid(st1, &a, 0);
        waitpid(pid, &b, 0);
        printf("bigmap: two readers of a shared map of %ld MB while memory fills: %s, %s\n", n >> 20, how(a), how(b));
    } else if (!strcmp(mode, "bigwrite")) {
        p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) { printf("bigmap: %s: %s\n", mode, ename(errno)); return 1; }
        i = 0;
        while (i < n / (long)sizeof(int)) { ((int *)p)[i] = (int)(i * 7 + 1); ++i; }
        want = msum(0, p, n);
        ok = msync(p, n, MS_SYNC) == 0;
        munmap(p, n);
        printf("bigmap: a shared map of %ld MB written whole, msync: %s, read() has it: %s\n", n >> 20, ok ? "yes" : "NO", readsum(name) == want ? "yes" : "NO");
    } else if (!strcmp(mode, "bigviews")) {
        // a store through one process's view; its page put out while memory
        // fills; msync from another process's; the file has the store
        pipe(pa); pipe(pb);
        fflush(stdout);
        if ((pid = fork()) < 0) { printf("bigmap: stores through one view: fork: %s\n", ename(errno)); return 1; }
        if (pid == 0) {
            p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (p == MAP_FAILED) _exit(2);
            k = 0;
            while (k < 8) { p[(long)k * (n / 8) + 5] = (char)('P' + k); ++k; }
            write(pa[1], "1", 1);
            read(pb[0], &c, 1);
            _exit(0);
        }
        read(pa[0], &c, 1);
        squeeze(n + n / 2);
        fflush(stdout);
        if ((st2 = fork()) < 0) { printf("bigmap: msync from another view: fork: %s\n", ename(errno)); write(pb[1], "2", 1); return 1; }
        if (st2 == 0) {
            p = mmap(0, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (p == MAP_FAILED) _exit(2);
            _exit(msync(p, n, MS_SYNC) == 0 ? 0 : 1);
        }
        waitpid(st2, &b, 0);
        ok = 1;
        k = 0;
        while (k < 8) { if (pread(fd, &c, 1, (long)k * (n / 8) + 5) != 1 || c != (char)('P' + k)) ok = 0; ++k; }
        write(pb[1], "2", 1);
        waitpid(pid, &a, 0);
        printf("bigmap: stores through one view, out while memory fills, msync from another: %s, the file has them: %s\n", how(b), ok ? "yes" : "NO");
    } else if (!strcmp(mode, "bigrace")) {
        // the kernel's copies from a shared map (write() to a pipe), the
        // whole of it twice, while its pages go out or are dropped; what a
        // second process reads from the pipe as read() has the file. As fast
        // as it goes: the pipe stops the writer at 64 KB, as Linux's does
        // (docs/c4ix-files.md, "Pipes"). Until 2026-12-23 C4IX's did not,
        // and the writer, ahead of its reader, filled a 32 MB machine's
        // memory, so the reader said when it had each 64 KB
        want = readbsum2(name);
        p = mmap(0, n, PROT_READ, MAP_SHARED, fd, 0);
        if (p == MAP_FAILED) { printf("bigmap: %s: %s\n", mode, ename(errno)); return 1; }
        pipe(pa); pipe(pb);
        fflush(stdout);
        if ((pid = fork()) < 0) { printf("bigmap: write() from a shared map: fork: %s\n", ename(errno)); return 1; }
        if (pid == 0) {
            // (and the first byte that is not the file's, where one is not)
            close(pa[1]);
            ffd = open(name, O_RDONLY);
            a = 0;
            i = 0;
            at = 0; bad = -1; nbad = 0;
            while ((k = read(pa[0], buf, sizeof(buf))) > 0) {
                a = bsum(a, buf, k);
                if (pread(ffd, fb, k, at % n) == k) {
                    m = 0;
                    while (m < k) { if (buf[m] != fb[m]) { if (bad < 0) bad = at + m; ++nbad; } ++m; }
                }
                at = at + k;
            }
            if (bad >= 0) printf("bigmap: (the pipe's bytes not the file's from %ld KB of pass %ld, %ld of them)\n", (bad % n) >> 10, bad / n, nbad);
            write(pb[1], (char *)&a, sizeof(int));
            _exit(0);
        }
        close(pa[0]);
        ok = 1;
        k = 0;
        while (ok && k < 2) {
            i = 0;
            while (ok && i < n) {
                // (n is a multiple of 64 KB: every chunk a whole one)
                j = 0;
                while (ok && j < 65536) {
                    b = write(pa[1], p + i + j, (int)(65536 - j));
                    if (b <= 0) { ok = 0; printf("bigmap: write() at %ld KB of pass %d: %d, %s\n", (i + j) >> 10, k, b, ename(errno)); }
                    else j = j + b;
                }
                i = i + 65536;
            }
            ++k;
        }
        close(pa[1]);
        a = 0;
        if (read(pb[0], (char *)&a, sizeof(int)) != sizeof(int)) ok = 0;
        waitpid(pid, &st1, 0);
        printf("bigmap: write() from a shared map of %ld MB to a pipe, twice: as read() has it: %s\n", n >> 20, ok && a == want ? "yes" : "NO");
        munmap(p, n);
    } else { printf("bigmap: no mode %s\n", mode); return 2; }
    close(fd);
    return 0;
}

// where a map that ends at E (its last byte E - 1) is: below 2 GB, past it,
// or past 4 GB
static char *sp_where(long e) {
    e = e - 1;
    if ((e >> 16) >> 16) return "past 4";
    return (unsigned long)e >= 0x80000000UL ? "past 2" : "below 2";
}

// N maps of MB each, one after another until one is refused: each's place,
// and the highest end of them
static int space(int mb, int n) {
    char *p;
    long n1, hi, e;
    int i, kept;
    hi = 0;
    n1 = (long)mb << 20;
    i = 0;
    while (i < n) {
        p = mmap(0, n1, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED) { printf("space: map %d of %d MB: %s\n", i, mb, ename(errno)); break; }
        p[0] = (char)(i + 1);
        p[n1 - 1] = (char)(i + 2);
        kept = p[0] == (char)(i + 1) && p[n1 - 1] == (char)(i + 2);
        e = (long)p + n1;
        if (e > hi) hi = e;
        printf("space: map %d of %d MB, its ends kept: %s, %s GB (0x%lx)\n", i, mb, kept ? "yes" : "NO", sp_where(e), (unsigned long)p);
        ++i;
    }
    printf("space: %d maps of %d MB; the highest ends %s GB\n", i, mb, sp_where(hi));
    return 0;
}

// /proc/meminfo's line NAME's value, or -1
static long mi_kb(char *name) {
    char b[1024], *p;
    int fd, n, k;
    if ((fd = open("/proc/meminfo", O_RDONLY)) < 0) return -1;
    n = read(fd, b, sizeof(b) - 1);
    close(fd);
    if (n <= 0) return -1;
    b[n] = 0;
    k = strlen(name);
    p = b;
    while (*p) {
        if (!strncmp(p, name, k) && p[k] == ' ') return atol(p + k + 1);
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return -1;
}

// The room in this process's space (/proc/meminfo's space and spacerun):
// what a map of MB takes from it, and gives back (test-c4ix-space.sh)
static int room(int mb) {
    char *p;
    long a, ar, b, br, c, cr, n1;
    n1 = (long)mb << 20;
    a = mi_kb("space"); ar = mi_kb("spacerun");
    printf("room: space %ld KB, its longest run %ld KB\n", a, ar);
    if (a < 0 || ar < 0) { printf("room: no space line\n"); return 1; }
    p = mmap(0, n1, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { printf("room: map of %d MB: %s\n", mb, ename(errno)); return 1; }
    p[0] = 1;
    b = mi_kb("space"); br = mi_kb("spacerun");
    munmap(p, n1);
    c = mi_kb("space"); cr = mi_kb("spacerun");
    printf("room: with a map of %d MB, space %ld KB, run %ld KB; after it, %ld KB, run %ld KB\n", mb, b, br, c, cr);
    // (give or take a MB: the program's own heap may grow between)
    printf("room: the run within the space: %s\n", ar > 0 && ar <= a && br <= b && cr <= c ? "yes" : "NO");
    printf("room: the map takes its size: %s\n", a - b >= (long)mb * 1024 && a - b <= (long)mb * 1024 + 1024 ? "yes" : "NO");
    printf("room: and gives it back: %s\n", c <= a + 1024 && c >= a - 1024 ? "yes" : "NO");
    return 0;
}

static char selfbuf[512];
int main(int argc, char **argv) {
    char *dir;
    int pid, st;
    if (argc == 3 && !strcmp(argv[1], "peer")) return peer(argv[2]);
    if (argc == 3 && !strncmp(argv[1], "big", 3)) return big(argv[1], argv[2]);
    if (argc == 4 && !strcmp(argv[1], "space")) return space(atoi(argv[2]), atoi(argv[3]));
    if (argc == 3 && !strcmp(argv[1], "room")) return room(atoi(argv[2]));
    if (argc != 2 && !(argc == 3 && (!strcmp(argv[2], "nofork") || !strcmp(argv[2], "noshare")))) { printf("usage: mmaptest DIR [nofork | noshare]\n"); return 2; }
    if (argc == 3 && !strcmp(argv[2], "noshare")) shares = 0;
    dir = argv[1];
    tdir = dir;
    // self: the program, for exec
    if (strchr(argv[0], '/')) sprintf(selfbuf, "%s", argv[0]); else sprintf(selfbuf, "/bin/%s", argv[0]);
    self = selfbuf;
    mkdir(dir, 0755);
    fflush(stdout);
    if ((pid = fork()) == 0) _exit(0);
    forks = pid > 0 && (argc == 2 || !shares);
    if (pid > 0) waitpid(pid, &st, 0);
    printf("mmaptest: start\n");
    anon();
    unmap();
    if (forks) prot();
    private(dir);
    shared(dir);
    preads(dir);
    if (forks) forked(dir);
    if (forks && shares) procs(dir);
    zero();
    fixed(dir);
    fixshared(dir);
    grow(dir);
    advise();
    errors(dir);
    maps(dir);
    printf("mmaptest: done\n");
    return 0;
}
