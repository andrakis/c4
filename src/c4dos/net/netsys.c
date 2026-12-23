// netsys.c -- NET.SYS, C4DOS's network driver (plan-c4dos-net.md).
//
//   DEVICE=NET.SYS [IP=a.b.c.d/n] [GW=a.b.c.d] [DNS=a.b.c.d] [SOCKETS=n] [QUIET]
//
// A resident image: C4DOS 1.1 loads it from CONFIG.SYS (API v9's driver
// files) and keeps it. It drives the c4net card, the window of registers
// at 0x580 that libjs (net.js), c4pc (its switch, net.c) and c4pc-host
// (--net udp: and lan:) all have (docs/c4pc-network.md), and offers its
// table (dosnet.h) by the name "NET".
//
// N0: the card, its MAC and address, the route the card gives (CMD 4) and
// changes to them (STATUS's 4); an address of one's own instead.
// N1, this version: ARP, IPv4, ICMP echo (answered here; replies to
// PING's sockets), UDP and loopback, and sockets for UDP and ICMP. TCP
// comes in N3. The protocols are C4IX's (src/c4ix/net.c), cut down to a
// driver nobody interrupts: no locks, no scheduler, no vnodes; the same
// names where the code is the same, so that a fix can go both ways.
//
// Cooperative. Nothing here runs unless it is called: by a program (every
// call looks at the card first), by DOS while it waits at the prompt (the
// idle hook), or by grin once a pass. While a program that never calls
// runs (a game), frames wait in the switch's queue, and past 64 are
// dropped there.
//
// It needs DEVICE=CLOCK.SYS above it and a card: it reads the window only
// on the machines that have one, and a machine with the window but no card
// reads 0 there, which is how "no network card" is told. Everything it
// holds is in its data, allocated as it loads and never later: a call from
// another program runs in that program's heap generation.

#include <stdio.h>
#include <string.h>
#include "dosnet.h"

extern int *__c4dos_api;

enum {
    NET_STATUS = 0x580, NET_MAC0 = 0x584, NET_MAC1 = 0x588, NET_IP = 0x58c,
    NET_ADDR = 0x590, NET_LEN = 0x594, NET_CMD = 0x598, NET_RXQ = 0x59c,
    NCMD_SEND = 1, NCMD_RECV = 2, NCMD_RESOLVE = 3, NCMD_ROUTE = 4, NCMD_ACK = 5,
    NST_LINK = 1, NST_RX = 2, NST_CHANGED = 4
};
enum { D_VERSION = 5, D_TIME = 15, D_IMAGE = 35, D_DRVSET = 36, D_IDLEADD = 38, D_UNLOADADD = 40, D_VMAJ = 41, D_VMIN = 42 };
enum {
    FRAME = 1536, MTU = 1500, UDP_MAX = 1472, QD = 1480,
    NSOCK = 16, SOCK0 = 8, SQ = 4, NARP = 16, LOQ = 8,
    ET_IP = 2048, ET_ARP = 2054, IP_ICMP = 1, IP_UDP = 17,
    EPHEM = 49152
};
#define ALL 0xffffffff
#define LOCALHOST 2130706433      /* 127.0.0.1 */

static int table[NETT_WORDS];
static int info[NETI_WORDS];
static int fixed;                       // an address of one's own (IP=, ifset)
static int fix_ip, fix_bits, fix_gw, fix_dns;
static int released;                    // IPCONFIG /RELEASE: no address until the card's again
static int busy;                        // the stack is running (a call, the hook): not again inside it
static int nsock;                       // sockets there may be (SOCKETS=, NSOCK at most)

// the address in use, its mask, the gateway; the card's MAC
static int my_ip, my_mask, my_gw;
static char mac[6];
static int ip_id;

static char rxf[FRAME];                 // a frame from the card
static char txf[FRAME];                 // ... to it: a datagram is built here, at txf + 34
static char lof[FRAME];                 // a datagram going round inside (loopback)
static char hold[FRAME];                // ARP's held datagrams go out through here

// loopback's queue
static char loq[LOQ * MTU];
static int loq_len[LOQ];
static int lo_head, lo_tail, lo_busy;

// ARP: an address's MAC, and one datagram held while it is asked for
static int arp_ip[NARP];
static int arp_ok[NARP];
static char arp_mac[NARP * 6];
static char arp_pend[NARP * MTU];
static int arp_plen[NARP];
static int arp_next;

