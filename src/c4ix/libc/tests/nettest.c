// nettest -- libc's BSD sockets (N5, docs/c4pc-network.md): byte order
// and addresses as text; TCP over loopback with a child that echoes;
// connect's and bind's errors; a connect that does not wait, with poll and
// SO_ERROR; select and SO_RCVTIMEO; UDP, connected and not; ICMP echo,
// SOCK_DGRAM and SOCK_RAW; accept with no fd free (EMFILE, the connection
// kept); fcntl and FD_CLOEXEC across an exec; and the
// names: getaddrinfo, getnameinfo, the services. Its output is compared
// with nettest.txt (libjs/tests/test-libjs.sh, test-c4ix-smp.sh), and
// every line says what it checks; nothing it prints depends on the ports
// it is given or the machine's address.
//
//   nettest                     the test
//   nettest serve FD            what the test execs: takes one connection on
//                               listener FD, says "peer A.B.C.D", echoes,
//                               says "bye" at the end, exits 0
//   nettest fd N                exits 1 if descriptor N is open, else 0
//   nettest get HOST PORT PATH  HTTP/1.0's GET, through getaddrinfo, connect,
//                               send and recv only: the body to stdout, exit 0
//                               on a 200 (test-c4pc-outside.sh)
//
// c4lc as C4IX's programs are built compiles '\r' as 10: a CR is written 13.

#include <stdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

char *self = "/bin/nettest";

static char *ename(int e) {
    if (e == 0) return "0";
    if (e == EAGAIN) return "EAGAIN";
    if (e == EBADF) return "EBADF";
    if (e == EINVAL) return "EINVAL";
    if (e == EPIPE) return "EPIPE";
    if (e == ENOTTY) return "ENOTTY";
    if (e == ENOTSOCK) return "ENOTSOCK";
    if (e == EDESTADDRREQ) return "EDESTADDRREQ";
    if (e == EMSGSIZE) return "EMSGSIZE";
    if (e == ENOPROTOOPT) return "ENOPROTOOPT";
    if (e == EPROTONOSUPPORT) return "EPROTONOSUPPORT";
    if (e == EOPNOTSUPP) return "EOPNOTSUPP";
    if (e == EAFNOSUPPORT) return "EAFNOSUPPORT";
    if (e == EADDRINUSE) return "EADDRINUSE";
    if (e == EADDRNOTAVAIL) return "EADDRNOTAVAIL";
    if (e == ECONNRESET) return "ECONNRESET";
    if (e == EISCONN) return "EISCONN";
    if (e == ENOTCONN) return "ENOTCONN";
    if (e == ETIMEDOUT) return "ETIMEDOUT";
    if (e == ECONNREFUSED) return "ECONNREFUSED";
    if (e == EALREADY) return "EALREADY";
    if (e == EINPROGRESS) return "EINPROGRESS";
    if (e == EMFILE) return "EMFILE";
    return "another";
}

// R, and errno's name if R is -1
static void said(char *what, int r) {
    if (r < 0) printf("%s: -1 %s\n", what, ename(errno));
    else printf("%s: %d\n", what, r);
}

static void lo(struct sockaddr_in *a, int port) {
    memset((char *)a, 0, sizeof(struct sockaddr_in));
    a->sin_family = AF_INET;
    a->sin_port = htons(port);
    a->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
}

static int port_of(int fd) {
    struct sockaddr_in a;
    socklen_t n;
    n = sizeof(struct sockaddr_in);
    if (getsockname(fd, (struct sockaddr *)&a, &n) < 0) return 0 - 1;
    return ntohs(a.sin_port);
}

static int ms_now() { struct timeval tv; gettimeofday(&tv, 0); return tv.tv_sec * 1000 + tv.tv_usec / 1000; }

// a program run as a child, vfork and execve as Busybox's NOMMU code has it
static int run(char **argv) {
    int pid, st;
    fflush(stdout);
    pid = vfork();
    if (pid == 0) { execve(self, argv, 0); _exit(127); }
    if (pid < 0) return 0 - 1;
    return pid;
}
static int reap(int pid) {
    int st;
    st = 0;
    if (waitpid(pid, &st, 0) != pid) return 0 - 1;
    return WEXITSTATUS(st);
}

