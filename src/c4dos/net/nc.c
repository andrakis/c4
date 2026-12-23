// nc.c -- NC: netcat for C4DOS, on NET.SYS (plan-c4dos-net.md 3.6; C4IX's
// nc, src/c4ix/user/nc.c, as far as a DOS can have it).
//
//   NC [-v] [-w S] [-d] [-f FILE] [-c] HOST PORT    a TCP connection
//   NC [-v] [-w S] [-d] [-f FILE] [-c] -l PORT      one, listened for
//   NC -u [-w S] HOST PORT                          UDP: each line a datagram
//   NC -u -l PORT                                   UDP: what comes, printed
//
// What comes is printed (to a file with REDIR.SYS's >); what is typed (or
// given with <) goes out, a line at a time, and its end sends the FIN.
// DOS reads the console a line at a time and nothing runs beside a
// program, so what comes is printed between lines, and once the input has
// ended, until the other side closes:
//   -f FILE  send FILE instead of the input, then the FIN
//   -d       read no input: only what comes (a listener that just takes);
//            the FIN goes when the other side's has come
//   -c       count what comes instead of printing it (a speed test's sink),
//            and with -v say its POSIX cksum (CRC and length, cksum(1)'s)
//   -w S     give up after S seconds with nothing either way (0: never)
//   -v       say what happened, and the bytes each way and their rate
// Exits 0, or 1 (refused, timed out, reset, no route), 2 on a usage error.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "dosnetc.h"

enum { BUF = 4096 };
static char buf[BUF];
static char line[1600];

static int sw(char *a, char *s) { return (a[0] == '-' || a[0] == '/') && !strcmp(a + 1, s); }
static int usage(void) {
    printf("usage: NC [-v] [-w S] [-d] [-f FILE] [-c] HOST PORT\n"
           "       NC [-v] [-w S] [-d] [-f FILE] [-c] -l PORT\n"
           "       NC -u [-w S] HOST PORT   |   NC -u -l PORT\n");
    return 2;
}

static int verbose, count, idle;
static int rx, tx, t0;

// POSIX cksum (cksum(1)): CRC-32, polynomial 0x04C11DB7, most significant
// bit first, over the bytes and then the length's bytes, complemented
#define ALL 0xffffffff
static int crctab[256], crc;
static void crc_init(void) {
    int i, k, c;
    for (i = 0; i < 256; i++) {
        c = (i << 24) & ALL;
        for (k = 0; k < 8; k++) c = (c & 0x80000000) ? ((c << 1) ^ 0x04c11db7) & ALL : (c << 1) & ALL;
        crctab[i] = c;
    }
    crc = 0;
}
static void crc_add(char *p, int n) {
    int i;
    for (i = 0; i < n; i++) crc = ((crc << 8) ^ crctab[((crc >> 24) ^ p[i]) & 255]) & ALL;
}
static int crc_end(int len) {
    char b[1];
    while (len) { b[0] = len & 255; crc_add(b, 1); len = (len >> 8) & 0xffffff; }
    return (crc ^ ALL) & ALL;
}

// what has come so far on S, printed (or counted); 0 at the end, -1 reset
static int take(int s, int deadline) {
    int n;
    while (1) {
        n = deadline ? dn_recv_until(s, buf, BUF, deadline) : dn_recv(s, buf, BUF);
        if (n == NET_AGAIN || n == NET_TIMEDOUT) return n;
        if (n <= 0) return n;
        rx = rx + n;
        if (!count) fwrite(buf, 1, n, stdout);
        else crc_add(buf, n);
    }
}

static int report(char *how) {
    int t, kbs;
    if (!verbose) return 0;
    t = dn_now() - t0;
    kbs = t > 0 ? (int)((rx + tx) / t) : 0;      // bytes a ms = KB a second, near enough
    fflush(stdout);
    fprintf(stderr, "NC: %s; %d bytes sent, %d received in %d ms (%d KB/s)\n", how, tx, rx, t, kbs);
    if (count) fprintf(stderr, "NC: cksum of what came: %08x %d\n", crc_end(rx), rx);
    return 0;
}

static int udp(char *host, int port, int listen) {
    int s, ip, from, fport, n, until;
    char a[20];
    if ((s = dn_socket(NETK_UDP)) < 0) { printf("NC: no socket free\n"); return 1; }
    if (listen) {
        if (dn_bind(s, port) < 0) { printf("NC: port %d is taken\n", port); return 1; }
        while (1) {
            n = dn_recvfrom_until(s, buf, BUF, &from, &fport, idle ? dn_now() + idle * 1000 : dn_now() + 1000000000);
            if (n == NET_TIMEDOUT) break;
            if (n < 0) break;
            if (verbose) fprintf(stderr, "NC: %d bytes from %s:%d\n", n, dn_ipstr(from, a), fport);
            fwrite(buf, 1, n, stdout);
            fflush(stdout);
        }
        dn_close(s);
        return 0;
    }
    if (!(ip = dn_resolve(host))) { printf("NC: %s: unknown host\n", host); return 1; }
    dn_bind(s, 0);
    while (fgets(line, sizeof line, stdin)) {
        n = strlen(line);
        if (dn_sendto(s, line, n, ip, port) < 0) { printf("NC: no route to %s\n", dn_ipstr(ip, a)); return 1; }
        until = dn_now() + 200;
        while ((n = dn_recvfrom_until(s, buf, BUF, &from, &fport, until)) >= 0) { fwrite(buf, 1, n, stdout); until = dn_now() + 200; }
    }
    until = dn_now() + (idle ? idle * 1000 : 1000);
    while ((n = dn_recvfrom_until(s, buf, BUF, &from, &fport, until)) >= 0) fwrite(buf, 1, n, stdout);
    dn_close(s);
    return 0;
}

