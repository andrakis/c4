// fdtest -- what a descriptor was opened for is what it does (docs/
// c4ix-users.md, "Descriptors"): reads need one open to read, writes one
// open to write, EBADF without, on every kind of file; and opening one
// again (/dev/fd/N, /dev/stdin, /dev/stdout, /proc/self/fd/N) gives what
// the file's mode gives the caller, or, where there is no file, no more
// than the descriptor had. Root makes the files in DIR; then alice (1000,
// this program again by vfork and execv, as permtest's users are) tries;
// then a setuid root copy she runs; then root, who looks whether anything
// changed. Every line says what it checks; compared with fdtest.txt (src/
// c4pc/tests/test-c4ix-fd.sh: in the RAM and on a disk, 32 and 64 bits).
//
//   fdtest DIR         the test, as root
//   fdtest user DIR    alice's turn; fds 10 and 11 are root's, on DIR/private
//   fdtest suid DIR    the setuid copy's; fd 12 is alice's, on DIR/pub
//   fdtest steps DIR   alice, on DIR/big (0644) and DIR/bigdrop (0622), files
//                      a disk has had since before it was mounted, which are
//                      read and written from it a step at a time
//   fdtest console     fds 0, 1 and 2 of a program at the console

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/uio.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <grp.h>

int __c4ix_sys(int num, int a, int b, int c);
enum { K_DISCARD = 231, BIG = 200000 };

char *self = "/bin/fdtest";
char *dir;
char *me;
char pb[256];
char big[BIG];
static int alice_g[1] = { 1000 };

static char *ename(int e) {
    static char other[24];
    if (e == EBADF) return "EBADF";
    if (e == EACCES) return "EACCES";
    if (e == EPERM) return "EPERM";
    if (e == ENOENT) return "ENOENT";
    if (e == EINVAL) return "EINVAL";
    if (e == EAGAIN) return "EAGAIN";
    if (e == ENXIO) return "ENXIO";
    sprintf(other, "errno %d", e);
    return other;
}
static char *at(char *name) { sprintf(pb, "%s/%s", dir, name); return pb; }
// what a call gave: its number, or its errno
static void got(char *what, int r) {
    if (r < 0) printf("%s: %s: %s\n", me, what, ename(errno));
    else printf("%s: %s: %d\n", me, what, r);
    fflush(stdout);
}
// ... or only that it worked
static void said(char *what, int r) {
    if (r < 0) got(what, r);
    else printf("%s: %s: ok\n", me, what);
    fflush(stdout);
}
static int opened(char *name, int flags) {
    int fd;
    if ((fd = open(at(name), flags)) < 0) printf("%s: cannot open %s: %s\n", me, name, ename(errno));
    return fd;
}
// fd N opened again by PREFIX/N with FLAGS: -1, or closed again
static int again(char *prefix, int n, int flags) {
    char p[64];
    int fd;
    sprintf(p, "%s%d", prefix, n);
    if ((fd = open(p, flags)) < 0) return -1;
    close(fd);
    return 0;
}
static void thrice(char *what, char *prefix, int n) {
    char w[128];
    sprintf(w, "%s, again to read", what); said(w, again(prefix, n, O_RDONLY));
    sprintf(w, "%s, again to write", what); said(w, again(prefix, n, O_WRONLY));
    sprintf(w, "%s, again for both", what); said(w, again(prefix, n, O_RDWR));
}

// every way to write to FD, which is open only to read
static void no_writes(char *what, int fd) {
    struct iovec v[2];
    char w[128];
    v[0].iov_base = "ab"; v[0].iov_len = 2;
    v[1].iov_base = "cd"; v[1].iov_len = 2;
    sprintf(w, "%s: write", what); got(w, write(fd, "XXXX", 4));
    sprintf(w, "%s: write of none", what); got(w, write(fd, "", 0));
    sprintf(w, "%s: write of %d", what, BIG); got(w, write(fd, big, BIG));
    sprintf(w, "%s: writev", what); got(w, writev(fd, v, 2));
}
// ... to read from FD, open only to write
static void no_reads(char *what, int fd) {
    struct iovec v[1];
    char w[128], b[8];
    v[0].iov_base = b; v[0].iov_len = 4;
    sprintf(w, "%s: read", what); got(w, read(fd, b, 4));
    sprintf(w, "%s: read of none", what); got(w, read(fd, b, 0));
    sprintf(w, "%s: read of %d", what, BIG); got(w, read(fd, big, BIG));
    sprintf(w, "%s: readv", what); got(w, readv(fd, v, 1));
}

