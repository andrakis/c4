// nslookup.c -- NSLOOKUP: a name's address (C4IX's nslookup on NET.SYS).
//
//   NSLOOKUP NAME           as PING finds it: a dotted address, localhost,
//                           a machine on the hypervisor's switch, or DNS
//   NSLOOKUP NAME SERVER    DNS alone, asked of SERVER
//
// DNS is an A query to the server the card's route names (c4pc's router,
// 10.4.0.254; the relay's, 10.5.0.1), IFCONFIG's, or SERVER: two tries of
// 1.5 s.

#include <stdio.h>
#include "dosnet.h"
#include "dosnetc.h"

int main(int argc, char **argv) {
    int v[NETI_WORDS], ip, dns;
    char a[20], b[20];
    if (argc < 2 || argc > 3) { printf("usage: NSLOOKUP NAME [SERVER]\n"); return 2; }
    if (!dn_open("NSLOOKUP")) return 2;
    dns = 0;
    if (argc == 3 && !(dns = dn_resolve(argv[2]))) { printf("NSLOOKUP: %s: unknown server\n", argv[2]); return 2; }
    if (!dns && dn_ifinfo(v, NETI_WORDS) >= NETI_WORDS) dns = v[NETI_DNS];
    if (dns) printf("Server:  %s\n", dn_ipstr(dns, a));
    else printf("Server:  (none: no DNS server; IFCONFIG NET0 ... DNS a.b.c.d names one)\n");
    ip = argc == 3 ? dn_dnsq(argv[1], dns) : dn_resolve(argv[1]);
    if (!ip) { printf("** cannot find %s\n", argv[1]); return 1; }
    printf("Name:    %s\n", argv[1]);
    printf("Address: %s\n", dn_ipstr(ip, b));
    return 0;
}
