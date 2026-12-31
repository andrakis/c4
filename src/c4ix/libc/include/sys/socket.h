// sys/socket.h -- BSD sockets over C4IX's network (src/c4ix/libc/net.c,
// docs/c4pc-network.md N5). AF_INET only: TCP (SOCK_STREAM), UDP
// (SOCK_DGRAM) and ICMP echo (SOCK_DGRAM or SOCK_RAW with IPPROTO_ICMP);
// and socketpair's AF_UNIX SOCK_STREAM pairs.
// Linux's numbers throughout, so a program's constants mean here what they
// mean there.

#ifndef __C4IX_SYS_SOCKET_H
#define __C4IX_SYS_SOCKET_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

typedef int socklen_t;
typedef unsigned short sa_family_t;

enum { AF_UNSPEC = 0, AF_UNIX = 1, AF_LOCAL = 1, AF_INET = 2, AF_INET6 = 10,
       PF_UNSPEC = 0, PF_UNIX = 1, PF_LOCAL = 1, PF_INET = 2, PF_INET6 = 10 };
// ... and macros of themselves, as glibc's are, for a program that asks
// #ifdef AF_INET6 (Dropbear's fake-rfc2553.h would make its own)
#define AF_UNSPEC AF_UNSPEC
#define AF_UNIX AF_UNIX
#define AF_LOCAL AF_LOCAL
#define AF_INET AF_INET
#define AF_INET6 AF_INET6
#define PF_UNSPEC PF_UNSPEC
#define PF_UNIX PF_UNIX
#define PF_LOCAL PF_LOCAL
#define PF_INET PF_INET
#define PF_INET6 PF_INET6
enum { SOCK_STREAM = 1, SOCK_DGRAM = 2, SOCK_RAW = 3,
       SOCK_RDM = 4, SOCK_SEQPACKET = 5, // Linux numbers; socket() refuses them
       SOCK_NONBLOCK = 2048,            // C4IX's O_NONBLOCK, as Linux's is its own
       SOCK_CLOEXEC = 524288 };
// (macros of themselves, for a program that asks #ifdef: Perl's Socket)
#define SOCK_STREAM SOCK_STREAM
#define SOCK_DGRAM SOCK_DGRAM
#define SOCK_RAW SOCK_RAW
#define SOCK_RDM SOCK_RDM
#define SOCK_SEQPACKET SOCK_SEQPACKET
#define SOCK_NONBLOCK SOCK_NONBLOCK
#define SOCK_CLOEXEC SOCK_CLOEXEC
// a socket's options (setsockopt, getsockopt): those not noted are kept
// and read back, and change nothing
enum { SOL_SOCKET = 1,
       SO_DEBUG = 1, SO_REUSEADDR = 2, SO_TYPE = 3, SO_ERROR = 4, SO_DONTROUTE = 5,
       SO_BROADCAST = 6, SO_SNDBUF = 7, SO_RCVBUF = 8, SO_KEEPALIVE = 9, SO_OOBINLINE = 10,
       SO_LINGER = 13, SO_REUSEPORT = 15, SO_RCVLOWAT = 18, SO_SNDLOWAT = 19,
       SO_BINDTODEVICE = 25, SO_RCVBUFFORCE = 33,
       SO_RCVTIMEO = 20,                // honoured: recv, recvfrom, accept
       SO_SNDTIMEO = 21,                // honoured: send, sendto, connect
       SO_ACCEPTCONN = 30 };
