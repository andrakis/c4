// dosnet.c -- NET.SYS for a program: linked into PING, NSLOOKUP and the
// rest (plan-c4dos-net.md 3.3). The driver's calls never wait; these do,
// looking again every millisecond with the machine napping in between, and
// they add what is a program's business rather than the driver's: a
// name's address by DNS, and an address's spelling.
//
// A wait naps (usleep), so under grin a program that waits here holds
// grin's loop until it ends (grin's own network windows, N5, do not wait:
// they use the table from a timer).

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "dosnet.h"
#include "dosnetc.h"

extern int *__c4dos_api;
enum { D_VERSION = 5, D_DRVGET = 37 };
#define ALL 0xffffffff

static int *net;

// NET.SYS's table, or 0 having said why, as PROG
int *dn_open(char *prog) {
    int *(*drvget)(char *);
    if (net) return net;
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 9 || !__c4dos_api[D_DRVGET]) {
        printf("%s: no network: needs C4DOS 1.1 and DEVICE=NET.SYS in CONFIG.SYS\n", prog);
        return 0;
    }
    drvget = (int *(*)(char *))__c4dos_api[D_DRVGET];
    if (!(net = drvget("NET")) || net[NETT_MAGIC] != NETT_MAGIC_V) {
        net = 0;
        printf("%s: no network: NET.SYS is not loaded (no network card, or no DEVICE=NET.SYS in CONFIG.SYS)\n", prog);
        return 0;
    }
    if (net[NETT_VERSION] < 2) {
        printf("%s: NET.SYS is too old (version %d)\n", prog, net[NETT_VERSION]);
        net = 0;
        return 0;
    }
    return net;
}

int dn_poll(void) { return ((int (*)(void))net[NETT_POLL])(); }
int dn_ifinfo(int *out, int n) { return ((int (*)(int *, int))net[NETT_IFINFO])(out, n); }
int dn_socket(int kind) { return ((int (*)(int))net[NETT_SOCKET])(kind); }
int dn_bind(int s, int port) { return ((int (*)(int, int))net[NETT_BIND])(s, port); }
int dn_close(int s) { return ((int (*)(int))net[NETT_CLOSE])(s); }
int dn_sendto(int s, char *buf, int len, int ip, int port) {
    int w[4];
    w[0] = (int)buf; w[1] = len; w[2] = ip; w[3] = port;
    return ((int (*)(int, int *))net[NETT_SENDTO])(s, w);
}
int dn_recvfrom(int s, char *buf, int len, int *ip, int *port) {
    int w[4], r;
    w[0] = (int)buf; w[1] = len; w[2] = 0; w[3] = 0;
    r = ((int (*)(int, int *))net[NETT_RECVFROM])(s, w);
    if (r >= 0) { if (ip) *ip = w[2]; if (port) *port = w[3]; }
    return r;
}

// the machine's milliseconds (DOS's clock, CLOCK.SYS's: NET.SYS needs it)
int dn_now(void) { return __time(); }

// the next datagram on S, waited for until DEADLINE (dn_now's): its bytes,
// NET_TIMEDOUT, or -1 (a connection's bytes: dn_recv_until)
int dn_recvfrom_until(int s, char *buf, int len, int *ip, int *port, int deadline) {
    int r;
    while (1) {
        r = dn_recvfrom(s, buf, len, ip, port);
        if (r != NET_AGAIN) return r;
        if (dn_now() - deadline >= 0) return NET_TIMEDOUT;
        usleep(1000);
    }
}

// MS of the network's time: the stack looked at while the machine naps
void dn_sleep(int ms) {
    int until;
    until = dn_now() + ms;
    while (dn_now() - until < 0) { dn_poll(); usleep(1000); }
}

// A as "a.b.c.d" into OUT (16 bytes)
char *dn_ipstr(int a, char *out) {
    sprintf(out, "%d.%d.%d.%d", (a >> 24) & 255, (a >> 16) & 255, (a >> 8) & 255, a & 255);
    return out;
}

