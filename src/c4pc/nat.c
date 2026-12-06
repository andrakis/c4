/* nat.c -- the router between the hypervisor's switch (net.c) and the
 * PC's own network (docs/c4pc-network.md, N4): the machines' way out, as
 * a home router or QEMU's slirp is, under every machine.
 *
 * Inside, it is a port on the switch: 10.4.0.254, MAC 52:54:00:c4:00:fe,
 * the machines' gateway and their DNS server. It answers ARP for that
 * address and pings to it; a datagram to its MAC for anywhere off
 * 10.4.0.0/24 goes out with its source the PC's own address and a port
 * of the router's (NAT: TCP, UDP, ICMP echo); DNS to 10.4.0.254:53 goes on
 * to the DNS server the PC's network named. What comes back for a port
 * the router gave out goes to the machine it belongs to.
 *
 * Outside, it is one machine with the card's MAC (pc/e1000.c), so a
 * hypervisor's NAT, a bridged adapter and QEMU's -nic user all take it
 * as they would any PC: its address, mask, gateway, DNS server and MTU
 * from DHCP (dhcp.c's lease, or given: --nic-ip), ARP for the next hop,
 * pings to it answered. Its outside is a station of the LAN beside the
 * bridged machines (net.c): its frames go out through the switch's LAN.
 *
 * Left out: fragments (dropped, counted: nothing inside sends one, and
 * the clamp keeps TCP's segments under the outside MTU), IP options, ICMP
 * errors from outside (not translated back to the machine: dropped),
 * IPv6. A SYN's MSS is cut to the outside MTU - 40, both ways.
 *
 * Portable C: the card is two hooks (router_start's OUT, and frames given
 * to router_outside), the switch net_from_router (net.c), the clock what
 * router_tick says. All of it under one lock: the machines' frames come
 * on their own processors (net.c's sw_send), the card's and the timers on
 * CPU 0's (pc.c). The lock is taken before the switch's, never after.
 */
#include "c4pc.h"
#include "clib.h"

enum { FMAX = 1536, NFLOW = 1024, NFWD = 32, NARP = 8, PLO = 40000, PHI = 60000 };
enum { P_TCP = 6, P_UDP = 17, P_ICMP = 1 };
#define RIP 0x0a0400feu                  /* 10.4.0.254 */
#define INNET 0x0a040000u                /* 10.4.0.0/24 */

const u8 router_mac[6] = { 0x52, 0x54, 0x00, 0xc4, 0x00, 0xfe };
int router_on;
void (*router_log)(const char *s);