// ---- nettest serve FD ----
static int serve(int lfd) {
    struct sockaddr_in peer;
    socklen_t n;
    char buf[256], line[64];
    int c, r;
    n = sizeof(struct sockaddr_in);
    if ((c = accept(lfd, (struct sockaddr *)&peer, &n)) < 0) return 2;
    close(lfd);
    sprintf(line, "peer %s\n", inet_ntoa(peer.sin_addr));
    if (send(c, line, strlen(line), 0) != strlen(line)) return 3;
    while ((r = recv(c, buf, 256, 0)) > 0)
        if (send(c, buf, r, 0) != r) return 4;
    if (r < 0) return 5;
    send(c, "bye\n", 4, 0);
    close(c);
    return 0;
}

// ---- nettest get HOST PORT PATH ----
static int get(char *host, char *port, char *path) {
    struct addrinfo hints, *res, *ai;
    char req[512], *buf, *body, *p;
    int fd, r, n, cap, k;
    memset((char *)&hints, 0, sizeof(struct addrinfo));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if ((r = getaddrinfo(host, port, &hints, &res))) { fprintf(stderr, "nettest: %s: %s\n", host, gai_strerror(r)); return 2; }
    fd = 0 - 1;
    for (ai = res; ai; ai = ai->ai_next) {
        if ((fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol)) < 0) continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = 0 - 1;
    }
    freeaddrinfo(res);
    if (fd < 0) { fprintf(stderr, "nettest: %s port %s: %s\n", host, port, strerror(errno)); return 3; }
    sprintf(req, "GET %s HTTP/1.0%c\nHost: %s%c\nConnection: close%c\n%c\n", path, 13, host, 13, 13, 13);
    if (send(fd, req, strlen(req), 0) != strlen(req)) { fprintf(stderr, "nettest: send: %s\n", strerror(errno)); return 4; }
    cap = 65536; n = 0;
    buf = malloc(cap + 1);
    while ((r = recv(fd, buf + n, cap - n, 0)) > 0) {
        n = n + r;
        if (n == cap) { cap = cap * 2; buf = realloc(buf, cap + 1); }
    }
    if (r < 0) { fprintf(stderr, "nettest: recv: %s\n", strerror(errno)); return 5; }
    close(fd);
    buf[n] = 0;
    // the headers end at an empty line, CRLF's or a bare LF's
    body = 0;
    for (k = 0; k + 1 < n && !body; k++) {
        if (buf[k] == 10 && buf[k + 1] == 10) body = buf + k + 2;
        else if (k + 3 < n && buf[k] == 13 && buf[k + 1] == 10 && buf[k + 2] == 13 && buf[k + 3] == 10) body = buf + k + 4;
    }
    if (!body) { fprintf(stderr, "nettest: no headers' end\n"); return 6; }
    write(1, body, n - (body - buf));
    p = strchr(buf, ' ');
    return p && !strncmp(p + 1, "200", 3) ? 0 : 7;
}

// ---- the test ----

static void bytes_and_text() {
    struct in_addr a;
    char buf[INET_ADDRSTRLEN];
    unsigned char *b;
    unsigned int v;
    printf("htons 0x1234: 0x%x\n", htons(4660));
    printf("htonl 0x0a040002: 0x%x\n", htonl(168034306));
    printf("ntohs(htons(80)): %d\n", ntohs(htons(80)));
    v = htonl(168034306);
    b = (unsigned char *)&v;
    printf("network order in memory: %d %d %d %d\n", b[0], b[1], b[2], b[3]);
    printf("inet_aton 10.4.0.2: %d, %s\n", inet_aton("10.4.0.2", &a), inet_ntoa(a));
    printf("inet_aton 1.2.3: %d\n", inet_aton("1.2.3", &a));
    printf("inet_aton 1.2.3.256: %d\n", inet_aton("1.2.3.256", &a));
    printf("inet_addr 255.255.255.255 is INADDR_NONE: %d\n", inet_addr("255.255.255.255") == INADDR_NONE);
    printf("inet_pton 192.168.1.202: %d", inet_pton(AF_INET, "192.168.1.202", &a));
    printf(", inet_ntop: %s\n", inet_ntop(AF_INET, &a, buf, INET_ADDRSTRLEN));
    errno = 0;
    printf("inet_pton AF_INET6: %d %s\n", inet_pton(AF_INET6, "::1", &a), ename(errno));
    errno = 0;
    printf("inet_ntop into 4 bytes: %s\n", inet_ntop(AF_INET, &a, buf, 4) ? "fits" : "too short");
}

