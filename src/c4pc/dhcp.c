/* dhcp.c -- DHCP's client (RFC 2131) for the addresses c4pc has on the
 * PC's LAN (docs/c4pc-network.md, "Bridged"): the router's own (its
 * outside, the card's MAC: nat.c), and each bridged machine's (vm net NAME
 * bridge: net.c), a lease a MAC. The machines do no DHCP of their own: the
 * switch hands a port its lease through the card (R_IP, C_ROUTE), and
 * STATUS's 4 tells the machine it changed.
 *
 * A lease is asked for with its MAC as chaddr and client id (61) and a
 * host name (12: "c4pc", or the machine's), so the LAN's DHCP server
 * lists the machines by name; answers are asked for by broadcast. It is
 * renewed at T1, rebound at T2, begun again at its end or on a NAK, and
 * given back (RELEASE) when its machine leaves the LAN or is deleted.
 *
 * Frames out go onto the LAN (dhcp_out_fn: net.c's, as the router's
 * outside sends); the card's frames for UDP port 68 are given to dhcp_in
 * (net.c's net_lan_in) before anything else sees them. Its own lock,
 * taken with no other held; what changed is said (dhcp_changed_fn) after
 * it is let go, and the changed lease read again with dhcp_get.
 */
#include "c4pc.h"
#include "clib.h"

enum { NLEASE = 20, P_UDP = 17, WAIT_SAY = 60000 };
void (*dhcp_out_fn)(const u8 *f, u32 len);
void (*dhcp_changed_fn)(int owner, int first);
void (*dhcp_log_fn)(const char *s);

struct lease {
  int used, owner;                    /* -1 the router, else the machine's id */
  u8 mac[6]; char name[65];           /* its host name, option 12 */
  int st;                             /* 1 discovering, 2 requesting, 3 bound */
  u32 xid, offer, server, tries;
  i64 next, t1, t2, end, began;
  int said;                           /* "no lease yet" said once */
  u32 ip, mask, gw, dns, mtu, secs;
};
static struct lease ls[NLEASE];
static volatile int dh_lk;
static i64 now;
static void lk(void) { while (__atomic_exchange_n(&dh_lk, 1, __ATOMIC_ACQUIRE)) __builtin_ia32_pause(); }
static void unlk(void) { __atomic_store_n(&dh_lk, 0, __ATOMIC_RELEASE); }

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
static int bits(u32 m) { int n = 0; while (m & 0x80000000u) { n++; m <<= 1; } return n; }

enum { BOOTP = 360 };                 /* a message: 240 and the options, a 64-byte name's too */
/* type TYPE (1 DISCOVER, 3 REQUEST, 7 RELEASE) for lease L, by broadcast */
static void send(struct lease *l, int type) {
  u8 f[14 + 20 + 8 + BOOTP];
  if (!dhcp_out_fn) return;
  memset(f, 0, sizeof f);
  memset(f, 0xff, 6); memcpy(f + 6, l->mac, 6); p16(f + 12, 0x0800);
  u8 *ip = f + 14, *u = ip + 20, *b = u + 8;
  int ours = l->st == 3 || type == 7;                   /* renewing or giving back: from our address */
  b[0] = 1; b[1] = 1; b[2] = 6;
  p32(b + 4, l->xid);
  p16(b + 8, l->tries);
  if (ours) p32(b + 12, l->ip); else p16(b + 10, 0x8000);              /* else: answer by broadcast */
  memcpy(b + 28, l->mac, 6);
  p32(b + 236, 0x63825363u);
  u8 *o = b + 240;
  *o++ = 53; *o++ = 1; *o++ = (u8)type;
  if ((type == 3 && l->st == 2) || type == 7) {
    if (type == 3) { *o++ = 50; *o++ = 4; p32(o, l->offer); o += 4; }
    *o++ = 54; *o++ = 4; p32(o, l->server); o += 4;
  }
  *o++ = 61; *o++ = 7; *o++ = 1; memcpy(o, l->mac, 6); o += 6;
  int n = 0; while (l->name[n] && n < 64) n++;
  if (n && type != 7) { *o++ = 12; *o++ = (u8)n; memcpy(o, l->name, (size_t)n); o += n; }
  if (type != 7) { *o++ = 55; *o++ = 7; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 26; *o++ = 51; *o++ = 58; *o++ = 59; }
  *o++ = 255;
  u32 ulen = 8 + BOOTP;
  ip[0] = 0x45; p16(ip + 2, 20 + ulen); ip[8] = 64; ip[9] = P_UDP;
  if (ours) p32(ip + 12, l->ip);
  p32(ip + 16, 0xffffffffu);
  p16(ip + 10, ~fold(sum(ip, 20, 0)) & 0xffff);
  p16(u, 68); p16(u + 2, 67); p16(u + 4, ulen);
  dhcp_out_fn(f, 14 + 20 + ulen);
}
static void begin(struct lease *l) {
  l->st = 1; l->tries = 0; l->ip = 0;
  l->xid = (u32)(now * 2654435761u) ^ g32(l->mac + 2) ^ (u32)l->owner << 24;
  l->next = now + 1000;
  send(l, 1);
}
static struct lease *of(int owner) {
  for (int k = 0; k < NLEASE; k++) if (ls[k].used && ls[k].owner == owner) return &ls[k];
  return 0;
}