int main(int argc, char **argv) {
    char *host, *file;
    char a[20];
    int k, port, listen, isudp, noin, s, l, ip, n, peer[2], st[NETST_WORDS], r, last, ended, seen;
    FILE *f;

    host = 0; file = 0; port = 0; listen = 0; isudp = 0; noin = 0;
    verbose = 0; count = 0; idle = 0;
    for (k = 1; k < argc; k++) {
        if (sw(argv[k], "l")) listen = 1;
        else if (sw(argv[k], "u")) isudp = 1;
        else if (sw(argv[k], "v")) verbose = 1;
        else if (sw(argv[k], "d")) noin = 1;
        else if (sw(argv[k], "c")) count = 1;
        else if (sw(argv[k], "p") && k + 1 < argc) port = atoi(argv[++k]);
        else if (sw(argv[k], "w") && k + 1 < argc) idle = atoi(argv[++k]);
        else if (sw(argv[k], "f") && k + 1 < argc) file = argv[++k];
        else if (argv[k][0] == '-' && argv[k][1]) return usage();
        else if (listen && !port) port = atoi(argv[k]);
        else if (!host && !listen) host = argv[k];
        else if (!port) port = atoi(argv[k]);
        else return usage();
    }
    if (port <= 0 || port > 65535 || (!listen && !host)) return usage();
    if (!dn_open("NC")) return 1;
    crc_init();
    if (isudp) return udp(host, port, listen);
    if (file && !(f = fopen(file, "rb"))) { printf("NC: cannot open %s\n", file); return 1; }

    if (listen) {
        if ((l = dn_tcp_listen(port, 1)) < 0) { printf("NC: cannot listen on port %d (taken?)\n", port); return 1; }
        if (verbose) fprintf(stderr, "NC: listening on port %d\n", port);
        s = dn_accept_until(l, peer, idle ? dn_now() + idle * 1000 : 0);
        dn_close(l);
        if (s < 0) { printf("NC: nobody came\n"); return 1; }
        if (verbose) fprintf(stderr, "NC: connection from %s:%d\n", dn_ipstr(peer[0], a), peer[1]);
    } else {
        if (!(ip = dn_resolve(host))) { printf("NC: %s: unknown host\n", host); return 1; }
        s = dn_connect(ip, port, 10000);
        if (s == NET_REFUSED) { printf("NC: %s port %d: refused\n", dn_ipstr(ip, a), port); return 1; }
        if (s == NET_TIMEDOUT) { printf("NC: %s port %d: timed out\n", dn_ipstr(ip, a), port); return 1; }
        if (s < 0) { printf("NC: %s: no route\n", dn_ipstr(ip, a)); return 1; }
        if (verbose) fprintf(stderr, "NC: connected to %s:%d\n", dn_ipstr(ip, a), port);
    }
    t0 = dn_now();
    rx = 0; tx = 0;
    ended = 0;

    // what goes out: the file, or the input a line at a time; what came
    // printed between
    if (file) {
        while ((n = fread(buf, 1, BUF, f)) > 0) {
            if (dn_send_all(s, buf, n) < 0) { ended = 1; break; }
            tx = tx + n;
            take(s, 0);
        }
        fclose(f);
    } else if (!noin) {
        while (fgets(line, sizeof line, stdin)) {
            n = strlen(line);
            if (dn_send_all(s, line, n) < 0) { ended = 1; break; }
            tx = tx + n;
            r = take(s, 0);
            if (r == 0 || r == -1) { ended = 1; break; }
        }
    }
    // the FIN once what goes out has gone; with -d nothing goes out, and the
    // FIN waits for the close, once the other side's has come -- a FIN at
    // once would tell a peer like C4IX's nc that both sides are done, and
    // its program end (and its machine, after it) while its bytes still
    // wait to be sent
    if (!ended && (file || !noin)) dn_shutdown(s);

    // then what comes, to the other side's close (or -w S of nothing)
    last = dn_now();
    seen = rx;
    while (1) {
        r = take(s, dn_now() + 100);
        if (r == 0 || r == -1) break;
        if (rx != seen) { seen = rx; last = dn_now(); }
        dn_state(s, st);
        if (st[NETST_STATE] == NETT_CLOSED) { r = 0; break; }
        if (idle && dn_now() - last >= idle * 1000) { r = NET_TIMEDOUT; break; }
    }
    fflush(stdout);
    dn_state(s, st);
    dn_drain(s, 5000);
    dn_close(s);
    if (st[NETST_ERR] == NETE_RESET) { report("reset by the other side"); printf("NC: the connection was reset\n"); return 1; }
    if (st[NETST_ERR] == NETE_TIMEDOUT) { report("timed out"); printf("NC: the connection timed out\n"); return 1; }
    if (r == NET_TIMEDOUT) { report("idle"); return 1; }
    report("closed");
    return 0;
}
