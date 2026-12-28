// net.c -- C4IX's network (docs/c4pc-network.md): the c4net card's
// driver, ARP, IPv4, ICMP echo, UDP, TCP, loopback, and sockets as file
// descriptors.
//
// The card is c4pc's (src/c4pc/net.c): a window of registers at 0x580,
// the kernel's alone, which sends and receives whole Ethernet frames
// between the kernel's memory and the hypervisor's switch, a command each
// (INFO's C4IX_I_NET says it is there). It interrupts nothing: the
// scheduler's trap looks at its queue each millisecond of the machine's
// clock (net_tick, a register read when nothing has come), and a syscall
// that waits for a datagram looks too. The host ends a napping machine's
// nap when a frame comes for it.
//
// What is taken in: ARP (requests for this machine's address answered,
// replies learnt), IPv4 to this machine, its subnet's broadcast or
// 255.255.255.255 -- no options looked at, no fragments (the MTU is 1500,
// and nothing here sends a datagram past it) -- ICMP echo requests
// (answered here) and replies (to ping's sockets), and UDP (to the socket
// bound to its port). 127.0.0.0/8 and the machine's own address go round
// inside, never to the card. One subnet, and beyond it a gateway when
// the switch has a router (c4pc's nat.c, N4: 10.4.0.254, which is the DNS
// server too); the card's ROUTE command says so at start. An address off
// the subnet with no gateway has no route.
//
// A socket is a vnode (VN_SOCK, vn->host its slot here) behind an fd, so
// close() and a task's end free it; its datagrams wait in a queue of 8,
// and a ninth is dropped (counted). RECVFROM blocks as a pipe's reader
// does, on the scheduler's poll queue, until a datagram or its deadline.
//
// TCP (N3): a stream socket is read and written as a pipe is, so cat,
// sh's redirections and a shell given one as its stdin work over a
// connection. What it does, and leaves out:
//   - the handshake both ways (CONNECT, LISTEN with a backlog, ACCEPT),
//     the MSS option on a SYN, the close both ways (SHUTDOWN, close),
//     TIME_WAIT (2 s; with no slot free, the closed connection longest
//     in it gives its slot up), RST for a port nobody listens on;
//   - a ring of TB (32 KB) bytes each way to start with, in the tcb, that
//     grows, doubling, to TB_MAX (2 MB) while one round trip carries half
//     of it ("Long round trips", docs/c4pc-network.md): the receive ring
//     as the bytes come (grown by the reader, tcp_read), the send ring as
//     the windows open (grown by the writer, net_write). A grown ring is
//     malloc'd, and given back when the slot is (sock_free); all of them
//     together at most a sixteenth of the heap (tcp_budget). Connections
//     round inside (loopback) keep TB: its queue holds LOQ datagrams;
//   - window scaling (RFC 7323, a shift of RWS): offered on a SYN, used
//     when both offer it; without it a window is 64 KB at most;
//   - what comes out of order is held in the receive ring, NOOO runs of
//     it, and the ACK says which (SACK, RFC 2018, when both offer it): the
//     peer sends the holes again, not the window;
//   - a congestion window (RFC 5681: slow start from 10 segments,
//     congestion avoidance past ssthresh), fast retransmit on DUPTH
//     duplicate ACKs and NewReno's recovery (RFC 6582), the holes the
//     peer's SACK blocks leave sent first. Loopback has no congestion
//     window;
//   - a retransmission timer from a round-trip estimate (RFC 6298, Karn's
//     rule; RTO0 before the first sample, the round trip and at least
//     RTO_MIN more), doubling to
//     RTO_MAX: the congestion window one segment, go-back-N from the first
//     byte unacknowledged; a shut window probed a byte at a time; a peer
//     silent through TRIES timeouts (SYN_TRIES for the handshake) gets a
//     RST and the socket an error;
//   - no Nagle, no delayed ACKs (an ACK for every segment with data), no
//     urgent data, no timestamps (one segment a round trip is timed).
// A connection's last close sends a FIN (a RST if bytes came that were
// never read); the slot stays the kernel's until the close is done
// (orphan). Timers run in net_tick each TCP_TICK ms while a TCP socket is
// open, card or not (loopback).
//
// Loopback: a datagram to 127/8 or to the machine's own address goes on a
// queue of LOQ, taken in as the net call that sent it ends (net_unlock):
// TCP answers what comes in, and an answer taken in from inside the send
// would come back before the sender had noted what it sent.

#include "c4ix.h"

enum {
    NET_STATUS = 0x580, NET_MAC0 = 0x584, NET_MAC1 = 0x588, NET_IP = 0x58c,
    NET_ADDR = 0x590, NET_LEN = 0x594, NET_CMD = 0x598, NET_RXQ = 0x59c,
    NCMD_SEND = 1, NCMD_RECV = 2, NCMD_RESOLVE = 3, NCMD_ROUTE = 4, NCMD_ACK = 5,
    NST_RX = 2, NST_CHANGED = 4,
    FRAME = 1536, MTU = 1500, UDP_MAX = 1472, QD = 1480,
    NSOCK = 64, SQ = 8, NARP = 16, LOQ = 24,
    ET_IP = 2048, ET_ARP = 2054,
    IP_ICMP = 1, IP_TCP = 6, IP_UDP = 17,
    EPHEM = 49152,
    K_UDP = 1, K_ICMP = 2, K_TCP = 3
};
// TCP's states (RFC 793's), flags and sizes
enum {
    T_CLOSED = 0, T_LISTEN = 1, T_SYNSENT = 2, T_SYNRCVD = 3, T_EST = 4, T_FW1 = 5, T_FW2 = 6,
    T_CLOSEWAIT = 7, T_CLOSING = 8, T_LASTACK = 9, T_TIMEWAIT = 10,
    F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16,
    TB = 32768, MSS = 1460, RTO0 = 200, RTO_MIN = 200, RTO_MAX = 8000, TRIES = 8, SYN_TRIES = 5,
    TW_MS = 2000, FW2_MS = 10000, TCP_TICK = 10, BACKLOG = 32,
    E_REFUSED = 1, E_TIMEDOUT = 2, E_RESET = 3,
    // the rings' largest, the window's shift (2 MB / 64 KB rounded up),
    // the out-of-order runs held, the peer's SACK runs kept, the duplicate
    // ACKs that start a fast retransmit, the congestion window's largest
    TB_MAX = 2097152, RWS = 6, NOOO = 16, NSK = 8, DUPTH = 3, CW_MAX = 16777216,
    TCP_BUDGET0 = 4194304       // the rings' budget where the host says nothing of its heap
};
// An address is its 32 bits, in a word: on the 64-bit word the high half
// is 0 (ALL is 2^32 - 1 there, -1 at 32 bits), so every address is masked
// with ALL as it comes in
#define ALL 0xffffffffL

int net_up;                     // a card (C4IX_I_NET)
int net_link;                   // its link (STATUS 1): none while unplugged (vm net NAME none)
int net_ms;                     // the machine ms the card was last looked at (net_tick)
static int net_lk[2];
static char rxf[FRAME];         // a frame from the card
static char txf[FRAME];         // ... to it: a datagram is built here, at txf + 34
static char lof[FRAME];         // a datagram going round inside (loopback)
static char hold[FRAME];        // ARP's held datagrams are copied out of txf through here
static char mac[6];
static int my_ip, my_mask;
static int my_gw, my_dns, my_mtu;       // the router's (NCMD_ROUTE), or ifconfig's; 0 none
static int ip_id;
static int n_rx, n_rxb, n_tx, n_txb, n_drop, n_lo, n_bad, n_noport, n_echo;
static int n_tseg, n_trex, n_trst;
static int n_tfrx, n_tooo;      // TCP segments sent again before a timeout; held out of order
static int tcp_ringbytes;       // grown rings' bytes (malloc'd), every connection's

// loopback's queue: LOQ datagrams of MTU bytes (ip_out)
static char *loq;
static int loq_len[LOQ];
static int lo_head, lo_tail, lo_busy;

// ARP: an address's MAC, and one datagram held while it is asked for
static int arp_ip[NARP];
static int arp_ok[NARP];
static char arp_mac[NARP * 6];
static char *arp_pend[NARP];
static int arp_plen[NARP];
static int arp_next;

// sockets: kind (0 free, K_UDP, K_ICMP, K_TCP), port (ICMP: the ident;
// TCP: the local port), and for UDP and ICMP a queue of SQ datagrams, QD
// bytes each, from s_qip:s_qport; TCP's state is its tcb
static int s_kind[NSOCK];
static int s_port[NSOCK];
static char *s_q[NSOCK];
static int s_qlen[NSOCK * SQ];
static int s_qip[NSOCK * SQ];
static int s_qport[NSOCK * SQ];
static int s_head[NSOCK];
static int s_tail[NSOCK];
static int s_drop[NSOCK];
static int s_rip[NSOCK];        // a UDP socket's peer (connect): only its datagrams taken, write's to it; 0 none
static int s_rport[NSOCK];
static int s_lip[NSOCK];            // the address bind named (0: any), getsockname's till a peer
static int s_next = EPHEM;

// a TCP socket's connection. Sequence numbers are 32 bits, masked with
// ALL, compared by sdiff. The send ring (tcap bytes) holds txn bytes from
// txs, the first of them sequence number sbase (una, once the SYN is
// acknowledged); nxt is the next to send (back to sbase on a timeout),
// hinxt the highest sent. The receive ring (rcap bytes) holds rxn bytes
// from rxs, rnxt the next expected; past them, at their distance from
// rnxt, the runs held out of order (oos to ooe, in order; ofin the FIN's
// place after them, if one came). swnd is the peer's window (shifted by
// sws), cwnd and ssthresh the congestion window's; in a recovery (inrec,
// till una passes recover) rxp is how far the holes have been sent again,
// sks to ske the runs the peer's SACKs say it holds.
struct tcb {
    int state, rip, rport, parent, child, backlog, accno, err, orphan, tried;
    int iss, una, nxt, hinxt, rnxt, swnd, mss, lastwnd;
    int sbase, txs, txn, rxs, rxn;
    int finq, finsent, finever, finseq, finrcvd;
    int rto, rtat, tries, twat;
    int rtob, srtt8, rttv4, rtn, rtt0, rtseq;
    int rcap, tcap, wsok, sws, sackok, loop;
    int cwnd, ssthresh, dupacks, recover, inrec, rxp;
    int nooo, oolast, hasofin, ofin, nsk;
    int rgot, rgat, growr, radv, advok, backoff;
    int oos[NOOO];
    int ooe[NOOO];
    int sks[NSK];
    int ske[NSK];
    char *rx;
    char *tx;
};
static struct tcb *tcb[NSOCK];
int net_tcp;                    // TCP sockets in use: the trap runs net_tick for their timers
static int tcp_ms;              // when the timers last ran
static int acc_no;              // the order connections were made in, for ACCEPT
static int iss_next;

