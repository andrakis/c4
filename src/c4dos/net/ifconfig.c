// ifconfig.c -- IFCONFIG, and IPCONFIG through it: C4DOS's network card,
// shown and set through NET.SYS (dosnet.h; plan-c4dos-net.md 3.6).
//
//   IFCONFIG [NET0] [/ALL]                 net0 and lo
//   IFCONFIG NET0 a.b.c.d[/n] [GW g] [DNS d]   an address of one's own
//   IFCONFIG NET0 DHCP | /RENEW            the card's again (its lease, the switch's)
//   IFCONFIG /RELEASE                      no address until /RENEW
//
// Windows' spellings (/ALL, /RENEW, /RELEASE) are taken as well, so that
// IPCONFIG, which only passes its words on, means the same.

#include <stdio.h>
#include <string.h>
#include "dosnet.h"

extern int *__c4dos_api;
enum { D_VERSION = 5, D_DRVGET = 37 };
#define ALL 0xffffffff

static int *net;
static int info[NETI_WORDS];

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

static int parse_ip(char *s, int *bits) {
    int v, k, n, d;
    v = 0;
    for (k = 0; k < 4; k++) {
        if (*s < '0' || *s > '9') return 0;
        n = 0; d = 0;
        while (*s >= '0' && *s <= '9' && d < 4) { n = n * 10 + (*s - '0'); ++s; ++d; }
        if (n > 255) return 0;
        v = (v << 8) | n;
        if (k < 3) { if (*s != '.') return 0; ++s; }
    }
    if (bits) {
        *bits = 0;
        if (*s == '/') { ++s; n = 0; while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); ++s; } *bits = n; }
    }
    return *s ? 0 : v & ALL;
}

static void ip(int v) { printf("%d.%d.%d.%d", (v >> 24) & 255, (v >> 16) & 255, (v >> 8) & 255, v & 255); }

static int mask(int bits) { return bits <= 0 ? 0 : (int)((ALL << (32 - bits)) & ALL); }

static int ifinfo(void) { return ((int (*)(int *, int))net[NETT_IFINFO])(info, NETI_WORDS); }
static int ifset(int op, int a, int b) { return ((int (*)(int, int, int))net[NETT_IFSET])(op, a, b); }

static int show(void) {
    int m0, m1;
    static char *src[] = { "none", "from the card", "fixed (IFCONFIG)" };
    ifinfo();
    m0 = info[NETI_MAC0]; m1 = info[NETI_MAC1];
    printf("net0: MAC %02x:%02x:%02x:%02x:%02x:%02x, %s\n", m0 & 255, (m0 >> 8) & 255, (m0 >> 16) & 255, (m0 >> 24) & 255,
           m1 & 255, (m1 >> 8) & 255, (info[NETI_FLAGS] & NETF_LINK) ? "link up" : "no link");
    printf("      inet ");
    if (info[NETI_IP]) { ip(info[NETI_IP]); printf("/%d (mask ", info[NETI_BITS]); ip(mask(info[NETI_BITS])); printf(")"); }
    else printf("none");
    printf(", %s\n", src[info[NETI_SOURCE] >= 0 && info[NETI_SOURCE] <= 2 ? info[NETI_SOURCE] : 0]);
    printf("      gateway "); if (info[NETI_GW]) ip(info[NETI_GW]); else printf("none");
    printf(", DNS "); if (info[NETI_DNS]) ip(info[NETI_DNS]); else printf("none");
    printf(", MTU %d\n", info[NETI_MTU]);
    printf("      frames in %d (%d bytes), out %d (%d bytes), dropped %d\n",
           info[NETI_RXF], info[NETI_RXB], info[NETI_TXF], info[NETI_TXB], info[NETI_DROP]);
    printf("lo:   inet 127.0.0.1/8\n");
    return 0;
}

static int usage(void) {
    printf("usage: IFCONFIG [NET0] [/ALL]\n"
           "       IFCONFIG NET0 a.b.c.d[/n] [GW a.b.c.d] [DNS a.b.c.d]\n"
           "       IFCONFIG NET0 DHCP     (or /RENEW: the card's address again)\n"
           "       IFCONFIG /RELEASE      (no address until /RENEW)\n");
    return 1;
}

int main(int argc, char **argv) {
    int i, a, b, g;
    int *(*drvget)(char *);
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 9 || !__c4dos_api[D_DRVGET]) {
        printf("no network: needs C4DOS 1.1 and DEVICE=NET.SYS in CONFIG.SYS\n");
        return 1;
    }
    drvget = (int *(*)(char *))__c4dos_api[D_DRVGET];
    if (!(net = drvget("NET")) || net[NETT_MAGIC] != NETT_MAGIC_V) {
        printf("no network: NET.SYS is not loaded (no network card, or no DEVICE=NET.SYS in CONFIG.SYS)\n");
        return 1;
    }
    i = 1;
    if (i < argc && ci_eq(argv[i], "NET0")) ++i;
    if (i >= argc) return show();
    if (ci_eq(argv[i], "/ALL") || ci_eq(argv[i], "-a")) return show();
    if (ci_eq(argv[i], "/?") || ci_eq(argv[i], "-h")) return usage();
    if (ci_eq(argv[i], "DHCP") || ci_eq(argv[i], "/RENEW")) { ifset(NETS_CARD, 0, 0); return show(); }
    if (ci_eq(argv[i], "/RELEASE")) { ifset(NETS_RELEASE, 0, 0); return show(); }
    if (!(a = parse_ip(argv[i], &b)) || b < 0 || b > 32) { printf("IFCONFIG: %s is not an address\n", argv[i]); return usage(); }
    if (ifset(NETS_ADDR, a, b) < 0) { printf("IFCONFIG: NET.SYS refused %s\n", argv[i]); return 1; }
    for (++i; i < argc; i += 2) {
        if (i + 1 >= argc || !(g = parse_ip(argv[i + 1], 0))) return usage();
        if (ci_eq(argv[i], "GW")) ifset(NETS_GW, g, 0);
        else if (ci_eq(argv[i], "DNS")) ifset(NETS_DNS, g, 0);
        else return usage();
    }
    return show();
}