static volatile int rt_lk;
static void rt_lock(void) { while (__atomic_exchange_n(&rt_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void rt_unlock(void) { __atomic_store_n(&rt_lk, 0, __ATOMIC_RELEASE); }

static void (*card_out)(const u8 *f, u32 len);
static u8 mac[6];                        /* the card's */
static u32 oip, omask, ogw, odns, omtu = 1500;
static i64 now;

/* ---- bytes ---- */
static u32 g16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 g32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void p16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void p32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u32 sum(const u8 *p, u32 n, u32 s) {
  for (u32 k = 0; k + 1 < n; k += 2) s += g16(p + k);
  if (n & 1) s += (u32)p[n - 1] << 8;
  return s;
}
static u32 fold(u32 s) { while (s >> 16) s = (s & 0xffff) + (s >> 16); return s; }
/* the checksum at C, a 16-bit word of what it covers changed from OLD to NEW (RFC 1624) */
static void adj(u8 *c, u32 old, u32 nw) {
  u32 s = (~g16(c) & 0xffff) + (~old & 0xffff) + (nw & 0xffff);
  p16(c, ~fold(s) & 0xffff);
}
static void adj32(u8 *c, u32 old, u32 nw) { adj(c, old >> 16, nw >> 16); adj(c, old & 0xffff, nw & 0xffff); }

/* ---- counts ---- */
static unsigned long long n_out, n_in, d_lease, d_frag, d_ttl, d_noflow, d_proto, d_arp, d_icmperr, n_evict;

/* ---- the outside's ARP: the next hop's MAC, one frame held while it is asked ---- */
static struct { u32 ip; int known; u8 mac[6]; i64 asked; u8 held[FMAX]; u32 hlen; } arp[NARP];
static int arp_next;

static void arp_send(int op, u32 tip, const u8 *tmac) {
  u8 f[60];
  memset(f, 0, sizeof f);
  if (op == 1) memset(f, 0xff, 6); else memcpy(f, tmac, 6);
  memcpy(f + 6, mac, 6);
  p16(f + 12, 0x0806);
  p16(f + 14, 1); p16(f + 16, 0x0800); f[18] = 6; f[19] = 4; p16(f + 20, (u32)op);
  memcpy(f + 22, mac, 6); p32(f + 28, oip);
  if (op == 2) memcpy(f + 32, tmac, 6);
  p32(f + 38, tip);
  card_out(f, sizeof f);
}
/* frame F (its Ethernet header to be filled in) to IP: now, or held while ARP asks */
static void out_to(u32 ip, u8 *f, u32 len) {
  u32 hop = ((ip ^ oip) & omask) ? ogw : ip;
  if (!hop) { d_noflow++; return; }
  memcpy(f + 6, mac, 6);
  p16(f + 12, 0x0800);
  for (int k = 0; k < NARP; k++)
    if (arp[k].ip == hop) {
      if (arp[k].known) { memcpy(f, arp[k].mac, 6); n_out++; card_out(f, len); return; }
      memcpy(arp[k].held, f, len); arp[k].hlen = len;               /* the newest waits */
      d_arp++;
      if (now - arp[k].asked >= 1000) { arp[k].asked = now; arp_send(1, hop, 0); }
      return;
    }
  int k = arp_next; arp_next = (arp_next + 1) % NARP;
  arp[k].ip = hop; arp[k].known = 0; arp[k].asked = now;
  memcpy(arp[k].held, f, len); arp[k].hlen = len;
  arp_send(1, hop, 0);
}
static void arp_learn(u32 ip, const u8 *m) {
  for (int k = 0; k < NARP; k++)
    if (arp[k].ip == ip) {
      memcpy(arp[k].mac, m, 6); arp[k].known = 1;
      if (arp[k].hlen) { u32 n = arp[k].hlen; arp[k].hlen = 0; memcpy(arp[k].held, m, 6); n_out++; card_out(arp[k].held, n); }
      return;
    }
}

/* ---- the switch's side ---- */
/* machine 10.4.0.N's MAC (net.c's: 52:54:00:c4:ID>>8:ID, ID = N - 1) */
static void inmac(u32 ip, u8 *m) {
  u32 id = (ip & 255) - 1;
  m[0] = 0x52; m[1] = 0x54; m[2] = 0x00; m[3] = 0xc4; m[4] = (u8)(id >> 8); m[5] = (u8)id;
}
static void to_inside(u8 *f, u32 len) {
  inmac(g32(f + 30), f);
  memcpy(f + 6, router_mac, 6);
  p16(f + 12, 0x0800);
  n_in++;
  net_from_router(f, len);
}

/* ---- NAT ---- */
struct flow {
  u8 used, proto, fwd, st;               /* st (TCP): 0 a SYN, 1 answered, 2 a FIN seen, 3 a RST */
  u16 in_port, out_port, rem_port;
  u32 in_ip, rem_ip, in_rem_ip;          /* in_rem_ip: the peer as the machine sees it (10.4.0.254 for DNS) */
  i64 last;
};
static struct flow fl[NFLOW];
static int nflows;
static u32 busy[3][(PHI - PLO + 31) / 32];   /* the ports given out: TCP, UDP, ICMP ids */
static u32 pnext[3];
static struct { u8 used, proto; u16 oport, port; u32 ip; } fw[NFWD];

static int pidx(int proto) { return proto == P_TCP ? 0 : proto == P_UDP ? 1 : 2; }
static void port_free(struct flow *e) {
  if (e->fwd || e->out_port < PLO || e->out_port >= PHI) return;
  u32 k = e->out_port - PLO;
  busy[pidx(e->proto)][k >> 5] &= ~(1u << (k & 31));
}
static int port_new(int proto) {
  int p = pidx(proto);
  for (u32 n = 0; n < PHI - PLO; n++) {
    u32 k = (pnext[p] + n) % (PHI - PLO);
    if (!(busy[p][k >> 5] & (1u << (k & 31)))) {
      busy[p][k >> 5] |= 1u << (k & 31);
      pnext[p] = (k + 1) % (PHI - PLO);
      return (int)(PLO + k);
    }
  }
  return -1;
}
static void flow_drop(struct flow *e) { port_free(e); e->used = 0; nflows--; }
static struct flow *flow_new(void) {
  struct flow *old = 0;
  for (int k = 0; k < NFLOW; k++) {
    if (!fl[k].used) { memset(&fl[k], 0, sizeof fl[k]); fl[k].used = 1; nflows++; return &fl[k]; }
    if (!old || fl[k].last < old->last) old = &fl[k];
  }
  n_evict++;
  flow_drop(old);
  memset(old, 0, sizeof *old); old->used = 1; nflows++;
  return old;
}
static i64 flow_life(const struct flow *e) {
  if (e->proto == P_UDP) return 60000;
  if (e->proto == P_ICMP) return 30000;
  return e->st == 1 ? 7200000 : e->st == 2 ? 120000 : e->st == 3 ? 10000 : 75000;
}
static void tcp_note(struct flow *e, u32 flags, int inbound) {
  if (flags & 4) e->st = 3;
  else if (flags & 1) { if (e->st < 2) e->st = 2; }
  else if (inbound && e->st == 0) e->st = 1;
}

/* a SYN's MSS option (TCP header at T) cut to the outside MTU - 40 */
static void mss_clamp(u8 *t, u32 tlen) {
  u32 hl = (u32)(t[12] >> 4) * 4, lim = omtu - 40;
  if (!(t[13] & 2) || hl < 20 || hl > tlen) return;
  for (u32 k = 20; k + 1 < hl; ) {
    u32 kind = t[k];
    if (kind == 0) break;
    if (kind == 1) { k++; continue; }
    u32 n = t[k + 1];
    if (n < 2 || k + n > hl) break;
    if (kind == 2 && n == 4) {
      u32 m = g16(t + k + 2);
      if (m > lim) { adj(t + 16, m, lim); p16(t + k + 2, lim); }
      return;
    }
    k += n;
  }
}

/* where the L4 header's port (or ICMP id) and checksum are; 0 none */
static int l4(u8 *ip, u32 len, u8 **t, u32 *tl, int *proto) {
  *proto = ip[9];
  *t = ip + 20; *tl = g16(ip + 2) - 20;
  if (g16(ip + 2) > len || g16(ip + 2) < 20) return 0;
  if (*proto == P_TCP) return *tl >= 20;
  if (*proto == P_UDP) return *tl >= 8;
  if (*proto == P_ICMP) return *tl >= 8;
  return 0;
}

/* a datagram from machine to anywhere off the switch: out, as ours */
static void nat_out(u8 *f, u32 len) {
  u8 *ip = f + 14, *t; u32 tl; int proto;
  if (!oip) { d_lease++; return; }
  if (!l4(ip, len - 14, &t, &tl, &proto)) { d_proto++; return; }
  u32 src = g32(ip + 12), dst = g32(ip + 16), rem = dst;
  u32 sp, dp;
  if (proto == P_ICMP) {
    if (t[0] != 8) { d_proto++; return; }                            /* echo requests only */
    sp = g16(t + 4); dp = 0;
  } else { sp = g16(t); dp = g16(t + 2); }
  if (dst == RIP) {                                                    /* DNS, to the PC's network's server */
    if (proto != P_UDP || dp != 53 || !odns) { d_proto++; return; }
    rem = odns;
  }
  struct flow *e = 0;
  for (int k = 0; k < NFLOW && !e; k++) {
    struct flow *c = &fl[k];
    if (c->used && c->proto == proto && c->in_ip == src && c->in_port == sp && c->rem_ip == rem && c->rem_port == dp && c->in_rem_ip == dst) e = c;
  }
  if (!e) {
    if (proto == P_TCP && (t[13] & 0x16) != 2) { d_noflow++; return; }   /* only a SYN begins one */
    int op = port_new(proto);
    if (op < 0) { d_noflow++; return; }
    e = flow_new();
    e->proto = (u8)proto; e->in_ip = src; e->in_port = (u16)sp; e->rem_ip = rem; e->rem_port = (u16)dp;
    e->in_rem_ip = dst; e->out_port = (u16)op;
  }
  e->last = now;
  if (proto == P_TCP) tcp_note(e, t[13], 0);
  /* the rewrite: the source ours, the port the flow's; the TTL one less */
  u8 *ck = proto == P_TCP ? t + 16 : proto == P_UDP ? t + 6 : t + 2;
  int udp0 = proto == P_UDP && !g16(ck);
  u32 w8 = g16(ip + 8);
  ip[8]--;
  adj(ip + 10, w8, g16(ip + 8));
  adj32(ip + 10, src, oip); p32(ip + 12, oip);
  if (rem != dst) { adj32(ip + 10, dst, rem); p32(ip + 16, rem); }
  if (proto == P_ICMP) { adj(ck, sp, e->out_port); p16(t + 4, e->out_port); }
  else {
    if (!udp0) {
      adj32(ck, src, oip);
      if (rem != dst) adj32(ck, dst, rem);
      adj(ck, sp, e->out_port);
      if (proto == P_UDP && !g16(ck)) p16(ck, 0xffff);
    }
    p16(t, e->out_port);
    if (proto == P_TCP) mss_clamp(t, tl);
  }
  out_to(rem, f, len);
}

/* a datagram from outside to our address: a flow's, a forward's, or none */
static void nat_in(u8 *f, u32 len) {
  u8 *ip = f + 14, *t; u32 tl; int proto;
  if (!l4(ip, len - 14, &t, &tl, &proto)) { d_proto++; return; }
  u32 src = g32(ip + 12), dp, sp;
  if (proto == P_ICMP) {
    if (t[0] != 0) { if (t[0] == 3 || t[0] == 11) d_icmperr++; else d_proto++; return; }
    dp = g16(t + 4); sp = 0;
  } else { sp = g16(t); dp = g16(t + 2); }
  struct flow *e = 0;
  for (int k = 0; k < NFLOW && !e; k++) {
    struct flow *c = &fl[k];
    if (c->used && c->proto == proto && c->out_port == dp && c->rem_ip == src && c->rem_port == sp) e = c;
  }
  if (!e && proto != P_ICMP)
    for (int k = 0; k < NFWD && !e; k++)
      if (fw[k].used && fw[k].proto == proto && fw[k].oport == dp) {
        if (proto == P_TCP && (t[13] & 0x16) != 2) break;
        e = flow_new();
        e->proto = (u8)proto; e->fwd = 1; e->in_ip = fw[k].ip; e->in_port = fw[k].port;
        e->rem_ip = src; e->rem_port = (u16)sp; e->in_rem_ip = src; e->out_port = (u16)dp;
      }
  if (!e) { d_noflow++; return; }
  e->last = now;
  if (proto == P_TCP) tcp_note(e, t[13], 1);
  if (ip[8] <= 1) { d_ttl++; return; }
  u8 *ck = proto == P_TCP ? t + 16 : proto == P_UDP ? t + 6 : t + 2;
  int udp0 = proto == P_UDP && !g16(ck);
  u32 dst = g32(ip + 16), w8 = g16(ip + 8);
  ip[8]--;
  adj(ip + 10, w8, g16(ip + 8));
  adj32(ip + 10, dst, e->in_ip); p32(ip + 16, e->in_ip);
  if (e->in_rem_ip != src) { adj32(ip + 10, src, e->in_rem_ip); p32(ip + 12, e->in_rem_ip); }
  if (proto == P_ICMP) { adj(ck, dp, e->in_port); p16(t + 4, e->in_port); }
  else {
    if (!udp0) {
      adj32(ck, dst, e->in_ip);
      if (e->in_rem_ip != src) adj32(ck, src, e->in_rem_ip);
      adj(ck, dp, e->in_port);
      if (proto == P_UDP && !g16(ck)) p16(ck, 0xffff);
    }
    p16(t + 2, e->in_port);
    if (proto == P_TCP) mss_clamp(t, tl);
  }
  to_inside(f, len);
}

/* an echo request at IP (an IPv4 datagram in F, LEN bytes) answered back out of its way in */
static void echo_reply(u8 *f, u32 len, int inside) {
  u8 *ip = f + 14, *t; u32 tl; int proto;
  if (!l4(ip, len - 14, &t, &tl, &proto) || proto != P_ICMP || t[0] != 8) { d_proto++; return; }
  u32 a = g32(ip + 12), b = g32(ip + 16);
  p32(ip + 12, b); p32(ip + 16, a);
  adj(t + 2, 0x0800, 0x0000); t[0] = 0;
  u8 m[6]; memcpy(m, f + 6, 6);
  memcpy(f, m, 6);
  memcpy(f + 6, inside ? router_mac : mac, 6);
  if (inside) net_from_router(f, len);
  else card_out(f, len);
}

/* ---- the outside's lease (dhcp.c's), and INFO's words ---- */
static u32 lease_s;                      /* its seconds; 0 given (--nic-ip) */

static void put_ipstr(char *b, int *n, u32 a) {
  for (int k = 3; k >= 0; k--) {
    u32 v = (a >> (8 * k)) & 255; char d[4]; int m = 0;
    do { d[m++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (m) b[(*n)++] = d[--m];
    if (k) b[(*n)++] = '.';
  }
}
static void put_str(char *b, int *n, const char *s) { while (*s) b[(*n)++] = *s++; }
/* 32 bits: the 32-bit c4pc.elf has no 64-bit division (counts wrap at 4 billion) */
static void put_dec(char *b, int *n, u32 v) {
  char d[12]; int m = 0;
  do { d[m++] = (char)('0' + v % 10); v /= 10; } while (v);
  while (m) b[(*n)++] = d[--m];
}
static int bits(u32 m) { int n = 0; while (m & 0x80000000u) { n++; m <<= 1; } return n; }

/* the outside's lease changed (dhcp.c, out of its lock): its address,
 * mask, gateway, DNS server and MTU taken -- or lost, none until the next */
void router_lease(void) {
  u32 ip = 0, mask = 0, gw = 0, dns = 0, mtu = 0, secs = 0;
  int have = dhcp_get(-1, &ip, &mask, &gw, &dns, &mtu, &secs);
  rt_lock();
  if (have) { oip = ip; omask = mask; ogw = gw; odns = dns; omtu = mtu; lease_s = secs; }
  else { oip = 0; lease_s = 0; }
  rt_unlock();
}

/* ---- the hooks ---- */

/* the card, MAC M, frames out through OUT; IP/BITS, GW, DNS given (--nic-ip), or IP 0: DHCP */
void router_start(const u8 *m, void (*out)(const u8 *f, u32 len), u32 ip, int nbits, u32 gw, u32 dns) {
  rt_lock();
  memcpy(mac, m, 6);
  card_out = out;
  router_on = 1;
  if (ip) {
    oip = ip; omask = nbits > 0 && nbits < 32 ? 0xffffffffu << (32 - nbits) : 0xffffff00u; ogw = gw; odns = dns; lease_s = 0;
    arp_send(1, oip, 0);                                             /* gratuitous: ours now */
  }
  rt_unlock();
  if (!ip) dhcp_start(-1, m, "c4pc");                                /* (its lock before ours, never after) */
}

void router_outside(const u8 *f, u32 len) {
  u8 b[FMAX];
  if (!router_on || len < 14 || len > FMAX) return;
  if (memcmp(f, mac, 6) && !(f[0] & 1)) return;
  rt_lock();
  memcpy(b, f, len);
  u32 type = g16(b + 12);
  if (type == 0x0806 && len >= 42 && g16(b + 14) == 1 && g16(b + 16) == 0x0800) {
    u32 op = g16(b + 20), sip = g32(b + 28), tip = g32(b + 38);
    if (sip) arp_learn(sip, b + 22);
    if (op == 1 && oip && tip == oip) arp_send(2, sip, b + 22);
  } else if (type == 0x0800 && len >= 34 && (b[14] >> 4) == 4) {
    u8 *ip = b + 14;
    u32 hl = (u32)(ip[0] & 15) * 4, tot = g16(ip + 2), dst = g32(ip + 16);
    if (hl != 20 || tot > len - 14) d_proto++;
    else if (g16(ip + 6) & 0x3fff) d_frag++;
    else if (!oip || dst != oip) ;
    else if (ip[9] == P_ICMP && tot >= 28 && ip[20] == 8) echo_reply(b, 14 + tot, 0);
    else nat_in(b, 14 + tot);
  }
  rt_unlock();
}

void router_inside(const u8 *f, u32 len) {
  u8 b[FMAX];
  if (!router_on || len < 14 || len > FMAX) return;
  rt_lock();
  memcpy(b, f, len);
  u32 type = g16(b + 12);
  if (type == 0x0806 && len >= 42 && g16(b + 14) == 1 && g16(b + 16) == 0x0800) {
    /* ARP: who has 10.4.0.254 */
    if (g16(b + 20) == 1 && g32(b + 38) == RIP) {
      u8 r[60];
      memset(r, 0, sizeof r);
      memcpy(r, b + 22, 6); memcpy(r + 6, router_mac, 6); p16(r + 12, 0x0806);
      p16(r + 14, 1); p16(r + 16, 0x0800); r[18] = 6; r[19] = 4; p16(r + 20, 2);
      memcpy(r + 22, router_mac, 6); p32(r + 28, RIP);
      memcpy(r + 32, b + 22, 6); memcpy(r + 38, b + 28, 4);
      net_from_router(r, sizeof r);
    }
  } else if (type == 0x0800 && len >= 34 && !memcmp(b, router_mac, 6)) {
    u8 *ip = b + 14;
    u32 hl = (u32)(ip[0] & 15) * 4, tot = g16(ip + 2), dst = g32(ip + 16);
    if ((ip[0] >> 4) != 4 || hl != 20 || tot > len - 14 || tot < 28) d_proto++;
    else if (g16(ip + 6) & 0x3fff) d_frag++;
    else if (dst == RIP && ip[9] == P_ICMP && ip[20] == 8) echo_reply(b, 14 + tot, 1);
    else if ((dst & 0xffffff00u) == INNET && dst != RIP) d_proto++;
    else if (ip[8] <= 1) d_ttl++;
    else nat_out(b, 14 + tot);
  }
  rt_unlock();
}

void router_tick(i64 ms) {
  static i64 swept;
  if (!router_on) return;
  rt_lock();
  now = ms;
  for (int k = 0; k < NARP; k++)
    if (arp[k].ip && !arp[k].known && arp[k].hlen && now - arp[k].asked >= 1000) {
      if (now - arp[k].asked > 5000) arp[k].hlen = 0;                /* given up: the frame dropped */
      else { arp[k].asked = now; arp_send(1, arp[k].ip, 0); }
    }
  if (now - swept >= 1000) {
    swept = now;
    for (int k = 0; k < NFLOW; k++) if (fl[k].used && now - fl[k].last > flow_life(&fl[k])) flow_drop(&fl[k]);
  }
  rt_unlock();
}

/* C_ROUTE (net.c): gateway, DNS, prefix bits, MTU into W; 4, or 0 no router */
int router_route(u32 *w) {
  if (!router_on) return 0;
  w[0] = RIP; w[1] = RIP; w[2] = 24; w[3] = 1500;
  return 4;
}

/* vm forward (hv.c): PROTO (6, 17) port OPORT on the PC's address to IP:PORT; DEL takes it away. 0, or -1 */
int router_forward(int proto, int oport, u32 ip, int port, int del) {
  int r = -1;
  /* not a port the router gives its flows (40000-59999) */
  if (!router_on || (proto != P_TCP && proto != P_UDP) || oport <= 0 || oport > 65535 || (oport >= PLO && oport < PHI)) return -1;
  rt_lock();
  for (int k = 0; k < NFWD; k++)
    if (fw[k].used && fw[k].proto == proto && fw[k].oport == oport) {
      if (del) {
        fw[k].used = 0;
        for (int j = 0; j < NFLOW; j++) if (fl[j].used && fl[j].fwd && fl[j].proto == proto && fl[j].out_port == oport) flow_drop(&fl[j]);
        r = 0;
      }
      rt_unlock();
      return r;
    }
  if (!del && port > 0 && port <= 65535 && (ip & 0xffffff00u) == INNET)
    for (int k = 0; k < NFWD; k++)
      if (!fw[k].used) { fw[k].used = 1; fw[k].proto = (u8)proto; fw[k].oport = (u16)oport; fw[k].ip = ip; fw[k].port = (u16)port; r = 0; break; }
  rt_unlock();
  return r;
}

/* INFO's lines: "nic ADDR/BITS gw G dns D mtu M" (or "nic waiting for DHCP"),
 * "nat flows N out O in I drops ...", and a "forward" line each */
int router_info(char *s, int max) {
  int k = 0;
  if (!router_on || max < 400) return 0;
  rt_lock();
  if (oip) {
    put_str(s, &k, "nic "); put_ipstr(s, &k, oip); s[k++] = '/'; put_dec(s, &k, (unsigned)bits(omask));
    put_str(s, &k, " gw "); put_ipstr(s, &k, ogw); put_str(s, &k, " dns "); put_ipstr(s, &k, odns);
    put_str(s, &k, " mtu "); put_dec(s, &k, omtu);
    if (lease_s) { put_str(s, &k, " lease "); put_dec(s, &k, lease_s); }
    s[k++] = '\n';
  } else put_str(s, &k, "nic waiting for DHCP\n");
  put_str(s, &k, "nat flows "); put_dec(s, &k, (unsigned)nflows);
  put_str(s, &k, " out "); put_dec(s, &k, n_out); put_str(s, &k, " in "); put_dec(s, &k, n_in);
  put_str(s, &k, " drops lease "); put_dec(s, &k, d_lease); put_str(s, &k, " frag "); put_dec(s, &k, d_frag);
  put_str(s, &k, " ttl "); put_dec(s, &k, d_ttl); put_str(s, &k, " noflow "); put_dec(s, &k, d_noflow);
  put_str(s, &k, " proto "); put_dec(s, &k, d_proto); put_str(s, &k, " arp "); put_dec(s, &k, d_arp);
  put_str(s, &k, " icmperr "); put_dec(s, &k, d_icmperr); put_str(s, &k, " evicted "); put_dec(s, &k, n_evict);
  s[k++] = '\n';
  for (int j = 0; j < NFWD && k < max - 60; j++)
    if (fw[j].used) {
      put_str(s, &k, "forward "); put_str(s, &k, fw[j].proto == P_TCP ? "tcp " : "udp ");
      put_dec(s, &k, fw[j].oport); s[k++] = ' '; put_ipstr(s, &k, fw[j].ip); s[k++] = ':'; put_dec(s, &k, fw[j].port);
      s[k++] = '\n';
    }
  s[k] = 0;
  rt_unlock();
  return k;
}