static int g16(char *p) { return (p[0] & 255) << 8 | (p[1] & 255); }
static int g32(char *p) { return (p[0] & 255) << 24 | (p[1] & 255) << 16 | (p[2] & 255) << 8 | (p[3] & 255); }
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
// the sum over a UDP or TCP datagram's N bytes at U and its pseudo-header
static int psum(int src, int dst, int proto, char *u, int n) {
    int sum;
    sum = (src >> 16 & 65535) + (src & 65535) + (dst >> 16 & 65535) + (dst & 65535) + proto + n;
    return csum(u, n, sum);
}
// A - B for sequence numbers, as a signed 32-bit difference (on the 64-bit
// word too): negative when A comes before B
static int sdiff(int a, int b) {
    int d;
    d = (a - b) & ALL;
    if (sizeof(int) > 4 && (d >> 31)) d = d - ALL - 1;
    return d;
}
static int is_loop(int a) { return ((a >> 24) & 255) == 127; }
static int bcast() { return (my_ip | (my_mask ^ ALL)) & ALL; }
// the address a datagram to DST goes from
static int src_for(int dst) { return is_loop(dst) || !my_ip ? 2130706433 : my_ip; }   // 127.0.0.1

// "a.b.c.d" for the log
static char *ip_str(int a, char *out) {
    char *p;
    int k, v;
    p = out;
    k = 24;
    while (k >= 0) {
        v = (a >> k) & 255;
        if (v >= 100) *p++ = '0' + v / 100;
        if (v >= 10) *p++ = '0' + v / 10 % 10;
        *p++ = '0' + v % 10;
        if (k) *p++ = '.';
        k = k - 8;
    }
    *p = 0;
    return out;
}

// ---- the card ----
static int card_send(char *f, int len) {
    int r;
    *(int *)NET_ADDR = (int)f;
    *(int *)NET_LEN = len;
    *(int *)NET_CMD = NCMD_SEND;
    r = *(int *)NET_CMD;
    if (r > 0) { ++n_tx; n_txb = n_txb + len; }
    return r;
}

static void ip_in(char *p, int len);

// the Ethernet header at F: to DST's MAC (6 bytes at D), from this card, TYPE
static void eth_hdr(char *f, char *d, int type) {
    memcpy(f, d, 6);
    memcpy(f + 6, mac, 6);
    p16(f + 12, type);
}

// an ARP packet of OP (1 request, 2 reply) to TIP at TMAC (broadcast for a request)
static void arp_send(int op, int tip, char *tmac) {
    char *a;
    char ff[6];
    memset(ff, 255, 6);
    eth_hdr(txf, op == 1 ? ff : tmac, ET_ARP);
    a = txf + 14;
    p16(a, 1); p16(a + 2, ET_IP); a[4] = 6; a[5] = 4; p16(a + 6, op);
    memcpy(a + 8, mac, 6); p32(a + 14, my_ip);
    if (op == 1) memset(a + 18, 0, 6); else memcpy(a + 18, tmac, 6);
    p32(a + 24, tip);
    card_send(txf, 42);
}
static int arp_find(int ip) {
    int k;
    k = 0;
    while (k < NARP) { if (arp_ip[k] == ip && (arp_ok[k] || arp_pend[k])) return k; ++k; }
    return 0 - 1;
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
        memcpy(hold + 14, arp_pend[k], arp_plen[k]);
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
        // round inside: queued, and taken in as the net call that sent it
        // ends (net_unlock)
        if (!loq && !(loq = malloc(LOQ * MTU))) return 0 - 1;
        if (lo_head - lo_tail >= LOQ) { ++n_drop; return plen; }
        memcpy(loq + (lo_head % LOQ) * MTU, h, len);
        loq_len[lo_head % LOQ] = len;
        lo_head = lo_head + 1;
        ++n_lo;
        return plen;
    }
    if (!net_up || !my_ip) return 0 - 1;
    if (dst == ALL || dst == bcast()) {
        memset(ff, 255, 6);
        eth_hdr(txf, ff, ET_IP);
        card_send(txf, 14 + len);
        return plen;
    }
    // off the subnet: by the gateway, if there is one
    hop = dst;
    if ((dst ^ my_ip) & my_mask) { if (!my_gw) return 0 - 1; hop = my_gw; }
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
    if (!arp_pend[k] && !(arp_pend[k] = malloc(MTU))) return 0 - 1;
    memcpy(arp_pend[k], h, len);
    arp_plen[k] = len;
    arp_send(1, hop, 0);
    return plen;
}

// loopback's queue taken in, and what that sends round inside too. Only
// here, as a net call ends: taken in from inside ip_out, TCP's answer came
// back before the sender had noted what it sent (a FIN's ACK taken for
// one of something never sent)
static void lo_drain() {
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
static void net_unlock() {
    lo_drain();
    klock_drop(net_lk);
}

// a datagram for socket S from IP:PORT
static void sock_put(int s, int ip, int port, char *d, int n) {
    int at;
    if (s_head[s] - s_tail[s] >= SQ) { ++s_drop[s]; return; }
    at = s * SQ + s_head[s] % SQ;
    if (n > QD) n = QD;
    memcpy(s_q[s] + (s_head[s] % SQ) * QD, d, n);
    s_qlen[at] = n;
    s_qip[at] = ip;
    s_qport[at] = port;
    s_head[s] = s_head[s] + 1;
    sched_netgen();
}

static void icmp_in(int src, char *m, int n, int ttl) {
    int s, id;
    if (n < 8 || csum(m, n, 0) != 65535) { ++n_bad; return; }
    if ((m[0] & 255) == 8) {
        // an echo request: the same back, as a reply
        if (n > MTU - 20) return;
        memcpy(txf + 34, m, n);
        txf[34] = 0;
        p16(txf + 36, 0);
        p16(txf + 36, csum(txf + 34, n, 0) ^ 65535);
        ++n_echo;
        ip_out(IP_ICMP, src, n);
        return;
    }
    if ((m[0] & 255) != 0) return;
    // a reply: to the ping whose ident it has (or one that took none)
    id = g16(m + 4);
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_ICMP && (s_port[s] == id || !s_port[s])) sock_put(s, src, ttl, m, n);
        ++s;
    }
}

static int udp_sum(int src, int dst, char *u, int n) { return psum(src, dst, IP_UDP, u, n); }
static void udp_in(int src, int dst, char *u, int n) {
    int ulen, port, s;
    if (n < 8) return;
    ulen = g16(u + 4);
    if (ulen < 8 || ulen > n) { ++n_bad; return; }
    if (g16(u + 6) && udp_sum(src, dst, u, ulen) != 65535) { ++n_bad; return; }
    port = g16(u + 2);
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_UDP && s_port[s] == port) {
            // bound to an address: datagrams to it alone (and, bound to
            // this machine's own, its broadcasts too), as for TCP
            if (s_lip[s] && (s_lip[s] & ALL) != (dst & ALL) &&
                (is_loop(s_lip[s]) || ((dst & ALL) != ALL && (dst & ALL) != bcast()))) { ++n_noport; return; }
            // connected: from its peer only
            if (s_rip[s] && (s_rip[s] != src || s_rport[s] != g16(u))) { ++s_drop[s]; return; }
            sock_put(s, src, g16(u), u + 8, ulen - 8);
            return;
        }
        ++s;
    }
    ++n_noport;
}

// ---- sockets' slots ----

// a slot of KIND (under net_lk): its queue (UDP, ICMP) or tcb (TCP) made
// the first time, kept for the next. The slot, or -1
static void sock_free(int s);

// a connection's rings back to the two of TB in its tcb, a grown one given
// back (the tcb's first use: both 0, and the tcb all 0)
static void tcp_shrink(struct tcb *c) {
    char *in;
    in = (char *)c + sizeof(struct tcb);
    if (c->rx && c->rx != in) { free(c->rx); tcp_ringbytes = tcp_ringbytes - c->rcap; }
    if (c->tx && c->tx != in + TB) { free(c->tx); tcp_ringbytes = tcp_ringbytes - c->tcap; }
    c->rx = in;
    c->tx = in + TB;
    c->rcap = TB;
    c->tcap = TB;
}

// the closed connection (an orphan) longest in TIME_WAIT, or -1
static int sock_twoldest() {
    int s, best;
    best = 0 - 1;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_TCP && tcb[s]->state == T_TIMEWAIT && tcb[s]->orphan &&
            (best < 0 || tcb[s]->twat - tcb[best]->twat < 0)) best = s;
        ++s;
    }
    return best;
}

static int sock_new(int kind) {
    int s;
    struct tcb *c;
    s = 0;
    while (s < NSOCK && s_kind[s]) ++s;
    if (s == NSOCK) {
        // none free: the closed connection longest in TIME_WAIT gives its
        // slot up. Its 2 s are for a late segment of the old connection,
        // which a switch's machines do not hold that long; under load
        // (hload, a connection a request) they were the table: each closer
        // keeps one 2 s, so 32 slots let 12 requests a second through on
        // loopback, and a SYN that found none was dropped (resent 200,
        // 400, 800 ms on)
        if ((s = sock_twoldest()) < 0) return 0 - 1;
        tcb[s]->rtat = 0;
        tcb[s]->twat = 0;
        sock_free(s);
    }
    if (kind == K_TCP) {
        if (!tcb[s]) {
            if (!(c = malloc(sizeof(struct tcb) + 2 * TB))) return 0 - 1;
            memset((char *)c, 0, sizeof(struct tcb));
            tcb[s] = c;
        }
        c = tcb[s];
        tcp_shrink(c);
        memset((char *)c, 0, sizeof(struct tcb));
        tcp_shrink(c);
        c->parent = 0 - 1;
        c->rto = RTO0;
        c->rtob = RTO0;
        c->mss = MSS;
        c->backlog = 1;
        c->cwnd = CW_MAX;
        c->ssthresh = CW_MAX;
        ++net_tcp;
    } else if (!s_q[s] && !(s_q[s] = malloc(SQ * QD))) return 0 - 1;
    s_kind[s] = kind;
    s_port[s] = 0;
    s_head[s] = 0;
    s_tail[s] = 0;
    s_drop[s] = 0;
    s_rip[s] = 0;
    s_rport[s] = 0;
    s_lip[s] = 0;
    return s;
}
static void sock_free(int s) {
    if (s_kind[s] == K_TCP) { --net_tcp; tcb[s]->state = T_CLOSED; tcp_shrink(tcb[s]); }
    s_kind[s] = 0;
    sched_netgen();
}

// ---- TCP ----

