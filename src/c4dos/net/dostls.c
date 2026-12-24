// dostls.c -- libtls on C4DOS (plan-c4dos-net.md N7): C4IX's tls.c over
// BearSSL, built with -D TLS_C4DOS, needs four things of the machine, and
// this file gives them through dosnet. The socket is NET.SYS's: a receive
// waits as dosnet's do, the stack looked at meanwhile, until a deadline. A
// name is dosnet's to resolve (HOSTS, the switch's machines, DNS). The
// random numbers' strength is the world window's (INFO's C4I_WORLD, its
// WCAPS), as C4IX's /proc/random says it; the numbers themselves and the
// date come through the bare libc (ugetrandom, uclock). The files, the CA
// bundle among them, are DOS's.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tls.h"
#include "dosnet.h"
#include "dosnetc.h"
#include "dostls.h"

enum { C4I_WORLD = 0x2000000, W_CAPS = 0x5ac, WC_RANDOM = 2, WC_STRONG = 4 };
static int deadline, timed_out;

void tlsdos_deadline(int d) { deadline = d; }
int tlsdos_send(int s, const void *buf, int len) { return dn_send_all(s, (char *)buf, len) < 0 ? 0 - 1 : len; }
int tlsdos_recv(int s, void *buf, int len) {
    int n;
    n = dn_recv_until(s, (char *)buf, len, deadline);
    if (n == NET_TIMEDOUT) { timed_out = 1; errno = ETIMEDOUT; return 0 - 1; }
    if (n < 0) { errno = ECONNRESET; return 0 - 1; }
    return n;
}
void tlsdos_close(int s) { dn_close(s); }
int tlsdos_randomness(void) {
    int caps;
    caps = (__c4_info() & C4I_WORLD) ? *(int *)W_CAPS : 0;
    return (caps & WC_STRONG) ? 1 : (caps & WC_RANDOM) ? 2 : 3;
}
int tlsdos_dial(const char *host, const char *port, char *err, int errlen) {
    int ip, s, p;
    p = atoi(port);
    if (!(ip = dn_resolve((char *)host))) { snprintf(err, errlen, "can't find host %s", host); return 0 - 1; }
    s = dn_connect(ip, p, 30000);
    if (s < 0) {
        snprintf(err, errlen, "can't connect to %s port %d: %s", host, p,
                 s == NET_REFUSED ? "refused" : s == NET_TIMEDOUT ? "timed out" : "no route");
        return 0 - 1;
    }
    return s;
}
int tlsdos_rx(void *t, char *buf, int len, int d) {
    int n;
    deadline = d;
    timed_out = 0;
    n = (int)tls_read((struct tls *)t, buf, len);
    if (n >= 0) return n;
    return timed_out ? NET_TIMEDOUT : 0 - 1;
}
