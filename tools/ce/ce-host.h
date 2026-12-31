// ce-host.h -- POSIX under the names C4IX gives the code engine's units
// (src/c4ix/ce: cedb.c, ce_ces1.c, c4rx.c, cepg.c; pgwire.c takes pgw-host.h),
// so that cedb builds and runs on this host: -D CE_HOST -D PGW_HOST, as
// tools/ce/cedb-host.sh builds it. A host cedb serves a CES1 store, or
// PostgreSQL's (-b pg), on 127.0.0.1 as the machine's serves, and is asked
// by the same tools (ce-dbtest.mjs): a way to work on cedb in seconds. It is
// no C4IX: there are no tasks to start or a boot script, so "cedb on", "off"
// and "-d" do nothing useful here; -f and -1 are what it is for.
#ifndef CE_HOST_H
#define CE_HOST_H
#define _GNU_SOURCE
#include "pgw-host.h"
#include <stdarg.h>
#include <poll.h>
#include <time.h>
#include <sys/stat.h>

// the units' int: a word with -D CE_ILP64, as in 64-bit C4IX (int made long
// at this file's end), else the host's; what they pass by pointer is of it
#ifdef CE_ILP64
typedef long hint;
#else
typedef int hint;
#endif

enum { STDIN = 0, STDOUT = 1, STDERR = 2 };
enum { O_RD = 0, O_WR = 1, O_CREATE = 256, O_TRUNCATE = 512 };
enum { TASKINFO_WORDS = 24, TS_ZOMBIE = 3 };
enum { SPAWN_NOENT = -1, SPAWN_NOMEM = -2, SPAWN_BAD = -3, SPAWN_ACCES = -4 };
enum { POLL_IN = 1, POLL_OUT = 4, POLL_ERR = 8, POLL_HUP = 16, POLL_NVAL = 32 };

// fcntl.h is not included: its O_NONBLOCK would clash with cedb's own name
extern int open(const char *path, int flags, ...);
// Linux's open flags
enum { H_RDONLY = 0, H_WRONLY = 1, H_CREAT = 64, H_TRUNC = 512, H_NONBLOCK = 2048 };

static int ustarts(char *s, char *p) { return strncmp(s, p, strlen(p)) == 0; }
static char *ustpcpy(char *d, char *s) { return stpcpy(d, s); }
static char *uitoa(int v, char *b) { sprintf(b, "%d", v); return b; }
static int uatoi(char *s) { return atoi(s); }
static int ufprintf(int fd, char *fmt, ...) {
    va_list a;
    int r;
    va_start(a, fmt); r = vdprintf(fd, fmt, a); va_end(a);
    return r;
}
static int uprintf(char *fmt, ...) {
    va_list a;
    int r;
    va_start(a, fmt); r = vdprintf(1, fmt, a); va_end(a);
    return r;
}
static int uopen(char *path, int flags) {
    int f;
    f = (flags & O_WR) ? H_WRONLY : H_RDONLY;
    if (flags & O_CREATE) f = f | H_CREAT;
    if (flags & O_TRUNCATE) f = f | H_TRUNC;
    return open(path, f, 0644);
}
static long ulseek(int fd, long off, int whence) { return (long)lseek(fd, (off_t)off, whence); }
// out[0] 1 a directory, 2 a file, 3 other; out[1] its bytes; out[2] 0; out[3] its time
static int ustat(char *path, hint *out) {
    struct stat s;
    if (stat(path, &s) < 0) return -1;
    out[0] = S_ISDIR(s.st_mode) ? 1 : S_ISREG(s.st_mode) ? 2 : 3;
    out[1] = (int)s.st_size; out[2] = 0; out[3] = (int)s.st_mtime;
    return 0;
}
static int uslurp(char *path, char *buf, int max) {
    int fd, n, k;
    if ((fd = open(path, H_RDONLY)) < 0) return -1;
    n = 0;
    while (n < max && (k = (int)read(fd, buf + n, (size_t)(max - n))) > 0) n = n + k;
    close(fd);
    return n;
}
static int uunlink(char *path) { return unlink(path); }
static int __time(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}
static void umsleep(int ms) { usleep((useconds_t)ms * 1000); }
// the host has no machine's cycles: its microseconds stand in
static int ucycles(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int)(t.tv_sec * 1000000 + t.tv_nsec / 1000); }

// TCP: on 127.0.0.1 only, this being a tool for working on cedb; with -D
// CE_HOST_ANY on every address, for a cedb built for another machine (a
// guest whose cedb a bench on its host asks: plan-or1kpg)
static int ubind(int fd, int port) {
    struct sockaddr_in a;
    int one;
    one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
#ifdef CE_HOST_ANY
    a.sin_addr.s_addr = htonl(0);
#else
    a.sin_addr.s_addr = htonl(0x7f000001);
#endif
    return bind(fd, (struct sockaddr *)&a, sizeof a) ? -1 : 0;
}
static int ulisten(int fd, int n) { return listen(fd, n) ? -1 : 0; }
static int uaccept4(int fd, hint *ip, hint *port, int flags) {
    struct sockaddr_in a;
    socklen_t l;
    int s;
    l = sizeof a;
    s = accept4(fd, (struct sockaddr *)&a, &l, (flags & H_NONBLOCK) ? SOCK_NONBLOCK : 0);
    if (s >= 0) { *ip = (hint)ntohl(a.sin_addr.s_addr); *port = ntohs(a.sin_port); }
    return s;
}
// C4IX's poll: N (fd, events, revents) triples
static int upoll(hint *p, int n, int ms) {
    struct pollfd q[64];
    int k, r, e;
    if (n > 64) n = 64;
    k = 0;
    while (k < n) {
        q[k].fd = p[3 * k];
        q[k].events = (short)(((p[3 * k + 1] & POLL_IN) ? POLLIN : 0) | ((p[3 * k + 1] & POLL_OUT) ? POLLOUT : 0));
        q[k].revents = 0;
        ++k;
    }
    r = poll(q, (nfds_t)n, ms);
    if (r < 0) return -1;
    k = 0;
    while (k < n) {
        e = q[k].revents;
        p[3 * k + 2] = ((e & POLLIN) ? POLL_IN : 0) | ((e & POLLOUT) ? POLL_OUT : 0) | ((e & POLLERR) ? POLL_ERR : 0) |
                       ((e & POLLHUP) ? POLL_HUP : 0) | ((e & POLLNVAL) ? POLL_NVAL : 0);
        ++k;
    }
    return r;
}

// no tasks here
static int spawn(char *path, int argc, char **argv) { (void)path; (void)argc; (void)argv; return SPAWN_NOENT; }
static int uwait(int pid) { (void)pid; return -1; }
static int ukill(int pid, int sig) { (void)pid; (void)sig; return -1; }
static int utaskinfo(int i, hint *out) { (void)i; (void)out; return 0; }
static int udropto(char *name) { (void)name; return -1; }
static int ugeteuid(void) { return (int)geteuid(); }
#ifdef CE_ILP64
#define int long
#endif
#endif