static int tnow(int ms) {
    int t;
    t = __time() + ms;
    return t ? t : 1;
}
// the retransmission timer, if it is not running
static void tcp_arm(struct tcb *c) { if (!c->rtat) c->rtat = tnow(c->rto); }
// the round trip (RFC 6298): one segment at a time is timed, from RTT0
// until an ACK reaches RTSEQ, and never one sent again (Karn's rule).
// SRTT8 is the smoothed time times 8, RTTV4 the variation times 4; the
// timeout they give, RTOB, is what an ACK of new data sets RTO back to --
// but not after a timeout (BACKOFF) until a new sample (Karn's algorithm,
// RFC 6298 5.7): a path longer than RTO0 (a SYN sent again, its sample
// thrown away) never had one, each timeout throwing the next away, and
// went back to the first byte unacknowledged every 200 ms
static void tcp_time(struct tcb *c, int end) {
    if (c->rtt0) return;
    c->rtt0 = tnow(0);
    c->rtseq = end & ALL;
}
static void tcp_rtt(struct tcb *c, int ack) {
    int r, d;
    if (!c->rtt0 || sdiff(ack, c->rtseq) < 0) return;
    r = __time() - c->rtt0;
    c->rtt0 = 0;
    if (r < 0) r = 0;
    if (!c->rtn) {
        c->srtt8 = r * 8;
        c->rttv4 = r * 2;
    } else {
        d = r - c->srtt8 / 8;
        c->srtt8 = c->srtt8 + d;
        if (d < 0) d = 0 - d;
        c->rttv4 = c->rttv4 + d - c->rttv4 / 4;
    }
    c->rtn = c->rtn + 1;
    c->backoff = 0;
    // the round trip and at least RTO_MIN more, as Linux has it: with
    // RFC 6298's clock granularity alone (TCP_TICK), a big window's own
    // queue, the round trip growing a little as it fills, ran the timer
    // out over and over on a steady 376 ms path (test-c4pc-longrtt)
    d = c->rttv4 > RTO_MIN ? c->rttv4 : RTO_MIN;
    r = c->srtt8 / 8 + d;
    if (r < RTO_MIN) r = RTO_MIN;
    if (r > RTO_MAX) r = RTO_MAX;
    c->rtob = r;
}
// ---- the rings' sizes ----
// A connection's rings start at TB, in its tcb. One grows, doubling, when
// a round trip carries half of it or more: the receive ring when that
// much came in one (tcp_rate) and the reader keeps up (less than half of
// it waits to be read), grown as the reader next reads (tcp_read); the
// send ring when the peer's window and the congestion window take half of
// it or more and a write finds no room (net_write). So a ring is about
// twice what one round trip carries, as Linux sizes its own. Grown rings
// are malloc'd, by the reader or the writer (a syscall, never the trap),
// all of them together at most tcp_budget() bytes: a sixteenth of the
// heap where the host says how big it is (4 MB on a 64 MB Pi, 16 on a
// 256 MB machine), else TCP_BUDGET0; and never so that more than three
// quarters of the heap would be in use. A connection round inside keeps
// TB; one with no window scaling grows to 64 KB at most.
static int tcp_budget() {
    if (!host_has(C4IX_I_C4MJS)) return TCP_BUDGET0;
    return (*(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE) / 16;
}
// the ring at *RING (CAP bytes, its first at *START) twice as big, its
// bytes from 0: 1, or 0 (no room for it)
static int tcp_double(char **ring, int *cap, int *start, int in) {
    int nc, size;
    char *n, *o;
    nc = *cap * 2;
    if (nc > TB_MAX || tcp_ringbytes + nc > tcp_budget()) return 0;
    if (host_has(C4IX_I_C4MJS)) {
        size = *(int *)C4IX_HEAP_END - *(int *)C4IX_HEAP_BASE;
        if (*(int *)C4IX_HEAP_USED + nc > size - size / 4) return 0;
    }
    if (!(n = malloc(nc))) return 0;
    o = *ring;
    memcpy(n, o + *start, *cap - *start);
    if (*start) memcpy(n + *cap - *start, o, *start);
    if (!in) { free(o); tcp_ringbytes = tcp_ringbytes - *cap; }
    tcp_ringbytes = tcp_ringbytes + nc;
    *ring = n;
    *cap = nc;
    *start = 0;
    return 1;
}
static int tcp_growrx(struct tcb *c) {
    if (c->loop || (!c->wsok && c->rcap >= 65536)) return 0;
    return tcp_double(&c->rx, &c->rcap, &c->rxs, c->rx == (char *)c + sizeof(struct tcb));
}
static int tcp_growtx(struct tcb *c) {
    if (c->loop) return 0;
    return tcp_double(&c->tx, &c->tcap, &c->txs, c->tx == (char *)c + sizeof(struct tcb) + TB);
}
// M bytes more come in order: a round trip's (srtt, TCP_TICK at least)
// counted, and the receive ring asked to grow if they came to half of it
static void tcp_rate(struct tcb *c, int m) {
    int now, rtt;
    if (c->loop || c->rcap >= TB_MAX) return;
    now = __time();
    if (!c->rgat) { c->rgat = now; c->rgot = 0; }
    c->rgot = c->rgot + m;
    // no round trip known yet (a SYN sent again leaves none: Karn): a second
    rtt = c->rtn ? c->srtt8 / 8 : 1000;
    if (rtt < TCP_TICK) rtt = TCP_TICK;
    if (now - c->rgat < rtt) return;
    if (c->rgot >= c->rcap / 2 && c->rxn < c->rcap / 2) c->growr = 1;
    c->rgat = now;
    c->rgot = 0;
}

// the window offered: the receive ring's room (what is held out of order
// is past rxn, inside it), its field shifted once both offered scaling. A
// SYN's is never shifted (RFC 7323), so 64 KB at most. LASTWND is the
// room the field says
static int tcp_win(struct tcb *c, int syn) {
    int room, w, k;
    room = c->rcap - c->rxn;
    if (syn || !c->wsok) {
        w = room > 65535 ? 65535 : room;
        c->lastwnd = w;
        return w;
    }
    // shifted, rounded down; but never less than what is left of the
    // window last offered (RFC 7323: the right edge does not go back),
    // rounded up (a few bytes past the room: the ring clips them)
    w = room >> RWS;
    k = c->advok ? sdiff(c->radv, c->rnxt) : 0;
    if (k > 0 && (w << RWS) < k) w = (k + (1 << RWS) - 1) >> RWS;
    if (w > 65535) w = 65535;
    c->lastwnd = w << RWS;
    c->radv = (c->rnxt + c->lastwnd) & ALL;
    c->advok = 1;
    return w;
}

// a segment from local port LP to RIP:RP -- SEQ, ACK (with F_ACK), FLAGS,
// window WIN; OL bytes of options at O (a multiple of 4); N1 bytes at D1
// and N2 at D2 -- built at txf + 34 and sent. ip_out's answer (-1: no route)
static int tcp_raw(int rip, int lp, int rp, int seq, int ack, int fl, int win, char *o, int ol, char *d1, int n1, char *d2, int n2) {
    char *g;
    int hl, len;
    g = txf + 34;
    hl = 20 + ol;
    p16(g, lp); p16(g + 2, rp); p32(g + 4, seq); p32(g + 8, (fl & F_ACK) ? ack : 0);
    g[12] = (hl / 4) << 4; g[13] = fl; p16(g + 14, win); p16(g + 16, 0); p16(g + 18, 0);
    if (ol > 0) memcpy(g + 20, o, ol);
    if (n1 > 0) memcpy(g + hl, d1, n1);
    if (n2 > 0) memcpy(g + hl + n1, d2, n2);
    len = hl + n1 + n2;
    p16(g + 16, psum(src_for(rip), rip, IP_TCP, g, len) ^ 65535);
    ++n_tseg;
    if (fl & F_RST) ++n_trst;
    return ip_out(IP_TCP, rip, len);
}
// a SYN's options into O: the MSS; window scaling and SACK offered (a
// SYN-ACK: only those the peer's SYN offered). Their length
static int tcp_synopts(struct tcb *c, char *o) {
    int n;
    o[0] = 2; o[1] = 4; p16(o + 2, MSS);
    n = 4;
    if (c->state == T_SYNSENT || c->wsok) { o[n] = 1; o[n + 1] = 3; o[n + 2] = 3; o[n + 3] = RWS; n = n + 4; }
    if (c->state == T_SYNSENT || c->sackok) { o[n] = 1; o[n + 1] = 1; o[n + 2] = 4; o[n + 3] = 2; n = n + 4; }
    return n;
}
// an ACK's SACK blocks into O (RFC 2018), when runs are held out of order:
// the one the last segment went into first, then the others, 4 at most.
// Their length, 0 none
static int tcp_sackopts(struct tcb *c, char *o) {
    int n, k, b, first;
    if (!c->sackok || !c->nooo) return 0;
    first = 0;
    k = 0;
    while (k < c->nooo) {
        if (sdiff(c->oos[k], c->oolast) <= 0 && sdiff(c->ooe[k], c->oolast) > 0) first = k;
        ++k;
    }
    o[0] = 1; o[1] = 1; o[2] = 5;
    p32(o + 4, c->oos[first]); p32(o + 8, c->ooe[first]);
    b = 1;
    n = 12;
    k = 0;
    while (k < c->nooo && b < 4) {
        if (k != first) { p32(o + n, c->oos[k]); p32(o + n + 4, c->ooe[k]); n = n + 8; ++b; }
        ++k;
    }
    o[3] = 2 + 8 * b;
    return n;
}
// socket S's segment: FLAGS, SEQ, and N bytes of its send ring from OFF;
// a SYN with its options, an ACK with no bytes with its SACK blocks
static int tcp_send(int s, int fl, int seq, int off, int n) {
    struct tcb *c;
    int at, n1, ol;
    char o[40];
    c = tcb[s];
    at = (c->txs + off) % c->tcap;
    n1 = n;
    if (at + n1 > c->tcap) n1 = c->tcap - at;
    ol = 0;
    if (fl & F_SYN) ol = tcp_synopts(c, o);
    else if (!n && !(fl & F_RST)) ol = tcp_sackopts(c, o);
    return tcp_raw(c->rip, s_port[s], c->rport, seq, c->rnxt, fl, tcp_win(c, fl & F_SYN), o, ol, c->tx + at, n1, c->tx, n - n1);
}
static void tcp_ack(int s) { tcp_send(s, F_ACK, tcb[s]->nxt, 0, 0); }
static void tcp_rst(int s) { tcp_send(s, F_RST | F_ACK, tcb[s]->nxt, 0, 0); }
// the SYN (connecting) or SYN-ACK (accepting); -1: no route
static int tcp_syn(int s) {
    struct tcb *c;
    c = tcb[s];
    if (!c->tries) tcp_time(c, c->iss + 1);
    if (c->state == T_SYNSENT) return tcp_send(s, F_SYN, c->iss, 0, 0);
    return tcp_send(s, F_SYN | F_ACK, c->iss, 0, 0);
}
// a connection's first sequence number, and the send ring empty after it
static void tcp_start(struct tcb *c) {
    iss_next = iss_next + 64007;
    c->iss = (__time() * 4096 + iss_next) & ALL;
    c->una = c->iss;
    c->nxt = (c->iss + 1) & ALL;
    c->hinxt = c->nxt;
    c->sbase = c->nxt;
}
// the peer's SYN (or SYN-ACK) options, of the header G of HL bytes: its MSS
// (536 without one; at most ours), its window's shift (wsok: both use
// scaling; at most 14), SACK permitted. A connection round inside has no
// congestion window and keeps its rings (loopback's queue holds LOQ);
// another's starts at 10 segments (RFC 6928)
static void tcp_synin(struct tcb *c, char *g, int hl) {
    int k, m, l;
    m = 536;
    c->wsok = 0;
    c->sws = 0;
    c->sackok = 0;
    k = 20;
    while (k < hl && g[k]) {
        if (g[k] == 1) l = 1;                                   // a NOP
        else {
            if (k + 1 >= hl || (l = g[k + 1] & 255) < 2) break;
            if (k + l > hl) break;
            if (g[k] == 2 && l == 4) m = g16(g + k + 2);
            else if (g[k] == 3 && l == 3) { c->wsok = 1; c->sws = g[k + 2] & 255; if (c->sws > 14) c->sws = 14; }
            else if (g[k] == 4 && l == 2) c->sackok = 1;
        }
        k = k + l;
    }
    if (m > MSS) m = MSS;
    if (m < 64) m = 64;
    c->mss = m;
    c->loop = is_loop(c->rip) || (my_ip && c->rip == my_ip);
    c->cwnd = c->loop ? CW_MAX : 10 * m;
    c->ssthresh = CW_MAX;
    c->recover = c->iss;
}
// the peer's SACK blocks in an ACK (G, HL bytes of header) taken into the
// runs it holds: each above una and not past what was sent. How many
static int tcp_runadd(int *st, int *en, int *pn, int max, int s0, int e0);
static int tcp_sackin(struct tcb *c, char *g, int hl) {
    int k, l, b, s0, e0, n;
    n = 0;
    k = 20;
    while (k < hl && g[k]) {
        if (g[k] == 1) l = 1;
        else {
            if (k + 1 >= hl || (l = g[k + 1] & 255) < 2 || k + l > hl) return n;
            if (g[k] == 5) {
                b = k + 2;
                while (b + 8 <= k + l) {
                    s0 = g32(g + b) & ALL;
                    e0 = g32(g + b + 4) & ALL;
                    if (sdiff(e0, s0) > 0 && sdiff(s0, c->una) > 0 && sdiff(e0, c->hinxt) <= 0) {
                        tcp_runadd(c->sks, c->ske, &c->nsk, NSK, s0, e0);
                        ++n;
                    }
                    b = b + 8;
                }
            }
        }
        k = k + l;
    }
    return n;
}

// the connection's end: CLOSED, its timers off; an orphan's slot free
static void tcp_closed(int s) {
    struct tcb *c;
    c = tcb[s];
    c->state = T_CLOSED;
    c->rtat = 0;
    c->twat = 0;
    if (c->orphan) sock_free(s);
    sched_netgen();
}

// what the send ring holds, sent as far as the peer's window lets, then
// the FIN once all of it has gone and one is asked for. FORCE: a byte
// even into a shut window (the timer's probe)
static void tcp_output(int s, int force) {
    struct tcb *c;
    int off, left, room, n;
    c = tcb[s];
    if (c->state < T_EST || c->state == T_TIMEWAIT) return;
    while (1) {
        off = sdiff(c->nxt, c->sbase);
        if (off < 0) off = 0;
        left = c->txn - off;
        if (left <= 0) break;
        // the peer's window, and the congestion window
        room = (c->swnd < c->cwnd ? c->swnd : c->cwnd) - off;
        if (room <= 0) {
            if (!force) break;
            room = 1;
        }
        n = left;
        if (n > room) n = room;
        if (n > c->mss) n = c->mss;
        if (c->nxt == c->hinxt) tcp_time(c, c->nxt + n);       // new bytes, not sent before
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
    // bytes waiting behind a shut window: the timer probes it
    if (c->txn > sdiff(c->nxt, c->sbase)) tcp_arm(c);
}

// the timer ran out: the SYN again, or everything from the first byte
// not acknowledged; after too many, the connection given up
static void tcp_rexmit(int s) {
    struct tcb *c;
    c = tcb[s];
    c->rtat = 0;
    c->rtt0 = 0;                                            // Karn: nothing timed is sent again
    ++n_trex;
    c->tries = c->tries + 1;
    if (c->tries > (c->state <= T_SYNRCVD ? SYN_TRIES : TRIES)) {
        if (c->state != T_SYNSENT) tcp_rst(s);
        if (c->parent >= 0) { sock_free(s); return; }        // never accepted
        c->err = E_TIMEDOUT;
        tcp_closed(s);
        return;
    }
    c->rto = c->rto * 2;
    c->backoff = 1;
    if (c->rto > RTO_MAX) c->rto = RTO_MAX;
    if (c->state == T_SYNSENT || c->state == T_SYNRCVD) {
        tcp_syn(s);
        tcp_arm(c);
        return;
    }
    // a segment lost (not a shut window probed): the congestion window
    // one segment, ssthresh half what was out (RFC 5681); what the peer's
    // SACKs said it held forgotten (it may have let it go, RFC 2018), a
    // recovery over, and none begun again by the duplicate ACKs of what
    // was out before (recover, RFC 6582)
    if (!c->loop && c->swnd > 0 && c->una != c->hinxt) {
        c->ssthresh = sdiff(c->hinxt, c->una) / 2;
        if (c->ssthresh < 2 * c->mss) c->ssthresh = 2 * c->mss;
        c->cwnd = c->mss;
    }
    c->nsk = 0;
    c->inrec = 0;
    c->dupacks = 0;
    c->recover = c->hinxt;
    c->nxt = c->sbase;
    if (c->state == T_FW1 || c->state == T_CLOSING || c->state == T_LASTACK) c->finsent = 0;
    tcp_output(s, 1);
}

// runs of sequence numbers, ST[k] to EN[k], *PN of them, in order and
// apart: S0 to E0 put in, joined with those it touches. Past MAX, the
// last is let go (the highest: what a receiver holds there, the peer
// sends again). The run's index
static int tcp_runadd(int *st, int *en, int *pn, int max, int s0, int e0) {
    int i, j, k, n;
    n = *pn;
    i = 0;
    while (i < n && sdiff(en[i], s0) < 0) ++i;             // those wholly before it
    j = i;
    while (j < n && sdiff(st[j], e0) <= 0) {               // those it touches
        if (sdiff(st[j], s0) < 0) s0 = st[j];
        if (sdiff(en[j], e0) > 0) e0 = en[j];
        ++j;
    }
    if (j == i) {
        // a run of its own at i, the others after it moved up
        if (n == max) {
            if (i == max) return 0 - 1;                     // past them all: not kept
            n = n - 1;
        }
        k = n;
        while (k > i) { st[k] = st[k - 1]; en[k] = en[k - 1]; --k; }
        n = n + 1;
    } else if (j > i + 1) {
        // runs i to j-1 become one: those after moved down
        k = i + 1;
        while (j < n) { st[k] = st[j]; en[k] = en[j]; ++k; ++j; }
        n = k;
    }
    st[i] = s0;
    en[i] = e0;
    *pn = n;
    return i;
}
// the peer's SACK runs below una (acknowledged now) dropped, one across it cut
static void tcp_skcut(struct tcb *c) {
    int i, k;
    i = 0;
    while (i < c->nsk && sdiff(c->ske[i], c->una) <= 0) ++i;
    if (i) {
        k = 0;
        while (i + k < c->nsk) { c->sks[k] = c->sks[i + k]; c->ske[k] = c->ske[i + k]; ++k; }
        c->nsk = k;
    }
    if (c->nsk && sdiff(c->sks[0], c->una) < 0) c->sks[0] = c->una;
}
// in a recovery: the next hole sent again, from rxp (or una), up to the
// next run the peer's SACKs say it holds; with no SACKs, the segment at
// una alone (NewReno). 1 if one went
static int tcp_hole(int s) {
    struct tcb *c;
    int p, i, lim, got, n, off;
    c = tcb[s];
    p = c->rxp;
    if (sdiff(p, c->una) < 0) p = c->una;
    i = 0;
    while (i < c->nsk) {
        if (sdiff(c->sks[i], p) <= 0 && sdiff(c->ske[i], p) > 0) p = c->ske[i];
        ++i;
    }
    lim = 0;
    if (c->nsk) {
        // the hole ends where the next run held begins; none past the last
        got = 0;
        i = 0;
        while (i < c->nsk && !got) { if (sdiff(c->sks[i], p) > 0) { lim = c->sks[i]; got = 1; } ++i; }
        if (!got) return 0;
    } else {
        if (p != c->una) return 0;
        lim = c->nxt;
    }
    if (sdiff(lim, c->nxt) > 0) lim = c->nxt;
    n = sdiff(lim, p);
    off = sdiff(p, c->sbase);
    if (n <= 0 || off < 0 || off >= c->txn) return 0;
    if (n > c->mss) n = c->mss;
    if (n > c->txn - off) n = c->txn - off;
    tcp_send(s, F_ACK | F_PSH, p, off, n);
    c->rxp = (p + n) & ALL;
    c->rtt0 = 0;                                            // Karn: what is timed may be among them
    ++n_tfrx;
    tcp_arm(c);
    return 1;
}
// a duplicate ACK (nothing new acknowledged, no bytes, data out): the
// DUPTH'th begins a recovery (fast retransmit, RFC 5681 and 6582) unless
// one began since what is out now was sent; in one, each more lets a
// segment more go (the window inflated) and the next hole goes
static void tcp_dupack(int s) {
    struct tcb *c;
    int out;
    c = tcb[s];
    if (c->loop) return;
    c->dupacks = c->dupacks + 1;
    if (!c->inrec) {
        if (c->dupacks != DUPTH || sdiff(c->una, c->recover) < 0) return;
        out = sdiff(c->hinxt, c->una);
        c->ssthresh = out / 2;
        if (c->ssthresh < 2 * c->mss) c->ssthresh = 2 * c->mss;
        c->cwnd = c->ssthresh + DUPTH * c->mss;
        c->recover = c->hinxt;
        c->inrec = 1;
        c->rxp = c->una;
        tcp_hole(s);
        return;
    }
    if (c->cwnd < CW_MAX) c->cwnd = c->cwnd + c->mss;
    tcp_hole(s);
}
// ACKED bytes newly acknowledged: in a recovery, its end once una passes
// recover (the window ssthresh), else the next hole sent and the window
// deflated by what left (NewReno's partial ACK); out of one, slow start
// (a segment more for each acknowledged, two at most an ACK, RFC 3465)
// below ssthresh, congestion avoidance (a segment more a round trip) above
static void tcp_newack(int s, int acked) {
    struct tcb *c;
    int k;
    c = tcb[s];
    c->dupacks = 0;
    if (c->loop) return;
    if (c->inrec) {
        if (sdiff(c->una, c->recover) >= 0) {
            c->inrec = 0;
            c->cwnd = c->ssthresh;
            return;
        }
        if (acked < c->cwnd) c->cwnd = c->cwnd - acked; else c->cwnd = 0;
        c->cwnd = c->cwnd + c->mss;
        if (c->cwnd < c->mss) c->cwnd = c->mss;
        tcp_hole(s);
        return;
    }
    if (c->cwnd < c->ssthresh) {
        k = acked < 2 * c->mss ? acked : 2 * c->mss;
        c->cwnd = c->cwnd + k;
    } else {
        k = c->mss * c->mss / c->cwnd;
        c->cwnd = c->cwnd + (k > 0 ? k : 1);
    }
    if (c->cwnd > CW_MAX) c->cwnd = CW_MAX;
}

static void tcp_timers(int now) {
    int s;
    struct tcb *c;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_TCP) {
            c = tcb[s];
            if (c->twat && now - c->twat >= 0) { c->twat = 0; tcp_closed(s); }
            else if (c->rtat && now - c->rtat >= 0) tcp_rexmit(s);
        }
        ++s;
    }
}