// a DNS name's labels from I in R (N bytes) skipped: where they end, -1
static int dns_skip(char *r, int n, int i) {
    int k;
    while (i < n) {
        k = r[i] & 255;
        if (k == 0) return i + 1;
        if ((k & 192) == 192) return i + 2 <= n ? i + 2 : -1;
        i = i + 1 + k;
    }
    return -1;
}

// DNS: NAME's first A record (past any CNAMEs the answer has), asked of
// SERVER's port 53, two tries of 1.5 s; 0 none (C4IX's udnsq)
int dn_dnsq(char *name, int server) {
    char q[300], r[512];
    char *p;
    int s, k, lab, n, id, tries, until, ip, port, an, i, type, rdlen, a;
    if (!server || !*name) return 0;
    id = (dn_now() * 7919 + 17) & 65535;
    q[0] = id >> 8; q[1] = id; q[2] = 1; q[3] = 0; q[4] = 0; q[5] = 1;     // recursion wanted; a question
    for (k = 6; k < 12; k++) q[k] = 0;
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
    if ((s = dn_socket(NETK_UDP)) < 0) return 0;
    if (dn_bind(s, 0) < 0) { dn_close(s); return 0; }
    a = 0;
    for (tries = 0; tries < 2 && !a; tries++) {
        if (dn_sendto(s, q, k, server, 53) < 0) break;
        until = dn_now() + 1500;
        while (!a) {
            n = dn_recvfrom_until(s, r, 512, &ip, &port, until);
            if (n < 0) break;
            if (n < 12 || ip != server || port != 53 || (((r[0] & 255) << 8) | (r[1] & 255)) != id || !(r[2] & 128)) continue;
            if (r[3] & 15) { tries = 2; break; }                       // no such name, or the server failed
            if ((i = dns_skip(r, n, 12)) < 0) break;
            i = i + 4;
            an = ((r[6] & 255) << 8) | (r[7] & 255);
            while (an > 0 && i < n) {
                if ((i = dns_skip(r, n, i)) < 0 || i + 10 > n) break;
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
    }
    dn_close(s);
    return a & ALL;
}

// HOST's address: a dotted one, localhost, a machine the switch knows, or
// DNS's, asked of the card's (or IFCONFIG's) server; 0 none
// NAME in a HOSTS file, as Windows' and /etc/hosts: a line each, an
// address and its names, # a comment. \NET\HOSTS, then the current
// directory's. 0 not there
static int hosts(char *name) {
    char l[256], *p, *w, *ip;
    FILE *f;
    int k, a;
    for (k = 0; k < 2; k++) {
        if (!(f = fopen(k ? "HOSTS" : "\\NET\\HOSTS", "r"))) continue;
        while (fgets(l, sizeof l, f)) {
            if ((p = strchr(l, '#'))) *p = 0;
            ip = 0;
            p = l;
            while (1) {
                while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
                if (!*p) break;
                w = p;
                while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
                if (*p) *p++ = 0;
                if (!ip) ip = w;
                else if (!strcasecmp(w, name) && (a = ((int (*)(char *))net[NETT_RESOLVE])(ip))) { fclose(f); return a; }
            }
        }
        fclose(f);
    }
    return 0;
}
int dn_resolve(char *name) {
    int a, v[NETI_WORDS];
    if ((a = ((int (*)(char *))net[NETT_RESOLVE])(name))) return a;
    if ((a = hosts(name))) return a;
    if (dn_ifinfo(v, NETI_WORDS) < NETI_WORDS || !v[NETI_DNS]) return 0;
    return dn_dnsq(name, v[NETI_DNS]);
}

// ---- TCP (N3) ----

static int t_connect(int s, int ip, int port) { return ((int (*)(int, int, int))net[NETT_CONNECT])(s, ip, port); }
int dn_listen(int s, int backlog) { return ((int (*)(int, int))net[NETT_LISTEN])(s, backlog); }
int dn_accept(int s, int *peer) { return ((int (*)(int, int *))net[NETT_ACCEPT])(s, peer); }
int dn_send(int s, char *buf, int len) { return ((int (*)(int, char *, int))net[NETT_SEND])(s, buf, len); }
int dn_recv(int s, char *buf, int len) { return ((int (*)(int, char *, int))net[NETT_RECV])(s, buf, len); }
int dn_shutdown(int s) { return ((int (*)(int))net[NETT_SHUTDOWN])(s); }
int dn_state(int s, int *out) { return ((int (*)(int, int *))net[NETT_STATE])(s, out); }

// a connection to IP:PORT, waited for MS at most: the socket, or
// NET_REFUSED, NET_TIMEDOUT, -1 (no socket, no route)
int dn_connect(int ip, int port, int ms) {
    int s, r, until;
    if ((s = dn_socket(NETK_TCP)) < 0) return -1;
    until = dn_now() + ms;
    r = t_connect(s, ip, port);
    while (r == NET_AGAIN) {
        if (dn_now() - until >= 0) { dn_close(s); return NET_TIMEDOUT; }
        usleep(1000);
        r = t_connect(s, ip, port);
    }
    if (r < 0) { dn_close(s); return r; }
    return s;
}
// listening on PORT: the socket, or -1
int dn_tcp_listen(int port, int backlog) {
    int s;
    if ((s = dn_socket(NETK_TCP)) < 0) return -1;
    if (dn_bind(s, port) < 0 || dn_listen(s, backlog) < 0) { dn_close(s); return -1; }
    return s;
}
// the next connection to listener L, waited for until DEADLINE (0: no
// end): the connection, or NET_TIMEDOUT, -1
int dn_accept_until(int l, int *peer, int deadline) {
    int r;
    while ((r = dn_accept(l, peer)) == NET_AGAIN) {
        if (deadline && dn_now() - deadline >= 0) return NET_TIMEDOUT;
        usleep(1000);
    }
    return r;
}
// all of LEN bytes into the connection, waiting for room: LEN, or -1
int dn_send_all(int s, char *buf, int len) {
    int k, n;
    k = 0;
    while (k < len) {
        n = dn_send(s, buf + k, len - k);
        if (n < 0) return -1;
        if (n == 0) usleep(1000);
        k = k + n;
    }
    return len;
}
// what comes next on the connection, waited for until DEADLINE (0: no
// end): bytes, 0 the end, NET_TIMEDOUT, -1
int dn_recv_until(int s, char *buf, int len, int deadline) {
    int r;
    while ((r = dn_recv(s, buf, len)) == NET_AGAIN) {
        if (deadline && dn_now() - deadline >= 0) return NET_TIMEDOUT;
        usleep(1000);
    }
    return r;
}
// the connection's bytes all acknowledged and its FIN sent, waited for MS
// at most (a program about to end: what it sent goes on after it, but its
// status should say if it went)
int dn_drain(int s, int ms) {
    int st[NETST_WORDS], until;
    until = dn_now() + ms;
    while (dn_state(s, st) == 0 && st[NETST_OUT] > 0 && st[NETST_STATE] >= NETT_EST) {
        if (dn_now() - until >= 0) return -1;
        usleep(1000);
    }
    return 0;
}

// ---- a connection read a line at a time (N4: HTTP, FTP) ----

// R reads connection S from now on
void dn_rd_init(struct dn_rd *r, int s) { r->s = s; r->pos = 0; r->len = 0; r->end = 0; r->ln = 0; r->rx = 0; r->ctx = 0; }
// ... and its bytes from RX(CTX, ...) from now on (FETCH's TLS), what R
// holds already kept
void dn_rd_from(struct dn_rd *r, int (*rx)(void *, char *, int, int), void *ctx) { r->rx = rx; r->ctx = ctx; }
// more bytes into R's buffer: 1, 0 at the end, NET_TIMEDOUT, -1
static int rd_fill(struct dn_rd *r, int deadline) {
    int n;
    if (r->end) return 0;
    if (r->rx) n = r->rx(r->ctx, r->b, DN_RDBUF, deadline);
    else n = dn_recv_until(r->s, r->b, DN_RDBUF, deadline);
    if (n == 0) { r->end = 1; return 0; }
    if (n < 0) return n;
    r->pos = 0;
    r->len = n;
    return 1;
}
// a line without its CR LF into LINE (MAX bytes with its 0): its length;
// -1 the end (or an error) before one, NET_TIMEDOUT, -3 too long
int dn_rd_line(struct dn_rd *r, char *line, int max, int deadline) {
    int n, c, k;
    n = 0;
    while (1) {
        if (r->pos == r->len) {
            k = rd_fill(r, deadline);
            if (k == NET_TIMEDOUT) return k;
            if (k <= 0) { if (n) { line[n] = 0; return n; } return -1; }
        }
        c = r->b[r->pos++] & 255;
        if (c == '\n') {
            if (n > 0 && line[n - 1] == '\r') --n;
            line[n] = 0;
            return n;
        }
        if (n >= max - 1) return -3;
        line[n++] = c;
    }
}
// up to LEN bytes: what the buffer holds first, then the connection's;
// 0 at the end, NET_TIMEDOUT, -1
int dn_rd_read(struct dn_rd *r, char *buf, int len, int deadline) {
    int n, k;
    if (r->pos == r->len) {
        k = rd_fill(r, deadline);
        if (k <= 0) return k;
    }
    n = r->len - r->pos;
    if (n > len) n = len;
    memcpy(buf, r->b + r->pos, n);
    r->pos = r->pos + n;
    return n;
}

// ---- POSIX cksum (cksum(1)): CRC-32 0x04C11DB7, MSB first, the length's
// bytes after the data's, complemented ----

static int crctab[256], crcready;
void dn_cksum_init(int *crc) {
    int i, k, c;
    if (!crcready) {
        for (i = 0; i < 256; i++) {
            c = (i << 24) & ALL;
            for (k = 0; k < 8; k++) c = (c & 0x80000000) ? ((c << 1) ^ 0x04c11db7) & ALL : (c << 1) & ALL;
            crctab[i] = c;
        }
        crcready = 1;
    }
    *crc = 0;
}
void dn_cksum_add(int *crc, char *p, int n) {
    int i, c;
    c = *crc;
    for (i = 0; i < n; i++) c = ((c << 8) ^ crctab[((c >> 24) ^ p[i]) & 255]) & ALL;
    *crc = c;
}
int dn_cksum_end(int *crc, int len) {
    char b[1];
    while (len) { b[0] = len & 255; dn_cksum_add(crc, b, 1); len = (len >> 8) & 0xffffff; }
    return (*crc ^ ALL) & ALL;
}
// FILE's cksum into *SUM and its length into *LEN: 0, or -1 (no such file)
int dn_cksum_file(char *name, int *sum, int *len) {
    FILE *f;
    char b[2048];
    int n, crc, total;
    if (!(f = fopen(name, "rb"))) return -1;
    dn_cksum_init(&crc);
    total = 0;
    while ((n = fread(b, 1, sizeof b, f)) > 0) { dn_cksum_add(&crc, b, n); total = total + n; }
    fclose(f);
    *sum = dn_cksum_end(&crc, total);
    *len = total;
    return 0;
}

// the next whole line, without waiting (a program run from a timer: grin's
// windows, FTPD's core): its length, with the line in LINE (MAX bytes with
// its 0); NET_AGAIN while it is not all there yet (what has come is kept
// in R, for the next call); -1 at the end; -3 too long (and let go)
int dn_rd_poll(struct dn_rd *r, char *line, int max) {
    int c, n;
    while (1) {
        if (r->pos == r->len) {
            if (r->end) return -1;
            n = dn_recv(r->s, r->b, DN_RDBUF);
            if (n == NET_AGAIN) return NET_AGAIN;
            if (n <= 0) { r->end = 1; return -1; }
            r->pos = 0;
            r->len = n;
        }
        c = r->b[r->pos++] & 255;
        if (c == '\n') {
            n = r->ln;
            if (n > 0 && r->l[n - 1] == '\r') --n;
            r->ln = 0;
            if (n >= max) return -3;
            memcpy(line, r->l, n);
            line[n] = 0;
            return n;
        }
        if (r->ln < DN_LINE - 1) r->l[r->ln++] = c;
        else { r->ln = 0; while (r->pos < r->len && r->b[r->pos] != '\n') ++r->pos; if (r->pos < r->len) { ++r->pos; return -3; } }
    }
}
