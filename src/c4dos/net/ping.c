// ping.c -- PING: ICMP echo requests to a machine, and its replies timed
// (plan-c4dos-net.md 3.6; C4IX's ping, src/c4ix/user/ping.c, on NET.SYS).
//
//   PING [-c COUNT] [-i MS] [-s BYTES] [-W MS] HOST
//
// HOST: an address, localhost, a machine on the hypervisor's switch (its
// name, vmN, control), or a name DNS knows. COUNT requests (4), one every
// MS (1000), each with BYTES of data (56), each waited for MS (-W, 1000).
// The output is Linux's. Exits 0 if any reply came, 1 if none, 2 on a
// usage error.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "dosnetc.h"

static char out[1500];
static char in[1500];

static void put16(char *p, int v) { p[0] = v >> 8; p[1] = v; }
static int get16(char *p) { return (p[0] & 255) << 8 | (p[1] & 255); }

static int usage(void) {
    printf("usage: PING [-c COUNT] [-i MS] [-s BYTES] [-W MS] HOST\n");
    return 2;
}

static int sw(char *a, char *s) { return (a[0] == '-' || a[0] == '/') && !strcmp(a + 1, s); }

int main(int argc, char **argv) {
    char a[20];
    char *host;
    int count, interval, size, wait, k, s, ip, ident, seq, sent, got, t0, t, n, from, ttl;
    int tmin, tmax, tsum, start, deadline;

    count = 4; interval = 1000; size = 56; wait = 1000; host = 0;
    for (k = 1; k < argc; k++) {
        if ((sw(argv[k], "c") || sw(argv[k], "n")) && k + 1 < argc) count = atoi(argv[++k]);
        else if (sw(argv[k], "i") && k + 1 < argc) interval = atoi(argv[++k]);
        else if ((sw(argv[k], "s") || sw(argv[k], "l")) && k + 1 < argc) size = atoi(argv[++k]);
        else if ((sw(argv[k], "W") || sw(argv[k], "w")) && k + 1 < argc) wait = atoi(argv[++k]);
        else if (argv[k][0] == '-' || argv[k][0] == '/' || host) return usage();
        else host = argv[k];
    }
    if (!host || count < 1 || interval < 1 || size < 4 || size > 1472 || wait < 1) return usage();
    if (!dn_open("PING")) return 2;
    if (!(ip = dn_resolve(host))) { printf("PING: %s: unknown host\n", host); return 2; }
    if ((s = dn_socket(NETK_ICMP)) < 0) { printf("PING: no socket free\n"); return 2; }
    ident = dn_bind(s, 0);
    printf("PING %s (%s) %d(%d) bytes of data.\n", host, dn_ipstr(ip, a), size, size + 28);

    seq = 0; sent = 0; got = 0; tmin = 0; tmax = 0; tsum = 0;
    start = dn_now();
    while (seq < count) {
        ++seq;
        out[0] = 8; out[1] = 0; put16(out + 2, 0); put16(out + 4, ident); put16(out + 6, seq);
        t0 = dn_now();
        out[8] = t0 >> 24; out[9] = t0 >> 16; out[10] = t0 >> 8; out[11] = t0;
        for (k = 12; k < 8 + size; k++) out[k] = k;
        if (dn_sendto(s, out, 8 + size, ip, 0) < 0) {
            printf("PING: sendto %s: no route (not on this machine's network)\n", dn_ipstr(ip, a));
            dn_close(s);
            return 1;
        }
        ++sent;
        deadline = t0 + wait;
        while (1) {
            n = dn_recvfrom_until(s, in, sizeof in, &from, &ttl, deadline);
            if (n < 0) break;
            if (n < 8 || in[0] != 0 || get16(in + 4) != ident || get16(in + 6) != seq) continue;
            t = dn_now() - t0;
            if (!got || t < tmin) tmin = t;
            if (t > tmax) tmax = t;
            tsum = tsum + t;
            ++got;
            if (t < 1) printf("%d bytes from %s: icmp_seq=%d ttl=%d time<1 ms\n", n, dn_ipstr(from, a), seq, ttl);
            else printf("%d bytes from %s: icmp_seq=%d ttl=%d time=%d ms\n", n, dn_ipstr(from, a), seq, ttl, t);
            break;
        }
        if (seq >= count) break;
        t = t0 + interval - dn_now();
        if (t > 0) dn_sleep(t);
    }
    dn_close(s);
    printf("\n--- %s ping statistics ---\n", host);
    printf("%d packets transmitted, %d received, %d%% packet loss, time %dms\n",
        sent, got, sent ? (sent - got) * 100 / sent : 0, dn_now() - start);
    if (got) printf("rtt min/avg/max = %d/%d/%d ms\n", tmin, tsum / got, tmax);
    return got ? 0 : 1;
}
