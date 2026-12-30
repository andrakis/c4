// libc: BSD sockets over C4IX's network (docs/c4pc-network.md N5) --
// sys/socket.h, netinet/in.h, arpa/inet.h, poll.h, sys/select.h, and
// fcntl, ioctl and gettimeofday. netdb.c has the names.
//
// socketpair (AF_UNIX SOCK_STREAM, plan-socketpair) is the kernel's two
// pipes (vfs.c, "a socketpair"): send and recv on one are write and read,
// with MSG_DONTWAIT and SO_RCVTIMEO/SO_SNDTIMEO; shutdown(SHUT_WR) its
// write side shut; its addresses AF_UNIX's with no name.
//
// The kernel's calls (src/c4ix/net.c, syscalls 258-270) take addresses as
// host-order ints, a.b.c.d being 0x0a0b0c0d; a struct sockaddr_in holds
// them in network order, as BSD has it, and this file converts at the
// boundary. A socket is an fd: read, write and close work on it as on a
// pipe, and these calls are the rest.
//
// What a socket's options are kept in: a table here, by fd, which
// socket() and accept() clear. It is the task's, so an exec loses it
// (the kernel's own state -- O_NONBLOCK, FD_CLOEXEC, the connection --
// survives), and a dup of the fd starts with none.

#include "sys.h"
#include "libc.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <poll.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <signal.h>

// the kernel's (c4ix.h): its syscalls, socket kinds and answers
enum { KS_SOCKET = 258, KS_BIND = 259, KS_SENDTO = 260, KS_RECVFROM = 261, KS_NETCTL = 262,
       KS_CONNECT = 263, KS_LISTEN = 264, KS_ACCEPT = 265, KS_SHUTSOCK = 266, KS_POLL = 267,
       KS_FCNTL = 269, KS_SOCKINFO = 270, KS_WINSZ = 280, KS_SOCKPAIR = 303 };
// KK_PAIR: libc's own, a socketpair's end (KS_SOCKPAIR's SP_IS: 1, or 2 shut for writing)
enum { KK_UDP = 1, KK_ICMP = 2, KK_TCP = 3, KK_PAIR = 16 };
enum { KSP_MAKE = 0, KSP_SHUT = 1, KSP_IS = 2 };
enum { KN_NOWAIT = -1, KN_TIMEDOUT = -2, KN_REFUSED = -4, KN_INPROGRESS = -5, KN_RESET = -6 };
enum { KNI_IP = 7, KNI_WORDS = 24, KO_NONBLOCK = 2048, K_UDP_MAX = 1472, K_ICMP_MAX = 1480,
       K_RING = 32768, NFD = 64 };
#define LOOPBACK 2130706433
// an address in host order, 0 to 2^32 - 1 in a word (-1 at 32 bits): an
// unsigned made an int takes its sign from bit 31 (c4lc-design 14.27), so
// ntohl(x) is made an int first and then masked: (int)ntohl(x) & ALL32
#define ALL32 0xffffffffL

static int fail(int e) { errno = e; return -1; }

// ---- byte order: the VM is little-endian ----
unsigned int htonl(unsigned int v) {
    return ((v & 255) << 24) | (((v >> 8) & 255) << 16) | (((v >> 16) & 255) << 8) | ((v >> 24) & 255);
}
unsigned int ntohl(unsigned int v) { return htonl(v); }
unsigned short htons(unsigned int v) { return ((v & 255) << 8) | ((v >> 8) & 255); }
unsigned short ntohs(unsigned int v) { return htons(v); }

// ---- each fd's options ----
enum { OB_LISTEN = 1, OB_SHUTWR = 2, OB_RAW = 4 };
static int o_bits[NFD];         // OB_*
static int o_flag[NFD];         // boolean options set: SO_* bits (1 << opt), TCP_NODELAY as bit 31's neighbour
static int o_rcvto[NFD];        // SO_RCVTIMEO, ms (0 none)
static int o_sndto[NFD];        // SO_SNDTIMEO
static int o_rcvbuf[NFD];
static int o_sndbuf[NFD];
static int o_linger[NFD];       // -1 off, else seconds
static int o_ttl[NFD];
static int o_tos[NFD];
enum { NODELAY_BIT = 1 << 30 };

static void fresh(int fd, int bits) {
    if (fd < 0 || fd >= NFD) return;
    o_bits[fd] = bits; o_flag[fd] = 0; o_rcvto[fd] = 0; o_sndto[fd] = 0;
    o_rcvbuf[fd] = K_RING; o_sndbuf[fd] = K_RING; o_linger[fd] = 0 - 1; o_ttl[fd] = 64; o_tos[fd] = 0;
}

// TO is a copy of FROM (dup, dup2, F_DUPFD): its options are FROM's.
// Busybox's ping moves its raw socket to fd 0 so (xmove_fd), and fd 0
// was a SOCK_DGRAM one to libc.
void __libc_net_dup(int from, int to) {
    if (from < 0 || from >= NFD || to < 0 || to >= NFD) return;
    o_bits[to] = o_bits[from]; o_flag[to] = o_flag[from];
    o_rcvto[to] = o_rcvto[from]; o_sndto[to] = o_sndto[from];
    o_rcvbuf[to] = o_rcvbuf[from]; o_sndbuf[to] = o_sndbuf[from];
    o_linger[to] = o_linger[from]; o_ttl[to] = o_ttl[from]; o_tos[to] = o_tos[from];
}

