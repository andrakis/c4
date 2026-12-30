// c4ix_net.h -- C4IX's sockets for programs (docs/c4pc-network.md): the
// kernel's net.c through its syscalls, and addresses as text. ping,
// ifconfig and nc include it. An address is its 32 bits in an int, the
// first byte highest (10.4.0.2 is 0x0a040002); on the 64-bit word the
// high half is 0.

#ifndef __C4IX_NET_H
#define __C4IX_NET_H 1

enum {
    SYS_SOCKET = 258, SYS_BIND = 259, SYS_SENDTO = 260, SYS_RECVFROM = 261, SYS_NETCTL = 262,
    SYS_CONNECT = 263, SYS_LISTEN = 264, SYS_ACCEPT = 265, SYS_SHUTSOCK = 266, SYS_POLL = 267,
    POLL_IN = 1, POLL_OUT = 4, POLL_ERR = 8, POLL_HUP = 16, POLL_NVAL = 32, POLL_MAX = 64, USET_WORDS = 2,
    SOCK_UDP = 1, SOCK_ICMP = 2, SOCK_TCP = 3,
    NET_TIMEDOUT = -2, NET_NOWAIT = -1, NET_REFUSED = -4, NET_INPROGRESS = -5,
    // NETCTL 0's words: the card, its MAC's six bytes, address, mask, frames
    // and bytes in and out, dropped, round inside, malformed, to no port,
    // sockets open, TCP segments sent, TCP timeouts, RSTs sent; the
    // gateway, the DNS server (0 none) and the MTU; asked for NI_WORDS2,
    // a kernel since 2026-12-21 also gives TCP's segments sent again before
    // a timeout (fast retransmit) and those held out of order
    NI_UP = 0, NI_MAC = 1, NI_IP = 7, NI_MASK = 8, NI_RX = 9, NI_RXB = 10, NI_TX = 11, NI_TXB = 12,
    NI_DROP = 13, NI_LO = 14, NI_BAD = 15, NI_NOPORT = 16, NI_SOCKS = 17,
    NI_TSEG = 18, NI_TREX = 19, NI_TRST = 20, NI_GW = 21, NI_DNS = 22, NI_MTU = 23, NI_WORDS = 24,
    NI_TFRX = 24, NI_TOOO = 25, NI_WORDS2 = 26,
    // NETCTL 4's words for each socket: kind, TCP state (TS_*), local port,
    // peer's address and port, bytes (datagrams) in, bytes to go, closing,
    // and the address it was bound to (0 any; S6). NETCTL 3 gives the first
    // 8, for programs built before NS_LIP.
    NS_KIND = 0, NS_STATE = 1, NS_PORT = 2, NS_RIP = 3, NS_RPORT = 4, NS_IN = 5, NS_OUT = 6,
    NS_ORPHAN = 7, NS_LIP = 8, NS_WORDS = 9,
    TS_CLOSED = 0, TS_LISTEN = 1, TS_SYNSENT = 2, TS_SYNRCVD = 3, TS_EST = 4
};
// 2^32-1, in decimal: c4's int, the word, in c4lc (14.44) and c4cc alike,
// which reads this header inside C4IX and has no L
#define NET_ALL 4294967295

static int nsys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }
// a socket: SOCK_UDP or SOCK_ICMP (echo); its fd, or -1
static int usocket(int kind) { return nsys(SYS_SOCKET, kind, 0, 0); }
// ... the same, with FLAGS C4IX_O_NONBLOCK (2048, Linux's SOCK_NONBLOCK):
// its connect, reads and writes do not wait
static int usocket2(int kind, int flags) { return nsys(SYS_SOCKET, kind, flags, 0); }
// its port (UDP) or ident (ICMP): PORT, or one chosen (0); the port, or -1
static int ubind(int fd, int port) { return nsys(SYS_BIND, fd, port, 0); }
// LEN bytes at BUF to IP:PORT (ICMP: a message, its checksum filled in); bytes sent, or -1
static int usendto(int fd, char *buf, int len, int ip, int port) {
    long w[4];
    w[0] = (long)buf; w[1] = len; w[2] = ip; w[3] = port;
    return nsys(SYS_SENDTO, fd, (long)w, 0);
}
// the next datagram into BUF (LEN at most), from *IP:*PORT (ICMP: *PORT
// its TTL): its length; NET_TIMEDOUT when DEADLINE (the machine's ms, as
// __time() says) passed first. DEADLINE 0 waits as long as it takes,
// NET_NOWAIT not at all
static int urecvfrom(int fd, char *buf, int len, int *ip, int *port, int deadline) {
    long w[5]; int r;
    w[0] = (long)buf; w[1] = len; w[2] = 0; w[3] = 0; w[4] = deadline;
    r = nsys(SYS_RECVFROM, fd, (long)w, 0);
    if (ip) *ip = w[2] & NET_ALL;
    if (port) *port = w[3];
    return r;
}
static int unetinfo(long *v) { return nsys(SYS_NETCTL, 0, (long)v, NI_WORDS); }
static int unetset(int ip, int bits) { return nsys(SYS_NETCTL, 1, ip, bits); }
// the gateway and the DNS server (0: none)
static int unetroute(int gw, int dns) { return nsys(SYS_NETCTL, 5, gw, dns); }
// the sockets, NS_WORDS each, into V (N words): how many
static int unetsocks(long *v, int n) { return nsys(SYS_NETCTL, 4, (long)v, n); }

