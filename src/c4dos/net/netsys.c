// netsys.c -- NET.SYS, C4DOS's network driver (plan-c4dos-net.md).
//
//   DEVICE=NET.SYS [IP=a.b.c.d/n] [GW=a.b.c.d] [DNS=a.b.c.d] [QUIET]
//
// A resident image: C4DOS 1.1 loads it from CONFIG.SYS (API v9's driver
// files) and keeps it. It drives the c4net card, the window of registers
// at 0x580 that libjs (net.js), c4pc (its switch, net.c) and c4pc-host
// (--net udp: and lan:) all have (docs/c4pc-network.md), and offers its
// table (dosnet.h) by the name "NET".
//
// N0, this version: the card, its MAC and address, the route the card
// gives (CMD 4) and changes to them (STATUS's 4), counted and shown by
// IFCONFIG; an address of one's own instead. No frames yet: ARP, IP,
// ICMP, UDP and TCP come in N1 and N3.
//
// It needs DEVICE=CLOCK.SYS above it (the timers to come; the idle loop is
// the clock builds') and a card: it reads the window only on the machines
// that have one, and a machine with the window but no card reads 0 there,
// which is how "no network card" is told. Everything it holds is allocated
// as it loads, none of it later: a call from another program runs in that
// program's heap generation.

#include <stdio.h>
#include <string.h>
#include "dosnet.h"

extern int *__c4dos_api;

enum {
    NET_STATUS = 0x580, NET_MAC0 = 0x584, NET_MAC1 = 0x588, NET_IP = 0x58c,
    NET_ADDR = 0x590, NET_LEN = 0x594, NET_CMD = 0x598, NET_RXQ = 0x59c,
    NCMD_ROUTE = 4, NCMD_ACK = 5, NST_LINK = 1, NST_CHANGED = 4
};
enum { D_VERSION = 5, D_TIME = 15, D_DRVSET = 36, D_IDLEADD = 38, D_UNLOADADD = 40, D_VMAJ = 41, D_VMIN = 42 };
#define ALL 0xffffffff

static int table[NETT_WORDS];
static int info[NETI_WORDS];
static int fixed;                       // an address of one's own (IP=, ifset)
static int fix_ip, fix_bits, fix_gw, fix_dns;
static int released;                    // IPCONFIG /RELEASE: no address until the card's again

static int route_word(int k) {
    *(int *)NET_LEN = k;
    *(int *)NET_CMD = NCMD_ROUTE;
    return *(int *)NET_CMD;
}

// what the card says: its MAC, link, address and route; then a fixed
// address over it where one was given
static void conf(void) {
    int st, k, bits, gw, dns, mtu, ip;
    st = *(int *)NET_STATUS;
    info[NETI_MAC0] = *(int *)NET_MAC0;
    info[NETI_MAC1] = *(int *)NET_MAC1 & 0xffff;
    info[NETI_FLAGS] = NETF_CARD | ((st & NST_LINK) ? NETF_LINK : 0);
    ip = *(int *)NET_IP & ALL;
    gw = 0; dns = 0; bits = 24; mtu = 1500;
    k = route_word(0);
    if (k != -1) {
        gw = k & ALL;
        dns = route_word(1) & ALL;
        k = route_word(2);
        if (k >= 8 && k <= 30) bits = k;
        k = route_word(3);
        if (k >= 576 && k <= 1500) mtu = k;
    }
    if (!(st & NST_LINK)) ip = 0;
    info[NETI_MTU] = mtu;
    if (fixed) {
        info[NETI_IP] = fix_ip; info[NETI_BITS] = fix_bits;
        info[NETI_GW] = fix_gw; info[NETI_DNS] = fix_dns ? fix_dns : dns;
        info[NETI_SOURCE] = NETSRC_FIXED;
    } else if (released || !ip) {
        info[NETI_IP] = 0; info[NETI_BITS] = bits; info[NETI_GW] = 0; info[NETI_DNS] = 0;
        info[NETI_SOURCE] = NETSRC_NONE;
    } else {
        info[NETI_IP] = ip; info[NETI_BITS] = bits; info[NETI_GW] = gw; info[NETI_DNS] = dns;
        info[NETI_SOURCE] = NETSRC_CARD;
    }
}

// a turn: the card's news. ms until it wants another
static int net_poll(void) {
    ++info[NETI_POLLS];
    if (*(int *)NET_STATUS & NST_CHANGED) { *(int *)NET_CMD = NCMD_ACK; conf(); }
    return -1;                          // nothing of its own due (N0 has no timers): DOS and grin nap as they would
}
static int net_idle(int ctx) { return net_poll(); }
static int net_unloaded(int h) { ++info[NETI_UNLOADS]; return 0; }

static int net_ifinfo(int *out, int n) {
    int i;
    net_poll();
    if (n > NETI_WORDS) n = NETI_WORDS;
    for (i = 0; i < n; i++) out[i] = info[i];
    return n;
}

