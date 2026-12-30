// C4IX userland: ifconfig -- the machine's network (docs/c4pc-network.md).
//
//   ifconfig                      net0, the c4net card, and lo
//   ifconfig net0 A.B.C.D[/BITS]  net0's address (a mask of BITS, 24 if not said)
//   ifconfig gw A.B.C.D [dns A.B.C.D]
//                                 the gateway and DNS server (0.0.0.0: none);
//                                 the switch's router (c4pc's, N4) gives both
//
// The card is c4pc's: each machine of the hypervisor's has one on its
// switch, 10.4.0.ID+1/24 on nat (VM 0, the control, is 10.4.0.1), or on
// another network (vm net, vm network: docs/c4pc-network.md "Networks").

#include "c4ix_user.h"
#include "c4ix_net.h"

static int bits_of(int mask) {
    int n;
    n = 0;
    while (n < 32 && (mask >> (31 - n)) & 1) ++n;
    return n;
}

int main(int argc, char **argv) {
    long v[NI_WORDS];
    int ip, bits, gw, dns;
    char a[20], b[20], c[20];
    if ((argc == 3 || argc == 5) && !ustrcmp(argv[1], "gw")) {
        gw = 0; dns = 0;
        if (ustrcmp(argv[2], "0.0.0.0") && !(gw = uparseip(argv[2], 0))) { ufprintf(STDERR, "ifconfig: %s: not an address\n", argv[2]); return 2; }
        if (argc == 5) {
            if (ustrcmp(argv[3], "dns") || (ustrcmp(argv[4], "0.0.0.0") && !(dns = uparseip(argv[4], 0)))) { ufprintf(STDERR, "usage: ifconfig gw A.B.C.D [dns A.B.C.D]\n"); return 2; }
        } else if (unetinfo(v) >= NI_WORDS) dns = v[NI_DNS];
        if (!uroot("ifconfig", "set the gateway")) return 1;
        if (unetroute(gw, dns) < 0) { ufprintf(STDERR, "ifconfig: the gateway could not be set\n"); return 1; }
        return 0;
    }
    if (argc == 3 && !ustrcmp(argv[1], "net0")) {
        if (!(ip = uparseip(argv[2], &bits))) { ufprintf(STDERR, "ifconfig: %s: not an address\n", argv[2]); return 2; }
        if (bits < 0) bits = 24;
        if (!uroot("ifconfig", "set the address")) return 1;
        if (unetset(ip, bits) < 0) { ufprintf(STDERR, "ifconfig: /%d: not a mask C4IX takes (8 to 30)\n", bits); return 1; }
        return 0;
    }
    if (argc != 1) { ufprintf(STDERR, "usage: ifconfig [net0 A.B.C.D[/BITS] | gw A.B.C.D [dns A.B.C.D]]\n"); return 2; }
    if (unetinfo(v) < NI_WORDS) { ufprintf(STDERR, "ifconfig: this kernel has no network\n"); return 1; }
    if (v[NI_UP] == 2) {
        uprintf("net0: flags=BROADCAST  mtu 1500  (c4net, no link: unplugged -- vm net NAME none)\n");
        uprintf("        ether %02x:%02x:%02x:%02x:%02x:%02x\n", v[NI_MAC], v[NI_MAC + 1], v[NI_MAC + 2],
            v[NI_MAC + 3], v[NI_MAC + 4], v[NI_MAC + 5]);
    } else if (v[NI_UP]) {
        // where on the switch (docs/c4pc-network.md): a bridged port's MAC is
        // locally administered, 06:...; inside a NAT network the router is the
        // gateway and DNS server both, on a host-only one the gateway alone
        if ((v[NI_MAC] & 255) == 6) uprintf("net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, bridged onto the PC's LAN)\n");
        else if (v[NI_GW] && v[NI_GW] == v[NI_DNS]) uprintf("net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, inside: the switch's router, NAT)\n");
        else if (v[NI_GW]) uprintf("net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, host-only: the switch's router, no way out)\n");
        else uprintf("net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, the hypervisor's switch)\n");
        uprintf("        inet %s  netmask %s  broadcast %s\n", uipstr(v[NI_IP], a), uipstr(v[NI_MASK], b),
            uipstr(v[NI_IP] | (v[NI_MASK] ^ NET_ALL), c));
        uprintf("        ether %02x:%02x:%02x:%02x:%02x:%02x\n", v[NI_MAC], v[NI_MAC + 1], v[NI_MAC + 2],
            v[NI_MAC + 3], v[NI_MAC + 4], v[NI_MAC + 5]);
        if (v[NI_GW]) uprintf("        gateway %s  dns %s\n", uipstr(v[NI_GW], a), uipstr(v[NI_DNS], b));
        else uprintf("        no gateway\n");
        uprintf("        RX packets %d  bytes %d\n", v[NI_RX], v[NI_RXB]);
        uprintf("        TX packets %d  bytes %d\n", v[NI_TX], v[NI_TXB]);
        uprintf("        dropped %d  malformed %d  to no port %d\n", v[NI_DROP], v[NI_BAD], v[NI_NOPORT]);
    } else uprintf("net0: none (c4pc's hypervisor gives each machine one: GRUB's \"C4PC hypervisor\" entries)\n");
    uprintf("lo: flags=UP,LOOPBACK,RUNNING  mtu 1500\n");
    uprintf("        inet 127.0.0.1  netmask 255.0.0.0\n");
    uprintf("        packets %d\n", v[NI_LO]);
    uprintf("sockets open: %d (/%d)\n", v[NI_SOCKS], bits_of(v[NI_MASK]));
    return 0;
}