#define SOL_SOCKET SOL_SOCKET
#define SO_DEBUG SO_DEBUG
#define SO_REUSEADDR SO_REUSEADDR
#define SO_TYPE SO_TYPE
#define SO_ERROR SO_ERROR
#define SO_DONTROUTE SO_DONTROUTE
#define SO_BROADCAST SO_BROADCAST
#define SO_SNDBUF SO_SNDBUF
#define SO_RCVBUF SO_RCVBUF
#define SO_KEEPALIVE SO_KEEPALIVE
#define SO_OOBINLINE SO_OOBINLINE
#define SO_LINGER SO_LINGER
#define SO_REUSEPORT SO_REUSEPORT
#define SO_RCVLOWAT SO_RCVLOWAT
#define SO_SNDLOWAT SO_SNDLOWAT
#define SO_BINDTODEVICE SO_BINDTODEVICE
#define SO_RCVBUFFORCE SO_RCVBUFFORCE
#define SO_RCVTIMEO SO_RCVTIMEO
#define SO_SNDTIMEO SO_SNDTIMEO
#define SO_ACCEPTCONN SO_ACCEPTCONN
enum { MSG_OOB = 1, MSG_PEEK = 2,       // MSG_PEEK: EOPNOTSUPP
       MSG_DONTROUTE = 4, MSG_TRUNC = 32, MSG_DONTWAIT = 64, MSG_EOR = 128,
       MSG_WAITALL = 256, MSG_NOSIGNAL = 16384 };
#define MSG_OOB MSG_OOB
#define MSG_PEEK MSG_PEEK
#define MSG_DONTROUTE MSG_DONTROUTE
#define MSG_TRUNC MSG_TRUNC
#define MSG_DONTWAIT MSG_DONTWAIT
#define MSG_EOR MSG_EOR
#define MSG_WAITALL MSG_WAITALL
#define MSG_NOSIGNAL MSG_NOSIGNAL
enum { SHUT_RD = 0, SHUT_WR = 1, SHUT_RDWR = 2 };
#define SHUT_RD SHUT_RD
#define SHUT_WR SHUT_WR
#define SHUT_RDWR SHUT_RDWR
enum { SOMAXCONN = 32 };                // the kernel's BACKLOG
#define SOMAXCONN SOMAXCONN

// sa_data is as long as struct sockaddr_in needs: 14 at 32 bits, 22 at 64
struct sockaddr {
    sa_family_t sa_family;
    char sa_data[2 * sizeof(int) + 6];
};
struct sockaddr_storage {
    sa_family_t ss_family;
    char __ss_pad[126];
};
struct linger { int l_onoff; int l_linger; };

#ifndef __C4IX_IOVEC
#define __C4IX_IOVEC 1
struct iovec { void *iov_base; size_t iov_len; };
#endif
struct msghdr {
    void *msg_name;             // a struct sockaddr_in, or 0
    socklen_t msg_namelen;
    struct iovec *msg_iov;
    int msg_iovlen;
    void *msg_control;          // none here: msg_controllen comes back 0
    socklen_t msg_controllen;
    int msg_flags;
};

int socket(int domain, int type, int protocol);
// two connected ends, sv[0] and sv[1]: AF_UNIX (AF_LOCAL) SOCK_STREAM alone,
// with SOCK_NONBLOCK and SOCK_CLOEXEC (the kernel's two pipes, plan-socketpair)
int socketpair(int domain, int type, int protocol, int *sv);
int bind(int fd, struct sockaddr *addr, socklen_t len);
int listen(int fd, int backlog);
int accept(int fd, struct sockaddr *addr, socklen_t *len);
int accept4(int fd, struct sockaddr *addr, socklen_t *len, int flags);
int connect(int fd, struct sockaddr *addr, socklen_t len);
ssize_t send(int fd, const void *buf, size_t n, int flags);
ssize_t recv(int fd, void *buf, size_t n, int flags);
ssize_t sendto(int fd, const void *buf, size_t n, int flags, struct sockaddr *to, socklen_t tolen);
ssize_t recvfrom(int fd, void *buf, size_t n, int flags, struct sockaddr *from, socklen_t *fromlen);
ssize_t sendmsg(int fd, const struct msghdr *m, int flags);
ssize_t recvmsg(int fd, struct msghdr *m, int flags);
int shutdown(int fd, int how);
int getsockname(int fd, struct sockaddr *addr, socklen_t *len);
int getpeername(int fd, struct sockaddr *addr, socklen_t *len);
int setsockopt(int fd, int level, int opt, const void *val, socklen_t len);
int getsockopt(int fd, int level, int opt, void *val, socklen_t *len);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