/* a lease for OWNER (-1 the router, or a machine's id) on MAC, called NAME */
void dhcp_start(int owner, const u8 *mac, const char *name) {
  lk();
  struct lease *l = of(owner);
  for (int k = 0; k < NLEASE && !l; k++) if (!ls[k].used) l = &ls[k];
  if (!l) { unlk(); return; }
  memset(l, 0, sizeof *l);
  l->used = 1; l->owner = owner;
  memcpy(l->mac, mac, 6);
  int k = 0;
  while (name && name[k] && k < (int)sizeof l->name - 1) { l->name[k] = name[k]; k++; }
  l->began = now;
  begin(l);
  unlk();
}
/* OWNER asks as NAME from now on (its hostname, or vm rename): at once if
 * it holds a lease, so the server's list follows */
void dhcp_rename(int owner, const char *name) {
  char s[160];
  int n = 0, said = 0;
  lk();
  struct lease *l = of(owner);
  if (l) {
    int k = 0;
    while (name[k] && k < (int)sizeof l->name - 1 && l->name[k] == name[k]) k++;
    if (name[k] != l->name[k] && k < (int)sizeof l->name - 1) {
      for (k = 0; name[k] && k < (int)sizeof l->name - 1; k++) l->name[k] = name[k];
      l->name[k] = 0;
      if (l->st == 3) send(l, 3);
      static const char *a = "c4pc: net: DHCP: vm", *b = " asks as ";
      for (const char *q = a; *q; q++) s[n++] = *q;
      if (owner >= 10) s[n++] = (char)('0' + owner / 10);
      s[n++] = (char)('0' + owner % 10);
      for (const char *q = b; *q; q++) s[n++] = *q;
      for (const char *q = l->name; *q; q++) s[n++] = *q;
      s[n++] = '\n'; s[n] = 0; said = 1;
    }
  }
  unlk();
  if (said && dhcp_log_fn) dhcp_log_fn(s);
}
/* OWNER's lease given back (RELEASE) and forgotten */
void dhcp_stop(int owner) {
  lk();
  struct lease *l = of(owner);
  if (l) {
    if (l->st == 3) send(l, 7);
    l->used = 0;
  }
  unlk();
}
/* OWNER's lease: 1 bound (its address, mask, gateway, DNS, MTU, seconds), else 0 */
int dhcp_get(int owner, u32 *ip, u32 *mask, u32 *gw, u32 *dns, u32 *mtu, u32 *secs) {
  int r = 0;
  lk();
  struct lease *l = of(owner);
  if (l && l->st == 3) { *ip = l->ip; *mask = l->mask; *gw = l->gw; *dns = l->dns; *mtu = l->mtu; *secs = l->secs; r = 1; }
  unlk();
  return r;
}