// PATH run as ARGV says, as UID (-1: as this task is): its exit code
static int run(char *path, char **argv, int uid) {
    int pid, st;
    fflush(stdout);
    pid = vfork();
    if (pid == 0) {
        if (uid >= 0) { setgroups(1, alice_g); setresgid(uid, uid, uid); setresuid(uid, uid, uid); }
        execv(path, argv);
        _exit(99);
    }
    if (pid < 0 || waitpid(pid, &st, 0) < 0) return -1;
    return WEXITSTATUS(st);
}

// ---- alice ----

static void files() {
    int fd, g, r;
    // root's, anyone's to read
    fd = opened("pub", O_RDONLY);
    no_writes("root's 0644, open to read", fd);
    said("... ftruncate", ftruncate(fd, 0) < 0 ? 0 : (errno = 0, -1));
    g = dup(fd);
    got("... a dup: write", write(g, "XXXX", 4));
    close(g);
    r = fcntl(fd, F_SETFL, O_RDWR);
    got("... after F_SETFL O_RDWR: write", write(fd, "XXXX", 4));
    fcntl(fd, F_SETFL, O_NONBLOCK);
    got("... with O_NONBLOCK: write", write(fd, "XXXX", 4));
    got("... O_RDONLY is what F_GETFL says", fcntl(fd, F_GETFL) & O_ACCMODE);
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    thrice("... /proc/self/fd/N", "/proc/self/fd/", fd);
    close(fd);
    // a big one, which a disk gives a step at a time
    fd = opened("big", O_RDONLY);
    got("root's big 0644, open to read: write", write(fd, big, BIG));
    got("... read", read(fd, big, BIG));
    got("... and then write", write(fd, big, BIG));
    close(fd);
    // a copy of /etc/passwd
    fd = opened("passwd", O_RDONLY);
    lseek(fd, 0, SEEK_END);
    got("a copy of /etc/passwd, open to read: a line added", write(fd, "eve:x:0:0::/:/bin/sh\n", 21));
    sprintf(pb, "/dev/fd/%d", fd);
    said("... opened again to append", open(pb, O_WRONLY | O_APPEND));
    close(fd);
    // root's, anyone's to write and not to read
    fd = opened("drop", O_WRONLY);
    no_reads("root's 0622, open to write", fd);
    got("... write", write(fd, "data\n", 5));
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    close(fd);
    // opened by root, and handed over
    got("root's 0600, handed over to read: read", read(10, big, 4));
    got("... write", write(10, "XXXX", 4));
    thrice("... /dev/fd/10", "/dev/fd/", 10);
    got("root's 0600, handed over to write: read", read(11, big, 4));
    got("... write", write(11, "data", 4));
    thrice("... /dev/fd/11", "/dev/fd/", 11);
    // her own
    fd = open(at("mine"), O_RDWR | O_CREAT | O_TRUNC, 0644);
    got("her own, open for both: write", write(fd, "data\n", 5));
    lseek(fd, 0, SEEK_SET);
    got("... read", read(fd, big, 16));
    close(fd);
    fd = opened("mine", O_RDONLY);
    got("her own, open to read: write", write(fd, "XXXX", 4));
    thrice("... /dev/fd/N, hers to write", "/dev/fd/", fd);
    close(fd);
    fd = opened("mine", O_RDWR);
    chmod(at("mine"), 0444);
    got("... 0444 since it was opened: write", write(fd, "data\n", 5));
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    close(fd);
    fd = opened("", O_RDONLY);
    got("a directory: write", write(fd, "XXXX", 4));
    close(fd);
}

// fds 0 and 1 moved to FROM a while, for the names that are theirs.
// /dev/tty is no longer fd 0 opened again (plan-nonroot's /dev/tty): it is
// the controlling terminal, or the console for a task on it -- alice's fds
// 1 and 2 are, here -- so it opens whatever fd 0 is
static void std() {
    int in, out, fd, r0, r1, r2, e0, e1, e2;
    in = dup(0); out = dup(1);
    fd = opened("drop", O_WRONLY);
    dup2(fd, 0); close(fd);
    r0 = open("/dev/stdin", O_RDONLY); e0 = errno;
    r1 = open("/dev/tty", O_RDONLY); e1 = errno;
    dup2(in, 0); close(in);
    errno = e0; said("/dev/stdin, on a file she may only write", r0);
    errno = e1; said("/dev/tty, there (the console's, not fd 0's file)", r1);
    if (r0 >= 0) close(r0);
    if (r1 >= 0) close(r1);
    fflush(stdout);
    fd = opened("pub", O_RDONLY);
    dup2(fd, 1); close(fd);
    r0 = open("/dev/stdout", O_WRONLY); e0 = errno;
    r1 = open("/dev/stdout", O_RDONLY); e1 = errno;
    r2 = write(1, "XXXX", 4); e2 = errno;
    dup2(out, 1); close(out);
    errno = e0; said("/dev/stdout to write, on a file she may only read", r0);
    errno = e1; said("... to read", r1);
    errno = e2; got("... write to fd 1", r2);
    if (r0 >= 0) close(r0);
    if (r1 >= 0) close(r1);
}