// sockets: kind (0 free), port (ICMP: the ident), the image that made it,
// and a queue of SQ datagrams, QD bytes each, from s_qip:s_qport
static int s_kind[NSOCK];
static int s_port[NSOCK];
static int s_owner[NSOCK];
static char s_q[NSOCK * SQ * QD];
static int s_qlen[NSOCK * SQ];
static int s_qip[NSOCK * SQ];
static int s_qport[NSOCK * SQ];
static int s_head[NSOCK];
static int s_tail[NSOCK];
static int s_drop[NSOCK];
static int s_next = EPHEM;

static int g16(char *p) { return (p[0] & 255) << 8 | (p[1] & 255); }
static int g32(char *p) { return ((p[0] & 255) << 24 | (p[1] & 255) << 16 | (p[2] & 255) << 8 | (p[3] & 255)) & ALL; }
static void p16(char *p, int v) { p[0] = v >> 8; p[1] = v; }
static void p32(char *p, int v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
// the ones' complement sum of N bytes at P, added to SUM, folded to 16 bits
static int csum(char *p, int n, int sum) {
    while (n > 1) {
        sum = sum + ((p[0] & 255) << 8 | (p[1] & 255));
        p = p + 2;
        n = n - 2;
    }
    if (n > 0) sum = sum + ((p[0] & 255) << 8);
    while (sum >> 16) sum = (sum & 65535) + (sum >> 16);
    return sum;
}
// the sum over a UDP datagram's N bytes at U and its pseudo-header
static int psum(int src, int dst, int proto, char *u, int n) {
    int sum;
    sum = (src >> 16 & 65535) + (src & 65535) + (dst >> 16 & 65535) + (dst & 65535) + proto + n;
    return csum(u, n, sum);
}
static int is_loop(int a) { return ((a >> 24) & 255) == 127; }
static int bcast(void) { return (my_ip | (my_mask ^ ALL)) & ALL; }
// the address a datagram to DST goes from
static int src_for(int dst) { return is_loop(dst) || !my_ip ? LOCALHOST : my_ip; }
static int mask_of(int bits) { return bits <= 0 ? 0 : (int)((ALL << (32 - bits)) & ALL); }

// ---- the card ----
static int route_word(int k) {
    *(int *)NET_LEN = k;
    *(int *)NET_CMD = NCMD_ROUTE;
    return *(int *)NET_CMD;
}

static int card_send(char *f, int len) {
    int r;
    *(int *)NET_ADDR = (int)f;
    *(int *)NET_LEN = len;
    *(int *)NET_CMD = NCMD_SEND;
    r = *(int *)NET_CMD;
    if (r > 0) { ++info[NETI_TXF]; info[NETI_TXB] = info[NETI_TXB] + len; }
    return r;
}

// what the card says: its MAC, link, address and route; then a fixed
// address over it where one was given. A new address forgets ARP.
static void conf(void) {
    int st, k, bits, gw, dns, mtu, ip, was;
    was = my_ip;
    st = *(int *)NET_STATUS;
    info[NETI_MAC0] = *(int *)NET_MAC0;
    info[NETI_MAC1] = *(int *)NET_MAC1 & 0xffff;
    k = info[NETI_MAC0];
    mac[0] = k; mac[1] = k >> 8; mac[2] = k >> 16; mac[3] = k >> 24;
    mac[4] = info[NETI_MAC1]; mac[5] = info[NETI_MAC1] >> 8;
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
        info[NETI_IP] = 0; info[NETI_BITS] = bits; info[NETI_GW] = 0; info[NETI_DNS] = fix_dns;
        info[NETI_SOURCE] = NETSRC_NONE;
    } else {
        info[NETI_IP] = ip; info[NETI_BITS] = bits; info[NETI_GW] = gw; info[NETI_DNS] = fix_dns ? fix_dns : dns;
        info[NETI_SOURCE] = NETSRC_CARD;
    }
    my_ip = info[NETI_IP];
    my_mask = mask_of(info[NETI_BITS]);
    my_gw = info[NETI_GW];
    if (my_ip != was) { memset((char *)arp_ok, 0, sizeof arp_ok); memset((char *)arp_plen, 0, sizeof arp_plen); }
}

static void ip_in(char *p, int len);

