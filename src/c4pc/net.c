/* net.c -- c4net (docs/c4pc-network.md): a network card for a c4
 * machine, and the switch the hypervisor's machines are plugged into.
 *
 * The card is a window of registers in the machine's page 0 (NET_BASE),
 * the kernel's alone (the MMU's IOPM gives user mode none of it, as the
 * disks' BLK window): Ethernet frames, copied a command at a time between
 * the machine's memory (physical) and the card, as a disk's sectors are.
 *
 *   0x580 STATUS  r: 1 a port (the link), 2 frames waiting, 4 the MAC,
 *                    address or route changed since C_ACK (vm net)
 *   0x584 MAC0    r: the MAC's bytes 0-3, the first in the low byte
 *   0x588 MAC1    r: its bytes 4-5
 *   0x58c IP      r: the port's address, 0 none (yet)
 *   0x590 ADDR    w: where in memory (physical) the next command reads or writes
 *   0x594 LEN     w: how many bytes
 *   0x598 CMD     w: 1 send the frame at ADDR, LEN bytes; 2 the next
 *                    frame received into ADDR, LEN bytes at most; 3 the
 *                    address of the machine named at ADDR (a C string:
 *                    its name, vmN or control); r: the result -- bytes
 *                    sent or received (0: none waiting), the address (0:
 *                    no such machine), or -1; 4 the route (N4): word LEN
 *                    of {gateway, DNS server, prefix bits, MTU}, 0 when
 *                    there is none; 5 the change seen: STATUS's 4 cleared
 *   0x59c RXQ     r: frames waiting
 *
 * The switch: a port a machine, by its hypervisor id (VM 0 the control,
 * pc/hv.c). Each port is on a segment:
 *
 *   0 inside (NAT, the default): MAC 52:54:00:c4:00:ID, address
 *     10.4.0.ID+1/24, behind the router (nat.c) at 10.4.0.254 -- and the
 *     N2 uplink (c4pc-host --net udp:...);
 *   1 the LAN (bridged: vm net NAME bridge): MAC 06 and the PC's card's
 *     bytes 2-5 and ID, the address the LAN's (given, or leased), the
 *     PC's card (net_card_fn) its way out. The router's outside -- the
 *     card's own MAC, the PC's address -- is a station of it too, so a
 *     bridged machine and the router reach each other here, not through
 *     the wire.
 *
 * A frame stays on its segment: it goes to the port whose MAC it names,
 * or to every other port of the segment when it is a broadcast or
 * multicast; each port keeps 64 frames for its machine, and drops
 * (counted) when they are not taken. On the LAN, a frame no port is named
 * by goes out of the card (or to the router, for the card's own MAC), and
 * one from the card that names no port of it is dropped. Segments are
 * numbers so that VLANs can be more of them later (docs/c4pc-network.md).
 * Delivery wakes the machine if it naps (net_kick_fn: hv.c ends a guest's
 * nap; pc.c's nap loop for VM 0 looks at net_waiting). The machines run on
 * processors of their own: the switch has its own lock, taken after the
 * router's (nat.c) when both are, and nothing taken while it is held.
 */
#include "c4pc.h"
#include "clib.h"

enum { NQ = 64, FMAX = 1536, NPORT = 16 };
enum { R_STATUS = 0x580, R_MAC0 = 0x584, R_MAC1 = 0x588, R_IP = 0x58c, R_ADDR = 0x590, R_LEN = 0x594, R_CMD = 0x598, R_RXQ = 0x59c };
enum { C_SEND = 1, C_RECV = 2, C_RESOLVE = 3, C_ROUTE = 4, C_ACK = 5 };
enum { SEG_IN = 0, SEG_LAN = 1 };
/* where a frame comes from (sw_deliver) */
enum { F_PORT, F_UPLINK, F_ROUTER, F_CARD, F_ROUTER_OUT };

struct netport {
  int used, id; char name[32];
  int seg;                             /* SEG_IN, SEG_LAN */
  u8 mac[6]; u32 ip;
  int bits; u32 gw, dns, mtu;          /* the LAN's: prefix bits, gateway, DNS server, MTU */
  int fixed;                           /* the LAN address given (vm net NAME bridge A.B.C.D/N), not leased */
  u32 lease;                           /* the lease's seconds (dhcp.c) */
  int changed;                         /* STATUS's 4 */
  machine *m;                          /* its machine, 0 while it has none (halted) */
  u8 *q; u16 qlen[NQ]; u32 head, tail; /* frames for it: written at head, taken at tail */
  u32 addr, len; i32 result;           /* the window's */
  unsigned long long rx, tx, rxb, txb, drops;
};
static struct netport ports[NPORT];
static volatile int sw_lk;
void (*net_kick_fn)(int id);           /* hv.c: a frame for machine ID, napping perhaps */
/* The uplink (N2): the switch's way out, c4pc-host's --net udp:... (host.c),
 * a frame a datagram. It is given every frame a machine sends that no port
 * here is named by, broadcasts too; net_inject puts one from outside onto
 * the switch, as a machine's would be but for the uplink itself. Inside's. */