// FD's kind (KK_*); -1 with EBADF not open, ENOTSOCK not a socket
static int kind_of(int fd) {
    int k;
    if (fd < 0 || fd >= NFD) return fail(EBADF);
    if ((k = __c4ix_sys(KS_SOCKINFO, fd, 2, 0)) > 0) return k;
    if (__c4ix_sys(KS_SOCKPAIR, KSP_IS, fd, 0) > 0) return KK_PAIR;
    return fail(__c4ix_sys(KS_FCNTL, fd, 3, 0) < 0 ? EBADF : ENOTSOCK);
}
static int nonblocking(int fd) { int f; f = __c4ix_sys(KS_FCNTL, fd, 3, 0); return f >= 0 && (f & KO_NONBLOCK); }
// read's -1 as errno (unix.c): a handler cut it short (posix.c's
// sig_tramp); with O_NONBLOCK, nothing yet
int __libc_eintr();
// /dev/full's (F5): a write there says ENOSPC
static int devfull(int fd) {
    struct stat a, b;
    return fstat(fd, &a) == 0 && S_ISCHR(a.st_mode) && stat("/dev/full", &b) == 0 && a.st_ino == b.st_ino;
}
// FD open, but not to be read, or written (WR): EBADF, with O_NONBLOCK too
static int wrong_way(int fd, int wr) {
    int f;
    f = __c4ix_sys(KS_FCNTL, fd, 3, 0);
    return f >= 0 && (f & O_ACCMODE) == (wr ? O_RDONLY : O_WRONLY);
}
// FD a pipe or FIFO that nobody reads any more: its write is EPIPE, and
// SIGPIPE too, as Linux's (__libc_wr_errno). The kernel says -1 at once,
// and poll says POLLERR (vfs.c, vfs_pollev)
static int broken(int fd) {
    struct stat a;
    struct pollfd p;
    if (fstat(fd, &a) != 0 || !S_ISFIFO(a.st_mode)) return 0;
    p.fd = fd; p.events = POLLOUT; p.revents = 0;
    return poll(&p, 1, 0) == 1 && (p.revents & POLLERR) != 0;
}
// FD a socketpair's end that can write no more: shut for writing, or its
// peer gone (poll's POLLERR, as a pipe's)
static int pair_broken(int fd) {
    struct pollfd p;
    int s;
    if ((s = __c4ix_sys(KS_SOCKPAIR, KSP_IS, fd, 0)) <= 0) return 0;
    if (s == 2) return 1;
    p.fd = fd; p.events = POLLOUT; p.revents = 0;
    return poll(&p, 1, 0) == 1 && (p.revents & POLLERR) != 0;
}
// FD a file (not a device, pipe or socket)
static int regular(int fd) {
    struct stat a;
    return fstat(fd, &a) == 0 && S_ISREG(a.st_mode);
}
extern int __c4ix_efault;      // libc4ix's: the kernel said the buffer was not the caller's
static int io_errno(int fd, int wr) {
    if (__c4ix_efault) { __c4ix_efault = 0; return EFAULT; }
    if (__libc_eintr()) return EINTR;
    if (wrong_way(fd, wr)) return EBADF;
    if (devfull(fd)) return ENOSPC;
    // a write to a file that found no room: memory for one kept there, or
    // blocks for one on an ext2 disk, or past the most a file may be
    // (vfs.c, vfs_write). It was EBADF: wget's "write error: Bad file
    // descriptor" when a 43 MB file outgrew a 160 MB machine's memory
    if (wr && regular(fd)) return ENOSPC;
    if (wr && broken(fd)) return EPIPE;
    if (wr && pair_broken(fd)) return EPIPE;
    return nonblocking(fd) ? EAGAIN : EBADF;
}
int __libc_io_errno(int fd) { return io_errno(fd, 0); }
// A poll a handler cut short (posix.c's sig_tramp): 1, and the kernel's look
// at it ended -- a poll with no time to wait gives its slot up, which a
// later poll would otherwise take on, deadline and all (sys.c, sys_poll)
static int poll_cut(long *p, int n) {
    if (!__libc_eintr()) return 0;
    __c4ix_sys(KS_POLL, (long)p, n, 0);
    return 1;
}
static void set_nonblocking(int fd, int on) {
    int f;
    if ((f = __c4ix_sys(KS_FCNTL, fd, 3, 0)) < 0) return;
    __c4ix_sys(KS_FCNTL, fd, 4, on ? f | KO_NONBLOCK : f & ~KO_NONBLOCK);
}
// FD ready for EV (POLLIN, POLLOUT) within MS: its events, 0 the time passed
static int wait_fd(int fd, int ev, int ms) {
    long p[3]; int r;
    p[0] = fd; p[1] = ev; p[2] = 0;
    if ((r = __c4ix_sys(KS_POLL, (long)p, 1, ms)) <= 0) { if (r < 0) poll_cut(p, 1); return 0; }
    return p[2];
}
static int own_ip() {
    long v[KNI_WORDS];
    if (__c4ix_sys(KS_NETCTL, 0, (long)v, KNI_WORDS) < KNI_WORDS) return 0;
    return v[KNI_IP] & ALL32;
}
static int peer_of(int fd, int *ip, int *port) {
    long w[2];
    if (__c4ix_sys(KS_SOCKINFO, fd, 1, (long)w) < 0) return 0 - 1;
    *ip = w[0] & ALL32; *port = w[1];
    return 0;
}
// write's -1 as errno (unix.c): as read's, but a TCP connection that can
// send no more is not "not yet". Dropbear writes to one that does not wait,
// and tries again for ever at EAGAIN: a client gone before its key exchange
// kept a session running flat out until the login time limit
// A write's EPIPE (a pipe, FIFO or socketpair with no reader, a connection
// over) is SIGPIPE too, as POSIX has it (c4pc-sigdfl): its handler runs, or
// its default ends the task; ignored, the write says EPIPE alone. Sent by
// the task to itself, as raise does. send and sendmsg with MSG_NOSIGNAL
// set this for the write they make
int __c4ix_nosigpipe;
static int wr_epipe() {
    int e;
    if (!__c4ix_nosigpipe) { e = errno; kill(getpid(), SIGPIPE); errno = e; }
    return EPIPE;
}
static int wr_errno(int fd) {
    int e, st, ip, port;
    e = io_errno(fd, 1);
    if ((e != EAGAIN && e != EBADF) || __c4ix_sys(KS_SOCKINFO, fd, 2, 0) != KK_TCP) return e;
    st = __c4ix_sys(KS_SOCKINFO, fd, 3, 0);
    if (st == KN_RESET) return ECONNRESET;
    if (st == KN_TIMEDOUT) return ETIMEDOUT;
    if (st == KN_INPROGRESS) return e;
    // over both ways, never made, or our side shut
    if ((fd < NFD && (o_bits[fd] & OB_SHUTWR)) || peer_of(fd, &ip, &port) < 0) return EPIPE;
    return e;
}
int __libc_wr_errno(int fd) {
    int e;
    e = wr_errno(fd);
    return e == EPIPE ? wr_epipe() : e;
}

// ---- addresses ----

