// netsys.c -- NET.SYS, C4DOS's network driver (plan-c4dos-net.md).
//
//   DEVICE=NET.SYS [IP=a.b.c.d/n] [GW=a.b.c.d] [DNS=a.b.c.d] [SOCKETS=n] [WIN=n] [QUIET]
//
// A resident image: C4DOS 1.1 loads it from CONFIG.SYS (API v9's driver
// files) and keeps it. It drives the c4net card, the window of registers
// at 0x580 that libjs (net.js), c4pc (its switch, net.c) and c4pc-host
// (--net udp: and lan:) all have (docs/c4pc-network.md), and offers its
// table (dosnet.h) by the name "NET".
//
// N0: the card, its MAC and address, the route the card gives (CMD 4) and
// changes to them (STATUS's 4); an address of one's own instead.
// N1: ARP, IPv4, ICMP echo (answered here; replies to PING's sockets),
// UDP and loopback, and sockets for UDP and ICMP.
// N3, this version: TCP, for windows of WIN bytes (8 KB). The protocols are
// C4IX's (src/c4ix/net.c), cut down to a driver nobody interrupts: no
// locks, no scheduler, no vnodes; the same names where the code is the
// same, so that a fix can go both ways. A connection's rings, WIN bytes
// each way, are allocated as NET.SYS loads, for every socket there may be.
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
// holds is in its data or allocated as it loads, never later: a call from
// another program runs in that program's heap generation.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "dosnet.h"

extern int *__c4dos_api;