static int net_ifset(int op, int a, int b) {
    if (op == NETS_ADDR) {
        if (b < 0 || b > 32) return -1;
        fixed = 1; released = 0;
        fix_ip = a & ALL; fix_bits = b ? b : 24;
        if (!fix_gw && info[NETI_SOURCE] == NETSRC_CARD) fix_gw = info[NETI_GW];
    } else if (op == NETS_GW) { if (!fixed) return -1; fix_gw = a & ALL; }
    else if (op == NETS_DNS) { fix_dns = a & ALL; if (!fixed) { conf(); info[NETI_DNS] = fix_dns; return 0; } }
    else if (op == NETS_CARD) { fixed = 0; released = 0; fix_gw = 0; fix_dns = 0; }
    else if (op == NETS_RELEASE) { fixed = 0; released = 1; }
    else return -1;
    conf();
    return 0;
}

// "a.b.c.d" at s, with "/n" after it when bits is not 0; 0 when it is none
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

static int ci_prefix(char *s, char *p) {
    while (*p) {
        int a, b;
        a = *s; b = *p;
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return 0;
        ++s; ++p;
    }
    return 1;
}

static void indent(void) { printf("             "); }

static void show_ip(int v) { printf("%d.%d.%d.%d", (v >> 24) & 255, (v >> 16) & 255, (v >> 8) & 255, v & 255); }

int main(int argc, char **argv) {
    int i, b, quiet, mac0, mac1;
    int (*drvset)(char *, int *);
    int (*idleadd)(int (*)(int), int);
    int (*unloadadd)(int (*)(int));

    quiet = 0;
    for (i = 1; i < argc; i++) if (ci_prefix(argv[i], "QUIET")) quiet = 1;
    printf("NET.SYS      c4net driver, C4DOS %d.%d\n",
           __c4dos_api && __c4dos_api[D_VERSION] >= 9 ? __c4dos_api[D_VMAJ] : 1,
           __c4dos_api && __c4dos_api[D_VERSION] >= 9 ? __c4dos_api[D_VMIN] : 0);
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 9) { indent(); printf("not installed: needs C4DOS 1.1 (API v9)\n"); return 1; }
    if (!__c4dos_api[D_TIME]) { indent(); printf("not installed: needs DEVICE=CLOCK.SYS above it\n"); return 1; }
    mac0 = *(int *)NET_MAC0;
    mac1 = *(int *)NET_MAC1 & 0xffff;
    if (!mac0 && !mac1) { indent(); printf("not installed: no network card\n"); return 1; }

    for (i = 1; i < argc; i++) {
        if (ci_prefix(argv[i], "IP=")) {
            if (!(fix_ip = parse_ip(argv[i] + 3, &b))) { indent(); printf("not installed: %s is not an address (IP=a.b.c.d/n)\n", argv[i]); return 1; }
            fixed = 1; fix_bits = b ? b : 24;
        } else if (ci_prefix(argv[i], "GW=")) {
            if (!(fix_gw = parse_ip(argv[i] + 3, 0))) { indent(); printf("not installed: %s is not an address\n", argv[i]); return 1; }
        } else if (ci_prefix(argv[i], "DNS=")) {
            if (!(fix_dns = parse_ip(argv[i] + 4, 0))) { indent(); printf("not installed: %s is not an address\n", argv[i]); return 1; }
        } else if (!ci_prefix(argv[i], "QUIET")) { indent(); printf("not installed: %s? (IP=, GW=, DNS=, QUIET)\n", argv[i]); return 1; }
    }
    if (fix_gw && !fixed) { indent(); printf("not installed: GW= needs IP=\n"); return 1; }

    *(int *)NET_CMD = NCMD_ACK;         // what the card had to say is said now
    conf();
    table[NETT_MAGIC] = NETT_MAGIC_V;
    table[NETT_VERSION] = 1;
    table[NETT_POLL] = (int)net_poll;
    table[NETT_IFINFO] = (int)net_ifinfo;
    table[NETT_IFSET] = (int)net_ifset;
    drvset = (int (*)(char *, int *))__c4dos_api[D_DRVSET];
    idleadd = (int (*)(int (*)(int), int))__c4dos_api[D_IDLEADD];
    unloadadd = (int (*)(int (*)(int)))__c4dos_api[D_UNLOADADD];
    if (drvset("NET", table) < 0) { indent(); printf("not installed: DOS has no room for another driver\n"); return 1; }
    idleadd(net_idle, 0);
    unloadadd(net_unloaded);

    indent();
    printf("installed: %02x:%02x:%02x:%02x:%02x:%02x", mac0 & 255, (mac0 >> 8) & 255, (mac0 >> 16) & 255, (mac0 >> 24) & 255, mac1 & 255, (mac1 >> 8) & 255);
    if (!(info[NETI_FLAGS] & NETF_LINK)) printf(", no link\n");
    else if (!info[NETI_IP]) printf(", waiting for an address\n");
    else {
        printf("  "); show_ip(info[NETI_IP]); printf("/%d", info[NETI_BITS]);
        if (info[NETI_GW]) { printf("  gw "); show_ip(info[NETI_GW]); }
        if (info[NETI_DNS]) { printf("  dns "); show_ip(info[NETI_DNS]); }
        printf("%s\n", fixed ? " (IP=)" : "");
    }
    if (!quiet) { indent(); printf("IFCONFIG shows and sets it\n"); }
    return 0;
}