static int get_in(struct sockaddr *sa, socklen_t len, int *ip, int *port) {
    struct sockaddr_in *in;
    if (!sa || len < (int)sizeof(struct sockaddr_in)) return fail(EINVAL);
    in = (struct sockaddr_in *)sa;
    if (in->sin_family != AF_INET) return fail(EAFNOSUPPORT);
    *ip = (int)ntohl(in->sin_addr.s_addr) & ALL32;
    *port = ntohs(in->sin_port);
    return 0;
}
static void put_in(struct sockaddr *sa, socklen_t *len, int ip, int port) {
    struct sockaddr_in in;
    int n;
    if (!sa || !len) return;
    memset((char *)&in, 0, sizeof(struct sockaddr_in));
    in.sin_family = AF_INET;
    in.sin_port = htons(port);
    in.sin_addr.s_addr = htonl(ip);
    n = *len < (int)sizeof(struct sockaddr_in) ? *len : (int)sizeof(struct sockaddr_in);
    if (n > 0) memcpy((char *)sa, (char *)&in, n);
    *len = sizeof(struct sockaddr_in);
}

// ---- sockets ----

int socket(int domain, int type, int proto) {
    int base, kind, fd;
    if (domain != AF_INET) return fail(EAFNOSUPPORT);
    if (type & ~(15 | SOCK_NONBLOCK | SOCK_CLOEXEC)) return fail(EINVAL);
    base = type & 15;
    if (base == SOCK_STREAM && (proto == 0 || proto == IPPROTO_TCP)) kind = KK_TCP;
    else if (base == SOCK_DGRAM && (proto == 0 || proto == IPPROTO_UDP)) kind = KK_UDP;
    else if ((base == SOCK_DGRAM || base == SOCK_RAW) && proto == IPPROTO_ICMP) kind = KK_ICMP;
    else if (base == SOCK_STREAM || base == SOCK_DGRAM || base == SOCK_RAW) return fail(EPROTONOSUPPORT);
    else return fail(ESOCKTNOSUPPORT);
    if ((fd = __c4ix_sys(KS_SOCKET, kind, (type & SOCK_NONBLOCK) ? KO_NONBLOCK : 0, 0)) < 0) return fail(EMFILE);
    if (type & SOCK_CLOEXEC) __c4ix_sys(KS_FCNTL, fd, 2, 1);
    fresh(fd, base == SOCK_RAW ? OB_RAW : 0);
    return fd;
}

// The kernel binds a port (an ICMP socket's ident); the address may be any,
// loopback or this machine's own
int bind(int fd, struct sockaddr *sa, socklen_t len) {
    int ip, port; long w[2]; int r, k;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (k == KK_PAIR) return fail(EINVAL);         // a pair's ends have no names to take
    if (get_in(sa, len, &ip, &port) < 0) return 0 - 1;
    if (ip && ((ip >> 24) & 255) != 127 && ip != own_ip()) return fail(EADDRNOTAVAIL);
    if (__c4ix_sys(KS_SOCKINFO, fd, 0, (long)w) >= 0 && w[1]) return fail(EINVAL);   // bound already
    // a port below 1024 is root's: EACCES (plan-users' U3)
    if ((r = __c4ix_sys(KS_BIND, fd, port, ip)) < 0) return fail(r < -1 ? 0 - r : port ? EADDRINUSE : EAGAIN);
    return 0;
}

int listen(int fd, int backlog) {
    int k;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (k != KK_TCP) return fail(EOPNOTSUPP);
    if (__c4ix_sys(KS_LISTEN, fd, backlog < 1 ? 1 : backlog, 0) < 0) {
        if (o_bits[fd] & OB_LISTEN) return 0;   // listening already: Linux allows it
        return fail(EINVAL);
    }
    o_bits[fd] = o_bits[fd] | OB_LISTEN;
    return 0;
}

int accept4(int fd, struct sockaddr *sa, socklen_t *len, int flags) {
    int k; long w[2]; int r, nb;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (k != KK_TCP) return fail(EOPNOTSUPP);
    if (flags & ~(SOCK_NONBLOCK | SOCK_CLOEXEC)) return fail(EINVAL);
    nb = nonblocking(fd);
    if (!nb && o_rcvto[fd] && !wait_fd(fd, POLLIN, o_rcvto[fd])) return fail(EAGAIN);
    w[0] = 0; w[1] = 0;
    r = __c4ix_sys(KS_ACCEPT, fd, (long)w, (flags & SOCK_NONBLOCK) ? KO_NONBLOCK : 0);
    // no fd free (the connection left waiting for the next accept), or no file
    if (r == 0 - 24 || r == 0 - 23) return fail(r == 0 - 24 ? EMFILE : ENFILE);
    if (r < 0) return fail(nb ? EAGAIN : EINVAL);
    if (flags & SOCK_CLOEXEC) __c4ix_sys(KS_FCNTL, r, 2, 1);
    fresh(r, 0);
    put_in(sa, len, w[0] & ALL32, w[1]);
    return r;
}
int accept(int fd, struct sockaddr *sa, socklen_t *len) { return accept4(fd, sa, len, 0); }

// the kernel's answer to a connect, as errno
static int connected(int r) {
    if (r == 0) return 0;
    if (r == KN_INPROGRESS) return fail(EINPROGRESS);
    if (r == KN_REFUSED) return fail(ECONNREFUSED);
    if (r == KN_TIMEDOUT) return fail(ETIMEDOUT);
    return fail(ENETUNREACH);
}

int connect(int fd, struct sockaddr *sa, socklen_t len) {
    int k, ip, port, st, r; long w[2];
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (k == KK_PAIR) return fail(EISCONN);        // connected to its peer from the start
    // AF_UNSPEC: a UDP socket's peer forgotten
    if (sa && len >= 2 && ((struct sockaddr_in *)sa)->sin_family == AF_UNSPEC) {
        if (k != KK_UDP) return fail(EAFNOSUPPORT);
        __c4ix_sys(KS_CONNECT, fd, 0, 0);
        return 0;
    }
    if (get_in(sa, len, &ip, &port) < 0) return 0 - 1;
    if (!ip) ip = LOOPBACK;                     // INADDR_ANY: this machine, as Linux has it
    if (k == KK_ICMP) return fail(EOPNOTSUPP);
    if (k == KK_UDP) return __c4ix_sys(KS_CONNECT, fd, ip, port) < 0 ? fail(EINVAL) : 0;
    st = __c4ix_sys(KS_SOCKINFO, fd, 3, 0);
    if (st == KN_INPROGRESS) return fail(EALREADY);
    if (st == 0 && __c4ix_sys(KS_SOCKINFO, fd, 1, (long)w) >= 0) return fail(EISCONN);
    if (o_bits[fd] & OB_LISTEN) return fail(EINVAL);
    if (st == 0 && o_sndto[fd] && !nonblocking(fd)) {
        // SO_SNDTIMEO: begun without waiting, then waited for that long
        set_nonblocking(fd, 1);
        r = __c4ix_sys(KS_CONNECT, fd, ip, port);
        if (r == KN_INPROGRESS) {
            if (!wait_fd(fd, POLLOUT, o_sndto[fd])) { set_nonblocking(fd, 0); return fail(EINPROGRESS); }
            r = __c4ix_sys(KS_CONNECT, fd, ip, port);
        }
        set_nonblocking(fd, 0);
        return connected(r);
    }
    return connected(__c4ix_sys(KS_CONNECT, fd, ip, port));
}