// the Ethernet header at F: to DST's MAC (6 bytes at D), from this card, TYPE
static void eth_hdr(char *f, char *d, int type) {
    memcpy(f, d, 6);
    memcpy(f + 6, mac, 6);
    p16(f + 12, type);
}

// an ARP packet of OP (1 request, 2 reply) to TIP at TMAC (broadcast for a
// request); built in its own frame, so a datagram in txf is left as it is
static char arpf[64];
static void arp_send(int op, int tip, char *tmac) {
    char *a;
    char ff[6];
    memset(ff, 255, 6);
    eth_hdr(arpf, op == 1 ? ff : tmac, ET_ARP);
    a = arpf + 14;
    p16(a, 1); p16(a + 2, ET_IP); a[4] = 6; a[5] = 4; p16(a + 6, op);
    memcpy(a + 8, mac, 6); p32(a + 14, my_ip);
    if (op == 1) memset(a + 18, 0, 6); else memcpy(a + 18, tmac, 6);
    p32(a + 24, tip);
    card_send(arpf, 42);
}
static int arp_find(int ip) {
    int k;
    for (k = 0; k < NARP; k++) if (arp_ip[k] == ip && (arp_ok[k] || arp_plen[k])) return k;
    return -1;
}
// IP is at MAC M: kept, and a datagram held for it sent
static void arp_learn(int ip, char *m) {
    int k;
    if ((k = arp_find(ip)) < 0) {
        k = arp_next;
        arp_next = (arp_next + 1) % NARP;
        arp_ip[k] = ip;
        arp_plen[k] = 0;
    }
    memcpy(arp_mac + k * 6, m, 6);
    arp_ok[k] = 1;
    if (arp_plen[k]) {
        eth_hdr(hold, m, ET_IP);
        memcpy(hold + 14, arp_pend + k * MTU, arp_plen[k]);
        card_send(hold, 14 + arp_plen[k]);
        arp_plen[k] = 0;
    }
}
static void arp_in(char *a, int len) {
    int op, sip, tip;
    if (len < 28 || g16(a) != 1 || g16(a + 2) != ET_IP || a[4] != 6 || a[5] != 4) return;
    op = g16(a + 6);
    sip = g32(a + 14);
    tip = g32(a + 24);
    if (!my_ip || tip != my_ip) return;
    arp_learn(sip, a + 8);
    if (op == 1) arp_send(2, sip, a + 8);
}

// ---- IPv4 ----

// the datagram at txf + 14, its payload (PLEN bytes) at txf + 34 already,
// of PROTO to DST: round inside, to the card, or held for ARP. PLEN, or -1
// (no route)
static int ip_out(int proto, int dst, int plen) {
    char *h;
    char ff[6];
    int len, k, src, hop;
    h = txf + 14;
    len = 20 + plen;
    src = src_for(dst);
    h[0] = 69; h[1] = 0; p16(h + 2, len); ip_id = (ip_id + 1) & 65535; p16(h + 4, ip_id);
    p16(h + 6, 16384); h[8] = 64; h[9] = proto; p16(h + 10, 0);
    p32(h + 12, src); p32(h + 16, dst);
    p16(h + 10, csum(h, 20, 0) ^ 65535);
    if (is_loop(dst) || (my_ip && dst == my_ip)) {
        // round inside: queued, and taken in as the call that sent it ends
        if (lo_head - lo_tail >= LOQ) { ++info[NETI_DROP]; return plen; }
        memcpy(loq + (lo_head % LOQ) * MTU, h, len);
        loq_len[lo_head % LOQ] = len;
        lo_head = lo_head + 1;
        ++info[NETI_LOOP];
        return plen;
    }
    if (!my_ip) return -1;
    if (dst == ALL || dst == bcast()) {
        memset(ff, 255, 6);
        eth_hdr(txf, ff, ET_IP);
        card_send(txf, 14 + len);
        return plen;
    }
    // off the subnet: by the gateway, if there is one
    hop = dst;
    if ((dst ^ my_ip) & my_mask) { if (!my_gw) return -1; hop = my_gw; }
    k = arp_find(hop);
    if (k >= 0 && arp_ok[k]) {
        eth_hdr(txf, arp_mac + k * 6, ET_IP);
        card_send(txf, 14 + len);
        return plen;
    }
    // held (the last one asked for, if more come first), and asked for
    if (k < 0) {
        k = arp_next;
        arp_next = (arp_next + 1) % NARP;
        arp_ip[k] = hop;
        arp_ok[k] = 0;
    }
    memcpy(arp_pend + k * MTU, h, len);
    arp_plen[k] = len;
    arp_send(1, hop, 0);
    return plen;
}