static void nofiles() {
    struct sockaddr_in sa;
    struct termios t;
    char b[16], p[64], *name;
    int fd, g, m, s, v[2];
    // a pipe
    pipe(v);
    got("a pipe's end to write: write", write(v[1], "pipe", 4));
    no_reads("a pipe's end to write", v[1]);
    no_writes("a pipe's end to read", v[0]);
    thrice("... /dev/fd/N", "/dev/fd/", v[0]);
    thrice("a pipe's end to write, /dev/fd/N", "/dev/fd/", v[1]);
    got("... what was written is still there: read", read(v[0], b, 16));
    close(v[0]); close(v[1]);
    // a FIFO
    fd = open(at("fifo"), O_RDONLY | O_NONBLOCK);
    g = open(at("fifo"), O_WRONLY | O_NONBLOCK);
    got("a FIFO, open to write: write", write(g, "fifo", 4));
    got("... read", read(g, b, 4));
    got("... what it holds thrown away", __c4ix_sys(K_DISCARD, g, 0, 0) >= 0);
    thrice("... /dev/fd/N", "/dev/fd/", g);
    got("a FIFO, open to read: write", write(fd, "XXXX", 4));
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    got("... read", read(fd, b, 16));
    close(fd); close(g);
    // a terminal
    if (openpty(&m, &s, 0, 0, 0) < 0) { said("openpty", -1); return; }
    tcgetattr(s, &t); t.c_lflag = t.c_lflag & ~ECHO; tcsetattr(s, TCSANOW, &t);
    name = ttyname(s);
    fd = open(name, O_RDONLY | O_NOCTTY);
    g = open(name, O_WRONLY | O_NOCTTY);
    write(m, "line\n", 5);
    got("a terminal, open to read: write", write(fd, "XXXX", 4));
    got("... to write: read", read(g, b, 16));
    got("... to read: read", read(fd, b, 16));
    got("... to write: write", write(g, "out", 3));
    got("... its master: read", read(m, b, 16));
    thrice("... open to read, /dev/fd/N", "/dev/fd/", fd);
    thrice("... open to write, /dev/fd/N", "/dev/fd/", g);
    thrice("... open for both, /dev/fd/N", "/dev/fd/", s);
    close(fd); close(g); close(s); close(m);
    // a socket
    s = socket(AF_INET, SOCK_DGRAM, 0);
    memset((char *)&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET; sa.sin_port = htons(40000); sa.sin_addr.s_addr = htonl(0x7F000001);
    sprintf(p, "/dev/fd/%d", s);
    fd = open(p, O_RDONLY);
    got("a socket opened again to read: sendto", sendto(fd, "XXXX", 4, 0, (struct sockaddr *)&sa, sizeof(sa)));
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    close(fd); close(s);
    // the devices
    fd = open("/dev/null", O_RDONLY);
    got("/dev/null, open to read: write", write(fd, "XXXX", 4));
    close(fd);
    fd = open("/dev/zero", O_WRONLY);
    got("/dev/zero, open to write: read", read(fd, b, 4));
    close(fd);
    fd = open("/dev/urandom", O_WRONLY);
    got("/dev/urandom, open to write: read", read(fd, b, 4));
    close(fd);
    fd = open("/proc/uptime", O_RDONLY);
    got("/proc/uptime: write", write(fd, "XXXX", 4));
    said("... /dev/fd/N, again to write", again("/dev/fd/", fd, O_WRONLY));
    close(fd);
}

static void user() {
    char *a[4];
    int fd;
    me = "alice";
    files();
    std();
    nofiles();
    fd = opened("pub", O_RDONLY);
    dup2(fd, 12); close(fd);
    sprintf(pb, "%s/suid", dir);
    a[0] = strdup(pb); a[1] = "suid"; a[2] = dir; a[3] = 0;
    got("a setuid program run", run(a[0], a, -1));
    close(12);
}

static void steps() {
    int fd;
    me = "steps";
    fd = opened("big", O_RDONLY);
    got("a disk's big file, open to read: write", write(fd, big, BIG));
    got("... read", read(fd, big, BIG));
    got("... what it read", big[0] == 'A' && big[BIG - 1] == 'A');
    got("... write", write(fd, big, BIG));
    close(fd);
    fd = opened("bigdrop", O_WRONLY);
    got("open to write: read", read(fd, big, BIG));
    got("... write", write(fd, big, BIG));
    got("... read", read(fd, big, BIG));
    close(fd);
}

// ---- the setuid program, root's, alice's descriptors ----
static void suid() {
    me = "suid";
    got("effective uid", geteuid());
    got("alice's fd, open to read: write", write(12, "XXXX", 4));
    thrice("... /dev/fd/12, root's to write", "/dev/fd/", 12);
    got("root's 0600, handed to alice to read: write", write(10, "XXXX", 4));
}

// ---- root ----

static void mk(char *name, int mode) {
    int fd;
    if ((fd = open(at(name), O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) { printf("root: cannot make %s\n", name); return; }
    write(fd, "data\n", 5);
    close(fd);
    chmod(at(name), mode);
}
static void copy(char *from, char *name, int mode) {
    char buf[4096];
    int in, out, n;
    if ((in = open(from, O_RDONLY)) < 0 || (out = open(at(name), O_WRONLY | O_CREAT | O_TRUNC, 0600)) < 0) { printf("root: cannot copy %s\n", from); return; }
    while ((n = read(in, buf, 4096)) > 0) write(out, buf, n);
    close(in); close(out);
    chmod(at(name), mode);
}
// is NAME what it was: "data\n" at its start and N bytes long, or /etc/passwd
static void same(char *name, int n) {
    struct stat st;
    char b[6];
    int fd;
    memset(b, 0, 6);
    if (stat(at(name), &st) < 0 || (fd = open(at(name), O_RDONLY)) < 0) { printf("root: %s: gone\n", name); return; }
    read(fd, b, 5);
    close(fd);
    printf("root: %s: %s\n", name, st.st_size == n && !strcmp(b, "data\n") ? "as it was" : "CHANGED");
}
static void same_as(char *name, char *as) {
    char x[512], y[512];
    int f, g, n, k, d;
    f = open(at(name), O_RDONLY); g = open(as, O_RDONLY);
    d = 0;
    do {
        n = read(f, x, 512); k = read(g, y, 512);
        if (n != k || (n > 0 && memcmp(x, y, n))) { d = 1; break; }
    } while (n > 0);
    close(f); close(g);
    printf("root: %s: %s\n", name, d ? "CHANGED" : "as it was");
}

int main(int argc, char **argv) {
    char *a[4];
    int fd, g, i;
    if (argc >= 3 && !strcmp(argv[1], "user")) { dir = argv[2]; user(); return 0; }
    if (argc >= 3 && !strcmp(argv[1], "suid")) { dir = argv[2]; suid(); return 0; }
    if (argc >= 3 && !strcmp(argv[1], "steps")) {
        dir = argv[2];
        if (getuid()) { steps(); return 0; }
        a[0] = self; a[1] = "steps"; a[2] = dir; a[3] = 0;
        return run(self, a, 1000);
    }
    if (argc == 2 && !strcmp(argv[1], "console")) {
        me = "console";
        i = 0;
        while (i < 3) { got("F_GETFL's access", fcntl(i, F_GETFL) & O_ACCMODE); ++i; }
        got("a write to fd 0", write(0, "fd0\n", 4));
        said("/dev/stdout again to write", again("/dev/fd/", 1, O_WRONLY));
        return 0;
    }
    if (argc != 2) { fprintf(stderr, "usage: fdtest DIR\n"); return 2; }
    dir = argv[1];
    me = "root";
    setvbuf(stdout, 0, _IOLBF, 1024);
    printf("fdtest: start\n");
    mkdir(dir, 0777); chmod(dir, 0777);
    mk("pub", 0644);
    mk("drop", 0622);
    mk("private", 0600);
    mk("big", 0600);
    fd = open(at("big"), O_WRONLY | O_APPEND);
    i = 0;
    while (i < 3) { write(fd, big, BIG); ++i; }
    close(fd);
    chmod(at("big"), 0644);
    copy("/etc/passwd", "passwd", 0644);
    copy(self, "suid", 0755); chmod(at("suid"), 04755);
    mkfifo(at("fifo"), 0666); chmod(at("fifo"), 0666);
    fd = opened("private", O_RDONLY); g = opened("private", O_WRONLY);
    dup2(fd, 10); dup2(g, 11); close(fd); close(g);
    a[0] = self; a[1] = "user"; a[2] = dir; a[3] = 0;
    got("alice's turn", run(self, a, 1000));
    close(10); close(11);
    // root is not let off it, but may open what it likes again
    fd = opened("pub", O_RDONLY);
    no_writes("0644, open to read", fd);
    thrice("... /dev/fd/N", "/dev/fd/", fd);
    close(fd);
    fd = opened("pub", O_WRONLY);
    no_reads("0644, open to write", fd);
    close(fd);
    same("pub", 5);
    same("private", 5);
    same("big", 5 + 3 * BIG);
    same_as("passwd", "/etc/passwd");
    printf("fdtest: done\n");
    return 0;
}