// ---- socketpair: AF_UNIX SOCK_STREAM, the kernel's two pipes ----

int socketpair(int domain, int type, int proto, int *sv) {
    int base; long fds[2];
    // AF_INET has no pairs on Linux either: EOPNOTSUPP there too
    if (domain == AF_INET) return fail(EOPNOTSUPP);
    if (domain != AF_UNIX) return fail(EAFNOSUPPORT);
    if (type & ~(15 | SOCK_NONBLOCK | SOCK_CLOEXEC)) return fail(EINVAL);
    base = type & 15;
    // datagram and packet pairs are Linux's, not here yet
    if (base == SOCK_DGRAM || base == SOCK_SEQPACKET) return fail(EOPNOTSUPP);
    if (base != SOCK_STREAM) return fail(ESOCKTNOSUPPORT);
    if (proto != 0) return fail(EPROTONOSUPPORT);
    if (!sv) return fail(EFAULT);
    if (__c4ix_sys(KS_SOCKPAIR, KSP_MAKE, (long)fds, type & (SOCK_NONBLOCK | SOCK_CLOEXEC)) < 0) return fail(EMFILE);
    fresh(fds[0], 0);
    fresh(fds[1], 0);
    sv[0] = fds[0];
    sv[1] = fds[1];
    return 0;
}

// AF_UNIX's address with no name: its family alone (Linux's length, 2)
static void put_unix(struct sockaddr *sa, socklen_t *len) {
    if (!sa || !len) return;
    if (*len >= (int)sizeof(sa_family_t)) sa->sa_family = AF_UNIX;
    *len = sizeof(sa_family_t);
}

// a pair's send and recv: write and read, MSG_DONTWAIT for this call alone,
// SO_SNDTIMEO and SO_RCVTIMEO as a TCP socket's wait
static int pair_io(int fd, char *buf, int n, int flags, int wr) {
    int nb, was, r, ms;
    was = nonblocking(fd);
    nb = was || (flags & MSG_DONTWAIT);
    ms = wr ? o_sndto[fd] : o_rcvto[fd];
    if (!nb && ms && !wait_fd(fd, wr ? POLLOUT : POLLIN, ms)) return fail(EAGAIN);
    if (nb && !was) set_nonblocking(fd, 1);
    // MSG_NOSIGNAL: a write with no reader is EPIPE alone (wr_epipe)
    if (wr) __c4ix_nosigpipe = (flags & MSG_NOSIGNAL) != 0;
    r = wr ? write(fd, buf, n) : read(fd, buf, n);
    __c4ix_nosigpipe = 0;
    if (nb && !was) set_nonblocking(fd, 0);
    return r;
}

int shutdown(int fd, int how) {
    int k;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (how < SHUT_RD || how > SHUT_RDWR) return fail(EINVAL);
    // a pair: SHUT_WR shuts its write side (the peer reads end of file);
    // SHUT_RD leaves what comes to be read, as a TCP socket's does here
    if (k == KK_PAIR) {
        if (how != SHUT_RD && __c4ix_sys(KS_SOCKPAIR, KSP_SHUT, fd, 0) < 0) return fail(ENOTCONN);
        if (how != SHUT_RD) o_bits[fd] = o_bits[fd] | OB_SHUTWR;
        return 0;
    }
    if (k != KK_TCP) return fail(ENOTCONN);
    if (how == SHUT_RD) return 0;               // what comes is still taken; reading it is the caller's choice
    if (__c4ix_sys(KS_SHUTSOCK, fd, 0, 0) < 0) return fail(ENOTCONN);
    o_bits[fd] = o_bits[fd] | OB_SHUTWR;
    return 0;
}

int getsockname(int fd, struct sockaddr *sa, socklen_t *len) {
    long w[2]; int k;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (!sa || !len || *len < 0) return fail(EINVAL);
    if (k == KK_PAIR) { put_unix(sa, len); return 0; }
    if (__c4ix_sys(KS_SOCKINFO, fd, 0, (long)w) < 0) return fail(EBADF);
    put_in(sa, len, w[0] & ALL32, w[1]);
    return 0;
}

int getpeername(int fd, struct sockaddr *sa, socklen_t *len) {
    int ip, port, k;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (!sa || !len || *len < 0) return fail(EINVAL);
    if (k == KK_PAIR) { put_unix(sa, len); return 0; }
    if (peer_of(fd, &ip, &port) < 0) return fail(ENOTCONN);
    put_in(sa, len, ip, port);
    return 0;
}

// ---- data ----

// a connection's -1 or 0, as errno: reset, would wait, or gone
static int tcp_err(int fd, int nb) {
    int ip, port;
    if (__c4ix_sys(KS_SOCKINFO, fd, 3, 0) == KN_RESET) return fail(ECONNRESET);
    if (peer_of(fd, &ip, &port) < 0) return fail(ENOTCONN);
    if (nb && !(o_bits[fd] & OB_SHUTWR)) return fail(EAGAIN);
    return fail(EPIPE);
}

static int tcp_send2(int fd, char *buf, int n, int flags);
static int tcp_send(int fd, char *buf, int n, int flags) {
    int nb, r;
    if (n <= 0) return 0;
    __c4ix_nosigpipe = (flags & MSG_NOSIGNAL) != 0;
    r = tcp_send2(fd, buf, n, flags);
    __c4ix_nosigpipe = 0;
    return r;
}
static int tcp_send2(int fd, char *buf, int n, int flags) {
    int nb, r;
    nb = nonblocking(fd);
    if ((flags & MSG_DONTWAIT) && !nb) {
        set_nonblocking(fd, 1);
        r = write(fd, buf, n);
        set_nonblocking(fd, 0);
        nb = 1;
    } else {
        if (!nb && o_sndto[fd] && !(wait_fd(fd, POLLOUT, o_sndto[fd]) & (POLLOUT | POLLERR | POLLHUP))) return fail(EAGAIN);
        r = write(fd, buf, n);
    }
    // nothing written and no error (the connection over): EPIPE, and SIGPIPE
    if (r == 0) { r = tcp_err(fd, nb); if (r < 0 && errno == EPIPE) wr_epipe(); return r; }
    if (r < 0) return tcp_err(fd, nb);
    return r;
}

