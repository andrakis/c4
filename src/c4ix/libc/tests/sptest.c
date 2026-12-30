// sptest -- socketpair (plan-socketpair; vfs.c, "a socketpair"): two ends
// of AF_UNIX SOCK_STREAM, each the other's peer. Its output is compared
// with sptest.txt (src/c4pc/tests/test-c4ix-socketpair.sh), which is what it
// prints under Linux (gcc -o sptest sptest.c; ./sptest): every line says
// what it checks.
//
//   sptest          the test
//   sptest nofork   ... the cases that need a child left out (C4IX without
//                   the MMU has no fork): every line starting "fork:" or
//                   "exec:"
//   sptest child FD (what the exec cases run): a line written to FD, and
//                   what the write said printed
//
// SIGPIPE is ignored, so that Linux's write says EPIPE, as C4IX's does.
// Linux's pair holds more than C4IX's 64 KB a way, and how much depends on
// its memory accounting, so a full end is reported as "32 KB or more".
// Before each fork stdout is flushed: the child has a copy of its buffer.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <poll.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

static char buf[4096];
char self[256];
int forks = 1;

static char *ename(int e) {
    static char other[32];
    if (e == 0) return "no error";
    if (e == EAGAIN) return "EAGAIN";
    if (e == EPIPE) return "EPIPE";
    if (e == EBADF) return "EBADF";
    if (e == ENOTSOCK) return "ENOTSOCK";
    if (e == EOPNOTSUPP) return "EOPNOTSUPP";
    if (e == EAFNOSUPPORT) return "EAFNOSUPPORT";
    if (e == EPROTONOSUPPORT) return "EPROTONOSUPPORT";
    if (e == EINVAL) return "EINVAL";
    sprintf(other, "errno %d", e);
    return other;
}

// what poll says of FD now: its POLLIN, POLLOUT and POLLHUP
static char *pollsay(int fd) {
    static char s[64];
    struct pollfd p;
    p.fd = fd;
    p.events = POLLIN | POLLOUT;
    p.revents = 0;
    if (poll(&p, 1, 0) < 0) return "poll failed";
    s[0] = 0;
    strcat(s, (p.revents & POLLIN) ? "in" : "no in");
    strcat(s, (p.revents & POLLOUT) ? ", out" : ", no out");
    if (p.revents & POLLHUP) strcat(s, ", hup");
    return s;
}

static int held(int fd) {
    int n;
    n = 0 - 1;
    if (ioctl(fd, FIONREAD, &n) < 0) return 0 - 1;
    return n;
}

// a write's answer: its count, or -1 and the errno
static void said(char *what, int r) {
    if (r < 0) printf("%s: -1 %s\n", what, ename(errno));
    else printf("%s: %d\n", what, r);
}

static void make() {
    int sv[2], r, t;
    struct stat st;
    struct sockaddr sa;
    socklen_t len;
    r = socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    printf("make: socketpair says %d, two fds: %s\n", r, r == 0 && sv[0] >= 0 && sv[1] >= 0 && sv[0] != sv[1] ? "yes" : "no");
    printf("make: fstat says a socket: %s\n", fstat(sv[0], &st) == 0 && S_ISSOCK(st.st_mode) ? "yes" : "no");
    len = sizeof(int);
    t = 0;
    r = getsockopt(sv[0], SOL_SOCKET, SO_TYPE, &t, &len);
    printf("make: SO_TYPE %s\n", r == 0 && t == SOCK_STREAM ? "SOCK_STREAM" : "something else");
    len = sizeof(sa);
    memset(&sa, 0, sizeof(sa));
    r = getsockname(sv[1], &sa, &len);
    printf("make: getsockname: %d, AF_UNIX %s, length %d\n", r, sa.sa_family == AF_UNIX ? "yes" : "no", (int)len);
    len = sizeof(sa);
    r = getpeername(sv[0], &sa, &len);
    printf("make: getpeername: %d, AF_UNIX %s\n", r, sa.sa_family == AF_UNIX ? "yes" : "no");
    close(sv[0]);
    close(sv[1]);
}

static void ways() {
    int sv[2], r;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    printf("ways: an empty end: %s\n", pollsay(sv[1]));
    r = write(sv[0], "ping\n", 5);
    printf("ways: write of 5 to the first end: %d; the second: %s, FIONREAD %d\n", r, pollsay(sv[1]), held(sv[1]));
    memset(buf, 0, 64);
    r = read(sv[1], buf, 64);
    printf("ways: read from the second: %d \"%.4s\"\n", r, buf);
    r = send(sv[1], "pong", 4, MSG_NOSIGNAL);
    memset(buf, 0, 64);
    printf("ways: send of 4 back: %d; recv: %d", r, (int)recv(sv[0], buf, 64, 0));
    printf(" \"%s\"\n", buf);
    memset(buf, 'y', 100);
    write(sv[0], buf, 100);
    printf("ways: 100 written, FIONREAD %d, the writer's own %d\n", held(sv[1]), held(sv[0]));
    close(sv[0]);
    close(sv[1]);
}

static void nonblock() {
    int sv[2], r, total, e;
    socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK, 0, sv);
    r = read(sv[0], buf, 16);
    printf("nonblock: a read of an empty end: %d %s\n", r, r < 0 ? ename(errno) : "");
    memset(buf, 'x', 1024);
    total = 0;
    e = 0;
    while (total < 8 * 1048576) {
        r = write(sv[0], buf, 1024);
        if (r < 0) { e = errno; break; }
        total = total + r;
    }
    printf("nonblock: writes of 1024 until refused: 32 KB or more %s, then %s\n", total >= 32768 ? "yes" : "no", ename(e));
    printf("nonblock: what is held as FIONREAD says: %s\n", held(sv[1]) == total ? "all of it" : "not that");
    r = read(sv[1], buf, 1024);
    printf("nonblock: a read from the full way: %d\n", r);
    close(sv[0]);
    close(sv[1]);
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    r = recv(sv[0], buf, 16, MSG_DONTWAIT);
    printf("nonblock: recv MSG_DONTWAIT of a blocking end: %d %s\n", r, r < 0 ? ename(errno) : "");
    printf("nonblock: still blocking after: %s\n", (fcntl(sv[0], F_GETFL) & O_NONBLOCK) ? "no" : "yes");
    close(sv[0]);
    close(sv[1]);
}