// loopback's queue taken in, and what that sends round inside too
static void lo_drain(void) {
    int k, n;
    if (lo_busy) return;
    lo_busy = 1;
    while (lo_tail != lo_head) {
        k = lo_tail % LOQ;
        n = loq_len[k];
        memcpy(lof, loq + k * MTU, n);
        lo_tail = lo_tail + 1;
        ip_in(lof, n);
    }
    lo_busy = 0;
}

// a datagram for socket S from IP:PORT
static void sock_put(int s, int ip, int port, char *d, int n) {
    int at;
    if (s_head[s] - s_tail[s] >= SQ) { ++s_drop[s]; return; }
    at = s * SQ + s_head[s] % SQ;
    if (n > QD) n = QD;
    memcpy(s_q + at * QD, d, n);
    s_qlen[at] = n;
    s_qip[at] = ip;
    s_qport[at] = port;
    s_head[s] = s_head[s] + 1;
}

// an echo reply is built in its own frame: the request may be in txf's
// place (loopback takes in from lof, the card from rxf, but a reply must
// not overwrite a datagram ip_out is holding)
static void icmp_in(int src, char *m, int n, int ttl) {
    int s, id;
    if (n < 8 || csum(m, n, 0) != 65535) { ++info[NETI_BAD]; return; }
    if ((m[0] & 255) == 8) {
        // an echo request: the same back, as a reply
        if (n > MTU - 20) return;
        memmove(txf + 34, m, n);
        txf[34] = 0;
        p16(txf + 36, 0);
        p16(txf + 36, csum(txf + 34, n, 0) ^ 65535);
        ++info[NETI_ECHO];
        ip_out(IP_ICMP, src, n);
        return;
    }
    if ((m[0] & 255) != 0) return;
    // a reply: to the ping whose ident it has (or one that took none)
    id = g16(m + 4);
    for (s = 0; s < nsock; s++)
        if (s_kind[s] == NETK_ICMP && (s_port[s] == id || !s_port[s])) sock_put(s, src, ttl, m, n);
}

static void udp_in(int src, int dst, char *u, int n) {
    int ulen, port, s;
    if (n < 8) return;
    ulen = g16(u + 4);
    if (ulen < 8 || ulen > n) { ++info[NETI_BAD]; return; }
    if (g16(u + 6) && psum(src, dst, IP_UDP, u, ulen) != 65535) { ++info[NETI_BAD]; return; }
    port = g16(u + 2);
    for (s = 0; s < nsock; s++)
        if (s_kind[s] == NETK_UDP && s_port[s] == port) { sock_put(s, src, g16(u), u + 8, ulen - 8); return; }
    ++info[NETI_NOPORT];
}

static void ip_in(char *p, int len) {
    int hl, tl, dst, src;
    if (len < 20 || ((p[0] >> 4) & 15) != 4) { ++info[NETI_BAD]; return; }
    hl = (p[0] & 15) * 4;
    tl = g16(p + 2);
    if (hl < 20 || tl > len || tl < hl || csum(p, hl, 0) != 65535) { ++info[NETI_BAD]; return; }
    if (g16(p + 6) & 16383) return;                   // a fragment: not taken
    src = g32(p + 12);
    dst = g32(p + 16);
    if (!is_loop(dst) && dst != my_ip && dst != ALL && dst != bcast()) return;
    if ((p[9] & 255) == IP_ICMP) icmp_in(src, p + hl, tl - hl, p[8] & 255);
    else if ((p[9] & 255) == IP_UDP) udp_in(src, dst, p + hl, tl - hl);
}

// every frame the card has: taken in
static void card_poll(void) {
    int n, guard;
    guard = 0;
    while (guard < 64 && *(int *)NET_RXQ > 0) {
        *(int *)NET_ADDR = (int)rxf;
        *(int *)NET_LEN = FRAME;
        *(int *)NET_CMD = NCMD_RECV;
        n = *(int *)NET_CMD;
        if (n <= 0) break;
        if (n > FRAME) n = FRAME;
        ++info[NETI_RXF];
        info[NETI_RXB] = info[NETI_RXB] + n;
        if (n >= 14 && g16(rxf + 12) == ET_ARP) arp_in(rxf + 14, n - 14);
        else if (n >= 34 && g16(rxf + 12) == ET_IP) ip_in(rxf + 14, n - 14);
        ++guard;
    }
}