static int tcp_recv(int fd, char *buf, int n, int flags) {
    int nb, r, got, a;
    if (n <= 0) return 0;
    nb = (flags & MSG_DONTWAIT) || nonblocking(fd);
    got = 0;
    while (got < n) {
        if (nb) {
            // nothing waiting is EAGAIN; the end (-1) a read gives as 0
            if ((a = uavail(fd)) == 0) {
                if (got) break;
                if (__c4ix_sys(KS_SOCKINFO, fd, 3, 0) == KN_RESET) return fail(ECONNRESET);
                return fail(EAGAIN);
            }
        } else if (o_rcvto[fd] && !wait_fd(fd, POLLIN, o_rcvto[fd])) {
            if (got) break;
            return fail(EAGAIN);
        }
        r = uread(fd, buf + got, n - got);
        if (r < 0) { if (got) break; return fail(nb ? EAGAIN : EBADF); }
        if (r == 0) {
            if (!got && __c4ix_sys(KS_SOCKINFO, fd, 3, 0) == KN_RESET) return fail(ECONNRESET);
            break;
        }
        got = got + r;
        if (!(flags & MSG_WAITALL) || nb) break;
    }
    return got;
}

// an ICMP socket's message: SOCK_DGRAM's echo has its ident made the
// socket's (bound if it was not), as Linux's ping sockets do; SOCK_RAW's
// goes as it is, and the socket, never bound, sees every reply
static int icmp_send(int fd, char *buf, int n, int ip) {
    char m[K_ICMP_MAX];
    long w[4]; int id;
    if (n < 8 || n > K_ICMP_MAX) return fail(n < 8 ? EINVAL : EMSGSIZE);
    memcpy(m, buf, n);
    if (!(o_bits[fd] & OB_RAW)) {
        if (__c4ix_sys(KS_SOCKINFO, fd, 0, (long)w) < 0) return fail(EBADF);
        id = w[1];
        if (!id && (id = __c4ix_sys(KS_BIND, fd, 0, 0)) < 0) return fail(EAGAIN);
        m[4] = id >> 8; m[5] = id;
    }
    w[0] = (long)m; w[1] = n; w[2] = ip; w[3] = 0;
    if (__c4ix_sys(KS_SENDTO, fd, (long)w, 0) < 0) return fail(ENETUNREACH);
    return n;
}

ssize_t sendto(int fd, void *buf, size_t n, int flags, struct sockaddr *to, socklen_t tolen) {
    int k, ip, port, r; long w[4];
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (flags & MSG_OOB) return fail(EOPNOTSUPP);
    if (k == KK_TCP) return tcp_send(fd, (char *)buf, n, flags);
    if (k == KK_PAIR) return to ? fail(EISCONN) : pair_io(fd, (char *)buf, n, flags, 1);
    if (to) {
        if (get_in(to, tolen, &ip, &port) < 0) return 0 - 1;
        if (!ip) ip = LOOPBACK;
    } else if (peer_of(fd, &ip, &port) < 0) return fail(EDESTADDRREQ);
    if (k == KK_ICMP) return icmp_send(fd, (char *)buf, n, ip);
    if (n < 0 || n > K_UDP_MAX) return fail(EMSGSIZE);
    if (!port) return fail(EINVAL);
    w[0] = (long)buf; w[1] = n; w[2] = ip; w[3] = port;
    if ((r = __c4ix_sys(KS_SENDTO, fd, (long)w, 0)) < 0) return fail(ENETUNREACH);
    return r;
}
ssize_t send(int fd, void *buf, size_t n, int flags) { return sendto(fd, buf, n, flags, 0, 0); }

// IPv4's header for a raw socket's reply: 20 bytes, its checksum filled in
static void ip_header(char *h, int len, int ttl, int src, int dst) {
    int i, sum;
    memset(h, 0, 20);
    h[0] = 69; h[2] = len >> 8; h[3] = len; h[8] = ttl; h[9] = 1;
    h[12] = src >> 24; h[13] = src >> 16; h[14] = src >> 8; h[15] = src;
    h[16] = dst >> 24; h[17] = dst >> 16; h[18] = dst >> 8; h[19] = dst;
    sum = 0;
    for (i = 0; i < 20; i = i + 2) sum = sum + (((h[i] & 255) << 8) | (h[i + 1] & 255));
    while (sum >> 16) sum = (sum & 65535) + (sum >> 16);
    sum = ~sum & 65535;
    h[10] = sum >> 8; h[11] = sum;
}

ssize_t recvfrom(int fd, void *buf, size_t n, int flags, struct sockaddr *from, socklen_t *fromlen) {
    int k, r, nb, dl; long w[5]; int ip, port, raw;
    char m[20 + K_ICMP_MAX];
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (flags & (MSG_PEEK | MSG_OOB)) return fail(EOPNOTSUPP);
    if (n < 0) return fail(EINVAL);
    if (k == KK_PAIR) {
        r = pair_io(fd, (char *)buf, n, flags, 0);
        if (r >= 0) put_unix(from, fromlen);
        return r;
    }
    if (k == KK_TCP) {
        r = tcp_recv(fd, (char *)buf, n, flags);
        if (r >= 0 && from && fromlen && peer_of(fd, &ip, &port) == 0) put_in(from, fromlen, ip, port);
        return r;
    }
    nb = (flags & MSG_DONTWAIT) || nonblocking(fd);
    dl = 0;
    if (nb) dl = KN_NOWAIT;
    else if (o_rcvto[fd]) { dl = __time() + o_rcvto[fd]; if (dl == 0 || dl == KN_NOWAIT) dl = 1; }
    raw = k == KK_ICMP && (o_bits[fd] & OB_RAW);
    if (raw) { w[0] = (long)(m + 20); w[1] = K_ICMP_MAX; }
    else { w[0] = (long)buf; w[1] = n; }
    w[2] = 0; w[3] = 0; w[4] = dl;
    r = __c4ix_sys(KS_RECVFROM, fd, (long)w, 0);
    if (r == KN_TIMEDOUT) return fail(EAGAIN);
    if (r < 0) return fail(EBADF);
    ip = w[2] & ALL32;
    if (raw) {
        if (r > K_ICMP_MAX) r = K_ICMP_MAX;
        ip_header(m, r + 20, w[3], ip, ((ip >> 24) & 255) == 127 ? ip : own_ip());
        r = r + 20;
        memcpy((char *)buf, m, r < n ? r : n);
    }
    put_in(from, fromlen, ip, k == KK_UDP ? w[3] : 0);
    // a datagram longer than BUF: cut, and its whole length said only with MSG_TRUNC
    if (r > n && !(flags & MSG_TRUNC)) r = n;
    return r;
}
ssize_t recv(int fd, void *buf, size_t n, int flags) { return recvfrom(fd, buf, n, flags, 0, 0); }