/* "c4pc: net: DHCP: 10.0.2.15/24 via 10.0.2.2, DNS 10.0.2.3, MTU 1500,
 * lease 86400 s" (the router's), "c4pc: net: DHCP for vm1 b: ..." */
static void put_str(char *b, int *n, const char *s) { while (*s) b[(*n)++] = *s++; }
static void put_dec(char *b, int *n, u32 v) {
  char d[12]; int m = 0;
  do { d[m++] = (char)('0' + v % 10); v /= 10; } while (v);
  while (m) b[(*n)++] = d[--m];
}
static void put_ip(char *b, int *n, u32 a) {
  for (int k = 3; k >= 0; k--) { put_dec(b, n, (a >> (8 * k)) & 255); if (k) b[(*n)++] = '.'; }
}
static void who(char *s, int *k, struct lease *l) {
  if (l->owner < 0) return;
  put_str(s, k, " for vm"); put_dec(s, k, (u32)l->owner);
  if (l->name[0]) { s[(*k)++] = ' '; put_str(s, k, l->name); }
}
static void say_bound(char *s, struct lease *l) {
  int k = 0;
  put_str(s, &k, "c4pc: net: DHCP"); who(s, &k, l); put_str(s, &k, ": ");
  put_ip(s, &k, l->ip); s[k++] = '/'; put_dec(s, &k, (u32)bits(l->mask));
  put_str(s, &k, " via "); put_ip(s, &k, l->gw); put_str(s, &k, ", DNS "); put_ip(s, &k, l->dns);
  put_str(s, &k, ", MTU "); put_dec(s, &k, l->mtu); put_str(s, &k, ", lease "); put_dec(s, &k, l->secs); put_str(s, &k, " s\n");
  s[k] = 0;
}
static void say_none(char *s, struct lease *l) {
  int k = 0;
  put_str(s, &k, "c4pc: net: DHCP"); who(s, &k, l);
  put_str(s, &k, ": no lease after a minute -- is there a DHCP server on the LAN? (VirtualBox: the bridged adapter's"
                 " Promiscuous Mode \"Allow All\"; a Wi-Fi bridge passes one MAC only)\n");
  s[k] = 0;
}

/* what changed, said once the lock is let go */
static int chg_owner[NLEASE], chg_first[NLEASE], nchg;
static char logs[2][320]; static int nlogs;
static void changed(struct lease *l, int first) {
  if (nchg < NLEASE) { chg_owner[nchg] = l->owner; chg_first[nchg] = first; nchg++; }
}
static void flush(void) {
  int o[NLEASE], f[NLEASE], n = nchg, nl = nlogs;
  char lg[2][320];
  for (int k = 0; k < n; k++) { o[k] = chg_owner[k]; f[k] = chg_first[k]; }
  for (int k = 0; k < nl; k++) memcpy(lg[k], logs[k], sizeof lg[k]);
  nchg = 0; nlogs = 0;
  unlk();
  for (int k = 0; k < nl; k++) if (dhcp_log_fn) dhcp_log_fn(lg[k]);
  for (int k = 0; k < n; k++) if (dhcp_changed_fn) dhcp_changed_fn(o[k], f[k]);
}

/* an Ethernet frame from the LAN: 1 if it was an answer to one of our
 * leases (taken), else 0 */