// TCP (SOCK_TCP): a socket's fd read and written as a pipe's is -- read
// waits for bytes and says 0 at the connection's end, write waits for room
// to send them all; uavail says the bytes waiting, -1 at the end.
// A connection to IP:PORT: 0, -1 (no route, reset), NET_REFUSED (nobody
// listens there) or NET_TIMEDOUT (nobody answered, 5 s). On a socket that
// does not wait (usocket2) it says NET_INPROGRESS, the SYN sent; once upoll
// says POLL_OUT (made) or POLL_ERR (not), uconnect again gives the answer
static int uconnect(int fd, int ip, int port) { return nsys(SYS_CONNECT, fd, ip, port); }
// connections to its port (ubind first) taken, BACKLOG waiting at most
static int ulisten(int fd, int backlog) { return nsys(SYS_LISTEN, fd, backlog, 0); }
// the next connection's fd, waited for; its peer at *IP:*PORT (if not 0).
// -24 (EMFILE) with no fd free: the connection is left on the queue, for
// an accept once one is closed
static int uaccept(int fd, int *ip, int *port) {
    long w[2]; int r;
    w[0] = 0; w[1] = 0;
    r = nsys(SYS_ACCEPT, fd, (long)w, 0);
    if (ip) *ip = w[0] & NET_ALL;
    if (port) *port = w[1];
    return r;
}
// ... the same, with FLAGS C4IX_O_NONBLOCK (2048): its reads and writes do
// not wait -- -1 with nothing to read, a write as much as there is room for
static int uaccept4(int fd, int *ip, int *port, int flags) {
    long w[2]; int r;
    w[0] = 0; w[1] = 0;
    r = nsys(SYS_ACCEPT, fd, (long)w, flags);
    if (ip) *ip = w[0] & NET_ALL;
    if (port) *port = w[1];
    return r;
}
// no more to send: the peer reads its end once it has the rest
static int ushutdown(int fd) { return nsys(SYS_SHUTSOCK, fd, 0, 0); }

// poll, for any fds (pipes, sockets, the console, files): N entries {fd,
// events, revents} at P (POLL_MAX at most; an fd < 0 is passed over), each's
// revents filled in -- POLL_IN a read would not wait (data, a connection
// to accept, the end), POLL_OUT a write would not, POLL_HUP the other end
// gone, POLL_ERR a connection reset, POLL_NVAL not an open fd; the last
// three whether asked or not. How many have some; 0 when MS passed first
// (-1: no limit, 0: do not wait); -1 a bad list.
static int upoll(long *p, int n, int ms) { return nsys(SYS_POLL, (long)p, n, ms); }

// select's sets, fds 0 to 63 in USET_WORDS ints of 32: fds below N in RD
// (to read) and WR (to write; either may be 0) looked at, until one is
// ready or MS pass (-1: no limit). The sets kept to those ready; how many
// there are, 0 at the time, -1 an fd not open.
static void uset_zero(int *s) { s[0] = 0; s[1] = 0; }
static void uset_add(int *s, int fd) { s[fd >> 5] = s[fd >> 5] | (1 << (fd & 31)); }
static int  uset_has(int *s, int fd) { return (s[fd >> 5] >> (fd & 31)) & 1; }
static int uselect(int n, int *rd, int *wr, int ms) {
    long p[POLL_MAX * 3];
    int k, i, fd, ev, got;
    if (n > POLL_MAX) n = POLL_MAX;
    k = 0;
    fd = 0;
    while (fd < n) {
        ev = 0;
        if (rd && uset_has(rd, fd)) ev = POLL_IN;
        if (wr && uset_has(wr, fd)) ev = ev | POLL_OUT;
        if (ev) { p[k * 3] = fd; p[k * 3 + 1] = ev; p[k * 3 + 2] = 0; ++k; }
        ++fd;
    }
    if (upoll(p, k, ms) < 0) return 0 - 1;
    if (rd) uset_zero(rd);
    if (wr) uset_zero(wr);
    got = 0;
    i = 0;
    while (i < k) {
        fd = p[i * 3];
        ev = p[i * 3 + 2];
        if (ev & POLL_NVAL) return 0 - 1;
        if ((p[i * 3 + 1] & POLL_IN) && (ev & (POLL_IN | POLL_HUP | POLL_ERR))) { uset_add(rd, fd); ++got; }
        if ((p[i * 3 + 1] & POLL_OUT) && (ev & (POLL_OUT | POLL_ERR))) { uset_add(wr, fd); ++got; }
        ++i;
    }
    return got;
}