// one buffer for all of MSG's pieces: its first, if it has only one
static char *iov_buf(struct msghdr *m, int *len) {
    int i, n;
    n = 0;
    for (i = 0; i < m->msg_iovlen; i++) n = n + m->msg_iov[i].iov_len;
    *len = n;
    if (m->msg_iovlen == 1) return (char *)m->msg_iov[0].iov_base;
    return malloc(n > 0 ? n : 1);
}

ssize_t sendmsg(int fd, struct msghdr *m, int flags) {
    char *b;
    int n, i, at, r;
    if (!m || m->msg_iovlen < 0) return fail(EINVAL);
    if (!(b = iov_buf(m, &n))) return fail(ENOMEM);
    if (m->msg_iovlen != 1) {
        at = 0;
        for (i = 0; i < m->msg_iovlen; i++) { memcpy(b + at, (char *)m->msg_iov[i].iov_base, m->msg_iov[i].iov_len); at = at + m->msg_iov[i].iov_len; }
    }
    r = sendto(fd, b, n, flags, (struct sockaddr *)m->msg_name, m->msg_namelen);
    if (m->msg_iovlen != 1) free(b);
    return r;
}

ssize_t recvmsg(int fd, struct msghdr *m, int flags) {
    char *b;
    int n, i, at, r, k;
    if (!m || m->msg_iovlen < 0) return fail(EINVAL);
    if (!(b = iov_buf(m, &n))) return fail(ENOMEM);
    r = recvfrom(fd, b, n, flags, (struct sockaddr *)m->msg_name, m->msg_name ? &m->msg_namelen : 0);
    if (m->msg_iovlen != 1) {
        at = 0;
        for (i = 0; i < m->msg_iovlen && at < r; i++) {
            k = m->msg_iov[i].iov_len;
            if (k > r - at) k = r - at;
            memcpy((char *)m->msg_iov[i].iov_base, b + at, k);
            at = at + k;
        }
        free(b);
    }
    m->msg_controllen = 0;
    m->msg_flags = r > n ? MSG_TRUNC : 0;
    return r;
}

// ---- options ----

static int timeval_ms(void *v) {
    struct timeval *tv;
    int ms;
    tv = (struct timeval *)v;
    ms = tv->tv_sec * 1000 + tv->tv_usec / 1000;
    if (!ms && tv->tv_usec > 0) ms = 1;
    return ms;
}
static void ms_timeval(int ms, void *v) {
    struct timeval *tv;
    tv = (struct timeval *)v;
    tv->tv_sec = ms / 1000;
    tv->tv_usec = ms % 1000 * 1000;
}

int setsockopt(int fd, int level, int opt, void *val, socklen_t len) {
    int k, v;
    struct linger *l;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (!val) return fail(EFAULT);
    if (level == SOL_SOCKET && (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO)) {
        if (len < (int)sizeof(struct timeval)) return fail(EINVAL);
        v = timeval_ms(val);
        if (v < 0) return fail(EDOM);
        if (opt == SO_RCVTIMEO) o_rcvto[fd] = v; else o_sndto[fd] = v;
        return 0;
    }
    if (level == SOL_SOCKET && opt == SO_LINGER) {
        if (len < (int)sizeof(struct linger)) return fail(EINVAL);
        l = (struct linger *)val;
        o_linger[fd] = l->l_onoff ? l->l_linger : 0 - 1;
        return 0;
    }
    if (len < (int)sizeof(int)) return fail(EINVAL);
    v = *(int *)val;
    if (level == SOL_SOCKET) {
        if (opt == SO_RCVBUF) { o_rcvbuf[fd] = v; return 0; }
        if (opt == SO_SNDBUF) { o_sndbuf[fd] = v; return 0; }
        if (opt == SO_DEBUG || opt == SO_REUSEADDR || opt == SO_DONTROUTE || opt == SO_BROADCAST ||
            opt == SO_KEEPALIVE || opt == SO_OOBINLINE || opt == SO_REUSEPORT || opt == SO_RCVLOWAT || opt == SO_SNDLOWAT) {
            o_flag[fd] = v ? o_flag[fd] | (1 << opt) : o_flag[fd] & ~(1 << opt);
            return 0;
        }
        return fail(ENOPROTOOPT);
    }
    if (level == IPPROTO_TCP) {
        if (k != KK_TCP) return fail(EOPNOTSUPP);
        if (opt == TCP_NODELAY) { o_flag[fd] = v ? o_flag[fd] | NODELAY_BIT : o_flag[fd] & ~NODELAY_BIT; return 0; }
        if (opt == TCP_MAXSEG) return 0;
        return fail(ENOPROTOOPT);
    }
    if (level == IPPROTO_IP) {
        if (opt == IP_TTL) { if (v < 1 || v > 255) return fail(EINVAL); o_ttl[fd] = v; return 0; }
        if (opt == IP_TOS) { o_tos[fd] = v & 255; return 0; }
        return fail(ENOPROTOOPT);
    }
    return fail(ENOPROTOOPT);
}