// the connection LP from RIP:RP, or -1
static int tcp_find(int lp, int rip, int rp) {
    int s;
    struct tcb *c;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_TCP && s_port[s] == lp) {
            c = tcb[s];
            if (c->state != T_CLOSED && c->state != T_LISTEN && c->rip == rip && c->rport == rp) return s;
        }
        ++s;
    }
    return 0 - 1;
}
// the listener on port LP that takes a connection to address DST: one
// bound to any address, or to DST itself. One bound to 127.0.0.1 takes
// none made to the machine's own LAN address, as on Linux: Dropbear's
// remote forwards (ssh -R) listen on loopback alone (docs/c4ix-ssh.md S6)
static int tcp_listener(int lp, int dst) {
    int s;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_TCP && s_port[s] == lp && tcb[s]->state == T_LISTEN &&
            (!s_lip[s] || (s_lip[s] & ALL) == (dst & ALL))) return s;
        ++s;
    }
    return 0 - 1;
}
// listener L's connections made and not yet accepted: the oldest, or -1
static int tcp_pending(int l) {
    int s, best;
    struct tcb *c;
    best = 0 - 1;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == K_TCP) {
            c = tcb[s];
            if (c->parent == l && c->state >= T_EST && (best < 0 || c->accno - tcb[best]->accno < 0)) best = s;
        }
        ++s;
    }
    return best;
}

