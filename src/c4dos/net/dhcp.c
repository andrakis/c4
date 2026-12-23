// dhcp.c -- DHCP: the address the card leases, shown and taken again
// (plan-c4dos-net.md 3.5, the user's D2a).
//
//   DHCP                  the address in use and where it came from
//   DHCP /RENEW [/W S]    the card's address again (dropping one of one's
//                         own), waited for up to S seconds (10) when the
//                         card has none yet
//   DHCP /ON              the same, without waiting
//   DHCP /OFF             the address in use kept as one's own, whatever
//                         the card says later
//
// Every host already gives the card its address: libjs runs DHCP for a
// card on the relay, c4pc for a bridged machine and c4pc-host for --net
// lan:, and the switch gives the machines inside theirs (10.4.0.ID+1).
// NET.SYS takes it from the card, as C4IX's kernel does; there is no DHCP
// client of its own. The card renews its lease itself, and says so
// (STATUS's 4), which NET.SYS follows.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "dosnetc.h"

extern int *__c4dos_api;

static int *net;
static int v[NETI_WORDS];

static int ci_eq(char *a, char *b) {
    int x, y;
    while (*a && *b) {
        x = *a; y = *b;
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return 0;
        ++a; ++b;
    }
    return !*a && !*b;
}

static int ifset(int op, int a, int b) { return ((int (*)(int, int, int))net[NETT_IFSET])(op, a, b); }

static int show(void) {
    char a[20], g[20], d[20];
    dn_ifinfo(v, NETI_WORDS);
    if (!(v[NETI_FLAGS] & NETF_LINK)) { printf("net0: no link (the card is unplugged)\n"); return 1; }
    if (!v[NETI_IP]) { printf("net0: no address yet%s\n", v[NETI_SOURCE] == NETSRC_NONE ? " (DHCP /RENEW waits for the card's)" : ""); return 1; }
    printf("net0: %s/%d, %s\n", dn_ipstr(v[NETI_IP], a), v[NETI_BITS],
           v[NETI_SOURCE] == NETSRC_FIXED ? "an address of its own (IFCONFIG, IP=, DHCP /OFF)" : "the card's (its lease, or the switch's)");
    printf("      gateway %s, DNS %s\n", v[NETI_GW] ? dn_ipstr(v[NETI_GW], g) : "none", v[NETI_DNS] ? dn_ipstr(v[NETI_DNS], d) : "none");
    return 0;
}

static int usage(void) {
    printf("usage: DHCP [/RENEW [/W SECONDS] | /ON | /OFF]\n");
    return 2;
}

int main(int argc, char **argv) {
    int k, wait, renew, until;
    if (!(net = dn_open("DHCP"))) return 1;
    renew = 0; wait = 10;
    for (k = 1; k < argc; k++) {
        if (ci_eq(argv[k], "/RENEW") || ci_eq(argv[k], "-r")) renew = 1;
        else if (ci_eq(argv[k], "/ON")) { renew = 1; wait = 0; }
        else if ((ci_eq(argv[k], "/W") || ci_eq(argv[k], "-w")) && k + 1 < argc) wait = atoi(argv[++k]);
        else if (ci_eq(argv[k], "/OFF")) {
            dn_ifinfo(v, NETI_WORDS);
            if (!v[NETI_IP]) { printf("DHCP: no address to keep\n"); return 1; }
            ifset(NETS_ADDR, v[NETI_IP], v[NETI_BITS]);
            if (v[NETI_GW]) ifset(NETS_GW, v[NETI_GW], 0);
            if (v[NETI_DNS]) ifset(NETS_DNS, v[NETI_DNS], 0);
            return show();
        }
        else return usage();
    }
    if (!renew) return show();
    ifset(NETS_CARD, 0, 0);
    dn_ifinfo(v, NETI_WORDS);
    if (!v[NETI_IP] && wait > 0) {
        printf("DHCP: waiting for the card's address (%d s)...\n", wait);
        until = dn_now() + wait * 1000;
        while (!v[NETI_IP] && dn_now() - until < 0) { dn_sleep(100); dn_ifinfo(v, NETI_WORDS); }
    }
    return show();
}