// "a.b.c.d" to an address, 0 if it is not one; *BITS, if not 0, a "/N" after it (-1 none)
static int uparseip(char *s, int *bits) {
    int a, k, v, n;
    a = 0; k = 0;
    if (bits) *bits = 0 - 1;
    while (k < 4) {
        if (*s < '0' || *s > '9') return 0;
        v = 0; n = 0;
        while (*s >= '0' && *s <= '9' && n < 4) { v = v * 10 + (*s - '0'); ++s; ++n; }
        if (v > 255) return 0;
        a = (a << 8) | v;
        ++k;
        if (k < 4) { if (*s != '.') return 0; ++s; }
    }
    if (*s == '/' && bits) { ++s; *bits = 0; while (*s >= '0' && *s <= '9') { *bits = *bits * 10 + (*s - '0'); ++s; } }
    if (*s) return 0;
    return a & NET_ALL;
}
// DNS's name at R[K] (N bytes) passed over: where what follows it is, -1 none
static int udns_skip(char *r, int n, int k) {
    int l;
    while (k < n) {
        l = r[k] & 255;
        if (l == 0) return k + 1;
        if ((l & 192) == 192) return k + 2;
        k = k + 1 + l;
    }
    return 0 - 1;
}
// DNS: NAME's first A record (past any CNAMEs the answer has), asked of
// SERVER's port 53, two tries of 1.5 s; 0 none
static int udnsq(char *name, int server) {
    char q[300], r[512];
    char *p;
    int fd, k, lab, n, id, tries, until, ip, port, an, i, type, rdlen, a;
    if (!server || !*name) return 0;
    id = (__time() * 7919 + 17) & 65535;
    q[0] = id >> 8; q[1] = id; q[2] = 1; q[3] = 0; q[4] = 0; q[5] = 1;     // recursion wanted; a question
    k = 6;
    while (k < 12) { q[k] = 0; ++k; }
    p = name;
    while (*p) {
        lab = k; ++k; n = 0;
        while (*p && *p != '.') { if (k > 280) return 0; q[k] = *p; ++k; ++p; ++n; }
        if (n == 0 || n > 63) return 0;
        q[lab] = n;
        if (*p == '.') ++p;
    }
    q[k] = 0; q[k + 1] = 0; q[k + 2] = 1; q[k + 3] = 0; q[k + 4] = 1;     // type A, class IN
    k = k + 5;
    if ((fd = usocket(SOCK_UDP)) < 0) return 0;
    if (ubind(fd, 0) < 0) { uclose(fd); return 0; }
    a = 0;
    tries = 0;
    while (tries < 2 && !a) {
        if (usendto(fd, q, k, server, 53) < 0) break;
        until = __time() + 1500;
        while (!a) {
            n = urecvfrom(fd, r, 512, &ip, &port, until);
            if (n < 0) break;
            if (n < 12 || ip != server || port != 53 || (((r[0] & 255) << 8) | (r[1] & 255)) != id || !(r[2] & 128)) continue;
            if (r[3] & 15) { tries = 2; break; }                       // no such name, or the server failed
            if ((i = udns_skip(r, n, 12)) < 0) break;
            i = i + 4;
            an = ((r[6] & 255) << 8) | (r[7] & 255);
            while (an > 0 && i < n) {
                if ((i = udns_skip(r, n, i)) < 0 || i + 10 > n) break;
                type = ((r[i] & 255) << 8) | (r[i + 1] & 255);
                rdlen = ((r[i + 8] & 255) << 8) | (r[i + 9] & 255);
                if (type == 1 && rdlen == 4 && i + 14 <= n) {
                    a = ((r[i + 10] & 255) << 24) | ((r[i + 11] & 255) << 16) | ((r[i + 12] & 255) << 8) | (r[i + 13] & 255);
                    break;
                }
                i = i + 10 + rdlen;
                --an;
            }
            break;
        }
        ++tries;
    }
    uclose(fd);
    return a & NET_ALL;
}
// HOST's address: a dotted one, localhost, a machine's name on the
// hypervisor's switch (its name, vmN, or control: the switch knows them),
// or DNS's, asked of the server the switch's router names; 0 none
static int uresolve(char *s) {
    int a; long v[NI_WORDS];
    if ((a = uparseip(s, 0))) return a;
    if (!ustrcmp(s, "localhost")) return 2130706433;
    if ((a = nsys(SYS_NETCTL, 2, (long)s, 0) & NET_ALL)) return a;
    if (nsys(SYS_NETCTL, 0, (long)v, NI_WORDS) < NI_WORDS || !v[NI_DNS]) return 0;
    return udnsq(s, v[NI_DNS]);
}
// A as "a.b.c.d" into OUT (16 bytes)
static char *uipstr(int a, char *out) {
    char *p;
    int k, v;
    p = out;
    k = 24;
    while (k >= 0) {
        v = (a >> k) & 255;
        if (v >= 100) *p++ = '0' + v / 100;
        if (v >= 10) *p++ = '0' + v / 10 % 10;
        *p++ = '0' + v % 10;
        if (k) *p++ = '.';
        k = k - 8;
    }
    *p = 0;
    return out;
}

#endif
