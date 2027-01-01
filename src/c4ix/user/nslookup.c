// C4IX userland: nslookup -- a name's address (docs/c4pc-network.md, N4).
//
//   nslookup NAME           as ping and nc find it: a dotted address,
//                           localhost, a machine on the hypervisor's switch
//                           (its name, vmN, control), or DNS
//   nslookup NAME SERVER    DNS alone, asked of SERVER
//
// DNS is an A query to the server the router names (10.4.0.254, which
// sends it on to the PC's network's), or SERVER: two tries of 1.5 s.

#include "c4ix_user.h"
#include "c4ix_net.h"

int main(int argc, char **argv) {
    long v[NI_WORDS];
    int ip, dns;
    char a[20], b[20];
    if (argc < 2 || argc > 3) { ufprintf(STDERR, "usage: nslookup NAME [SERVER]\n"); return 2; }
    dns = 0;
    if (argc == 3 && !(dns = uresolve(argv[2]))) { ufprintf(STDERR, "nslookup: %s: unknown server\n", argv[2]); return 2; }
    if (!dns && unetinfo(v) >= NI_WORDS) dns = v[NI_DNS];
    if (dns) uprintf("Server:  %s\n", uipstr(dns, a));
    else uprintf("Server:  (none: no router on the switch)\n");
    ip = argc == 3 ? udnsq(argv[1], dns) : uresolve(argv[1]);
    if (!ip) { uprintf("** cannot find %s\n", argv[1]); return 1; }
    uprintf("Name:    %s\n", argv[1]);
    uprintf("Address: %s\n", uipstr(ip, b));
    return 0;
}