int getsockopt(int fd, int level, int opt, void *val, socklen_t *len) {
    int k, v, st;
    struct linger *l;
    if ((k = kind_of(fd)) < 0) return 0 - 1;
    if (!val || !len) return fail(EFAULT);
    if (level == SOL_SOCKET && (opt == SO_RCVTIMEO || opt == SO_SNDTIMEO)) {
        if (*len < (int)sizeof(struct timeval)) return fail(EINVAL);
        ms_timeval(opt == SO_RCVTIMEO ? o_rcvto[fd] : o_sndto[fd], val);
        *len = sizeof(struct timeval);
        return 0;
    }
    if (level == SOL_SOCKET && opt == SO_LINGER) {
        if (*len < (int)sizeof(struct linger)) return fail(EINVAL);
        l = (struct linger *)val;
        l->l_onoff = o_linger[fd] >= 0;
        l->l_linger = o_linger[fd] >= 0 ? o_linger[fd] : 0;
        *len = sizeof(struct linger);
        return 0;
    }
    if (*len < (int)sizeof(int)) return fail(EINVAL);
    if (level == SOL_SOCKET) {
        if (opt == SO_ERROR) {
            // a connect's failure, said once: the kernel's taken by connecting again
            v = 0;
            if (k == KK_TCP) {
                st = __c4ix_sys(KS_SOCKINFO, fd, 3, 0);
                if (st == KN_REFUSED) v = ECONNREFUSED;
                else if (st == KN_TIMEDOUT) v = ETIMEDOUT;
                else if (st == KN_RESET) v = ECONNRESET;
                if (v) __c4ix_sys(KS_CONNECT, fd, 0, 0);
            }
        } else if (opt == SO_TYPE) v = k == KK_TCP || k == KK_PAIR ? SOCK_STREAM : (o_bits[fd] & OB_RAW) ? SOCK_RAW : SOCK_DGRAM;
        else if (opt == SO_ACCEPTCONN) v = (o_bits[fd] & OB_LISTEN) != 0;
        else if (opt == SO_RCVBUF) v = o_rcvbuf[fd];
        else if (opt == SO_SNDBUF) v = o_sndbuf[fd];
        else if (opt == SO_DEBUG || opt == SO_REUSEADDR || opt == SO_DONTROUTE || opt == SO_BROADCAST ||
                 opt == SO_KEEPALIVE || opt == SO_OOBINLINE || opt == SO_REUSEPORT || opt == SO_RCVLOWAT || opt == SO_SNDLOWAT)
            v = (o_flag[fd] >> opt) & 1;
        else return fail(ENOPROTOOPT);
    } else if (level == IPPROTO_TCP) {
        if (k != KK_TCP) return fail(EOPNOTSUPP);
        if (opt == TCP_NODELAY) v = (o_flag[fd] & NODELAY_BIT) != 0;
        else if (opt == TCP_MAXSEG) v = 1460;
        else return fail(ENOPROTOOPT);
    } else if (level == IPPROTO_IP) {
        if (opt == IP_TTL) v = o_ttl[fd];
        else if (opt == IP_TOS) v = o_tos[fd];
        else return fail(ENOPROTOOPT);
    } else return fail(ENOPROTOOPT);
    *(int *)val = v;
    *len = sizeof(int);
    return 0;
}

// ---- waiting: poll and select, over the kernel's triples ----

int poll(struct pollfd *fds, nfds_t n, int ms) {
    long p[192]; int i, r, ev, rev, out;
    if (n > 64) return fail(EINVAL);
    for (i = 0; i < n; i++) {
        ev = fds[i].events;
        p[i * 3] = fds[i].fd;
        p[i * 3 + 1] = (ev & (POLLIN | POLLOUT)) | ((ev & POLLRDNORM) ? POLLIN : 0) | ((ev & POLLWRNORM) ? POLLOUT : 0);
        p[i * 3 + 2] = 0;
    }
    if ((r = __c4ix_sys(KS_POLL, (long)p, n, ms < 0 ? 0 - 1 : ms)) < 0) return fail(poll_cut(p, n) ? EINTR : EINVAL);
    for (i = 0; i < n; i++) {
        ev = fds[i].events;
        rev = fds[i].fd < 0 ? 0 : p[i * 3 + 2];
        out = rev & (POLLERR | POLLHUP | POLLNVAL);
        if (rev & POLLIN) out = out | (ev & (POLLIN | POLLRDNORM));
        if (rev & POLLOUT) out = out | (ev & (POLLOUT | POLLWRNORM));
        fds[i].revents = out;
    }
    return r;
}

int select(int n, fd_set *rd, fd_set *wr, fd_set *ex, struct timeval *tv) {
    long p[192]; int k, i, fd, ev, rev, ms, got;
    if (n < 0) return fail(EINVAL);
    if (n > FD_SETSIZE) n = FD_SETSIZE;
    ms = 0 - 1;
    if (tv) { if (tv->tv_sec < 0 || tv->tv_usec < 0) return fail(EINVAL); ms = timeval_ms(tv); }
    k = 0;
    for (fd = 0; fd < n; fd++) {
        ev = 0;
        if (rd && FD_ISSET(fd, rd)) ev = POLLIN;
        if (wr && FD_ISSET(fd, wr)) ev = ev | POLLOUT;
        if (ex && FD_ISSET(fd, ex) && !ev) ev = POLLIN | POLLOUT;   // only so a bad fd is EBADF
        if (ev) { p[k * 3] = fd; p[k * 3 + 1] = ev; p[k * 3 + 2] = 0; ++k; }
    }
    if (__c4ix_sys(KS_POLL, (long)p, k, ms) < 0) return fail(poll_cut(p, k) ? EINTR : EINVAL);
    for (i = 0; i < k; i++) if (p[i * 3 + 2] & POLLNVAL) return fail(EBADF);
    got = 0;
    for (i = 0; i < k; i++) {
        fd = p[i * 3];
        rev = p[i * 3 + 2];
        if (rd && FD_ISSET(fd, rd) && !(rev & (POLLIN | POLLHUP | POLLERR))) FD_CLR(fd, rd);
        else if (rd && FD_ISSET(fd, rd)) ++got;
        if (wr && FD_ISSET(fd, wr) && !(rev & (POLLOUT | POLLERR))) FD_CLR(fd, wr);
        else if (wr && FD_ISSET(fd, wr)) ++got;
    }
    if (ex) FD_ZERO(ex);
    return got;
}

// ---- fcntl, ioctl, gettimeofday ----