// a segment for no connection, nobody listening: a RST back (RFC 793's)
static void tcp_refuse(int src, int lp, int rp, int seq, int ack, int fl, int dlen) {
    if (fl & F_ACK) tcp_raw(src, lp, rp, ack, 0, F_RST, 0, 0, 0, 0, 0, 0, 0);
    else tcp_raw(src, lp, rp, 0, (seq + dlen + ((fl & F_SYN) ? 1 : 0) + ((fl & F_FIN) ? 1 : 0)) & ALL,
                 F_RST | F_ACK, 0, 0, 0, 0, 0, 0, 0);
}

// a SYN for listener L from SRC:SP: a connection of its own, SYN_RCVD,
// while L's backlog has room (a SYN past it is dropped: the peer sends again)
static void tcp_child(int l, int src, int sp, int seq, int win, char *g, int hl) {
    struct tcb *c;
    int s, k, n;
    n = 0;
    k = 0;
    while (k < NSOCK) { if (s_kind[k] == K_TCP && tcb[k]->parent == l) ++n; ++k; }
    if (n >= tcb[l]->backlog || (s = sock_new(K_TCP)) < 0) return;
    c = tcb[s];
    s_port[s] = s_port[l];
    c->rip = src;
    c->rport = sp;
    c->parent = l;
    c->child = 1;
    c->rnxt = (seq + 1) & ALL;
    c->swnd = win;
    tcp_start(c);
    tcp_synin(c, g, hl);
    c->state = T_SYNRCVD;
    tcp_syn(s);
    tcp_arm(c);
}

// connecting: the SYN-ACK (or a RST: refused)
static void tcp_synsent(int s, int src, int seq, int ack, int fl, int win, char *g, int hl) {
    struct tcb *c;
    c = tcb[s];
    if ((fl & F_ACK) && ack != ((c->iss + 1) & ALL)) {
        if (!(fl & F_RST)) tcp_raw(src, s_port[s], c->rport, ack, 0, F_RST, 0, 0, 0, 0, 0, 0, 0);
        return;
    }
    if (fl & F_RST) {
        if (fl & F_ACK) { c->err = E_REFUSED; tcp_closed(s); }
        return;
    }
    if (!(fl & F_SYN) || !(fl & F_ACK)) return;            // a simultaneous open: not done
    c->rnxt = (seq + 1) & ALL;
    c->una = ack;
    c->swnd = win;
    tcp_synin(c, g, hl);
    c->state = T_EST;
    c->tries = 0;
    tcp_rtt(c, ack);
    if (!c->backoff) c->rto = c->rtob;
    c->rtat = 0;
    tcp_ack(s);
    tcp_output(s, 0);
    sched_netgen();
}

// the FIN taken: no more bytes will come
static void tcp_finin(int s) {
    struct tcb *c;
    c = tcb[s];
    c->rnxt = (c->rnxt + 1) & ALL;
    c->finrcvd = 1;
    c->hasofin = 0;
    c->nooo = 0;
    sched_netgen();
    if (c->state == T_EST) c->state = T_CLOSEWAIT;
    else if (c->state == T_FW1) c->state = T_CLOSING;
    else if (c->state == T_FW2) { c->state = T_TIMEWAIT; c->twat = tnow(TW_MS); }
}
// the runs held out of order that the bytes in order have reached: theirs too
static void tcp_join(struct tcb *c) {
    int k, add;
    while (c->nooo && sdiff(c->oos[0], c->rnxt) <= 0) {
        add = sdiff(c->ooe[0], c->rnxt);
        if (add > 0) {
            c->rxn = c->rxn + add;
            c->rnxt = c->ooe[0];
            tcp_rate(c, add);
        }
        k = 1;
        while (k < c->nooo) { c->oos[k - 1] = c->oos[k]; c->ooe[k - 1] = c->ooe[k]; ++k; }
        c->nooo = c->nooo - 1;
    }
}
// DLEN bytes at D, sequence SEQ past rnxt (a hole before them): held at
// their place in the receive ring, as far as its room goes, and their run
// noted (oos, ooe; the SACK blocks say so). FIN: the FIN after them
static void tcp_hold(struct tcb *c, int seq, char *d, int dlen, int fin) {
    int off, room, m, at, n1;
    off = sdiff(seq, c->rnxt);
    room = c->rcap - c->rxn;
    if (off >= room) return;
    m = dlen;
    if (off + m > room) m = room - off;
    if (m > 0) {
        at = (c->rxs + c->rxn + off) % c->rcap;
        n1 = m;
        if (at + n1 > c->rcap) n1 = c->rcap - at;
        memcpy(c->rx + at, d, n1);
        if (m > n1) memcpy(c->rx, d + n1, m - n1);
        if (tcp_runadd(c->oos, c->ooe, &c->nooo, NOOO, seq, (seq + m) & ALL) >= 0) {
            c->oolast = seq;
            ++n_tooo;
        }
    }
    if (fin && m == dlen) { c->hasofin = 1; c->ofin = (seq + dlen) & ALL; }
}

// a TCP segment, N bytes at G, from SRC to DST
static void tcp_in(int src, int dst, char *g, int n) {
    int sp, dp, seq, ack, hl, fl, win, dlen, s, k, m, at, n1, need, acked, dup;
    struct tcb *c;
    char *d;
    if (n < 20 || psum(src, dst, IP_TCP, g, n) != 65535) { ++n_bad; return; }
    hl = ((g[12] >> 4) & 15) * 4;
    if (hl < 20 || hl > n) { ++n_bad; return; }
    sp = g16(g);
    dp = g16(g + 2);
    seq = g32(g + 4) & ALL;
    ack = g32(g + 8) & ALL;
    fl = g[13] & 63;
    win = g16(g + 14);
    d = g + hl;
    dlen = n - hl;
    if ((s = tcp_find(dp, src, sp)) < 0) {
        if (fl & F_RST) return;
        if ((s = tcp_listener(dp, dst)) >= 0 && (fl & F_SYN) && !(fl & F_ACK)) { tcp_child(s, src, sp, seq, win, g, hl); return; }
        tcp_refuse(src, dp, sp, seq, ack, fl, dlen);
        return;
    }
    c = tcb[s];
    if (c->state == T_SYNSENT) { tcp_synsent(s, src, seq, ack, fl, win, g, hl); return; }
    if (fl & F_RST) {
        // in the window (a RST from the past is not taken)
        k = sdiff(seq, c->rnxt);
        if (k < 0 || k > c->rcap) return;
        if (c->parent >= 0) { sock_free(s); return; }      // not accepted yet: gone
        c->err = E_RESET;
        tcp_closed(s);
        return;
    }
    if (fl & F_SYN) {
        // our SYN-ACK lost (the SYN again), or a SYN in a connection: an ACK says where we are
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
        sched_netgen();
    }
    // the ACK: what it acknowledges leaves the send ring
    if (sdiff(ack, c->hinxt) > 0) { tcp_ack(s); return; }
    if (sdiff(ack, c->una) >= 0) {
        c->tries = 0;
        // a duplicate ACK says the window it said before (one that opens
        // it is a window update, RFC 5681), or has SACK blocks
        k = c->wsok ? win << c->sws : win;
        dup = k == c->swnd;
        c->swnd = k;
        if (c->sackok && hl > 20 && tcp_sackin(c, g, hl)) dup = 1;
        if (sdiff(ack, c->una) > 0) {
            acked = sdiff(ack, c->una);
            k = sdiff(ack, c->sbase);
            if (k > c->txn) k = c->txn;
            if (k > 0) {
                c->txs = (c->txs + k) % c->tcap;
                c->txn = c->txn - k;
                c->sbase = (c->sbase + k) & ALL;
            }
            c->una = ack;
            if (sdiff(ack, c->nxt) > 0) c->nxt = ack;
            tcp_skcut(c);
            tcp_rtt(c, ack);
            if (!c->backoff) c->rto = c->rtob;
            c->rtat = 0;
            if (c->una != c->hinxt) tcp_arm(c);
            tcp_newack(s, acked);
            sched_netgen();
            if (c->finever && sdiff(ack, c->finseq) > 0) {
                // our FIN acknowledged
                c->finsent = 1;
                if (c->state == T_FW1) { c->state = T_FW2; if (c->orphan) c->twat = tnow(FW2_MS); }
                else if (c->state == T_CLOSING) { c->state = T_TIMEWAIT; c->twat = tnow(TW_MS); }
                else if (c->state == T_LASTACK) { tcp_closed(s); return; }
            }
        } else if (dup && dlen == 0 && !(fl & (F_SYN | F_FIN)) && c->una != c->hinxt && c->state >= T_EST) tcp_dupack(s);
    }
    // the bytes: the next expected (a part already had cut off) as many
    // as the ring has room for, and what was held out of order after
    // them; bytes further on held at their place (tcp_hold); then the FIN
    // after them, or once the bytes before it have come
    need = 0;
    if (dlen > 0 || (fl & F_FIN)) {
        need = 1;
        k = sdiff(c->rnxt, seq);
        if (k >= 0 && k <= dlen && !c->finrcvd) {
            d = d + k;
            dlen = dlen - k;
            m = 0;
            if (dlen > 0 && (c->state == T_EST || c->state == T_FW1 || c->state == T_FW2)) {
                m = c->rcap - c->rxn;
                if (m > dlen) m = dlen;
                at = (c->rxs + c->rxn) % c->rcap;
                n1 = m;
                if (at + n1 > c->rcap) n1 = c->rcap - at;
                memcpy(c->rx + at, d, n1);
                if (m > n1) memcpy(c->rx, d + n1, m - n1);
                c->rxn = c->rxn + m;
                c->rnxt = (c->rnxt + m) & ALL;
                tcp_rate(c, m);
                tcp_join(c);
                if (m) sched_netgen();
            }
            if (((fl & F_FIN) && m == dlen) || (c->hasofin && c->rnxt == c->ofin)) tcp_finin(s);
        } else if (k < 0 && !c->finrcvd && (c->state == T_EST || c->state == T_FW1 || c->state == T_FW2))
            tcp_hold(c, seq, d, dlen, fl & F_FIN);
    }
    if (need) tcp_ack(s);
    tcp_output(s, 0);
}

