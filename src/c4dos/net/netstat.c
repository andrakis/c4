// netstat.c -- NETSTAT: NET.SYS's sockets and its counts (C4IX's netstat
// on NET.SYS).
//
//   NETSTAT        each socket: protocol, bytes waiting in and out, local
//                  port, peer, TCP state; then the counts

#include <stdio.h>
#include "dosnet.h"
#include "dosnetc.h"

extern int *__c4dos_api;
enum { MAXS = 16 };

static char *states[] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RECV", "ESTABLISHED", "FIN_WAIT1",
                          "FIN_WAIT2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };

int main(int argc, char **argv) {
    int *net, o[MAXS * NETO_WORDS], v[NETI_WORDS], n, k, *w;
    char a[20], peer[32], local[32];
    if (!(net = dn_open("NETSTAT"))) return 1;
    n = ((int (*)(int *, int))net[NETT_SOCKETS])(o, MAXS);
    dn_ifinfo(v, NETI_WORDS);
    printf("Proto Recv-Q Send-Q Local Address          Foreign Address        State\n");
    for (k = 0; k < n; k++) {
        w = o + k * NETO_WORDS;
        sprintf(local, "%s:%d", v[NETI_IP] ? dn_ipstr(v[NETI_IP], a) : "0.0.0.0", w[NETO_PORT]);
        if (w[NETO_KIND] == NETK_TCP && w[NETO_RIP]) sprintf(peer, "%s:%d", dn_ipstr(w[NETO_RIP], a), w[NETO_RPORT]);
        else sprintf(peer, "*:*");
        printf("%-5s %6d %6d %-22s %-22s %s\n",
               w[NETO_KIND] == NETK_TCP ? "tcp" : w[NETO_KIND] == NETK_UDP ? "udp" : "icmp",
               w[NETO_QUEUED], w[NETO_SENDQ], local, peer,
               w[NETO_KIND] == NETK_TCP && w[NETO_STATE] >= 0 && w[NETO_STATE] <= 10 ? states[w[NETO_STATE]] : "");
    }
    printf("\nframes in %d, out %d; dropped %d, bad %d; pings answered %d; UDP to no port %d\n",
           v[NETI_RXF], v[NETI_TXF], v[NETI_DROP], v[NETI_BAD], v[NETI_ECHO], v[NETI_NOPORT]);
    printf("TCP: %d segments sent, %d sent again, %d resets\n", v[NETI_TSEG], v[NETI_TREX], v[NETI_TRST]);
    return 0;
}