// fcntl's lock calls over SYS_FCNTL's five words (F7): SEEK_CUR and
// SEEK_END made a start from the file's beginning
static int lock_call(int fd, int cmd, struct flock *fl) {
    long w[5]; int r, base;
    struct stat st;
    if (!fl) return fail(EFAULT);
    base = 0;
    if (fl->l_whence == SEEK_CUR) { if ((base = lseek(fd, 0, SEEK_CUR)) < 0) return -1; }
    else if (fl->l_whence == SEEK_END) { if (fstat(fd, &st) < 0) return -1; base = (int)st.st_size; }
    else if (fl->l_whence != SEEK_SET) return fail(EINVAL);
    w[0] = fl->l_type; w[1] = 0; w[2] = base + fl->l_start; w[3] = fl->l_len; w[4] = 0;
    if (w[3] < 0) { w[2] = w[2] + w[3]; w[3] = 0 - w[3]; }
    while ((r = __c4ix_sys(KS_FCNTL, fd, cmd, (long)w)) == -4) ;   // EINTR's: again
    if (r < 0) return fail(r == -1 ? EBADF : 0 - r);
    if (cmd == F_GETLK) {
        fl->l_type = w[0];
        if (w[0] != F_UNLCK) { fl->l_whence = SEEK_SET; fl->l_start = w[2]; fl->l_len = w[3]; fl->l_pid = w[4]; }
    }
    return 0;
}
int fcntl(int fd, int cmd, ...) {
    va_list ap;
    va_list walk;
    long arg; int r;
    va_start(ap, cmd);
    walk = ap;
    arg = va_arg(walk, long);
    va_end(ap);
    if (cmd == F_DUPFD_CLOEXEC) {
        if ((r = __c4ix_sys(KS_FCNTL, fd, F_DUPFD, arg)) < 0) return fail(__c4ix_sys(KS_FCNTL, fd, 3, 0) < 0 ? EBADF : EMFILE);
        __c4ix_sys(KS_FCNTL, r, F_SETFD, 1);
        __libc_net_dup(fd, r);
        return r;
    }
    // record locks (F7): the kernel's, a range from the file's start
    if (cmd == F_SETLK || cmd == F_SETLKW || cmd == F_GETLK) return lock_call(fd, cmd, (struct flock *)arg);
    if (cmd < F_DUPFD || cmd > F_SETFL) return fail(EINVAL);
    if (cmd == F_DUPFD && (arg < 0 || arg >= NFD)) return fail(EINVAL);
    if ((r = __c4ix_sys(KS_FCNTL, fd, cmd, arg)) < 0)
        return fail(__c4ix_sys(KS_FCNTL, fd, 3, 0) < 0 ? EBADF : EMFILE);
    if (cmd == F_DUPFD) __libc_net_dup(fd, r);
    return r;
}

int __libc_tty_ioctl(int fd, int req, int *arg);   // posix.c

int ioctl(int fd, int req, ...) {
    va_list ap;
    va_list walk;
    int *arg, r;
    va_start(ap, req);
    walk = ap;
    arg = va_arg(walk, int *);
    va_end(ap);
    if (__c4ix_sys(KS_FCNTL, fd, 3, 0) < 0) return fail(EBADF);
    if (req == FIONBIO) { set_nonblocking(fd, *arg); return 0; }
    if (req == FIONREAD) {
        // a UDP socket's: the next datagram's bytes, as Linux says
        r = uavail(fd);
        *arg = r > 0 ? r : 0;
        return 0;
    }
    // a pty's: its termios, size, groups and the rest (posix.c)
    if ((r = __libc_tty_ioctl(fd, req, arg)) != 0 - 2) return r;
    // a Terminal's size, kept on its pipes (SYS_WINSZ); none elsewhere
    if (req == TIOCGWINSZ) {
        if ((r = __c4ix_sys(KS_WINSZ, 0, fd, 0)) <= 0) return fail(ENOTTY);
        ((struct winsize *)arg)->ws_row = r >> 16;
        ((struct winsize *)arg)->ws_col = r & 65535;
        ((struct winsize *)arg)->ws_xpixel = 0;
        ((struct winsize *)arg)->ws_ypixel = 0;
        return 0;
    }
    return fail(ENOTTY);
}

// the date where the machine has one, else the time since the boot (unix.c clock_gettime)
int gettimeofday(struct timeval *tv, struct timezone *tz) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    if (tv) { tv->tv_sec = ts.tv_sec; tv->tv_usec = ts.tv_nsec / 1000; }
    if (tz) { tz->tz_minuteswest = 0; tz->tz_dsttime = 0; }
    return 0;
}

// ---- addresses as text ----

int inet_aton(char *s, struct in_addr *out) {
    int a, k, v, n;
    a = 0;
    for (k = 0; k < 4; k++) {
        if (*s < '0' || *s > '9') return 0;
        v = 0; n = 0;
        while (*s >= '0' && *s <= '9' && n < 4) { v = v * 10 + (*s - '0'); ++s; ++n; }
        if (v > 255) return 0;
        a = (a << 8) | v;
        if (k < 3) { if (*s != '.') return 0; ++s; }
    }
    if (*s) return 0;
    if (out) out->s_addr = htonl(a);
    return 1;
}

in_addr_t inet_addr(char *s) {
    struct in_addr a;
    return inet_aton(s, &a) ? a.s_addr : INADDR_NONE;
}

static char *ip_text(int a, char *out) {
    sprintf(out, "%d.%d.%d.%d", (a >> 24) & 255, (a >> 16) & 255, (a >> 8) & 255, a & 255);
    return out;
}

char *inet_ntoa(struct in_addr a) {
    static char buf[INET_ADDRSTRLEN];
    return ip_text(ntohl(a.s_addr), buf);
}

int inet_pton(int af, char *s, void *out) {
    if (af != AF_INET) { errno = EAFNOSUPPORT; return 0 - 1; }
    return inet_aton(s, (struct in_addr *)out);
}

char *inet_ntop(int af, void *a, char *out, socklen_t n) {
    char buf[INET_ADDRSTRLEN];
    if (af != AF_INET) { errno = EAFNOSUPPORT; return 0; }
    ip_text(ntohl(((struct in_addr *)a)->s_addr), buf);
    if (strlen(buf) + 1 > n) { errno = ENOSPC; return 0; }
    strcpy(out, buf);
    return out;
}

// ---- IPv6's names (netinet/in.h): the constants and IN6_IS_ADDR_* ----
struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;
// WHAT 0: ::, 1: ::1, 2: ::ffff:a.b.c.d, 3: fe80::/10
int __c4ix_in6is(const struct in6_addr *a, int what) {
    int i, z;
    unsigned char *b;
    b = (unsigned char *) a->s6_addr;
    if (what == 3) return b[0] == 0xfe && (b[1] & 0xc0) == 0x80;
    z = 0;
    i = 0;
    while (i < (what == 2 ? 10 : 15)) { z = z | b[i]; ++i; }
    if (what == 2) return !z && b[10] == 0xff && b[11] == 0xff;
    return !z && b[15] == (what == 1 ? 1 : 0);
}