static void ip_in(char *p, int len) {
    int hl, tl, dst, src;
    if (len < 20 || ((p[0] >> 4) & 15) != 4) { ++n_bad; return; }
    hl = (p[0] & 15) * 4;
    tl = g16(p + 2);
    if (hl < 20 || tl > len || tl < hl || csum(p, hl, 0) != 65535) { ++n_bad; return; }
    if (g16(p + 6) & 16383) return;                   // a fragment: not taken
    src = g32(p + 12);
    dst = g32(p + 16);
    if (!is_loop(dst) && dst != my_ip && dst != ALL && dst != bcast()) return;
    if ((p[9] & 255) == IP_ICMP) icmp_in(src, p + hl, tl - hl, p[8] & 255);
    else if ((p[9] & 255) == IP_UDP) udp_in(src, dst, p + hl, tl - hl);
    else if ((p[9] & 255) == IP_TCP && dst != ALL && (dst == my_ip || is_loop(dst))) tcp_in(src, dst, p + hl, tl - hl);
}

// every frame the card has: taken in
static void net_poll() {
    int n, guard;
    if (!net_up) return;
    guard = 0;
    while (guard < 64 && *(int *)NET_RXQ > 0) {
        *(int *)NET_ADDR = (int)rxf;
        *(int *)NET_LEN = FRAME;
        *(int *)NET_CMD = NCMD_RECV;
        n = *(int *)NET_CMD;
        if (n <= 0) break;
        if (n > FRAME) n = FRAME;
        ++n_rx;
        n_rxb = n_rxb + n;
        if (n >= 14 && g16(rxf + 12) == ET_ARP) arp_in(rxf + 14, n - 14);
        else if (n >= 34 && g16(rxf + 12) == ET_IP) ip_in(rxf + 14, n - 14);
        ++guard;
    }
}

// each ms of the machine's clock, from the scheduler's trap (sched.c)
// (with a card, or with TCP sockets open): the card's frames, and TCP's
// timers each TCP_TICK ms
void net_tick(int now) {
    int st, rx, tm;
    net_ms = now;
    st = net_up ? *(int *)NET_STATUS : 0;
    rx = st & NST_RX;
    tm = net_tcp && now - tcp_ms >= TCP_TICK;
    if (!rx && !tm && !(st & NST_CHANGED)) return;
    klock_take(net_lk);
    // the MAC, address or route changed (vm net), or the machine's name (vm
    // rename): seen first, then taken
    if (st & NST_CHANGED) { *(int *)NET_CMD = NCMD_ACK; net_conf(0); hostname_changed(); }
    if (rx) net_poll();
    if (tm) { tcp_ms = now; tcp_timers(now); }
    net_unlock();
}

static int hexc(int v) { return v < 10 ? '0' + v : 'a' + v - 10; }

// word K of the card's route: {gateway, DNS, prefix bits, MTU}; 0 none,
// -1 a card with no such command
static int route_word(int k) {
    *(int *)NET_LEN = k;
    *(int *)NET_CMD = NCMD_ROUTE;
    return *(int *)NET_CMD;
}

// The card's MAC, address and route: at the start, and again when the card
// says they have changed (STATUS's 4: vm net put the machine on the LAN, on
// another network, back inside or unplugged it, or its lease came). The route is the switch's router's
// (10.4.0.254, /24) inside, the LAN's when bridged (docs/c4pc-network.md).
// A new address ends the connections the old one had, as a real change of
// address does; ARP starts again.
static void net_conf(int boot) {
    char m[24], a[20], g[20];
    int lo, hi, k, b, was;
    was = my_ip;
    lo = *(int *)NET_MAC0;
    hi = *(int *)NET_MAC1;
    mac[0] = lo; mac[1] = lo >> 8; mac[2] = lo >> 16; mac[3] = lo >> 24; mac[4] = hi; mac[5] = hi >> 8;
    my_ip = *(int *)NET_IP & ALL;
    net_link = *(int *)NET_STATUS & 1;
    if (!net_link) my_ip = 0;
    my_gw = 0; my_dns = 0; my_mtu = 1500; b = 24;
    k = route_word(0);
    if (k != 0 - 1) {
        my_gw = k & ALL;
        my_dns = route_word(1) & ALL;
        k = route_word(2);
        if (k >= 8 && k <= 30) b = k;
        k = route_word(3);
        if (k >= 576 && k <= 1500) my_mtu = k;
    }
    my_mask = (ALL << (32 - b)) & ALL;
    k = 0;
    while (k < NARP) { arp_ok[k] = 0; arp_plen[k] = 0; arp_ip[k] = 0; ++k; }
    if (!boot && was && was != my_ip) {
        k = 0;
        while (k < NSOCK) {
            if (s_kind[k] == K_TCP && tcb[k] && tcb[k]->state > T_LISTEN && tcb[k]->state != T_CLOSED) { tcb[k]->err = E_RESET; tcp_closed(k); }
            ++k;
        }
    }
    k = 0;
    while (k < 6) {
        m[k * 3] = hexc((mac[k] >> 4) & 15);
        m[k * 3 + 1] = hexc(mac[k] & 15);
        m[k * 3 + 2] = k < 5 ? ':' : 0;
        ++k;
    }
    if (!net_link) klog("net0: c4net, MAC %s, no link (unplugged: vm net NAME none)\n", m);
    else if (!my_ip) klog("net0: c4net, MAC %s, waiting for an address\n", m);
    else klog("net0: c4net, MAC %s, %s/%d%s\n", m, ip_str(my_ip, a), b, boot && (mac[0] & 255) != 2 ? " (the hypervisor's switch)" : "");
    // inside a NAT network, the switch's router (10.4.0.254 on nat) is
    // both, as it has always said; a host-only one's gives no DNS server.
    // Only a switch port's card (52:54:00:c4:...) is behind that router: a
    // bridged one (06:...) has the LAN's, a relay card (02:c4:..., libjs's
    // --net relay) the relay's
    if (my_gw && my_gw == my_dns && (mac[0] & 255) == 0x52) klog("net0: gateway and DNS %s (the switch's router)\n", ip_str(my_gw, a));
    else if (my_gw && !my_dns && (mac[0] & 255) == 0x52) klog("net0: gateway %s (the switch's router), host-only: no way out\n", ip_str(my_gw, a));
    else if (my_gw) klog("net0: gateway %s, DNS %s\n", ip_str(my_gw, a), ip_str(my_dns, g));
}

void net_init() {
    int r[2];
    net_up = 0;
    my_mask = (0 - 256) & ALL;
    // a card with no link yet (vm net NAME none) is looked at all the same:
    // the link may come (STATUS 4)
    if (!(__c4_info() & C4IX_I_NET)) return;
    net_up = 1;
    // where the chosen ports and the first sequence numbers start: not the
    // same at every boot, or a machine started again within a minute or so
    // has the port, and near enough the number, of a connection from before
    // it stopped, which a router or the server holds still (TIME-WAIT):
    // "cannot connect"
    if (rng_read((char *)r, sizeof(r)) == sizeof(r)) {
        s_next = EPHEM + (r[0] & 16383);
        iss_next = r[1] & ALL;
    }
    net_conf(1);
}

// ---- sockets (sys.c's syscalls) ----

// a socket of KIND (1 UDP, 2 ICMP echo, 3 TCP): its slot, or -1
int net_socket(int kind) {
    int s;
    if (kind != K_UDP && kind != K_ICMP && kind != K_TCP) return 0 - 1;
    klock_take(net_lk);
    s = sock_new(kind);
    net_unlock();
    return s;
}
static int is_tcp(int s) { return s >= 0 && s < NSOCK && s_kind[s] == K_TCP; }

// its last fd closed (vfs.c vn_release): its slot free again (its queue
// kept, for the next). A TCP connection is closed first: a listener's
// connections not accepted get a RST; one with bytes never read a RST; a
// connection open its FIN, the slot the kernel's till the close is done
void net_close(int s) {
    struct tcb *c;
    int k;
    if (s < 0 || s >= NSOCK || !s_kind[s]) return;
    klock_take(net_lk);
    if (s_kind[s] != K_TCP) { s_kind[s] = 0; net_unlock(); return; }
    c = tcb[s];
    if (c->state == T_LISTEN) {
        k = 0;
        while (k < NSOCK) {
            if (s_kind[k] == K_TCP && tcb[k]->parent == s) { tcp_rst(k); sock_free(k); }
            ++k;
        }
        sock_free(s);
    } else if (c->state == T_CLOSED || c->state == T_SYNSENT) sock_free(s);
    else if (c->state == T_SYNRCVD || c->rxn > 0) { tcp_rst(s); sock_free(s); }
    else {
        c->orphan = 1;
        c->finq = 1;
        tcp_output(s, 0);
        if (c->state == T_FW2) c->twat = tnow(FW2_MS);
    }
    net_unlock();
}
// a connection's bytes are all read and no more will come
static int tcp_eof(struct tcb *c) { return c->finrcvd || c->state == T_CLOSED; }
int net_readable(int s) {
    struct tcb *c;
    if (s < 0 || s >= NSOCK) return 0;
    if (s_kind[s] != K_TCP) return s_head[s] != s_tail[s];
    c = tcb[s];
    if (c->state == T_LISTEN) return tcp_pending(s) >= 0;
    if (c->state == T_SYNSENT || c->state == T_SYNRCVD) return 0;
    return c->rxn > 0 || tcp_eof(c);
}
// AVAIL: bytes waiting (UDP: the next datagram's), 0 none, -1 a
// connection's end (TCP); a listener 1 with a connection to accept
int net_avail(int s) {
    struct tcb *c;
    if (s < 0 || s >= NSOCK || !s_kind[s]) return 0 - 1;
    if (s_kind[s] != K_TCP) return s_head[s] != s_tail[s] ? s_qlen[s * SQ + s_tail[s] % SQ] : 0;
    c = tcb[s];
    if (c->state == T_LISTEN) return tcp_pending(s) >= 0;
    if (c->state == T_SYNSENT || c->state == T_SYNRCVD) return 0;
    if (c->rxn > 0) return c->rxn;
    return tcp_eof(c) ? 0 - 1 : 0;
}
// SYS_POLL's bits (vfs_pollev): POLL_IN as net_readable says, POLL_OUT when
// a write would not wait (TCP: some room in the send ring; a write that
// waits wants room for all it writes, one with O_NONBLOCK takes what there
// is), POLL_HUP a connection over both ways, POLL_ERR one reset or timed out
int net_pollev(int s) {
    struct tcb *c;
    int r;
    if (s < 0 || s >= NSOCK || !s_kind[s]) return POLL_HUP;
    if (s_kind[s] != K_TCP) return (s_head[s] != s_tail[s] ? POLL_IN : 0) | POLL_OUT;
    c = tcb[s];
    if (c->state == T_LISTEN) return tcp_pending(s) >= 0 ? POLL_IN : 0;
    if (c->state == T_SYNSENT || c->state == T_SYNRCVD) return 0;
    r = (c->rxn > 0 || tcp_eof(c)) ? POLL_IN : 0;
    if ((c->state == T_EST || c->state == T_CLOSEWAIT) && !c->finq && c->txn < c->tcap) r = r | POLL_OUT;
    if (c->state == T_CLOSED || (c->finrcvd && c->finq)) r = r | POLL_HUP;
    if (c->err) r = r | POLL_ERR;
    return r;
}
int net_room(int s) { return is_tcp(s) ? tcb[s]->tcap - tcb[s]->txn : 0; }