int dhcp_in(const u8 *f, u32 len) {
  if (len < 14 + 20 + 8 + 240 || g16(f + 12) != 0x0800) return 0;
  const u8 *ip = f + 14;
  if ((ip[0] >> 4) != 4 || ip[9] != P_UDP || (g16(ip + 6) & 0x3fff)) return 0;
  u32 hl = (u32)(ip[0] & 15) * 4, tot = g16(ip + 2);
  if (tot > len - 14 || tot < hl + 8 + 240) return 0;
  const u8 *u = ip + hl, *b = u + 8;
  if (g16(u) != 67 || g16(u + 2) != 68) return 0;
  u32 n = tot - hl - 8;
  if (b[0] != 2 || g32(b + 236) != 0x63825363u) return 0;
  lk();
  struct lease *l = 0;
  for (int k = 0; k < NLEASE && !l; k++)
    if (ls[k].used && ls[k].xid == g32(b + 4) && !memcmp(ls[k].mac, b + 28, 6)) l = &ls[k];
  if (!l) { unlk(); return 0; }
  int type = 0; u32 server = 0, mask = 0, gw = 0, dns = 0, mtu = 0, lease = 0, t1 = 0, t2 = 0;
  for (u32 k = 240; k < n; ) {
    u32 c = b[k];
    if (c == 255) break;
    if (c == 0) { k++; continue; }
    if (k + 1 >= n) break;
    u32 sz = b[k + 1];
    const u8 *v = b + k + 2;
    if (k + 2 + sz > n) break;
    if (c == 53 && sz >= 1) type = v[0];
    else if (c == 54 && sz >= 4) server = g32(v);
    else if (c == 1 && sz >= 4) mask = g32(v);
    else if (c == 3 && sz >= 4) gw = g32(v);
    else if (c == 6 && sz >= 4) dns = g32(v);
    else if (c == 26 && sz >= 2) mtu = g16(v);
    else if (c == 51 && sz >= 4) lease = g32(v);
    else if (c == 58 && sz >= 4) t1 = g32(v);
    else if (c == 59 && sz >= 4) t2 = g32(v);
    k += 2 + sz;
  }
  if (type == 2 && l->st == 1) {                                     /* OFFER */
    l->offer = g32(b + 16); l->server = server;
    l->st = 2; l->tries = 0; send(l, 3); l->next = now + 1000;
  } else if (type == 5 && (l->st == 2 || l->st == 3)) {              /* ACK */
    int first = l->st == 2 || l->ip != g32(b + 16);
    l->ip = g32(b + 16); l->mask = mask ? mask : 0xffffff00u; l->gw = gw; l->dns = dns;
    l->mtu = mtu >= 576 && mtu <= 1500 ? mtu : 1500;
    if (!lease || lease > 0x7fffffffu / 1000) lease = 86400;
    l->secs = lease;
    if (!t1 || t1 >= lease) t1 = lease / 2;
    if (!t2 || t2 >= lease || t2 <= t1) t2 = lease / 8 * 7;
    l->t1 = now + (i64)t1 * 1000; l->t2 = now + (i64)t2 * 1000; l->end = now + (i64)lease * 1000;
    l->st = 3; l->server = server ? server : l->server;
    if (first) { if (nlogs < 2) say_bound(logs[nlogs++], l); changed(l, 1); }
  } else if (type == 6 && l->st >= 2) {                              /* NAK: from the start */
    int had = l->st == 3;
    begin(l);
    if (had) changed(l, 0);
  }
  flush();
  return 1;
}

/* the leases' timers, from CPU 0's poll (pc.c), MS its clock */
void dhcp_tick(i64 ms) {
  lk();
  now = ms;
  for (int k = 0; k < NLEASE; k++) {
    struct lease *l = &ls[k];
    if (!l->used) continue;
    if (l->st == 1 || l->st == 2) {
      if (!l->said && now - l->began >= WAIT_SAY) { l->said = 1; if (nlogs < 2) say_none(logs[nlogs++], l); }
      if (now < l->next) continue;
      l->tries++;
      if (l->tries > 4 && l->st == 2) { begin(l); continue; }
      send(l, l->st == 1 ? 1 : 3);
      i64 w = 1000; for (u32 j = 0; j < l->tries && w < 32000; j++) w *= 2;
      l->next = now + w;
    } else if (l->st == 3) {
      if (now >= l->end) { begin(l); changed(l, 0); continue; }
      if (now >= l->t1 && now >= l->next) { l->xid++; send(l, 3); l->next = now + (now >= l->t2 ? 10000 : 60000); }
    }
  }
  flush();
}