// a turn: the card's news and its frames, and what went round inside.
// ms until it wants another: soon while a socket is open (a program is
// waiting for an answer), else -1, nothing of its own due
static int net_poll(void) {
    int s;
    if (busy) return -1;
    busy = 1;
    ++info[NETI_POLLS];
    if (*(int *)NET_STATUS & NST_CHANGED) { *(int *)NET_CMD = NCMD_ACK; conf(); }
    card_poll();
    lo_drain();
    busy = 0;
    for (s = 0; s < nsock; s++) if (s_kind[s]) return 10;
    return -1;
}
static int net_idle(int ctx) { return net_poll(); }

// every call into the stack: the card first, and what it sent round inside after
static void enter(void) { if (!busy) { busy = 1; card_poll(); } else busy = busy + 1; }
static void leave(void) { if (busy == 1) lo_drain(); busy = busy - 1; }

static int net_ifinfo(int *out, int n) {
    int i, k;
    net_poll();
    k = 0;
    for (i = 0; i < nsock; i++) if (s_kind[i]) ++k;
    info[NETI_SOCKS] = k;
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
    else if (op == NETS_DNS) fix_dns = a & ALL;
    else if (op == NETS_CARD) { fixed = 0; released = 0; fix_gw = 0; fix_dns = 0; }
    else if (op == NETS_RELEASE) { fixed = 0; released = 1; }
    else return -1;
    conf();
    return 0;
}

// ---- sockets ----

static int cur_image(void) {
    int (*image)(int);
    image = (int (*)(int))__c4dos_api[D_IMAGE];
    return image ? image(0) : 0;
}

static int net_socket(int kind) {
    int s;
    if (kind != NETK_UDP && kind != NETK_ICMP) return -1;
    for (s = 0; s < nsock && s_kind[s]; s++) ;
    if (s >= nsock) return -1;
    s_kind[s] = kind;
    s_port[s] = 0;
    s_owner[s] = cur_image();
    s_head[s] = 0;
    s_tail[s] = 0;
    s_drop[s] = 0;
    return s;
}
static int port_used(int kind, int port) {
    int s;
    for (s = 0; s < nsock; s++) if (s_kind[s] == kind && s_port[s] == port) return 1;
    return 0;
}
static int net_bind(int s, int port) {
    int tries;
    if (s < 0 || s >= nsock || !s_kind[s] || port < 0 || port > 65535) return -1;
    if (port) {
        if (port_used(s_kind[s], port) && s_port[s] != port) return -1;
        s_port[s] = port;
        return port;
    }
    for (tries = 0; tries < 16384; tries++) {
        port = s_next;
        s_next = s_next >= 65535 ? EPHEM : s_next + 1;
        if (!port_used(s_kind[s], port)) { s_port[s] = port; return port; }
    }
    return -1;
}
static int net_close(int s) {
    if (s < 0 || s >= nsock || !s_kind[s]) return -1;
    s_kind[s] = 0;
    return 0;
}
// an image is going: its sockets go with it (DOS's unload hook)
static int net_unloaded(int h) {
    int s;
    ++info[NETI_UNLOADS];
    for (s = 0; s < nsock; s++) if (s_kind[s] && s_owner[s] == h) s_kind[s] = 0;
    return 0;
}