// PORT taken among KIND's sockets: by any of them (ALL, choosing one), or
// (binding) for TCP by a listener or a socket not a listener's
// connection and not in TIME_WAIT
static int port_used(int kind, int port, int any) {
    int s;
    struct tcb *c;
    s = 0;
    while (s < NSOCK) {
        if (s_kind[s] == kind && s_port[s] == port) {
            if (kind != K_TCP || any) return 1;
            c = tcb[s];
            if (!c->child && c->state != T_TIMEWAIT) return 1;
        }
        ++s;
    }
    return 0;
}
static int bind_locked(int s, int port) {
    int k;
    if (port && port_used(s_kind[s], port, 0)) return 0 - 1;
    // a datagram's port is looked for from a random place, so that nobody can
    // say which a question (DNS's) is asked from, and answer it first. (Every
    // caller has the kernel's lock, which rng_read takes again.)
    if (!port && s_kind[s] == K_UDP && rng_read((char *)&k, sizeof(int)) == sizeof(int)) s_next = EPHEM + (k & 16383);
    k = 0;
    while (!port && k < 16384) {
        if (!port_used(s_kind[s], s_next, 1)) port = s_next;
        s_next = s_next + 1;
        if (s_next > 65535) s_next = EPHEM;
        ++k;
    }
    s_port[s] = port;
    return port ? port : 0 - 1;
}
// socket S's port (UDP, TCP) or ident (ICMP): PORT, or one chosen (0),
// and IP the address it was bound to (0: any; libc's bind has checked it
// is this machine's or loopback), which getsockname says until it has a
// peer. The port, or -1 (taken)
int net_bind(int s, int port, int ip) {
    int r;
    if (s < 0 || s >= NSOCK || !s_kind[s] || port < 0 || port > 65535) return 0 - 1;
    // the ports below 1024 are root's (U3: EACCES); a ping's ident is no port
    if (port && port < 1024 && s_kind[s] != K_ICMP && !task_isroot(sched_current())) return 0 - 13;
    klock_take(net_lk);
    r = bind_locked(s, port);
    if (r >= 0) s_lip[s] = ip & ALL;
    net_unlock();
    return r;
}

// CONNECT: the SYN sent to IP:PORT, then NET_AGAIN while it is answered
// (sys.c asks again each ms); 0 connected; -1 no route or a connection
// reset, NET_REFUSED (a RST: nobody listens there), NET_TIMEDOUT
int net_connect(int s, int ip, int port) {
    struct tcb *c;
    int e;
    // UDP: a peer to send to and take from (ip 0: none again); bound if it was not
    if (s >= 0 && s < NSOCK && s_kind[s] == K_UDP) {
        ip = ip & ALL;
        if (ip && (port <= 0 || port > 65535)) return 0 - 1;
        klock_take(net_lk);
        if (ip && !s_port[s] && bind_locked(s, 0) < 0) { net_unlock(); return 0 - 1; }
        s_rip[s] = ip;
        s_rport[s] = ip ? port : 0;
        net_unlock();
        return 0;
    }
    if (!is_tcp(s)) return 0 - 1;
    klock_take(net_lk);
    c = tcb[s];
    if (c->state == T_CLOSED && c->tried) {
        e = c->err;
        c->err = 0;
        c->tried = 0;
        net_unlock();
        return e == E_REFUSED ? NET_REFUSED : e == E_TIMEDOUT ? NET_TIMEDOUT : e ? 0 - 1 : 0;
    }
    if (c->state == T_CLOSED) {
        ip = ip & ALL;
        if (!ip || port <= 0 || port > 65535 || (!s_port[s] && bind_locked(s, 0) < 0)) { net_unlock(); return 0 - 1; }
        c->rip = ip;
        c->rport = port;
        tcp_start(c);
        c->state = T_SYNSENT;
        c->tried = 1;
        c->rto = RTO0;
        c->rtob = RTO0;
        c->rtn = 0;
        c->backoff = 0;
        c->rtt0 = 0;
        c->tries = 0;
        if (tcp_syn(s) < 0) { c->state = T_CLOSED; c->tried = 0; net_unlock(); return 0 - 1; }
        tcp_arm(c);
        net_unlock();
        return NET_AGAIN;
    }
    e = c->state == T_SYNSENT ? NET_AGAIN : c->state == T_LISTEN ? 0 - 1 : 0;
    if (!e) c->tried = 0;
    net_unlock();
    return e;
}
// LISTEN: connections to its port taken, BACKLOG of them waiting at most
int net_listen(int s, int backlog) {
    struct tcb *c;
    if (!is_tcp(s)) return 0 - 1;
    klock_take(net_lk);
    c = tcb[s];
    if (c->state != T_CLOSED || (!s_port[s] && bind_locked(s, 0) < 0)) { net_unlock(); return 0 - 1; }
    c->state = T_LISTEN;
    c->backlog = backlog < 1 ? 1 : backlog > BACKLOG ? BACKLOG : backlog;
    net_unlock();
    return 0;
}
// ACCEPT: the oldest connection made to listener S, its slot (W, if not 0,
// = {ip, port} its peer); NET_AGAIN none yet
int net_accept(int s, int *w) {
    int k;
    if (!is_tcp(s)) return 0 - 1;
    klock_take(net_lk);
    if (tcb[s]->state != T_LISTEN) { net_unlock(); return 0 - 1; }
    if ((k = tcp_pending(s)) < 0) { net_unlock(); return NET_AGAIN; }
    tcb[k]->parent = 0 - 1;
    if (w) { w[0] = tcb[k]->rip; w[1] = tcb[k]->rport; }
    net_unlock();
    return k;
}
// connection S, which ACCEPT took from listener L and had no fd for (sys.c):
// back on L's queue, its place in it kept (its accno), for the next accept.
// Ended meanwhile (a RST, given up), or L no longer listening on its port:
// closed, as one never accepted is
void net_requeue(int l, int s) {
    struct tcb *c;
    if (!is_tcp(s)) return;
    klock_take(net_lk);
    c = tcb[s];
    if (c->parent < 0 && c->state >= T_EST && is_tcp(l) && tcb[l]->state == T_LISTEN && s_port[l] == s_port[s]) {
        c->parent = l;
        sched_netgen();               // its pollers look again: it is there to take
        net_unlock();
        return;
    }
    net_unlock();
    net_close(s);
}
// SHUTDOWN: no more to send -- the FIN, after what the ring holds
int net_shutdown(int s) {
    struct tcb *c;
    if (!is_tcp(s)) return 0 - 1;
    klock_take(net_lk);
    c = tcb[s];
    if (c->state != T_EST && c->state != T_CLOSEWAIT) { net_unlock(); return 0 - 1; }
    c->finq = 1;
    tcp_output(s, 0);
    net_unlock();
    return 0;
}
// write() on a connection: LEN bytes into the send ring, and sent. All of
// them once there is room for all (LEN past the ring: a ring's worth, once
// it is empty); NET_AGAIN until then (sys.c waits a ms at a time); -1 when
// the connection can send no more
int net_write(int s, char *buf, int len) {
    struct tcb *c;
    int n, at, n1, w[4];
    // a connected UDP socket: a datagram to its peer
    if (s >= 0 && s < NSOCK && s_kind[s] == K_UDP) {
        if (!s_rip[s]) return 0 - 1;
        w[0] = (int)buf; w[1] = len; w[2] = s_rip[s]; w[3] = s_rport[s];
        return net_sendto(s, w);
    }
    if (!is_tcp(s)) return 0 - 1;
    klock_take(net_lk);
    c = tcb[s];
    if ((c->state != T_EST && c->state != T_CLOSEWAIT) || c->finq) { net_unlock(); return 0 - 1; }
    if (len <= 0) { net_unlock(); return 0; }
    // no room: the ring grown, if the windows take half of it (the round
    // trip, not the ring, is what should hold the bytes back)
    while (c->tcap - c->txn < (len < c->tcap ? len : c->tcap)) {
        w[0] = c->swnd < c->cwnd ? c->swnd : c->cwnd;
        if (w[0] < c->tcap / 2 || !tcp_growtx(c)) { net_unlock(); return NET_AGAIN; }
    }
    n = c->tcap - c->txn;
    if (n > len) n = len;
    at = (c->txs + c->txn) % c->tcap;
    n1 = n;
    if (at + n1 > c->tcap) n1 = c->tcap - at;
    memcpy(c->tx + at, buf, n1);
    if (n > n1) memcpy(c->tx, buf + n1, n - n1);
    c->txn = c->txn + n;
    tcp_output(s, 0);
    net_unlock();
    return n;
}