void (*net_uplink_fn)(const u8 *f, u32 len);
unsigned long long net_up_counts[4];   /* frames out, in; bytes out, in */
/* The PC's own card (pc.c, e1000.c), the LAN's way out: a frame out, its
 * MAC, and its promiscuous mode, on while a port is bridged (frames for
 * the bridged machines' MACs are not the card's own) */
void (*net_card_fn)(const u8 *f, u32 len);
const u8 *net_card_mac;
void (*net_promisc_fn)(int on);
unsigned long long net_lan_counts[3];  /* frames from the card dropped: no port's; ours coming back; out */

static void sw_lock(void) { while (__atomic_exchange_n(&sw_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void sw_unlock(void) { __atomic_store_n(&sw_lk, 0, __ATOMIC_RELEASE); }

/* a port's MAC and address for its segment */
static void port_inside(struct netport *p) {
  p->seg = SEG_IN;
  p->mac[0] = 0x52; p->mac[1] = 0x54; p->mac[2] = 0x00; p->mac[3] = 0xc4; p->mac[4] = (u8)(p->id >> 8); p->mac[5] = (u8)p->id;
  p->ip = 0x0a040001u + (u32)p->id;
  p->bits = 24; p->gw = p->dns = 0; p->mtu = 0; p->fixed = 0; p->lease = 0;
}
/* on the LAN: locally administered (06:...), from the card's bytes 2-5, so
 * that two PCs' machines on one LAN differ, and the machine's id */
static void port_lan(struct netport *p) {
  p->seg = SEG_LAN;
  p->mac[0] = 0x06;
  for (int k = 0; k < 4; k++) p->mac[1 + k] = net_card_mac ? net_card_mac[2 + k] : 0;
  p->mac[5] = (u8)p->id;
  p->ip = 0; p->bits = 24; p->gw = p->dns = 0; p->mtu = 1500; p->fixed = 0; p->lease = 0;
}
static struct netport *port_of(int id) {
  for (int k = 0; k < NPORT; k++) if (ports[k].used && ports[k].id == id) return &ports[k];
  return 0;
}
static struct netport *port_new(int id) {
  for (int k = 0; k < NPORT; k++)
    if (!ports[k].used) {
      struct netport *p = &ports[k];
      memset(p, 0, sizeof *p);
      p->used = 1; p->id = id;
      port_inside(p);
      return p;
    }
  return 0;
}
static int any_lan(void) {
  for (int k = 0; k < NPORT; k++) if (ports[k].used && ports[k].seg == SEG_LAN) return 1;
  return 0;
}

/* machine M plugged into the switch as ID, called NAME: its card (its
 * port's segment and address kept from before, vm net's) */
void net_attach(machine *m, int id, const char *name) {
  struct netport *p;
  sw_lock();
  if (!(p = port_of(id)) && !(p = port_new(id))) { sw_unlock(); return; }
  if (!p->q) p->q = xmalloc((size_t)NQ * FMAX);
  int k = 0;
  while (name && *name && k < (int)sizeof p->name - 1) p->name[k++] = *name++;
  p->name[k] = 0;
  p->head = p->tail = 0;
  p->changed = 0;
  p->m = m;
  m->dv->net = p;
  sw_unlock();
}
/* M has stopped: its card out of the switch (its port kept, for its id) */
void net_detach(machine *m) {
  struct netport *p = m->dv->net;
  if (!p) return;
  sw_lock();
  p->m = 0; p->head = p->tail = 0;
  m->dv->net = 0;
  sw_unlock();
}
/* machine ID deleted (hv.c): its port forgotten, a new machine with its id inside again */
void net_forget(int id) {
  int lan;
  sw_lock();
  struct netport *p = port_of(id);
  if (p && !p->m) { p->used = 0; xfree(p->q); p->q = 0; }
  lan = any_lan();
  sw_unlock();
  dhcp_stop(id);                       /* its lease given back */
  if (net_promisc_fn) net_promisc_fn(lan);
}

/* vm net (hv.c): machine ID (called NAME) inside (SEG 0), or on the LAN
 * (1) with IP/BITS, GW, DNS given, or IP 0: leased (dhcp.c), the lease
 * given to it when it comes. The machine sees it at once (STATUS's 4).
 * 0, or -1: no LAN (no card of the PC's) */
int net_set_mode(int id, int seg, u32 ip, int bits, u32 gw, u32 dns, const char *name) {
  struct netport *p;
  int kick = -1, lan;
  u8 mac[6];
  if (seg == SEG_LAN && !net_card_fn) return -1;
  sw_lock();
  if (!(p = port_of(id)) && !(p = port_new(id))) { sw_unlock(); return -1; }
  if (seg == SEG_LAN) {
    port_lan(p);
    if (ip) { p->ip = ip; p->bits = bits > 0 && bits < 32 ? bits : 24; p->gw = gw; p->dns = dns; p->fixed = 1; }
  } else port_inside(p);
  p->head = p->tail;                   /* what waited was the other segment's */
  p->changed = 1;
  if (p->m) kick = p->id;
  lan = any_lan();
  memcpy(mac, p->mac, 6);
  sw_unlock();
  if (net_promisc_fn) net_promisc_fn(lan);
  if (seg == SEG_LAN && !ip) dhcp_start(id, mac, name);
  else dhcp_stop(id);                  /* a lease it had given back */
  if (kick >= 0 && net_kick_fn) net_kick_fn(kick);
  return 0;
}

/* a lease came, changed or ended (dhcp.c, out of its lock): OWNER -1 the
 * router's (nat.c), else machine OWNER's, which sees it at once */
void net_dhcp_changed(int owner, int first) {
  u32 ip = 0, mask = 0, gw = 0, dns = 0, mtu = 0, secs = 0;
  int kick = -1;
  (void)first;
  if (owner < 0) { router_lease(); return; }
  int have = dhcp_get(owner, &ip, &mask, &gw, &dns, &mtu, &secs);
  sw_lock();
  struct netport *p = port_of(owner);
  if (p && p->seg == SEG_LAN && !p->fixed) {
    int b = 0;
    while (b < 32 && (mask << b) & 0x80000000u) b++;
    p->ip = have ? ip : 0; p->bits = have && b >= 8 && b <= 30 ? b : 24;
    p->gw = have ? gw : 0; p->dns = have ? dns : 0; p->mtu = have ? mtu : 1500; p->lease = have ? secs : 0;
    p->changed = 1;
    if (p->m) kick = p->id;
  }
  sw_unlock();
  if (kick >= 0 && net_kick_fn) net_kick_fn(kick);
}

/* machine ID's port as INFO says it (hv.c), two lines with no newline
 * after: "netmode nat 10.4.0.3", "netmode bridge 192.168.1.23/24 gw G dns
 * D given" or "netmode bridge waiting"; then its MAC, "netmac 06:..." */
static int put(char *s, int k, const char *t) { while (*t) s[k++] = *t++; return k; }
static int putn(char *s, int k, u32 v) {
  char b[12]; int n = 0;
  do b[n++] = (char)('0' + v % 10); while (v /= 10);
  while (n) s[k++] = b[--n];
  return k;
}
static int putip(char *s, int k, u32 a) {
  for (int j = 3; j >= 0; j--) { k = putn(s, k, a >> (8 * j) & 255); if (j) s[k++] = '.'; }
  return k;
}
int net_port_info(int id, char *s, int max) {
  static const char *h = "0123456789abcdef";
  int k = 0;
  if (max < 160) return 0;
  sw_lock();
  struct netport *p = port_of(id);
  if (!p) { sw_unlock(); return 0; }
  k = put(s, k, "netmode ");
  if (p->seg == SEG_IN) { k = put(s, k, "nat "); k = putip(s, k, p->ip); }
  else if (!p->ip) k = put(s, k, "bridge waiting");
  else {
    k = put(s, k, "bridge "); k = putip(s, k, p->ip); s[k++] = '/'; k = putn(s, k, (u32)p->bits);
    k = put(s, k, " gw "); k = putip(s, k, p->gw); k = put(s, k, " dns "); k = putip(s, k, p->dns);
    if (p->fixed) k = put(s, k, " given");
    else { k = put(s, k, " lease "); k = putn(s, k, p->lease); }
  }
  k = put(s, k, "\nnetmac ");
  for (int j = 0; j < 6; j++) { s[k++] = h[p->mac[j] >> 4]; s[k++] = h[p->mac[j] & 15]; if (j < 5) s[k++] = ':'; }
  s[k] = 0;
  sw_unlock();
  return k;
}

int net_waiting(machine *m) {
  struct netport *p = m->dv->net;
  return p && (p->head != p->tail || p->changed);
}
/* port P's counts: "rx R tx T rxbytes RB txbytes TB drops D" (INFO, later) */
void net_counts(machine *m, unsigned long long *c) {
  struct netport *p = m->dv->net;
  for (int k = 0; k < 5; k++) c[k] = 0;
  if (!p) return;
  c[0] = p->rx; c[1] = p->tx; c[2] = p->rxb; c[3] = p->txb; c[4] = p->drops;
}

/* a frame through the switch, from FROM (F_*: port SRC, the uplink, the
 * router's inside, the card, the router's outside), on its segment. The
 * router (nat.c) is given inside's frames for its MAC and inside's
 * broadcasts (ARP), and the LAN's for the card's MAC and its broadcasts,
 * out of the switch's lock: it answers through net_from_router (inside)
 * and net_lan_from_router (outside) */
static void sw_deliver(struct netport *src, const u8 *f, u32 len, int from) {
  int kick[NPORT], nk = 0, mine = 0;
  int bcast = f[0] & 1;
  int seg = from == F_PORT ? src->seg : from == F_CARD || from == F_ROUTER_OUT ? SEG_LAN : SEG_IN;
  int card = seg == SEG_LAN && net_card_mac && !memcmp(f, net_card_mac, 6);
  sw_lock();
  if (from == F_CARD) {
    /* one of our own frames, back from the wire (a host that reflects them): dropped */
    int ours = net_card_mac && !memcmp(f + 6, net_card_mac, 6);
    for (int k = 0; k < NPORT && !ours; k++) ours = ports[k].used && ports[k].seg == SEG_LAN && !memcmp(f + 6, ports[k].mac, 6);
    if (ours) { net_lan_counts[1]++; sw_unlock(); return; }
  }
  if (src) { src->tx++; src->txb += len; }
  for (int k = 0; k < NPORT; k++) {
    struct netport *p = &ports[k];
    if (!p->used || p->seg != seg || !p->m || p == src) continue;
    if (!bcast && memcmp(f, p->mac, 6)) continue;
    mine = 1;
    if (p->head - p->tail >= NQ) { p->drops++; continue; }
    u32 at = p->head % NQ;
    memcpy(p->q + (size_t)at * FMAX, f, len);
    p->qlen[at] = (u16)len;
    __atomic_store_n(&p->head, p->head + 1, __ATOMIC_RELEASE);
    p->rx++; p->rxb += len;
    kick[nk++] = p->id;
  }
  /* inside: the router for its MAC and broadcasts, the uplink for the rest */
  int rt = seg == SEG_IN && from == F_PORT && router_on && (bcast || !memcmp(f, router_mac, 6));
  int up = seg == SEG_IN && from == F_PORT && net_uplink_fn && (bcast || (!mine && !rt));
  if (up) { net_up_counts[0]++; net_up_counts[2] += len; }
  else if (from == F_UPLINK) { net_up_counts[1]++; net_up_counts[3] += len; }
  /* the LAN: the router's outside for the card's MAC and broadcasts; the
   * card for what is no port's; from the card, what is no one's dropped */
  int rout = seg == SEG_LAN && from != F_ROUTER_OUT && router_on && (bcast || card);
  int wire = seg == SEG_LAN && from != F_CARD && net_card_fn && (bcast || (!mine && !card));
  if (from == F_CARD && !mine && !rout) net_lan_counts[0]++;
  if (wire) net_lan_counts[2]++;
  sw_unlock();
  if (net_kick_fn) for (int k = 0; k < nk; k++) net_kick_fn(kick[k]);
  if (up) net_uplink_fn(f, len);
  if (rt) router_inside(f, len);
  if (wire) net_card_fn(f, len);
  if (rout) router_outside(f, len);
}
static void sw_send(struct netport *src, const u8 *f, u32 len) { sw_deliver(src, f, len, F_PORT); }

/* a frame from outside (the uplink) onto the switch */
void net_inject(const u8 *f, u32 len) {
  if (len >= 14 && len <= FMAX) sw_deliver(0, f, len, F_UPLINK);
}
/* a frame from the router (nat.c) to the machines inside */
void net_from_router(const u8 *f, u32 len) {
  if (len >= 14 && len <= FMAX) sw_deliver(0, f, len, F_ROUTER);
}
/* the PC's card's frames (pc.c's nic_poll), onto the LAN: the router's
 * and the bridged machines' */
void net_lan_in(const u8 *f, u32 len) {
  if (len < 14 || len > FMAX) return;
  if (dhcp_in(f, len)) return;         /* an answer to one of our leases (dhcp.c) */
  sw_deliver(0, f, len, F_CARD);
}
/* the router's outside sends (nat.c's card_out): to a bridged machine, or out of the card */
void net_lan_from_router(const u8 *f, u32 len) {
  if (len >= 14 && len <= FMAX) sw_deliver(0, f, len, F_ROUTER_OUT);
}

static u32 resolve(const char *s) {
  u32 ip = 0;
  sw_lock();
  if (s[0] == 'v' && s[1] == 'm' && s[2] >= '0' && s[2] <= '9') {
    int id = 0;
    const char *q = s + 2;
    while (*q >= '0' && *q <= '9') id = id * 10 + (*q++ - '0');
    if (!*q) for (int k = 0; k < NPORT; k++) if (ports[k].used && ports[k].id == id) ip = ports[k].ip;
    /* beyond the uplink, a machine N is 10.4.0.N+1 all the same */
    if (!*q && !ip && net_uplink_fn && id < 254) ip = 0x0a040001u + (u32)id;
  }
  for (int k = 0; k < NPORT && !ip; k++) {
    if (!ports[k].used) continue;
    const char *a = ports[k].name, *b = s;
    while (*a && *a == *b) { a++; b++; }
    if (!*a && !*b) ip = ports[k].ip;
  }
  sw_unlock();
  return ip;
}

i32 net_rd(machine *m, u32 a) {
  struct netport *p = m->dv->net;
  if (!p) return 0;
  switch (a) {
    case R_STATUS: return 1 | (p->head != p->tail ? 2 : 0) | (p->changed ? 4 : 0);
    case R_MAC0: return (i32)((u32)p->mac[0] | (u32)p->mac[1] << 8 | (u32)p->mac[2] << 16 | (u32)p->mac[3] << 24);
    case R_MAC1: return (i32)((u32)p->mac[4] | (u32)p->mac[5] << 8);
    case R_IP: return (i32)p->ip;
    case R_ADDR: return (i32)p->addr;
    case R_LEN: return (i32)p->len;
    case R_CMD: return p->result;
    case R_RXQ: return (i32)(__atomic_load_n(&p->head, __ATOMIC_ACQUIRE) - p->tail);
  }
  return 0;
}
void net_wr(machine *m, u32 a, i32 v) {
  struct netport *p = m->dv->net;
  if (!p) return;
  switch (a) {
    case R_ADDR: p->addr = (u32)v; return;
    case R_LEN: p->len = (u32)v; return;
    case R_CMD: break;
    default: return;
  }
  p->result = -1;
  if (v == C_SEND) {
    u8 f[FMAX];
    if (p->len < 14 || p->len > FMAX) return;
    if (dev_dma_read(m, p->addr, p->len, f) != p->len) return;
    sw_send(p, f, p->len);
    p->result = (i32)p->len;
  } else if (v == C_RECV) {
    if (__atomic_load_n(&p->head, __ATOMIC_ACQUIRE) == p->tail) { p->result = 0; return; }
    u32 at = p->tail % NQ, n = p->qlen[at];
    if (n > p->len) n = p->len;
    if (dev_dma_write(m, p->addr, p->q + (size_t)at * FMAX, n) != n) return;
    __atomic_store_n(&p->tail, p->tail + 1, __ATOMIC_RELEASE);
    p->result = (i32)p->qlen[at];
  } else if (v == C_RESOLVE) {
    char s[40];
    u32 k = dma_cstring(m, p->addr, s, sizeof s - 1);
    s[k < sizeof s ? k : sizeof s - 1] = 0;
    p->result = (i32)resolve(s);
  } else if (v == C_ROUTE) {
    u32 w[4];
    if (p->seg == SEG_LAN) {
      w[0] = p->gw; w[1] = p->dns; w[2] = p->ip ? (u32)p->bits : 0; w[3] = p->mtu;
      p->result = p->len < 4 ? (i32)w[p->len] : 0;
    } else p->result = router_route(w) && p->len < 4 ? (i32)w[p->len] : 0;
  } else if (v == C_ACK) {
    p->changed = 0;
    p->result = 0;
  }
}