// W = {buf, len, ip, port}: a UDP datagram, or an ICMP message as it is (its sum filled)
static int net_sendto(int s, int *w) {
    int len, r, dst;
    char *u;
    if (s < 0 || s >= nsock || !s_kind[s]) return -1;
    len = w[1];
    dst = w[2] & ALL;
    if (!dst) return -1;
    if (s_kind[s] == NETK_UDP && !s_port[s] && net_bind(s, 0) < 0) return -1;
    enter();
    u = txf + 34;
    if (s_kind[s] == NETK_UDP) {
        if (len < 0 || len > UDP_MAX) { leave(); return -1; }
        p16(u, s_port[s]); p16(u + 2, w[3]); p16(u + 4, len + 8); p16(u + 6, 0);
        memcpy(u + 8, (char *)w[0], len);
        r = psum(src_for(dst), dst, IP_UDP, u, len + 8) ^ 65535;
        p16(u + 6, r ? r : 65535);
        r = ip_out(IP_UDP, dst, len + 8);
        if (r >= 0) r = len;
    } else {
        if (len < 8 || len > MTU - 20) { leave(); return -1; }
        memcpy(u, (char *)w[0], len);
        p16(u + 2, 0);
        p16(u + 2, csum(u, len, 0) ^ 65535);
        r = ip_out(IP_ICMP, dst, len);
    }
    leave();
    return r;
}
// W = {buf, len, ip, port}: the next datagram into buf, from ip and port
// (an ICMP reply's TTL), its bytes; NET_AGAIN while there is none
static int net_recvfrom(int s, int *w) {
    int at, n;
    if (s < 0 || s >= nsock || !s_kind[s]) return -1;
    enter();
    leave();
    if (s_head[s] == s_tail[s]) return NET_AGAIN;
    at = s * SQ + s_tail[s] % SQ;
    n = s_qlen[at];
    memcpy((char *)w[0], s_q + at * QD, n < w[1] ? n : w[1]);
    w[2] = s_qip[at];
    w[3] = s_qport[at];
    s_tail[s] = s_tail[s] + 1;
    return n;
}
static int net_sockets(int *out, int n) {
    int s, k;
    k = 0;
    for (s = 0; s < nsock && k < n; s++) {
        if (!s_kind[s]) continue;
        out[k * NETO_WORDS + NETO_KIND] = s_kind[s];
        out[k * NETO_WORDS + NETO_PORT] = s_port[s];
        out[k * NETO_WORDS + NETO_QUEUED] = s_head[s] - s_tail[s];
        out[k * NETO_WORDS + NETO_DROPS] = s_drop[s];
        out[k * NETO_WORDS + NETO_OWNER] = s_owner[s];
        ++k;
    }
    return k;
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

// NAME's address without DNS: dotted, localhost, or a machine the switch
// knows (its name, vmN, control: the card's CMD 3); 0 none
static int net_resolve(char *name) {
    int a;
    if (!name || !*name) return 0;
    if ((a = parse_ip(name, 0))) return a;
    if (ci_eq(name, "localhost")) return LOCALHOST;
    *(int *)NET_ADDR = (int)name;
    *(int *)NET_CMD = NCMD_RESOLVE;
    a = *(int *)NET_CMD;
    return a == -1 ? 0 : a & ALL;
}

// ---- loading ----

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
    nsock = SOCK0;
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
        } else if (ci_prefix(argv[i], "SOCKETS=")) {
            nsock = 0;
            for (b = 8; argv[i][b] >= '0' && argv[i][b] <= '9'; b++) nsock = nsock * 10 + argv[i][b] - '0';
            if (nsock < 1 || nsock > NSOCK) { indent(); printf("not installed: SOCKETS= is 1 to %d\n", NSOCK); return 1; }
        } else if (!ci_prefix(argv[i], "QUIET")) { indent(); printf("not installed: %s? (IP=, GW=, DNS=, SOCKETS=, QUIET)\n", argv[i]); return 1; }
    }
    if (fix_gw && !fixed) { indent(); printf("not installed: GW= needs IP=\n"); return 1; }

    *(int *)NET_CMD = NCMD_ACK;         // what the card had to say is said now
    conf();
    table[NETT_MAGIC] = NETT_MAGIC_V;
    table[NETT_VERSION] = 2;
    table[NETT_POLL] = (int)net_poll;
    table[NETT_IFINFO] = (int)net_ifinfo;
    table[NETT_IFSET] = (int)net_ifset;
    table[NETT_SOCKET] = (int)net_socket;
    table[NETT_BIND] = (int)net_bind;
    table[NETT_SENDTO] = (int)net_sendto;
    table[NETT_RECVFROM] = (int)net_recvfrom;
    table[NETT_CLOSE] = (int)net_close;
    table[NETT_RESOLVE] = (int)net_resolve;
    table[NETT_SOCKETS] = (int)net_sockets;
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
    if (!quiet) { indent(); printf("ARP, IPv4, ICMP, UDP; %d sockets. IFCONFIG shows and sets it\n", nsock); }
    return 0;
}