// W = {buf, len, ip, port}: a UDP datagram, or an ICMP message (its checksum
// filled in here). The bytes sent, or -1
int net_sendto(int s, int *w) {
    int len, r, dst;
    char *u;
    if (s < 0 || s >= NSOCK || !s_kind[s] || s_kind[s] == K_TCP) return 0 - 1;
    len = w[1];
    dst = w[2] & ALL;
    if (!dst) return 0 - 1;
    if (s_kind[s] == 1 && !s_port[s] && net_bind(s, 0, 0) < 0) return 0 - 1;
    klock_take(net_lk);
    if (s_kind[s] == 1) {
        if (len < 0 || len > UDP_MAX) { net_unlock(); return 0 - 1; }
        u = txf + 34;
        p16(u, s_port[s]); p16(u + 2, w[3]); p16(u + 4, len + 8); p16(u + 6, 0);
        memcpy(u + 8, (char *)w[0], len);
        r = udp_sum(src_for(dst), dst, u, len + 8) ^ 65535;
        p16(u + 6, r ? r : 65535);
        r = ip_out(IP_UDP, dst, len + 8);
        if (r >= 0) r = len;
    } else {
        if (len < 8 || len > MTU - 20) { net_unlock(); return 0 - 1; }
        u = txf + 34;
        memcpy(u, (char *)w[0], len);
        p16(u + 2, 0);
        p16(u + 2, csum(u, len, 0) ^ 65535);
        r = ip_out(IP_ICMP, dst, len);
    }
    net_unlock();
    return r;
}
// W = {buf, len, ip, port, deadline}: the next datagram into buf, from ip
// and port (an ICMP reply's TTL), its bytes (its whole length, if buf was
// shorter); NET_AGAIN while there is none (sys.c then waits)
int net_recvfrom(int s, int *w) {
    int at, n;
    if (s < 0 || s >= NSOCK || !s_kind[s] || s_kind[s] == K_TCP) return 0 - 1;
    klock_take(net_lk);
    net_poll();
    if (s_head[s] == s_tail[s]) { net_unlock(); return NET_AGAIN; }
    at = s * SQ + s_tail[s] % SQ;
    n = s_qlen[at];
    memcpy((char *)w[0], s_q[s] + (s_tail[s] % SQ) * QD, n < w[1] ? n : w[1]);
    w[2] = s_qip[at];
    w[3] = s_qport[at];
    s_tail[s] = s_tail[s] + 1;
    net_unlock();
    return n;
}
// SOCKINFO: OP 0 its own {ip, port} into OUT -- the ip its datagrams go
// from once it has a peer, before that the one bind named (0: any; a
// listener's, as BSD's getsockname says it) --; 1 its peer's {ip, port}
// (-1: none); 2 its kind; 3 what a connect has come to, left for connect
// to take: 0 (connected, or none tried), NET_INPROGRESS, NET_REFUSED,
// NET_TIMEDOUT, NET_RESET (reset, no route). -1 not a socket
int net_sockinfo(int s, int op, int *out) {
    struct tcb *c;
    int rip, rport, r;
    if (s < 0 || s >= NSOCK || !s_kind[s]) return 0 - 1;
    klock_take(net_lk);
    c = s_kind[s] == K_TCP ? tcb[s] : 0;
    rip = 0;
    rport = 0;
    if (c && c->state != T_CLOSED && c->state != T_LISTEN) { rip = c->rip; rport = c->rport; }
    if (!c) { rip = s_rip[s]; rport = s_rport[s]; }
    r = 0;
    if (op == 0) { out[0] = rip ? src_for(rip) : s_lip[s]; out[1] = s_port[s]; }
    else if (op == 1) { if (rip) { out[0] = rip; out[1] = rport; } else r = 0 - 1; }
    else if (op == 2) r = s_kind[s];
    else if (op == 3) {
        if (c && c->state == T_SYNSENT) r = NET_INPROGRESS;
        else if (c && c->err) r = c->err == E_REFUSED ? NET_REFUSED : c->err == E_TIMEDOUT ? NET_TIMEDOUT : NET_RESET;
    } else r = 0 - 1;
    net_unlock();
    return r;
}

// read() on a connection: what the receive ring holds, LEN at most (0 at
// its end); the ring grown if a round trip filled half of it (tcp_rate);
// the window offered again once half the ring is free, or it has grown
static int tcp_read(int s, char *buf, int len) {
    struct tcb *c;
    int m, n1, grew;
    klock_take(net_lk);
    c = tcb[s];
    m = c->rxn;
    if (m > len) m = len;
    if (m > 0) {
        n1 = m;
        if (c->rxs + n1 > c->rcap) n1 = c->rcap - c->rxs;
        memcpy(buf, c->rx + c->rxs, n1);
        if (m > n1) memcpy(buf + n1, c->rx, m - n1);
        c->rxs = (c->rxs + m) % c->rcap;
        c->rxn = c->rxn - m;
        grew = 0;
        if (c->growr) { c->growr = 0; grew = tcp_growrx(c); }
        if (!c->finrcvd && c->state >= T_EST && c->state != T_TIMEWAIT &&
            (grew || (c->lastwnd < c->rcap / 2 && c->rcap - c->rxn >= c->rcap / 2)))
            tcp_ack(s);
    }
    net_unlock();
    return m;
}
// read() on a socket: a connection's bytes, or the next datagram's (the caller saw one waiting)
int net_read(int s, char *buf, int len) {
    int w[5], n;
    if (is_tcp(s)) return tcp_read(s, buf, len);
    w[0] = (int)buf; w[1] = len;
    n = net_recvfrom(s, w);
    if (n == NET_AGAIN) return 0;
    return n < len ? n : len;
}

// NETCTL: OP 0 the counts into A (B words: up -- 2 a card with no link --, MAC 0-5, ip, mask, rx, rx
// bytes, tx, tx bytes, dropped, loopback, bad, no port, echoes answered,
// sockets open, TCP segments sent, TCP timeouts, RSTs sent, gateway, DNS,
// MTU; then, asked for 26, TCP segments sent again before a timeout (fast
// retransmit, the holes of a recovery) and segments held out of order); 1 the
// address A, mask of B bits; 2 the address of the machine named at A (the
// switch knows them), 0 none; 3 the sockets into A (B words at most), 8
// words each -- kind, TCP state, local port, peer's address and port,
// bytes (datagrams) waiting in, bytes waiting to go, the kernel's
// (closed, finishing) -- and how many; 4 the same, 9 words each, the
// 9th the address the socket was bound to (0 any: netstat shows ssh -R's
// 127.0.0.1, S6); 5 the gateway A and the DNS server B, 0 none
static char rname[40];
// /proc/net/dev (vfs.c), Linux's form: two header lines, then lo and,
// with a card, net0: receive bytes, packets, errs, drop, fifo, frame,
// compressed, multicast; transmit bytes, packets, errs, drop, fifo, colls,
// carrier, compressed. The length; P has room for NET_DEV_MAX.
static int net_udec(char *p, int v, int width) {
    char d[24];
    unsigned int u;
    int n, i;
    u = v & ALL;
    n = 0;
    d[n++] = '0' + u % 10; u = u / 10;
    while (u) { d[n++] = '0' + u % 10; u = u / 10; }
    i = 0;
    while (i + n < width) { p[i] = ' '; ++i; }
    while (n) { --n; p[i++] = d[n]; }
    return i;
}
static int net_dev_line(char *p, char *name, int *c) {
    int n, k, len;
    len = 0;
    while (name[len]) ++len;
    n = 0;
    while (n + len < 6) { p[n] = ' '; ++n; }
    while (*name) { p[n++] = *name; ++name; }
    p[n++] = ':';
    k = 0;
    while (k < 16) { p[n++] = ' '; n = n + net_udec(p + n, c[k], k == 0 || k == 8 ? 8 : 7); ++k; }
    p[n++] = 10;
    return n;
}
int net_dev_text(char *p) {
    int n, c[16], k;
    char *h;
    h = "Inter-|   Receive                                                |  Transmit\n"
        " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
    n = 0;
    while (h[n]) { p[n] = h[n]; ++n; }
    k = 0;
    while (k < 16) { c[k] = 0; ++k; }
    c[1] = n_lo; c[9] = n_lo;
    n = n + net_dev_line(p + n, "lo", c);
    if (net_up) {
        c[0] = n_rxb; c[1] = n_rx; c[2] = n_bad; c[3] = n_drop;
        c[8] = n_txb; c[9] = n_tx;
        n = n + net_dev_line(p + n, "net0", c);
    }
    p[n] = 0;
    return n;
}

int net_ctl(int op, int a, int b) {
    int *o, v[26], k, n, w;
    char *s;
    struct tcb *c;
    if (op == 3 || op == 4) {
        o = (int *)a;
        w = op == 3 ? 8 : 9;
        n = 0;
        k = 0;
        klock_take(net_lk);
        while (k < NSOCK && (n + 1) * w <= b) {
            if (s_kind[k]) {
                o[0] = s_kind[k]; o[2] = s_port[k];
                if (s_kind[k] == K_TCP) {
                    c = tcb[k];
                    o[1] = c->state; o[3] = c->rip; o[4] = c->rport; o[5] = c->rxn; o[6] = c->txn; o[7] = c->orphan;
                } else { o[1] = 0; o[3] = 0; o[4] = 0; o[5] = s_head[k] - s_tail[k]; o[6] = 0; o[7] = 0; }
                if (w == 9) o[8] = s_lip[k] & ALL;
                o = o + w;
                ++n;
            }
            ++k;
        }
        net_unlock();
        return n;
    }
    if (op == 0) {
        o = (int *)a;
        v[0] = net_up ? (net_link ? 1 : 2) : 0;   // 2: a card, no link
        k = 0;
        while (k < 6) { v[1 + k] = mac[k] & 255; ++k; }
        v[7] = my_ip; v[8] = my_mask; v[9] = n_rx; v[10] = n_rxb; v[11] = n_tx; v[12] = n_txb;
        n = 0; k = 0;
        while (k < NSOCK) { n = n + s_drop[k]; ++k; }
        v[13] = n_drop + n; v[14] = n_lo; v[15] = n_bad; v[16] = n_noport;
        n = 0; k = 0;
        while (k < NSOCK) { if (s_kind[k]) ++n; ++k; }
        v[17] = n;
        v[18] = n_tseg; v[19] = n_trex; v[20] = n_trst;
        v[21] = my_gw; v[22] = my_dns; v[23] = my_mtu; v[24] = n_tfrx; v[25] = n_tooo;
        k = 0;
        while (k < b && k < 26) { o[k] = v[k]; ++k; }
        return k;
    }
    if (op == 1) {
        if (b < 8 || b > 30) return 0 - 1;
        klock_take(net_lk);
        my_ip = a & ALL;
        my_mask = (ALL << (32 - b)) & ALL;
        k = 0;
        while (k < NARP) { arp_ok[k] = 0; arp_plen[k] = 0; arp_ip[k] = 0; ++k; }
        net_unlock();
        return 0;
    }
    if (op == 5) {
        // the gateway A and DNS server B (ifconfig gw, dns; root's, sys.c
        // sys_refused); 4 until the sockets' nine words took that number
        // (S6), and it was never reached
        klock_take(net_lk);
        my_gw = a & ALL;
        my_dns = b & ALL;
        net_unlock();
        return 0;
    }
    if (op == 2) {
        if (!net_up) return 0;
        s = (char *)a;
        k = 0;
        while (k < 39 && s[k]) { rname[k] = s[k]; ++k; }
        rname[k] = 0;
        klock_take(net_lk);
        *(int *)NET_ADDR = (int)rname;
        *(int *)NET_CMD = NCMD_RESOLVE;
        n = *(int *)NET_CMD;
        net_unlock();
        return n == 0 - 1 ? 0 : n & ALL;
    }
    return 0 - 1;
}