enum {
    NET_STATUS = 0x580, NET_MAC0 = 0x584, NET_MAC1 = 0x588, NET_IP = 0x58c,
    NET_ADDR = 0x590, NET_LEN = 0x594, NET_CMD = 0x598, NET_RXQ = 0x59c,
    NCMD_SEND = 1, NCMD_RECV = 2, NCMD_RESOLVE = 3, NCMD_ROUTE = 4, NCMD_ACK = 5,
    NST_LINK = 1, NST_RX = 2, NST_CHANGED = 4
};
enum { D_VERSION = 5, D_TIME = 15, D_IMAGE = 35, D_DRVSET = 36, D_DRVGET = 37, D_IDLEADD = 38, D_UNLOADADD = 40, D_VMAJ = 41, D_VMIN = 42, D_NAPSET = 43 };
enum {
    FRAME = 1536, MTU = 1500, UDP_MAX = 1472, QD = 1480,
    NSOCK = 16, SOCK0 = 8, SQ = 4, NARP = 16, LOQ = 8,
    ET_IP = 2048, ET_ARP = 2054, IP_ICMP = 1, IP_TCP = 6, IP_UDP = 17,
    EPHEM = 49152
};
// TCP's states (RFC 793's), flags and sizes: C4IX's, but for windows of
// WIN bytes (8 KB; WIN= up to 32 KB) -- no window scaling, no SACK, nothing
// held out of order (the peer sends it again), and a duplicate ACK's
// fast retransmit without NewReno's recovery
enum {
    T_CLOSED = 0, T_LISTEN = 1, T_SYNSENT = 2, T_SYNRCVD = 3, T_EST = 4, T_FW1 = 5, T_FW2 = 6,
    T_CLOSEWAIT = 7, T_CLOSING = 8, T_LASTACK = 9, T_TIMEWAIT = 10,
    F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16,
    MSS = 1460, RTO0 = 200, RTO_MIN = 200, RTO_MAX = 8000, TRIES = 8, SYN_TRIES = 5,
    TW_MS = 2000, FW2_MS = 10000, BACKLOG = 8, DUPTH = 3,
    WIN0 = 8192, WIN_MIN = 2048, WIN_MAX = 32768,
    E_REFUSED = 1, E_TIMEDOUT = 2, E_RESET = 3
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

// a TCP socket's connection. Sequence numbers are 32 bits, masked with
// ALL, compared by sdiff. The send ring (win bytes) holds txn bytes from
// txs, the first of them sequence number sbase (una, once the SYN is
// acknowledged); nxt is the next to send (back to sbase on a timeout),
// hinxt the highest sent. The receive ring holds rxn bytes from rxs, rnxt
// the next expected. Rings are allocated as NET.SYS loads (s_rx, s_tx).
struct tcb {
    int state, rip, rport, parent, child, backlog, accno, err, orphan, tried;
    int iss, una, nxt, hinxt, rnxt, swnd, mss, lastwnd;
    int sbase, txs, txn, rxs, rxn;
    int finq, finsent, finever, finseq, finrcvd;
    int rto, rtat, tries, twat;
    int rtob, srtt8, rttv4, rtn, rtt0, rtseq, backoff;
    int cwnd, ssthresh, dupacks, loop;
};
static struct tcb tcbs[NSOCK];
static char *s_rx[NSOCK];
static char *s_tx[NSOCK];
static int win;                         // each ring's bytes (WIN=)
static int ntcp;                        // TCP sockets open: the timers run while there are
static int acc_no, iss_next;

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
// A - B for sequence numbers, as a signed 32-bit difference (on the 64-bit
// word too): negative when A comes before B
static int sdiff(int a, int b) {
    int d;
    d = (a - b) & ALL;
    if (sizeof(int) > 4 && (d >> 31)) d = d - ALL - 1;
    return d;
}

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

// ---- TCP (C4IX's, cut down: see the enum above) ----

static int now_ms(void) { return __time(); }
static int tnow(int ms) {
    int t;
    t = now_ms() + ms;
    return t ? t : 1;
}
// a socket's slot free again (an orphan's too, once its close is done)
static void sock_free(int s) {
    if (s_kind[s] == NETK_TCP) { --ntcp; tcbs[s].state = T_CLOSED; }
    s_kind[s] = 0;
}
// the retransmission timer, if it is not running
static void tcp_arm(struct tcb *c) { if (!c->rtat) c->rtat = tnow(c->rto); }
// the round trip (RFC 6298, Karn's rule): one segment at a time is timed,
// never one sent again; RTO the round trip and at least RTO_MIN more
static void tcp_time(struct tcb *c, int end) {
    if (c->rtt0) return;
    c->rtt0 = tnow(0);
    c->rtseq = end & ALL;
}
static void tcp_rtt(struct tcb *c, int ack) {
    int r, d;
    if (!c->rtt0 || sdiff(ack, c->rtseq) < 0) return;
    r = now_ms() - c->rtt0;
    c->rtt0 = 0;
    if (r < 0) r = 0;
    if (!c->rtn) { c->srtt8 = r * 8; c->rttv4 = r * 2; }
    else {
        d = r - c->srtt8 / 8;
        c->srtt8 = c->srtt8 + d;
        if (d < 0) d = -d;
        c->rttv4 = c->rttv4 + d - c->rttv4 / 4;
    }
    c->rtn = c->rtn + 1;
    c->backoff = 0;
    d = c->rttv4 > RTO_MIN ? c->rttv4 : RTO_MIN;
    r = c->srtt8 / 8 + d;
    if (r < RTO_MIN) r = RTO_MIN;
    if (r > RTO_MAX) r = RTO_MAX;
    c->rtob = r;
}
// the window offered: the receive ring's room
static int tcp_win(struct tcb *c) {
    int w;
    w = win - c->rxn;
    if (w > 65535) w = 65535;
    c->lastwnd = w;
    return w;
}
// a segment from local port LP to RIP:RP -- SEQ, ACK (with F_ACK), FLAGS,
// window WN; OL bytes of options at O; N1 bytes at D1 and N2 at D2 --
// built at txf + 34 and sent. ip_out's answer (-1: no route)
static int tcp_raw(int rip, int lp, int rp, int seq, int ack, int fl, int wn, char *o, int ol, char *d1, int n1, char *d2, int n2) {
    char *g;
    int hl, len;
    g = txf + 34;
    hl = 20 + ol;
    p16(g, lp); p16(g + 2, rp); p32(g + 4, seq); p32(g + 8, (fl & F_ACK) ? ack : 0);
    g[12] = (hl / 4) << 4; g[13] = fl; p16(g + 14, wn); p16(g + 16, 0); p16(g + 18, 0);
    if (ol > 0) memcpy(g + 20, o, ol);
    if (n1 > 0) memcpy(g + hl, d1, n1);
    if (n2 > 0) memcpy(g + hl + n1, d2, n2);
    len = hl + n1 + n2;
    p16(g + 16, psum(src_for(rip), rip, IP_TCP, g, len) ^ 65535);
    ++info[NETI_TSEG];
    if (fl & F_RST) ++info[NETI_TRST];
    return ip_out(IP_TCP, rip, len);
}
// socket S's segment: FLAGS, SEQ, and N bytes of its send ring from OFF; a
// SYN with the MSS option
static int tcp_send(int s, int fl, int seq, int off, int n) {
    struct tcb *c;
    int at, n1, ol;
    char o[4];
    c = &tcbs[s];
    at = (c->txs + off) % win;
    n1 = n;
    if (at + n1 > win) n1 = win - at;
    ol = 0;
    if (fl & F_SYN) { o[0] = 2; o[1] = 4; p16(o + 2, MSS); ol = 4; }
    return tcp_raw(c->rip, s_port[s], c->rport, seq, c->rnxt, fl, tcp_win(c), o, ol, s_tx[s] + at, n1, s_tx[s], n - n1);
}
static void tcp_ack(int s) { tcp_send(s, F_ACK, tcbs[s].nxt, 0, 0); }
static void tcp_rst(int s) { tcp_send(s, F_RST | F_ACK, tcbs[s].nxt, 0, 0); }
static int tcp_syn(int s) {
    struct tcb *c;
    c = &tcbs[s];
    if (!c->tries) tcp_time(c, c->iss + 1);
    if (c->state == T_SYNSENT) return tcp_send(s, F_SYN, c->iss, 0, 0);
    return tcp_send(s, F_SYN | F_ACK, c->iss, 0, 0);
}
static void tcp_start(struct tcb *c) {
    iss_next = iss_next + 64007;
    c->iss = (now_ms() * 4096 + iss_next) & ALL;
    c->una = c->iss;
    c->nxt = (c->iss + 1) & ALL;
    c->hinxt = c->nxt;
    c->sbase = c->nxt;
}
// the peer's SYN options (HL bytes of header at G): its MSS, 536 without
// one, at most ours. Round inside: no congestion window
static void tcp_synin(struct tcb *c, char *g, int hl) {
    int k, m, l;
    m = 536;
    k = 20;
    while (k < hl && g[k]) {
        if (g[k] == 1) l = 1;
        else {
            if (k + 1 >= hl || (l = g[k + 1] & 255) < 2 || k + l > hl) break;
            if (g[k] == 2 && l == 4) m = g16(g + k + 2);
        }
        k = k + l;
    }
    if (m > MSS) m = MSS;
    if (m < 64) m = 64;
    c->mss = m;
    c->loop = is_loop(c->rip) || (my_ip && c->rip == my_ip);
    c->cwnd = c->loop ? 1 << 30 : 4 * m;
    c->ssthresh = 1 << 30;
}
static void tcp_closed(int s) {
    struct tcb *c;
    c = &tcbs[s];
    c->state = T_CLOSED;
    c->rtat = 0;
    c->twat = 0;
    if (c->orphan) sock_free(s);
}
// what the send ring holds, sent as far as the windows let, then the FIN
// once all of it has gone and one is asked for. FORCE: a byte even into a
// shut window (the timer's probe)
static void tcp_output(int s, int force) {
    struct tcb *c;
    int off, left, room, n;
    c = &tcbs[s];
    if (c->state < T_EST || c->state == T_TIMEWAIT) return;
    while (1) {
        off = sdiff(c->nxt, c->sbase);
        if (off < 0) off = 0;
        left = c->txn - off;
        if (left <= 0) break;
        room = (c->swnd < c->cwnd ? c->swnd : c->cwnd) - off;
        if (room <= 0) {
            if (!force) break;
            room = 1;
        }
        n = left;
        if (n > room) n = room;
        if (n > c->mss) n = c->mss;
        if (c->nxt == c->hinxt) tcp_time(c, c->nxt + n);
        tcp_send(s, F_ACK | F_PSH, c->nxt, off, n);
        c->nxt = (c->nxt + n) & ALL;
        if (sdiff(c->nxt, c->hinxt) > 0) c->hinxt = c->nxt;
        force = 0;
        tcp_arm(c);
    }
    if (c->finq && !c->finsent && sdiff(c->nxt, c->sbase) >= c->txn) {
        c->finseq = c->nxt;
        tcp_send(s, F_ACK | F_FIN, c->nxt, 0, 0);
        c->nxt = (c->nxt + 1) & ALL;
        if (sdiff(c->nxt, c->hinxt) > 0) c->hinxt = c->nxt;
        c->finsent = 1;
        c->finever = 1;
        if (c->state == T_EST) c->state = T_FW1;
        else if (c->state == T_CLOSEWAIT) c->state = T_LASTACK;
        tcp_arm(c);
    }
    if (c->txn > sdiff(c->nxt, c->sbase)) tcp_arm(c);
}
// the timer ran out: the SYN again, or everything from the first byte not
// acknowledged (go-back-N); after too many, the connection given up
static void tcp_rexmit(int s) {
    struct tcb *c;
    c = &tcbs[s];
    c->rtat = 0;
    c->rtt0 = 0;
    ++info[NETI_TREX];
    c->tries = c->tries + 1;
    if (c->tries > (c->state <= T_SYNRCVD ? SYN_TRIES : TRIES)) {
        if (c->state != T_SYNSENT) tcp_rst(s);
        if (c->parent >= 0) { sock_free(s); return; }       // never accepted
        c->err = E_TIMEDOUT;
        tcp_closed(s);
        return;
    }
    c->rto = c->rto * 2;
    c->backoff = 1;
    if (c->rto > RTO_MAX) c->rto = RTO_MAX;
    if (c->state == T_SYNSENT || c->state == T_SYNRCVD) { tcp_syn(s); tcp_arm(c); return; }
    if (!c->loop && c->swnd > 0 && c->una != c->hinxt) {
        c->ssthresh = sdiff(c->hinxt, c->una) / 2;
        if (c->ssthresh < 2 * c->mss) c->ssthresh = 2 * c->mss;
        c->cwnd = c->mss;
    }
    c->dupacks = 0;
    c->nxt = c->sbase;
    if (c->state == T_FW1 || c->state == T_CLOSING || c->state == T_LASTACK) c->finsent = 0;
    tcp_output(s, 1);
}
// ACKED bytes newly acknowledged: slow start below ssthresh, congestion
// avoidance above (RFC 5681)
static void tcp_newack(struct tcb *c, int acked) {
    int k;
    c->dupacks = 0;
    if (c->loop) return;
    if (c->cwnd < c->ssthresh) c->cwnd = c->cwnd + (acked < 2 * c->mss ? acked : 2 * c->mss);
    else { k = c->mss * c->mss / c->cwnd; c->cwnd = c->cwnd + (k > 0 ? k : 1); }
    if (c->cwnd > (1 << 30)) c->cwnd = 1 << 30;
}
// the third duplicate ACK: the segment at una sent again (fast
// retransmit), the window halved
static void tcp_dupack(int s) {
    struct tcb *c;
    int out, n, off;
    c = &tcbs[s];
    if (c->loop || ++c->dupacks != DUPTH) return;
    out = sdiff(c->hinxt, c->una);
    c->ssthresh = out / 2;
    if (c->ssthresh < 2 * c->mss) c->ssthresh = 2 * c->mss;
    c->cwnd = c->ssthresh;
    off = sdiff(c->una, c->sbase);
    n = c->txn - off;
    if (n > c->mss) n = c->mss;
    if (off < 0 || n <= 0) return;
    c->rtt0 = 0;
    tcp_send(s, F_ACK | F_PSH, c->una, off, n);
    ++info[NETI_TREX];
}
static int tcp_timers(int now) {
    int s, any;
    struct tcb *c;
    any = 0;
    for (s = 0; s < nsock; s++) {
        if (s_kind[s] != NETK_TCP) continue;
        c = &tcbs[s];
        if (c->twat && now - c->twat >= 0) { c->twat = 0; tcp_closed(s); }
        else if (c->rtat && now - c->rtat >= 0) tcp_rexmit(s);
        if (s_kind[s] == NETK_TCP && (tcbs[s].rtat || tcbs[s].twat)) any = 1;
    }
    return any;
}
static int tcp_find(int lp, int rip, int rp) {
    int s;
    struct tcb *c;
    for (s = 0; s < nsock; s++) {
        if (s_kind[s] != NETK_TCP || s_port[s] != lp) continue;
        c = &tcbs[s];
        if (c->state != T_CLOSED && c->state != T_LISTEN && c->rip == rip && c->rport == rp) return s;
    }
    return -1;
}
static int tcp_listener(int lp) {
    int s;
    for (s = 0; s < nsock; s++) if (s_kind[s] == NETK_TCP && s_port[s] == lp && tcbs[s].state == T_LISTEN) return s;
    return -1;
}
// listener L's connections made and not yet accepted: the oldest, or -1
static int tcp_pending(int l) {
    int s, best;
    best = -1;
    for (s = 0; s < nsock; s++)
        if (s_kind[s] == NETK_TCP && tcbs[s].parent == l && tcbs[s].state >= T_EST &&
            (best < 0 || tcbs[s].accno - tcbs[best].accno < 0)) best = s;
    return best;
}
static void tcp_refuse(int src, int lp, int rp, int seq, int ack, int fl, int dlen) {
    if (fl & F_ACK) tcp_raw(src, lp, rp, ack, 0, F_RST, 0, 0, 0, 0, 0, 0, 0);
    else tcp_raw(src, lp, rp, 0, (seq + dlen + ((fl & F_SYN) ? 1 : 0) + ((fl & F_FIN) ? 1 : 0)) & ALL,
                 F_RST | F_ACK, 0, 0, 0, 0, 0, 0, 0);
}
static int tcp_new(void);
// a SYN for listener L from SRC:SP: a connection of its own, SYN_RCVD,
// while L's backlog has room (a SYN past it is dropped: the peer sends again)
static void tcp_child(int l, int src, int sp, int seq, int wn, char *g, int hl) {
    struct tcb *c;
    int s, k, n;
    n = 0;
    for (k = 0; k < nsock; k++) if (s_kind[k] == NETK_TCP && tcbs[k].parent == l) ++n;
    if (n >= tcbs[l].backlog || (s = tcp_new()) < 0) return;
    c = &tcbs[s];
    s_port[s] = s_port[l];
    s_owner[s] = s_owner[l];
    c->rip = src;
    c->rport = sp;
    c->parent = l;
    c->child = 1;
    c->rnxt = (seq + 1) & ALL;
    c->swnd = wn;
    tcp_start(c);
    tcp_synin(c, g, hl);
    c->state = T_SYNRCVD;
    tcp_syn(s);
    tcp_arm(c);
}
static void tcp_synsent(int s, int src, int seq, int ack, int fl, int wn, char *g, int hl) {
    struct tcb *c;
    c = &tcbs[s];
    if ((fl & F_ACK) && ack != ((c->iss + 1) & ALL)) {
        if (!(fl & F_RST)) tcp_raw(src, s_port[s], c->rport, ack, 0, F_RST, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    if (fl & F_RST) {
        if (fl & F_ACK) { c->err = E_REFUSED; tcp_closed(s); }
        return;
    }
    if (!(fl & F_SYN) || !(fl & F_ACK)) return;
    c->rnxt = (seq + 1) & ALL;
    c->una = ack;
    c->swnd = wn;
    tcp_synin(c, g, hl);
    c->state = T_EST;
    c->tries = 0;
    tcp_rtt(c, ack);
    if (!c->backoff) c->rto = c->rtob;
    c->rtat = 0;
    tcp_ack(s);
    tcp_output(s, 0);
}
static void tcp_finin(int s) {
    struct tcb *c;
    c = &tcbs[s];
    c->rnxt = (c->rnxt + 1) & ALL;
    c->finrcvd = 1;
    if (c->state == T_EST) c->state = T_CLOSEWAIT;
    else if (c->state == T_FW1) c->state = T_CLOSING;
    else if (c->state == T_FW2) { c->state = T_TIMEWAIT; c->twat = tnow(TW_MS); }
}
// a TCP segment, N bytes at G, from SRC to DST
static void tcp_in(int src, int dst, char *g, int n) {
    int sp, dp, seq, ack, hl, fl, wn, dlen, s, k, m, at, n1, need, acked, dup;
    struct tcb *c;
    char *d;
    if (n < 20 || psum(src, dst, IP_TCP, g, n) != 65535) { ++info[NETI_BAD]; return; }
    hl = ((g[12] >> 4) & 15) * 4;
    if (hl < 20 || hl > n) { ++info[NETI_BAD]; return; }
    sp = g16(g);
    dp = g16(g + 2);
    seq = g32(g + 4);
    ack = g32(g + 8);
    fl = g[13] & 63;
    wn = g16(g + 14);
    d = g + hl;
    dlen = n - hl;
    if ((s = tcp_find(dp, src, sp)) < 0) {
        if (fl & F_RST) return;
        if ((s = tcp_listener(dp)) >= 0 && (fl & F_SYN) && !(fl & F_ACK)) { tcp_child(s, src, sp, seq, wn, g, hl); return; }
        tcp_refuse(src, dp, sp, seq, ack, fl, dlen);
        return;
    }
    c = &tcbs[s];
    if (c->state == T_SYNSENT) { tcp_synsent(s, src, seq, ack, fl, wn, g, hl); return; }
    if (fl & F_RST) {
        k = sdiff(seq, c->rnxt);
        if (k < 0 || k > win) return;                      // a RST from the past is not taken
        if (c->parent >= 0) { sock_free(s); return; }
        c->err = E_RESET;
        tcp_closed(s);
        return;
    }
    if (fl & F_SYN) {
        if (c->state == T_SYNRCVD && seq == ((c->rnxt - 1) & ALL)) { c->rtt0 = 0; tcp_syn(s); }
        else tcp_ack(s);
        return;
    }
    if (!(fl & F_ACK)) return;
    if (c->state == T_SYNRCVD) {
        if (sdiff(ack, c->una) <= 0 || sdiff(ack, c->hinxt) > 0) { tcp_raw(src, dp, sp, ack, 0, F_RST, 0, 0, 0, 0, 0, 0, 0); return; }
        c->state = T_EST;
        acc_no = acc_no + 1;
        c->accno = acc_no;
    }
    // the ACK: what it acknowledges leaves the send ring
    if (sdiff(ack, c->hinxt) > 0) { tcp_ack(s); return; }
    if (sdiff(ack, c->una) >= 0) {
        c->tries = 0;
        dup = wn == c->swnd;
        c->swnd = wn;
        if (sdiff(ack, c->una) > 0) {
            acked = sdiff(ack, c->una);
            k = sdiff(ack, c->sbase);
            if (k > c->txn) k = c->txn;
            if (k > 0) {
                c->txs = (c->txs + k) % win;
                c->txn = c->txn - k;
                c->sbase = (c->sbase + k) & ALL;
            }
            c->una = ack;
            if (sdiff(ack, c->nxt) > 0) c->nxt = ack;
            tcp_rtt(c, ack);
            if (!c->backoff) c->rto = c->rtob;
            c->rtat = 0;
            if (c->una != c->hinxt) tcp_arm(c);
            tcp_newack(c, acked);
            if (c->finever && sdiff(ack, c->finseq) > 0) {
                c->finsent = 1;
                if (c->state == T_FW1) { c->state = T_FW2; if (c->orphan) c->twat = tnow(FW2_MS); }
                else if (c->state == T_CLOSING) { c->state = T_TIMEWAIT; c->twat = tnow(TW_MS); }
                else if (c->state == T_LASTACK) { tcp_closed(s); return; }
            }
        } else if (dup && dlen == 0 && !(fl & (F_SYN | F_FIN)) && c->una != c->hinxt && c->state >= T_EST) tcp_dupack(s);
    }
    // the bytes: the next expected (a part already had cut off), as many as
    // the ring has room for; then the FIN after them. Bytes further on are
    // not kept (the ACK says where we are, and the peer sends them again)
    need = 0;
    if (dlen > 0 || (fl & F_FIN)) {
        need = 1;
        k = sdiff(c->rnxt, seq);
        if (k >= 0 && k <= dlen && !c->finrcvd) {
            d = d + k;
            dlen = dlen - k;
            m = 0;
            if (dlen > 0 && (c->state == T_EST || c->state == T_FW1 || c->state == T_FW2)) {
                m = win - c->rxn;
                if (m > dlen) m = dlen;
                at = (c->rxs + c->rxn) % win;
                n1 = m;
                if (at + n1 > win) n1 = win - at;
                memcpy(s_rx[s] + at, d, n1);
                if (m > n1) memcpy(s_rx[s], d + n1, m - n1);
                c->rxn = c->rxn + m;
                c->rnxt = (c->rnxt + m) & ALL;
            }
            if ((fl & F_FIN) && m == dlen) tcp_finin(s);
        }
    }
    if (need) tcp_ack(s);
    tcp_output(s, 0);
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
    else if ((p[9] & 255) == IP_TCP && dst != ALL && (dst == my_ip || is_loop(dst))) tcp_in(src, dst, p + hl, tl - hl);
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
    int s, timers;
    if (busy) return -1;
    busy = 1;
    ++info[NETI_POLLS];
    if (*(int *)NET_STATUS & NST_CHANGED) { *(int *)NET_CMD = NCMD_ACK; conf(); }
    card_poll();
    timers = ntcp ? tcp_timers(now_ms()) : 0;
    lo_drain();
    busy = 0;
    if (timers) return 10;
    for (s = 0; s < nsock; s++) if (s_kind[s]) return 10;
    return -1;
}
static int net_idle(int ctx) { return net_poll(); }
// DOS's wait between looks at the console, lent to it (slot 43): USLP is
// above DOS's own rung, and the driver that gives DOS idle work has it.
static int net_nap(int ms) { usleep(ms * 1000); return 0; }

// every call into the stack: the card and the timers first, and what it
// sent round inside after
static void enter(void) {
    if (busy) { busy = busy + 1; return; }
    busy = 1;
    card_poll();
    if (ntcp) tcp_timers(now_ms());
}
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

// a free slot, or the closed connection longest in TIME_WAIT given up for it; -1
static int slot_new(void) {
    int s, best;
    for (s = 0; s < nsock && s_kind[s]; s++) ;
    if (s < nsock) return s;
    best = -1;
    for (s = 0; s < nsock; s++)
        if (s_kind[s] == NETK_TCP && tcbs[s].state == T_TIMEWAIT && tcbs[s].orphan &&
            (best < 0 || tcbs[s].twat - tcbs[best].twat < 0)) best = s;
    if (best >= 0) sock_free(best);
    return best;
}
// a TCP slot, its tcb as new
static int tcp_new(void) {
    int s;
    struct tcb *c;
    if ((s = slot_new()) < 0) return -1;
    c = &tcbs[s];
    memset((char *)c, 0, sizeof(struct tcb));
    c->parent = -1;
    c->rto = RTO0;
    c->rtob = RTO0;
    c->mss = MSS;
    c->backlog = 1;
    c->cwnd = 1 << 30;
    c->ssthresh = 1 << 30;
    s_kind[s] = NETK_TCP;
    s_port[s] = 0;
    s_owner[s] = cur_image();
    ++ntcp;
    return s;
}
static int net_socket(int kind) {
    int s;
    if (kind == NETK_TCP) return tcp_new();
    if (kind != NETK_UDP && kind != NETK_ICMP) return -1;
    if ((s = slot_new()) < 0) return -1;
    s_kind[s] = kind;
    s_port[s] = 0;
    s_owner[s] = cur_image();
    s_head[s] = 0;
    s_tail[s] = 0;
    s_drop[s] = 0;
    return s;
}
static int is_tcp(int s) { return s >= 0 && s < nsock && s_kind[s] == NETK_TCP; }
// PORT taken among KIND's sockets: by any (ANY: choosing one), or (binding)
// for TCP by a listener or a socket not a listener's connection and not in
// TIME_WAIT
static int port_used(int kind, int port, int any) {
    int s;
    for (s = 0; s < nsock; s++) {
        if (s_kind[s] != kind || s_port[s] != port) continue;
        if (kind != NETK_TCP || any) return 1;
        if (!tcbs[s].child && tcbs[s].state != T_TIMEWAIT) return 1;
    }
    return 0;
}
static int net_bind(int s, int port) {
    int tries;
    if (s < 0 || s >= nsock || !s_kind[s] || port < 0 || port > 65535) return -1;
    if (port) {
        if (s_port[s] == port) return port;
        if (port_used(s_kind[s], port, 0)) return -1;
        s_port[s] = port;
        return port;
    }
    for (tries = 0; tries < 16384; tries++) {
        port = s_next;
        s_next = s_next >= 65535 ? EPHEM : s_next + 1;
        if (!port_used(s_kind[s], port, 1)) { s_port[s] = port; return port; }
    }
    return -1;
}
// a socket closed. A TCP connection is closed first: a listener's
// connections not accepted get a RST, as does one with bytes never read;
// an open one its FIN, the slot NET.SYS's (an orphan) till the close is done
static void tcp_close(int s) {
    struct tcb *c;
    int k;
    c = &tcbs[s];
    if (c->state == T_LISTEN) {
        for (k = 0; k < nsock; k++) if (s_kind[k] == NETK_TCP && tcbs[k].parent == s) { tcp_rst(k); sock_free(k); }
        sock_free(s);
    } else if (c->state == T_CLOSED || c->state == T_SYNSENT) sock_free(s);
    else if (c->state == T_SYNRCVD || c->rxn > 0) { tcp_rst(s); sock_free(s); }
    else {
        c->orphan = 1;
        s_owner[s] = 0;
        c->finq = 1;
        tcp_output(s, 0);
        if (c->state == T_FW2) c->twat = tnow(FW2_MS);
        else if (c->state == T_TIMEWAIT && !c->twat) c->twat = tnow(TW_MS);
    }
}
static int net_close(int s) {
    if (s < 0 || s >= nsock || !s_kind[s]) return -1;
    if (s_kind[s] != NETK_TCP) { s_kind[s] = 0; return 0; }
    if (tcbs[s].orphan) return -1;                  // closed already: NET.SYS's now
    enter();
    tcp_close(s);
    leave();
    return 0;
}
// an image is going: its sockets go with it (DOS's unload hook); a
// connection is closed as close() closes it
static int net_unloaded(int h) {
    int s;
    ++info[NETI_UNLOADS];
    enter();
    for (s = 0; s < nsock; s++) {
        if (!s_kind[s] || s_owner[s] != h) continue;
        if (s_kind[s] == NETK_TCP) { if (!tcbs[s].orphan) tcp_close(s); }
        else s_kind[s] = 0;
    }
    leave();
    return 0;
}

// CONNECT: the SYN sent to IP:PORT, then NET_AGAIN while it is answered;
// 0 connected; -1 no route or reset, NET_REFUSED (a RST: nobody listens
// there), NET_TIMEDOUT. Called again until it is not NET_AGAIN
static int net_connect(int s, int ip, int port) {
    struct tcb *c;
    int e;
    if (!is_tcp(s) || tcbs[s].orphan) return -1;
    enter();
    c = &tcbs[s];
    if (c->state == T_CLOSED && c->tried) {
        e = c->err;
        c->err = 0;
        c->tried = 0;
        leave();
        return e == E_REFUSED ? NET_REFUSED : e == E_TIMEDOUT ? NET_TIMEDOUT : e ? -1 : 0;
    }
    if (c->state == T_CLOSED) {
        ip = ip & ALL;
        if (!ip || port <= 0 || port > 65535 || (!s_port[s] && net_bind(s, 0) < 0)) { leave(); return -1; }
        c->rip = ip;
        c->rport = port;
        tcp_start(c);
        c->state = T_SYNSENT;
        c->tried = 1;
        c->rto = RTO0; c->rtob = RTO0; c->rtn = 0; c->backoff = 0; c->rtt0 = 0; c->tries = 0;
        if (tcp_syn(s) < 0) { c->state = T_CLOSED; c->tried = 0; leave(); return -1; }
        tcp_arm(c);
        leave();
        return NET_AGAIN;
    }
    e = c->state == T_SYNSENT ? NET_AGAIN : c->state == T_LISTEN ? -1 : 0;
    if (!e) c->tried = 0;
    leave();
    return e;
}
// LISTEN: connections to its port taken, BACKLOG of them waiting at most
static int net_listen(int s, int backlog) {
    struct tcb *c;
    if (!is_tcp(s)) return -1;
    c = &tcbs[s];
    if (c->state != T_CLOSED || !s_port[s]) return -1;
    c->state = T_LISTEN;
    c->backlog = backlog < 1 ? 1 : backlog > BACKLOG ? BACKLOG : backlog;
    return 0;
}
// ACCEPT: the oldest connection made to listener S, its slot (PEER, if not
// 0, = {ip, port}); NET_AGAIN none yet. It belongs to whoever accepts it
static int net_accept(int s, int *peer) {
    int k;
    if (!is_tcp(s) || tcbs[s].state != T_LISTEN) return -1;
    enter();
    leave();
    if ((k = tcp_pending(s)) < 0) return NET_AGAIN;
    tcbs[k].parent = -1;
    s_owner[k] = cur_image();
    if (peer) { peer[0] = tcbs[k].rip; peer[1] = tcbs[k].rport; }
    return k;
}
// SEND: as many of LEN bytes as the send ring has room for, and sent; 0
// with no room yet, -1 when the connection can send no more
static int net_send(int s, char *buf, int len) {
    struct tcb *c;
    int n, at, n1;
    if (!is_tcp(s)) return -1;
    enter();
    c = &tcbs[s];
    if ((c->state != T_EST && c->state != T_CLOSEWAIT) || c->finq || c->orphan) { leave(); return -1; }
    n = win - c->txn;
    if (n > len) n = len;
    if (n > 0) {
        at = (c->txs + c->txn) % win;
        n1 = n;
        if (at + n1 > win) n1 = win - at;
        memcpy(s_tx[s] + at, buf, n1);
        if (n > n1) memcpy(s_tx[s], buf + n1, n - n1);
        c->txn = c->txn + n;
        tcp_output(s, 0);
    }
    leave();
    return n < 0 ? 0 : n;
}
// RECV: what has come, LEN bytes at most; NET_AGAIN none yet, 0 the end
// (the peer closed, or the connection was reset: state says which)
static int net_recv(int s, char *buf, int len) {
    struct tcb *c;
    int m, n1;
    if (!is_tcp(s)) return -1;
    enter();
    c = &tcbs[s];
    m = c->rxn;
    if (m > len) m = len;
    if (m > 0) {
        n1 = m;
        if (c->rxs + n1 > win) n1 = win - c->rxs;
        memcpy(buf, s_rx[s] + c->rxs, n1);
        if (m > n1) memcpy(buf + n1, s_rx[s], m - n1);
        c->rxs = (c->rxs + m) % win;
        c->rxn = c->rxn - m;
        // the window opened again from nearly shut: the peer is told
        if (!c->finrcvd && c->state >= T_EST && c->state != T_TIMEWAIT && c->lastwnd < win / 2 && win - c->rxn >= win / 2) tcp_ack(s);
    }
    leave();
    if (m > 0) return m;
    if (c->finrcvd || c->state == T_CLOSED) return 0;
    if (c->state == T_LISTEN || c->state == T_SYNSENT) return -1;
    return NET_AGAIN;
}
// SHUTDOWN: no more to send -- the FIN, after what the ring holds
static int net_shutdown(int s) {
    struct tcb *c;
    if (!is_tcp(s)) return -1;
    c = &tcbs[s];
    if (c->state != T_EST && c->state != T_CLOSEWAIT) return -1;
    enter();
    c->finq = 1;
    tcp_output(s, 0);
    leave();
    return 0;
}
// STATE: socket S's {kind, TCP state, local port, peer's ip, port, bytes
// waiting in, bytes waiting to go, error (NETE_*), readiness (NETR_*)} into OUT
static int net_state(int s, int *out) {
    struct tcb *c;
    int r;
    if (s < 0 || s >= nsock || !s_kind[s]) return -1;
    enter();
    leave();
    out[NETST_KIND] = s_kind[s];
    out[NETST_PORT] = s_port[s];
    if (s_kind[s] != NETK_TCP) {
        out[NETST_STATE] = 0; out[NETST_RIP] = 0; out[NETST_RPORT] = 0;
        out[NETST_IN] = s_head[s] - s_tail[s]; out[NETST_OUT] = 0; out[NETST_ERR] = 0;
        out[NETST_READY] = (s_head[s] != s_tail[s] ? NETR_IN : 0) | NETR_OUT;
        return 0;
    }
    c = &tcbs[s];
    out[NETST_STATE] = c->state;
    out[NETST_RIP] = c->rip;
    out[NETST_RPORT] = c->rport;
    out[NETST_IN] = c->rxn;
    out[NETST_OUT] = c->txn;
    out[NETST_ERR] = c->err;
    if (c->state == T_LISTEN) r = tcp_pending(s) >= 0 ? NETR_IN : 0;
    else if (c->state == T_SYNSENT || c->state == T_SYNRCVD) r = 0;
    else {
        r = (c->rxn > 0 || c->finrcvd || c->state == T_CLOSED) ? NETR_IN : 0;
        if ((c->state == T_EST || c->state == T_CLOSEWAIT) && !c->finq && c->txn < win) r = r | NETR_OUT;
        if (c->state == T_CLOSED || (c->finrcvd && c->finq)) r = r | NETR_HUP;
        if (c->err) r = r | NETR_ERR;
    }
    out[NETST_READY] = r;
    return 0;
}

// W = {buf, len, ip, port}: a UDP datagram, or an ICMP message as it is (its sum filled)
static int net_sendto(int s, int *w) {
    int len, r, dst;
    char *u;
    if (s < 0 || s >= nsock || !s_kind[s] || s_kind[s] == NETK_TCP) return -1;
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
    if (s < 0 || s >= nsock || !s_kind[s] || s_kind[s] == NETK_TCP) return -1;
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
        out[k * NETO_WORDS + NETO_STATE] = s_kind[s] == NETK_TCP ? tcbs[s].state : 0;
        out[k * NETO_WORDS + NETO_RIP] = s_kind[s] == NETK_TCP ? tcbs[s].rip : 0;
        out[k * NETO_WORDS + NETO_RPORT] = s_kind[s] == NETK_TCP ? tcbs[s].rport : 0;
        out[k * NETO_WORDS + NETO_SENDQ] = s_kind[s] == NETK_TCP ? tcbs[s].txn : 0;
        if (s_kind[s] == NETK_TCP) out[k * NETO_WORDS + NETO_QUEUED] = tcbs[s].rxn;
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
    win = WIN0;
    for (i = 1; i < argc; i++) if (ci_prefix(argv[i], "QUIET")) quiet = 1;
    printf("NET.SYS      c4net driver, C4DOS %d.%d\n",
           __c4dos_api && __c4dos_api[D_VERSION] >= 9 ? __c4dos_api[D_VMAJ] : 1,
           __c4dos_api && __c4dos_api[D_VERSION] >= 9 ? __c4dos_api[D_VMIN] : 0);
    if (!__c4dos_api || __c4dos_api[D_VERSION] < 9) { indent(); printf("not installed: needs C4DOS 1.1 (API v9)\n"); return 1; }
    if (!__c4dos_api[D_TIME]) { indent(); printf("not installed: needs DEVICE=CLOCK.SYS above it\n"); return 1; }
    // a second DEVICE=NET.SYS (the disk's line and one of one's own): two
    // drivers on one card would take each other's frames
    if (((int *(*)(char *))__c4dos_api[D_DRVGET])("NET")) { indent(); printf("not installed: NET.SYS is loaded already\n"); return 1; }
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
        } else if (ci_prefix(argv[i], "WIN=")) {
            win = 0;
            for (b = 4; argv[i][b] >= '0' && argv[i][b] <= '9'; b++) win = win * 10 + argv[i][b] - '0';
            if (win < WIN_MIN || win > WIN_MAX) { indent(); printf("not installed: WIN= is %d to %d bytes\n", WIN_MIN, WIN_MAX); return 1; }
        } else if (!ci_prefix(argv[i], "QUIET")) { indent(); printf("not installed: %s? (IP=, GW=, DNS=, SOCKETS=, WIN=, QUIET)\n", argv[i]); return 1; }
    }
    if (fix_gw && !fixed) { indent(); printf("not installed: GW= needs IP=\n"); return 1; }

    // every socket's TCP rings, now: nothing is allocated later
    for (i = 0; i < nsock; i++)
        if (!(s_rx[i] = malloc(win)) || !(s_tx[i] = malloc(win))) { indent(); printf("not installed: no memory for %d sockets' rings of %d bytes\n", nsock, win); return 1; }

    *(int *)NET_CMD = NCMD_ACK;         // what the card had to say is said now
    conf();
    table[NETT_MAGIC] = NETT_MAGIC_V;
    table[NETT_VERSION] = 3;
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
    table[NETT_CONNECT] = (int)net_connect;
    table[NETT_LISTEN] = (int)net_listen;
    table[NETT_ACCEPT] = (int)net_accept;
    table[NETT_SEND] = (int)net_send;
    table[NETT_RECV] = (int)net_recv;
    table[NETT_SHUTDOWN] = (int)net_shutdown;
    table[NETT_STATE] = (int)net_state;
    drvset = (int (*)(char *, int *))__c4dos_api[D_DRVSET];
    idleadd = (int (*)(int (*)(int), int))__c4dos_api[D_IDLEADD];
    unloadadd = (int (*)(int (*)(int)))__c4dos_api[D_UNLOADADD];
    if (drvset("NET", table) < 0) { indent(); printf("not installed: DOS has no room for another driver\n"); return 1; }
    idleadd(net_idle, 0);
    if (__c4dos_api[D_NAPSET]) ((int (*)(int (*)(int)))__c4dos_api[D_NAPSET])(net_nap);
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
    if (!quiet) { indent(); printf("ARP, IPv4, ICMP, UDP, TCP; %d sockets, windows of %d bytes. IFCONFIG shows and sets it\n", nsock, win); }
    return 0;
}