static void shut() {
    int sv[2], r;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    write(sv[0], "last", 4);
    r = shutdown(sv[0], SHUT_WR);
    printf("shut: shutdown SHUT_WR: %d\n", r);
    memset(buf, 0, 64);
    r = read(sv[1], buf, 64);
    printf("shut: the peer reads %d \"%s\", then %d\n", r, buf, (int)read(sv[1], buf, 64));
    printf("shut: the peer's poll: %s\n", pollsay(sv[1]));
    said("shut: a write to the shut end", write(sv[0], "x", 1));
    write(sv[1], "back", 4);
    memset(buf, 0, 64);
    r = read(sv[0], buf, 64);
    printf("shut: the shut end still reads: %d \"%s\"\n", r, buf);
    close(sv[0]);
    close(sv[1]);
}

static void gone() {
    int sv[2], r;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    write(sv[1], "bye", 3);
    close(sv[1]);
    memset(buf, 0, 64);
    r = read(sv[0], buf, 64);
    printf("gone: the peer closed: read %d \"%s\", then %d\n", r, buf, (int)read(sv[0], buf, 64));
    said("gone: a write", write(sv[0], "x", 1));
    said("gone: a send with MSG_NOSIGNAL", send(sv[0], "x", 1, MSG_NOSIGNAL));
    close(sv[0]);
}

static void errs() {
    int sv[2], p[2];
    said("errs: AF_INET", socketpair(AF_INET, SOCK_STREAM, 0, sv));
    said("errs: domain 12345", socketpair(12345, SOCK_STREAM, 0, sv));
    said("errs: protocol 5", socketpair(AF_UNIX, SOCK_STREAM, 5, sv));
    pipe(p);
    said("errs: send on a pipe", send(p[1], "x", 1, 0));
    said("errs: shutdown of a pipe", shutdown(p[0], SHUT_WR));
    close(p[0]);
    close(p[1]);
}

// ---- with a child ----

static void echo() {
    int sv[2], r, i;
    pid_t pid;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        close(sv[0]);
        r = read(sv[1], buf, 64);
        for (i = 0; i < r; i++) if (buf[i] >= 'a' && buf[i] <= 'z') buf[i] = buf[i] - 32;
        write(sv[1], buf, r);
        _exit(0);
    }
    close(sv[1]);
    write(sv[0], "hello child", 11);
    memset(buf, 0, 64);
    r = read(sv[0], buf, 64);
    waitpid(pid, 0, 0);
    printf("fork: the child echoes, upper-cased: %d \"%s\"\n", r, buf);
    r = read(sv[0], buf, 64);
    printf("fork: then the child has gone: read %d\n", r);
    close(sv[0]);
}

static void wake() {
    int sv[2], r;
    pid_t pid;
    socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        usleep(300000);
        write(sv[1], "late", 4);
        _exit(0);
    }
    memset(buf, 0, 64);
    r = read(sv[0], buf, 64);
    printf("fork: a read that waited, woken by the child's write: %d \"%s\"\n", r, buf);
    waitpid(pid, 0, 0);
    close(sv[0]);
    close(sv[1]);
}

static void execs(int flags, char *what) {
    int sv[2], r;
    char fdn[16];
    pid_t pid;
    socketpair(AF_UNIX, SOCK_STREAM | flags, 0, sv);
    sprintf(fdn, "%d", sv[1]);
    fflush(stdout);
    if ((pid = fork()) == 0) {
        close(sv[0]);
        execl(self, "sptest", "child", fdn, (char *)0);
        _exit(9);
    }
    close(sv[1]);
    memset(buf, 0, 64);
    r = read(sv[0], buf, 64);
    waitpid(pid, 0, 0);
    printf("exec: %s: the parent read %d \"%s\"\n", what, r, buf);
    close(sv[0]);
}

static int child(char *fdn) {
    int r;
    r = write(atoi(fdn), "from exec", 9);
    if (r < 0) printf("exec: the child's write: -1 %s\n", ename(errno));
    else printf("exec: the child's write: %d\n", r);
    return 0;
}

int main(int argc, char **argv) {
    // the EPIPE answers here are a write's with SIGPIPE ignored (since
    // c4pc-sigdfl its default ends the task, as Linux's; pipetest's sigdfl)
    signal(SIGPIPE, SIG_IGN);
    // the program's own file, to exec: /proc/self/exe, on Linux and on
    // C4IX, whose shell finds c4ix-sptest.c4r for "sptest"
    memset(self, 0, sizeof(self));
    if (readlink("/proc/self/exe", self, sizeof(self) - 1) < 0) strcpy(self, argv[0]);
    signal(SIGPIPE, SIG_IGN);
    if (argc > 2 && !strcmp(argv[1], "child")) return child(argv[2]);
    if (argc > 1 && !strcmp(argv[1], "nofork")) forks = 0;
    printf("sptest: start\n");
    make();
    ways();
    nonblock();
    shut();
    gone();
    errs();
    if (forks) {
        echo();
        wake();
        execs(0, "the pair kept");
        execs(SOCK_CLOEXEC, "SOCK_CLOEXEC");
    }
    printf("sptest: done\n");
    return 0;
}