static void socket_errors() {
    struct sockaddr_in a;
    socklen_t n;
    said("socket AF_INET6", socket(AF_INET6, SOCK_STREAM, 0));
    said("socket SOCK_STREAM with IPPROTO_UDP", socket(AF_INET, SOCK_STREAM, IPPROTO_UDP));
    n = sizeof(struct sockaddr_in);
    said("getsockname of the console", getsockname(0, (struct sockaddr *)&a, &n));
    said("getsockname of fd 50", getsockname(50, (struct sockaddr *)&a, &n));
    said("listen on fd 50", listen(50, 1));
    said("send on the console", send(1, "x", 1, 0));
}

static void tcp() {
    struct sockaddr_in a, b;
    socklen_t n;
    int l, l2, c, port, pid, k, r, v, got;
    char buf[64], fdarg[16];
    char *argv[4];

    l = socket(AF_INET, SOCK_STREAM, 0);
    v = 1;
    said("SO_REUSEADDR", setsockopt(l, SOL_SOCKET, SO_REUSEADDR, &v, sizeof(int)));
    lo(&a, 0);
    said("bind 127.0.0.1, any port", bind(l, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    port = port_of(l);
    printf("getsockname: a port given: %d\n", port > 0);
    said("bind again", bind(l, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    said("listen", listen(l, 4));
    n = sizeof(int);
    getsockopt(l, SOL_SOCKET, SO_ACCEPTCONN, &v, &n);
    printf("SO_ACCEPTCONN: %d\n", v);
    getsockopt(l, SOL_SOCKET, SO_TYPE, &v, &n);
    printf("SO_TYPE is SOCK_STREAM: %d\n", v == SOCK_STREAM);

    l2 = socket(AF_INET, SOCK_STREAM, 0);
    lo(&b, port);
    said("bind a second socket to its port", bind(l2, (struct sockaddr *)&b, sizeof(struct sockaddr_in)));
    b.sin_addr.s_addr = htonl(168364297);       // 10.9.9.9, no address of this machine's
    b.sin_port = 0;
    said("bind 10.9.9.9", bind(l2, (struct sockaddr *)&b, sizeof(struct sockaddr_in)));
    b.sin_family = AF_INET6;
    said("bind an AF_INET6 address", bind(l2, (struct sockaddr *)&b, sizeof(struct sockaddr_in)));
    said("bind a short address", bind(l2, (struct sockaddr *)&b, 4));
    close(l2);

    // the child takes the connection on L, which it gets across the exec
    sprintf(fdarg, "%d", l);
    argv[0] = "nettest"; argv[1] = "serve"; argv[2] = fdarg; argv[3] = 0;
    pid = run(argv);
    close(l);

    c = socket(AF_INET, SOCK_STREAM, 0);
    lo(&a, port);
    said("connect", connect(c, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    said("connect again", connect(c, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    n = sizeof(struct sockaddr_in);
    getpeername(c, (struct sockaddr *)&b, &n);
    printf("getpeername: the listener's port: %d, %s\n", ntohs(b.sin_port) == port, inet_ntoa(b.sin_addr));
    n = sizeof(struct sockaddr_in);
    getsockname(c, (struct sockaddr *)&b, &n);
    printf("getsockname: %s, a port of its own: %d\n", inet_ntoa(b.sin_addr), ntohs(b.sin_port) != port && ntohs(b.sin_port) > 0);
    v = 1;
    said("TCP_NODELAY", setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &v, sizeof(int)));
    // the greeting, then an echo
    got = 0;
    while (got < 15 && (r = recv(c, buf + got, 15 - got, 0)) > 0) got = got + r;
    buf[got] = 0;
    printf("the child says: %s", buf);
    said("send hello", send(c, "hello", 5, 0));
    got = 0;
    while (got < 5 && (r = recv(c, buf + got, 64 - got, 0)) > 0) got = got + r;
    buf[got] = 0;
    printf("echoed: %s\n", buf);
    // sendmsg's two pieces, recvmsg's two
    {
        struct iovec iv[2];
        struct msghdr m;
        char x[3], y[8];
        memset((char *)&m, 0, sizeof(struct msghdr));
        iv[0].iov_base = "abc"; iv[0].iov_len = 3;
        iv[1].iov_base = "defgh"; iv[1].iov_len = 5;
        m.msg_iov = iv; m.msg_iovlen = 2;
        said("sendmsg of 3 and 5", sendmsg(c, &m, 0));
        iv[0].iov_base = x; iv[0].iov_len = 3;
        iv[1].iov_base = y; iv[1].iov_len = 5;      // 8 in all: MSG_WAITALL waits for all of it
        got = 0;
        k = 0;
        while (got < 8 && k++ < 8) {
            r = recvmsg(c, &m, MSG_WAITALL);
            if (r <= 0) break;
            got = got + r;
        }
        y[5] = 0;
        printf("recvmsg: %d, %c%c%c then %s\n", got, x[0], x[1], x[2], y);
    }
    said("shutdown SHUT_WR", shutdown(c, SHUT_WR));
    said("send after it", send(c, "x", 1, MSG_NOSIGNAL));
    got = 0;
    while ((r = recv(c, buf + got, 63 - got, 0)) > 0) got = got + r;
    buf[got] = 0;
    printf("then: %s", buf);
    said("and at the end, recv", r);
    close(c);
    printf("the child: %d\n", reap(pid));
}

static void nonblocking() {
    struct sockaddr_in a, b;
    struct pollfd p[2];
    struct timeval tv;
    fd_set rd;
    socklen_t n;
    int l, s, s2, c, port, closed, v, r, t0, t;
    char buf[16];

    // a port nobody listens on
    s = socket(AF_INET, SOCK_STREAM, 0);
    lo(&a, 0);
    bind(s, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    closed = port_of(s);
    close(s);
    s = socket(AF_INET, SOCK_STREAM, 0);
    lo(&a, closed);
    said("connect to a port nobody listens on", connect(s, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    close(s);

    l = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    lo(&a, 0);
    bind(l, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    port = port_of(l);
    listen(l, 4);
    said("F_SETFL O_NONBLOCK on the listener", fcntl(l, F_SETFL, fcntl(l, F_GETFL) | O_NONBLOCK));
    printf("F_GETFL has O_NONBLOCK: %d\n", (fcntl(l, F_GETFL) & O_NONBLOCK) != 0);
    printf("F_GETFD (SOCK_CLOEXEC): %d\n", fcntl(l, F_GETFD));
    said("accept, none waiting", accept(l, 0, 0));

    s = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    lo(&a, port);
    said("connect, not waiting", connect(s, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    p[0].fd = s; p[0].events = POLLOUT; p[0].revents = 0;
    r = poll(p, 1, 5000);
    printf("poll: %d, POLLOUT %d\n", r, (p[0].revents & POLLOUT) != 0);
    n = sizeof(int);
    said("SO_ERROR", getsockopt(s, SOL_SOCKET, SO_ERROR, &v, &n));
    printf("SO_ERROR's value: %s\n", ename(v));
    said("connect once made", connect(s, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    p[0].fd = l; p[0].events = POLLIN; p[0].revents = 0;
    poll(p, 1, 5000);
    n = sizeof(struct sockaddr_in);
    c = accept(l, (struct sockaddr *)&b, &n);
    printf("accept: %d, its peer the connecting socket: %d\n", c >= 0, ntohs(b.sin_port) == port_of(s));
    said("recv MSG_DONTWAIT, nothing yet", recv(c, buf, 16, MSG_DONTWAIT));
    said("recv on the socket that does not wait", recv(s, buf, 16, 0));

    // select: nothing within 50 ms, then the byte sent
    FD_ZERO(&rd); FD_SET(c, &rd);
    tv.tv_sec = 0; tv.tv_usec = 50000;
    said("select, 50 ms", select(c + 1, &rd, 0, 0, &tv));
    send(s, "z", 1, 0);
    FD_ZERO(&rd); FD_SET(c, &rd); FD_SET(l, &rd);
    tv.tv_sec = 5; tv.tv_usec = 0;
    r = select((c > l ? c : l) + 1, &rd, 0, 0, &tv);
    printf("select, once sent: %d, the connection %d, the listener %d\n", r, FD_ISSET(c, &rd) != 0, FD_ISSET(l, &rd) != 0);
    v = 0;
    said("FIONREAD", ioctl(c, FIONREAD, &v));
    printf("FIONREAD's count: %d\n", v);
    r = recv(c, buf, 16, 0);
    printf("recv: %d %c\n", r, buf[0]);

    // SO_RCVTIMEO: 100 ms, then EAGAIN
    tv.tv_sec = 0; tv.tv_usec = 100000;
    said("SO_RCVTIMEO 100 ms", setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(struct timeval)));
    t0 = ms_now();
    said("recv with it", recv(c, buf, 16, 0));
    t = ms_now() - t0;
    printf("waited 80 ms or more: %d\n", t >= 80);
    n = sizeof(struct timeval);
    getsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, &n);
    printf("SO_RCVTIMEO read back: %d s %d us\n", tv.tv_sec, tv.tv_usec);
    n = sizeof(int);
    said("SO_KEEPALIVE", getsockopt(c, SOL_SOCKET, SO_KEEPALIVE, &v, &n));
    said("an option there is not", setsockopt(c, SOL_SOCKET, 99, &v, sizeof(int)));

    // its peer gone with a byte not read, so the connection reset: a write
    // that does not wait says so, not EAGAIN (a server would try for ever)
    said("write to the peer", write(s, "u", 1));
    p[0].fd = c; p[0].events = POLLIN; p[0].revents = 0;
    poll(p, 1, 5000);
    close(c);
    p[0].fd = s; p[0].events = POLLIN; p[0].revents = 0;
    r = poll(p, 1, 5000);
    printf("poll, the peer gone: %d, POLLERR %d\n", r, (p[0].revents & POLLERR) != 0);
    said("write once reset", write(s, "v", 1));
    close(s);

    // refused, not waiting: poll's POLLERR, then SO_ERROR once
    s2 = socket(AF_INET, SOCK_STREAM, 0);
    v = 1;
    said("FIONBIO 1", ioctl(s2, FIONBIO, &v));
    lo(&a, closed);
    said("connect to nobody, not waiting", connect(s2, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    p[0].fd = s2; p[0].events = POLLOUT; p[0].revents = 0;
    p[1].fd = 0 - 1; p[1].events = POLLIN; p[1].revents = 0;
    r = poll(p, 2, 5000);
    printf("poll: %d, POLLERR %d, the -1 entry %d\n", r, (p[0].revents & POLLERR) != 0, p[1].revents);
    n = sizeof(int);
    getsockopt(s2, SOL_SOCKET, SO_ERROR, &v, &n);
    printf("SO_ERROR: %s\n", ename(v));
    getsockopt(s2, SOL_SOCKET, SO_ERROR, &v, &n);
    printf("SO_ERROR again: %s\n", ename(v));
    close(s2);
    close(l);
    p[0].fd = l; p[0].events = POLLIN; p[0].revents = 0;
    poll(p, 1, 0);
    printf("poll of a closed fd: POLLNVAL %d\n", (p[0].revents & POLLNVAL) != 0);
}

// accept with no fd free: EMFILE, POSIX's, and the connection left on the
// listener's queue -- not taken and closed, which reset its client (httpd
// out of fds under hload). What the client sent is there for the accept
// once an fd is closed, and the answer reaches it
static void nofds() {
    struct sockaddr_in a;
    struct pollfd p;
    int l, c, s, port, k, n, fill[64];
    char buf[16];
    l = socket(AF_INET, SOCK_STREAM, 0);
    lo(&a, 0);
    bind(l, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    port = port_of(l);
    listen(l, 4);
    c = socket(AF_INET, SOCK_STREAM, 0);
    lo(&a, port);
    said("no fds: connect", connect(c, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    said("... and send", send(c, "ping", 4, 0));
    n = 0;
    while (n < 64 && (fill[n] = dup(l)) >= 0) ++n;
    printf("... every fd taken: %d\n", n > 0 && n < 64);
    said("... accept", accept(l, 0, 0));
    fcntl(l, F_SETFL, O_NONBLOCK);
    said("... again, not waiting", accept(l, 0, 0));
    fcntl(l, F_SETFL, 0);
    p.fd = l; p.events = POLLIN; p.revents = 0;
    printf("... the listener still has it: poll %d\n", poll(&p, 1, 0));
    --n;
    close(fill[n]);
    // (gone from the queue, an accept would wait for ever)
    p.revents = 0;
    s = poll(&p, 1, 2000) == 1 ? accept(l, 0, 0) : 0 - 1;
    printf("... one closed, accept: %d\n", s >= 0);
    k = recv(s, buf, 15, 0);
    buf[k > 0 ? k : 0] = 0;
    printf("... what was sent: %d %s\n", k, buf);
    said("... the answer", send(s, "pong", 4, 0));
    k = recv(c, buf, 15, 0);
    buf[k > 0 ? k : 0] = 0;
    printf("... the client has it, no reset: %d %s %s\n", k, buf, k < 0 ? ename(errno) : "0");
    while (n > 0) { --n; close(fill[n]); }
    close(s); close(c); close(l);
}

static void udp() {
    struct sockaddr_in a, from;
    struct pollfd pf;
    socklen_t n;
    int u1, u2, u3, p1, p2, r, v;
    char buf[2048];

    u1 = socket(AF_INET, SOCK_DGRAM, 0);
    lo(&a, 0);
    bind(u1, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    p1 = port_of(u1);
    u2 = socket(AF_INET, SOCK_DGRAM, 0);
    lo(&a, p1);
    said("sendto, unbound", sendto(u2, "ping", 4, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    p2 = port_of(u2);
    printf("bound by it: %d\n", p2 > 0);
    n = sizeof(struct sockaddr_in);
    r = recvfrom(u1, buf, 2048, 0, (struct sockaddr *)&from, &n);
    buf[r > 0 ? r : 0] = 0;
    printf("recvfrom: %d %s, from %s, its port: %d\n", r, buf, inet_ntoa(from.sin_addr), ntohs(from.sin_port) == p2);
    said("send, no peer", send(u2, "x", 1, 0));
    said("sendto 2000 bytes", sendto(u2, buf, 2000, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    said("recv MSG_DONTWAIT, none", recv(u1, buf, 16, MSG_DONTWAIT));

    // connected: write and read, and only the peer heard
    lo(&a, p2);
    said("connect u1 to u2", connect(u1, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    n = sizeof(struct sockaddr_in);
    getpeername(u1, (struct sockaddr *)&from, &n);
    printf("getpeername: u2's port: %d\n", ntohs(from.sin_port) == p2);
    said("write", write(u1, "pong", 4));
    r = read(u2, buf, 16);
    buf[r > 0 ? r : 0] = 0;
    printf("read: %d %s\n", r, buf);
    u3 = socket(AF_INET, SOCK_DGRAM, 0);
    lo(&a, p1);
    sendto(u3, "stranger", 8, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    lo(&a, p1);
    sendto(u2, "0123456789", 10, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    // loopback's datagrams go round when the kernel next looks: waited for
    pf.fd = u1; pf.events = POLLIN; pf.revents = 0;
    poll(&pf, 1, 2000);
    v = 0;
    ioctl(u1, FIONREAD, &v);
    printf("FIONREAD, the peer's datagram only: %d\n", v);
    said("recv into 4 bytes", recv(u1, buf, 4, 0));
    sendto(u2, "0123456789", 10, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in));
    said("recv into 4, MSG_TRUNC", recv(u1, buf, 4, MSG_TRUNC));
    said("recv MSG_DONTWAIT, the stranger's dropped", recv(u1, buf, 16, MSG_DONTWAIT));
    a.sin_family = AF_UNSPEC;
    said("connect AF_UNSPEC", connect(u1, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    n = sizeof(struct sockaddr_in);
    said("getpeername after it", getpeername(u1, (struct sockaddr *)&from, &n));
    said("shutdown UDP", shutdown(u1, SHUT_RDWR));
    said("listen UDP", listen(u1, 1));
    close(u1); close(u2); close(u3);
}

// ICMP echo to 127.0.0.1: SOCK_DGRAM's ident is the socket's; SOCK_RAW's
// reply comes after an IPv4 header
static void icmp() {
    struct sockaddr_in a, from;
    struct timeval tv;
    socklen_t n;
    char m[64], r[128];
    int s, k, got;
    for (k = 0; k < 64; k++) m[k] = k;
    m[0] = 8; m[1] = 0; m[2] = 0; m[3] = 0; m[4] = 0; m[5] = 0; m[6] = 0; m[7] = 1;
    lo(&a, 0);
    tv.tv_sec = 2; tv.tv_usec = 0;

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(struct timeval));
    said("ICMP SOCK_DGRAM echo", sendto(s, m, 64, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    n = sizeof(struct sockaddr_in);
    got = recvfrom(s, r, 128, 0, (struct sockaddr *)&from, &n);
    printf("reply: %d bytes, type %d, from %s, the ident its port: %d, seq %d\n", got, r[0],
           inet_ntoa(from.sin_addr), (((r[4] & 255) << 8) | (r[5] & 255)) == port_of(s), r[7]);
    close(s);

    s = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(struct timeval));
    m[4] = 18; m[5] = 52; m[7] = 2;
    said("ICMP SOCK_RAW echo", sendto(s, m, 64, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    got = recv(s, r, 128, 0);
    printf("reply: %d bytes, IPv4 %d, protocol %d, type %d, ident %d, seq %d\n", got, (r[0] & 255) == 69, r[9],
           r[20], ((r[24] & 255) << 8) | (r[25] & 255), r[27]);
    // moved as Busybox's ping moves it (xmove_fd: dup2, then close), it
    // is still raw: a socket's options go with the descriptor
    k = dup2(s, 30);
    close(s);
    m[7] = 3;
    said("ICMP SOCK_RAW echo after dup2", sendto(k, m, 64, 0, (struct sockaddr *)&a, sizeof(struct sockaddr_in)));
    got = recv(k, r, 128, 0);
    printf("reply: %d bytes, IPv4 %d, seq %d\n", got, (r[0] & 255) == 69, r[27]);
    s = fcntl(k, F_DUPFD, 31);
    close(k);
    n = sizeof(int);
    getsockopt(s, SOL_SOCKET, SO_TYPE, &got, &n);
    printf("F_DUPFD of it: SOCK_RAW %d\n", got == SOCK_RAW);
    close(s);
}

static void fds() {
    int p[2], d, pid;
    char arg[16];
    char *argv[4];
    pipe(p);
    printf("F_GETFD: %d\n", fcntl(p[0], F_GETFD));
    said("F_SETFD FD_CLOEXEC", fcntl(p[0], F_SETFD, FD_CLOEXEC));
    printf("F_GETFD: %d\n", fcntl(p[0], F_GETFD));
    d = fcntl(p[1], F_DUPFD, 20);
    printf("F_DUPFD 20: 20 or more: %d\n", d >= 20);
    said("F_GETFL of a bad fd", fcntl(60, F_GETFL));
    said("ioctl TCGETS", ioctl(0, 21505, &d));
    argv[0] = "nettest"; argv[1] = "fd"; argv[2] = arg; argv[3] = 0;
    sprintf(arg, "%d", p[0]);
    pid = run(argv);
    printf("after exec, FD_CLOEXEC's open: %d\n", reap(pid));
    sprintf(arg, "%d", p[1]);
    pid = run(argv);
    printf("after exec, the other end open: %d\n", reap(pid));
    close(p[0]); close(p[1]); close(d);
}

// sethostname: gethostname and uname say it; a blank or an empty one is
// EINVAL and changes nothing. The machine's own name is put back
static void hostname_checks() {
    char was[68], now[68];
    struct utsname u;
    int r;
    gethostname(was, 68);
    r = sethostname("nettest-host", 12);
    gethostname(now, 68);
    uname(&u);
    printf("sethostname: %d %s, uname %s %s\n", r, now, u.sysname, u.nodename);
    errno = 0;
    r = sethostname("a b", 3);
    printf("sethostname with a blank: %d %s\n", r, errno == EINVAL ? "EINVAL" : strerror(errno));
    r = sethostname("", 0);
    gethostname(now, 68);
    printf("sethostname empty: %d, still %s\n", r, now);
    r = gethostname(now, 4);
    printf("gethostname into 4 bytes: %d\n", r);
    sethostname(was, strlen(was));
    gethostname(now, 68);
    printf("put back: %d\n", !strcmp(now, was));
}

static void names() {
    struct addrinfo hints, *res, *ai;
    struct sockaddr_in a;
    struct servent *se;
    struct protoent *pe;
    struct hostent *he;
    char host[64], serv[32];
    int r, k;

    memset((char *)&hints, 0, sizeof(struct addrinfo));
    hints.ai_socktype = SOCK_STREAM;
    r = getaddrinfo("127.0.0.1", "80", &hints, &res);
    printf("getaddrinfo 127.0.0.1 80: %d", r);
    for (ai = res; ai; ai = ai->ai_next)
        printf(", %s:%d stream %d tcp %d", inet_ntoa(((struct sockaddr_in *)ai->ai_addr)->sin_addr),
               ntohs(((struct sockaddr_in *)ai->ai_addr)->sin_port), ai->ai_socktype == SOCK_STREAM, ai->ai_protocol == IPPROTO_TCP);
    printf("\n");
    freeaddrinfo(res);
    hints.ai_socktype = 0;
    hints.ai_flags = AI_CANONNAME;
    r = getaddrinfo("localhost", "http", &hints, &res);
    k = 0;
    for (ai = res; ai; ai = ai->ai_next) ++k;
    printf("getaddrinfo localhost http: %d, %d results, %s:%d, named %s\n", r, k,
           inet_ntoa(((struct sockaddr_in *)res->ai_addr)->sin_addr), ntohs(((struct sockaddr_in *)res->ai_addr)->sin_port), res->ai_canonname);
    freeaddrinfo(res);
    hints.ai_flags = AI_PASSIVE;
    hints.ai_socktype = SOCK_DGRAM;
    r = getaddrinfo(0, "5353", &hints, &res);
    printf("getaddrinfo passive 5353: %d, %s:%d dgram %d\n", r, inet_ntoa(((struct sockaddr_in *)res->ai_addr)->sin_addr),
           ntohs(((struct sockaddr_in *)res->ai_addr)->sin_port), res->ai_socktype == SOCK_DGRAM);
    freeaddrinfo(res);
    hints.ai_flags = AI_NUMERICHOST;
    hints.ai_socktype = 0;
    printf("getaddrinfo no.such.name, AI_NUMERICHOST: %s\n", gai_strerror(getaddrinfo("no.such.name", "80", &hints, &res)));
    hints.ai_flags = AI_NUMERICSERV;
    printf("getaddrinfo 127.0.0.1 http, AI_NUMERICSERV: %s\n", gai_strerror(getaddrinfo("127.0.0.1", "http", &hints, &res)));
    hints.ai_flags = 0;
    printf("getaddrinfo 127.0.0.1 nosuchservice: %s\n", gai_strerror(getaddrinfo("127.0.0.1", "nosuchservice", &hints, &res)));
    hints.ai_family = AF_INET6;
    printf("getaddrinfo AF_INET6: %s\n", gai_strerror(getaddrinfo("127.0.0.1", "80", &hints, &res)));
    hints.ai_family = AF_UNSPEC;
    res = 0;
    r = getaddrinfo("no.such.name.invalid", "80", &hints, &res);
    printf("getaddrinfo no.such.name.invalid: fails %d, no list %d\n", r != 0, res == 0);

    se = getservbyname("http", "tcp");
    printf("getservbyname http tcp: %d %s\n", se ? ntohs(se->s_port) : 0 - 1, se ? se->s_proto : "-");
    se = getservbyport(htons(53), "udp");
    printf("getservbyport 53 udp: %s\n", se ? se->s_name : "-");
    printf("getservbyname nosuch: %d\n", getservbyname("nosuch", 0) != 0);
    pe = getprotobyname("udp");
    printf("getprotobyname udp: %d\n", pe ? pe->p_proto : 0 - 1);
    lo(&a, 80);
    r = getnameinfo((struct sockaddr *)&a, sizeof(struct sockaddr_in), host, 64, serv, 32, 0);
    printf("getnameinfo 127.0.0.1 80: %d %s %s\n", r, host, serv);
    r = getnameinfo((struct sockaddr *)&a, sizeof(struct sockaddr_in), host, 64, serv, 32, NI_NUMERICHOST | NI_NUMERICSERV);
    printf("... numeric: %d %s %s\n", r, host, serv);
    a.sin_addr.s_addr = htonl(168364297);
    printf("getnameinfo 10.9.9.9, NI_NAMEREQD: %s\n", gai_strerror(getnameinfo((struct sockaddr *)&a, sizeof(struct sockaddr_in), host, 64, 0, 0, NI_NAMEREQD)));
    printf("getnameinfo into 3 bytes: %s\n", gai_strerror(getnameinfo((struct sockaddr *)&a, sizeof(struct sockaddr_in), host, 3, 0, 0, NI_NUMERICHOST)));
    he = gethostbyname("localhost");
    printf("gethostbyname localhost: %s, length %d, %d.%d.%d.%d\n", he ? he->h_name : "-", he ? he->h_length : 0,
           he->h_addr[0], he->h_addr[1], he->h_addr[2], he->h_addr[3]);
    printf("gethostname: %d\n", gethostname(host, 64) == 0 && strlen(host) > 0);
    hostname_checks();
    printf("strerror ECONNREFUSED: %s\n", strerror(ECONNREFUSED));
    printf("strerror EADDRINUSE: %s\n", strerror(EADDRINUSE));
}

int main(int argc, char **argv) {
    // the EPIPE answers here are a write's with SIGPIPE ignored (since
    // c4pc-sigdfl its default ends the task, as Linux's; pipetest's sigdfl)
    signal(SIGPIPE, SIG_IGN);
    if (argc == 3 && !strcmp(argv[1], "serve")) return serve(atoi(argv[2]));
    if (argc == 3 && !strcmp(argv[1], "fd")) return fcntl(atoi(argv[2]), F_GETFD) >= 0;
    if (argc == 5 && !strcmp(argv[1], "get")) return get(argv[2], argv[3], argv[4]);
    if (argc != 1) { fprintf(stderr, "usage: nettest [get HOST PORT PATH]\n"); return 2; }
    bytes_and_text();
    socket_errors();
    tcp();
    nonblocking();
    nofds();
    udp();
    icmp();
    fds();
    names();
    printf("nettest: done\n");
    return 0;
}
