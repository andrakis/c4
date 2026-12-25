/* netvsc.c -- Hyper-V's synthetic network adapter (plan-hvweb W9.3,
 * ~/gate/plans/plan-hvweb-w9.md): its VMBus channel (vmbus.c), NVSP (the
 * netvsc protocol) in the channel's packets, RNDIS inside NVSP, and the
 * card table's entry (netvsc_card, c4pc.h), polled as e1000 and the 21140
 * are. From the published NVSP and RNDIS documents.
 *
 * Frames out: an RNDIS packet in a slot of ours (2 KB, never across a
 * page), given to the host by its page (a GPA-direct packet), the slot
 * free again once the host completes it. Frames in: the host writes RNDIS
 * packets into our receive buffer (a GPADL) and sends a transfer-page
 * packet naming where; each is completed so the host can use the room
 * again. Every message is built at the protocol's byte offsets. */
#include "../c4pc.h"
#include "hyperv.h"
#include "vmbus.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

/* netvsc's class: f8615163-df3e-46c5-913f-f2d2f965ed0e, as the wire has it */
static const u8 NETVSC_TYPE[16] = { 0x63, 0x51, 0x61, 0xf8, 0x3e, 0xdf, 0xc5, 0x46, 0x91, 0x3f, 0xf2, 0xd2, 0xf9, 0x65, 0xed, 0x0e };

enum {
  RING_OUT = 16 * HV_PAGE, RING_IN = 16 * HV_PAGE,
  RECV_BYTES = 512 * HV_PAGE, RECV_ID = 0xcafe,
  /* an NVSP message is sent at its union's whole size, 40 bytes, whatever it holds
   * (Linux's driver does; the host may want no less, Cyron 2026-12-25) */
  NSLOT = 32, SLOT = 2048, NVSP_LEN = 40, MAXFRAME = 1514,
  /* NVSP */
  NVSP_INIT = 1, NVSP_INIT_DONE = 2, NVSP_NDIS_VER = 100, NVSP_RECV_BUF = 101, NVSP_RECV_BUF_DONE = 102,
  NVSP_RNDIS = 107, NVSP_RNDIS_DONE = 108, NVSP_NDIS_CONFIG = 125, NVSP_OK = 1,
  /* RNDIS */
  RN_PACKET = 1, RN_INIT = 2, RN_QUERY = 4, RN_SET = 5, RN_INDICATE = 7,
  RN_DONE = 0x80000000, RN_HEAD = 44,
  OID_MAC = 0x01010101, OID_FILTER = 0x0001010e,
  F_DIRECTED = 1, F_ALLMULTI = 4, F_BROADCAST = 8, F_PROMISC = 0x20,
  ST_CONNECT = 0x4001000b, ST_DISCONNECT = 0x4001000c,
};

static u8 ring[RING_OUT + RING_IN] __attribute__((aligned(HV_PAGE)));
static u8 recvbuf[RECV_BYTES] __attribute__((aligned(HV_PAGE)));
static u8 slots[NSLOT][SLOT] __attribute__((aligned(HV_PAGE)));
static volatile int busy[NSLOT];
static u8 pk[8192];                     /* a packet from the host */
static int ch = -1;
static u32 nvsp_ver, ndis_ver, recv_sections, link_up = 1;
/* two locks: rx_lk the reading of the host's packets (poll's, tried, never
 * waited for by send), tx_lk the ring's writes (held only around vmbus_send).
 * A frame given up in a poll may be answered at once (the router: ARP, DHCP)
 * by send on the same processor: it must take nothing the poll holds */
static volatile int rx_lk, tx_lk;

int netvsc_on;
u8 netvsc_mac[6];
unsigned long long netvsc_counts[CARD_NCOUNTS];
const char *netvsc_why = "no Hyper-V synthetic network adapter";
const char *netvsc_reason = "";

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }
static void put64(u8 *p, uint64_t v) { put32(p, (u32)v); put32(p + 4, (u32)(v >> 32)); }
static u32 get16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2) << 16; }
static uint64_t get64(const u8 *p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }
static void lock(void) { while (__atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE)) {} }
static int trylock(void) { return !__atomic_exchange_n(&rx_lk, 1, __ATOMIC_ACQUIRE); }
static void unlock(void) { __atomic_store_n(&rx_lk, 0, __ATOMIC_RELEASE); }
/* a packet onto the channel's ring, the ring's writers one at a time */
static int chan_send(uint16_t type, uint16_t flags, uint64_t trans, const void *ex, uint32_t elen, const void *d, uint32_t dlen) {
  int r;
  while (__atomic_exchange_n(&tx_lk, 1, __ATOMIC_ACQUIRE)) {}
  r = vmbus_send(ch, type, flags, trans, ex, elen, d, dlen);
  __atomic_store_n(&tx_lk, 0, __ATOMIC_RELEASE);
  return r;
}

/* ---- what the host sends: completions, and received RNDIS messages ---- */
static u8 answer[NVSP_RECV_BUF_DONE + 1][64];  /* an NVSP completion, by its type */
static int answered[NVSP_RECV_BUF_DONE + 1];
static u8 rn_answer[256];                /* the RNDIS completion of the request asked */
static u32 rn_waiting, rn_got;
static u32 seen_pk, seen_xfer, seen_comp, seen_rn, rn_last;   /* what came: packets, of each kind, RNDIS messages (the last's type) */
/* transfer-page packets not completed yet (the ring was full) */
static uint64_t owed[64];
static int nowed;

static void pay_debts(void) {
  u8 m[NVSP_LEN];
  memset(m, 0, sizeof m);
  put32(m, NVSP_RNDIS_DONE); put32(m + 4, NVSP_OK);
  while (nowed && chan_send(VMPKT_COMP, 0, owed[nowed - 1], 0, 0, m, NVSP_LEN) == 0) nowed--;
}
/* one RNDIS message from the host (N bytes at M): a frame for FN, an answer, the link */
static int rndis_in(const u8 *m, u32 n, void (*fn)(const u8 *f, u32 len)) {
  u32 t, len;
  if (n < 8) return 0;
  t = get32(m); len = get32(m + 4);
  seen_rn++; rn_last = t;
  if (len > n) { netvsc_counts[CARD_RXBAD]++; return 0; }
  if (t == RN_PACKET && len >= RN_HEAD) {
    u32 off = 8 + get32(m + 8), dl = get32(m + 12);
    if (off + dl > len || dl < 14 || dl > MAXFRAME) { netvsc_counts[CARD_RXBAD]++; return 0; }
    netvsc_counts[CARD_RX]++; netvsc_counts[CARD_RXB] += dl;
    if (fn) fn(m + off, dl);
    return 1;
  }
  if (t == RN_INDICATE && len >= 20) {
    u32 st = get32(m + 8);
    if (st == ST_CONNECT) { link_up = 1; netvsc_reason = "the link came up"; }
    if (st == ST_DISCONNECT) { link_up = 0; netvsc_reason = "the link went down"; }
    return 0;
  }
  if ((t & RN_DONE) && len >= 16 && get32(m + 8) == rn_waiting) {
    memcpy(rn_answer, m, len < sizeof rn_answer ? len : sizeof rn_answer);
    rn_got = 1;
  }
  return 0;
}
/* one packet from the host: how many frames it brought */
static int packet_in(const u8 *p, int n, void (*fn)(const u8 *f, u32 len)) {
  u32 type = get16(p), off = get16(p + 2) * 8;
  int frames = 0;
  seen_pk++;
  if (type == VMPKT_COMP) seen_comp++;
  if (type == VMPKT_XFER_PAGES) seen_xfer++;
  if (n < 16 || off > (u32)n) return 0;
  if (type == VMPKT_COMP && off + 4 <= (u32)n) {
    u32 t = get32(p + off);
    uint64_t tr = get64(p + 8);
    if (t == NVSP_RNDIS_DONE) {
      if (tr >= 1 && tr <= NSLOT) busy[tr - 1] = 0;   /* a send's slot free again */
    } else if (t <= NVSP_RECV_BUF_DONE && (u32)n - off <= sizeof answer[0]) {
      memcpy(answer[t], p + off, (u32)n - off);
      answered[t] = 1;
    }
    return 0;
  }
  if (type == VMPKT_XFER_PAGES && n >= 24) {
    u32 ranges = get32(p + 20);
    if (get16(p + 16) != RECV_ID || 24 + 8 * ranges > off) { netvsc_counts[CARD_RXBAD]++; }
    else for (u32 k = 0; k < ranges; k++) {
      u32 bc = get32(p + 24 + 8 * k), bo = get32(p + 28 + 8 * k);
      if (bo > RECV_BYTES || bc > RECV_BYTES - bo) { netvsc_counts[CARD_RXBAD]++; continue; }
      frames += rndis_in(recvbuf + bo, bc, fn);
    }
    /* the room given back (a completion with the packet's transaction) */
    if (nowed < 64) owed[nowed++] = get64(p + 8);
    else netvsc_counts[CARD_RXSTUCK]++;
    pay_debts();
  }
  return frames;
}
/* what came, taken (FN gets the frames): how many frames */
static int take(void (*fn)(const u8 *f, u32 len), int most) {
  int got = 0, n, k = 0;
  vmbus_poll();
  pay_debts();
  while (k++ < most && (n = vmbus_recv(ch, pk, sizeof pk)) != 0) {
    if (n < 0) { netvsc_counts[CARD_RXBAD]++; continue; }
    got += packet_in(pk, n, fn);
  }
  return got;
}
/* the NVSP completion of type T within MS: 1, or 0 */
static int wait_nvsp(u32 t, u32 ms) {
  uint64_t t0 = hv_ms();
  do { take(0, 64); if (answered[t]) return 1; } while (hv_ms() - t0 < ms);
  return 0;
}
static int nvsp_send(const u8 *m, int completion, uint64_t trans) {
  u8 b[NVSP_LEN];
  memset(b, 0, sizeof b);
  memcpy(b, m, 16);
  return chan_send(VMPKT_INBAND, completion ? VMPKT_COMPLETION_REQUESTED : 0, trans, 0, 0, b, NVSP_LEN);
}

/* ---- sending: an RNDIS message in a slot, by its page ---- */
static int slot_free(void) {
  /* claimed atomically: sends on two processors at once take two slots */
  for (int k = 0; k < (int)NSLOT; k++) if (!__atomic_exchange_n(&busy[k], 1, __ATOMIC_ACQUIRE)) return k;
  return -1;
}
/* slot S's N bytes to the host as RNDIS on channel KIND (0 data, 1 control): 0, -1 */
static int slot_send(int s, u32 n, u32 kind) {
  u8 ex[24], m[NVSP_LEN];
  uint64_t a = hv_addr(slots[s]);
  put32(ex, 0); put32(ex + 4, 1);                       /* one range */
  put32(ex + 8, n); put32(ex + 12, (u32)(a & 0xfff)); put64(ex + 16, a >> 12);
  memset(m, 0, sizeof m);
  put32(m, NVSP_RNDIS); put32(m + 4, kind); put32(m + 8, 0xffffffffu); put32(m + 12, 0);
  if (chan_send(VMPKT_GPA_DIRECT, VMPKT_COMPLETION_REQUESTED, (uint64_t)s + 1, ex, 24, m, NVSP_LEN)) { busy[s] = 0; return -1; }
  return 0;
}
/* an RNDIS request (TYPE, then BODY of N bytes after its id) and its answer: the answer's status, or -1 */
static u32 next_req = 1;
static int request(u32 type, const u8 *body, u32 n) {
  int s = slot_free();
  u8 *m;
  if (s < 0) return -1;
  m = slots[s];
  put32(m, type); put32(m + 4, 12 + n); put32(m + 8, next_req);
  memcpy(m + 12, body, n);
  rn_waiting = next_req++; rn_got = 0;
  if (slot_send(s, 12 + n, 1)) return -1;
  uint64_t t0 = hv_ms();
  do { take(0, 64); if (rn_got) break; } while (hv_ms() - t0 < 3000);
  rn_waiting = 0;
  if (!rn_got || get32(rn_answer) != (type | RN_DONE)) return -1;
  return (int)get32(rn_answer + 12);
}
static int set_filter(u32 f) {
  u8 b[20];
  put32(b, OID_FILTER); put32(b + 4, 4); put32(b + 8, 20); put32(b + 12, 0); put32(b + 16, f);
  return request(RN_SET, b, 20);
}

/* V in decimal at O: past it */
static char *num(char *o, u32 v) {
  char b[12]; int n = 0;
  do b[n++] = (char)('0' + v % 10); while (v /= 10);
  while (n) *o++ = b[--n];
  return o;
}

/* ---- the card table's ---- */
static const char *netvsc_init(void) {
  static char desc[160];
  static const u32 nvsps[] = { 0x60001, 0x60000, 0x50000, 0x40000, 0x30002, 0x2 };
  u8 m[16], b[12];
  int r;
  if ((r = vmbus_init()) <= 0) { if (r < 0) netvsc_why = vmbus_why; return 0; }
  if ((ch = vmbus_find(NETVSC_TYPE, 0)) < 0) { netvsc_why = "Hyper-V, but no synthetic network adapter offered"; return 0; }
  if (vmbus_open(ch, ring, RING_OUT, RING_IN, 0, 0)) { netvsc_why = "netvsc: its channel would not open"; return 0; }
  /* NVSP: the newest the host takes */
  for (unsigned k = 0; k < sizeof nvsps / sizeof nvsps[0] && !nvsp_ver; k++) {
    memset(m, 0, sizeof m);
    put32(m, NVSP_INIT); put32(m + 4, nvsps[k]); put32(m + 8, nvsps[k]);
    answered[NVSP_INIT_DONE] = 0;
    if (nvsp_send(m, 1, 0x1001) || !wait_nvsp(NVSP_INIT_DONE, 2000)) { netvsc_why = "netvsc: no answer to NVSP's init"; return 0; }
    if (get32(answer[NVSP_INIT_DONE] + 12) == NVSP_OK) nvsp_ver = nvsps[k];
  }
  if (!nvsp_ver) { netvsc_why = "netvsc: the host took none of NVSP 2-6.1"; return 0; }
  if (nvsp_ver >= 0x30002) {
    memset(m, 0, sizeof m);
    put32(m, NVSP_NDIS_CONFIG); put32(m + 4, MAXFRAME);
    nvsp_send(m, 0, 0x1002);
  }
  ndis_ver = nvsp_ver >= 0x50000 ? 6 << 16 | 30 : 6 << 16 | 1;
  memset(m, 0, sizeof m);
  put32(m, NVSP_NDIS_VER); put32(m + 4, ndis_ver >> 16); put32(m + 8, ndis_ver & 0xffff);
  nvsp_send(m, 0, 0x1003);
  /* the receive buffer */
  u32 h = vmbus_gpadl(ch, recvbuf, RECV_BYTES);
  if (!h) { netvsc_why = "netvsc: the receive buffer's GPADL was refused"; return 0; }
  memset(m, 0, sizeof m);
  put32(m, NVSP_RECV_BUF); put32(m + 4, h); put16(m + 8, RECV_ID);
  answered[NVSP_RECV_BUF_DONE] = 0;
  if (nvsp_send(m, 1, 0x1004) || !wait_nvsp(NVSP_RECV_BUF_DONE, 3000) || get32(answer[NVSP_RECV_BUF_DONE] + 4) != NVSP_OK) {
    netvsc_why = "netvsc: the receive buffer was refused"; return 0;
  }
  recv_sections = get32(answer[NVSP_RECV_BUF_DONE] + 8);
  /* RNDIS: initialized, its MAC, its filter */
  put32(b, 1); put32(b + 4, 0); put32(b + 8, 0x4000);  /* 1.0, 16 KB a transfer */
  seen_pk = seen_xfer = seen_comp = seen_rn = 0;
  if ((r = request(RN_INIT, b, 12)) != 0) {
    /* what came back says where it stopped (Cyron) */
    static char why[200];
    char *o = why;
    for (const char *t = r < 0 && !rn_got ? "netvsc: RNDIS would not initialize: no answer (packets " : "netvsc: RNDIS would not initialize: status 0x"; *t; ) *o++ = *t++;
    if (r < 0 && !rn_got) {
      o = num(o, seen_pk);
      for (const char *t = ", completions "; *t; ) *o++ = *t++;
      o = num(o, seen_comp);
      for (const char *t = ", transfers "; *t; ) *o++ = *t++;
      o = num(o, seen_xfer);
      for (const char *t = ", RNDIS messages "; *t; ) *o++ = *t++;
      o = num(o, seen_rn);
      for (const char *t = ", NVSP "; *t; ) *o++ = *t++;
      o = num(o, nvsp_ver >> 16); *o++ = '.'; o = num(o, nvsp_ver & 0xffff);
      for (const char *t = ", sections "; *t; ) *o++ = *t++;
      o = num(o, recv_sections);
      *o++ = ')';
    } else {
      static const char *hx = "0123456789abcdef";
      for (int k = 28; k >= 0; k -= 4) *o++ = hx[((u32)r >> k) & 15];
    }
    *o = 0;
    netvsc_why = why;
    return 0;
  }
  u8 q[16];
  put32(q, OID_MAC); put32(q + 4, 0); put32(q + 8, 20); put32(q + 12, 0);
  if (request(RN_QUERY, q, 16) != 0 || get32(rn_answer + 16) < 6) { netvsc_why = "netvsc: no MAC"; return 0; }
  memcpy(netvsc_mac, rn_answer + 8 + get32(rn_answer + 20), 6);
  if (set_filter(F_DIRECTED | F_BROADCAST | F_ALLMULTI) != 0) { netvsc_why = "netvsc: the packet filter was refused"; return 0; }
  netvsc_on = 1;
  static const char *hx = "0123456789abcdef";
  char mac[18];
  for (int k = 0; k < 6; k++) { mac[3 * k] = hx[netvsc_mac[k] >> 4]; mac[3 * k + 1] = hx[netvsc_mac[k] & 15]; mac[3 * k + 2] = k < 5 ? ':' : 0; }
  /* "Hyper-V's synthetic network adapter (netvsc), MAC ..., VMBus 5.2, NVSP 6.1" */
  char *o = desc;
  const char *parts[] = { "Hyper-V's synthetic network adapter (netvsc), MAC ", mac, ", VMBus " };
  for (unsigned k = 0; k < 3; k++) for (const char *t = parts[k]; *t; ) *o++ = *t++;
  o = num(o, vmbus_version >> 16); *o++ = '.'; o = num(o, vmbus_version & 0xffff);
  for (const char *t = ", NVSP "; *t; ) *o++ = *t++;
  o = num(o, nvsp_ver >> 16); *o++ = '.'; o = num(o, nvsp_ver & 0xffff);
  *o = 0;
  return desc;
}
static void netvsc_stop(void) { netvsc_on = 0; }
static int netvsc_send(const u8 *f, u32 len) {
  int s;
  if (!netvsc_on || len < 14 || len > MAXFRAME || !link_up) return -1;
  /* (no lock of the poll's: the poll may be what called it; completions are taken in the poll) */
  if ((s = slot_free()) < 0) { netvsc_counts[CARD_TXFULL]++; return -1; }
  u8 *m = slots[s];
  memset(m, 0, RN_HEAD);
  put32(m, RN_PACKET); put32(m + 4, RN_HEAD + len); put32(m + 8, RN_HEAD - 8); put32(m + 12, len);
  memcpy(m + RN_HEAD, f, len);
  if (slot_send(s, RN_HEAD + len, 0)) { netvsc_counts[CARD_TXFULL]++; return -1; }
  netvsc_counts[CARD_TX]++; netvsc_counts[CARD_TXB] += len;
  return 0;
}
static int netvsc_poll(void (*fn)(const u8 *f, u32 len)) {
  int n;
  if (!netvsc_on || !trylock()) return 0;
  n = take(fn, 256);
  unlock();
  return n;
}
static int netvsc_waiting(void) {
  if (!netvsc_on) return 0;
  const volatile u32 *in = (const volatile u32 *)vmbus_chans[ch].in;
  return in[0] != in[1] || hyperv_msg() != 0;
}
static void netvsc_promisc(int on) {
  if (!netvsc_on) return;
  lock();
  set_filter(F_DIRECTED | F_BROADCAST | F_ALLMULTI | (on ? F_PROMISC : 0));
  unlock();
}
static int netvsc_watch(i64 now) { (void)now; return 0; }
static int netvsc_info(char *s, int max) { return netvsc_on ? card_info_line("netvsc", netvsc_counts, s, max) : 0; }

const struct netcard netvsc_card = {
  "netvsc", netvsc_init, netvsc_stop, netvsc_send, netvsc_poll, netvsc_waiting, netvsc_promisc, netvsc_watch, netvsc_info,
  netvsc_mac, netvsc_counts, &netvsc_reason, &netvsc_why
};
#ifdef HV_PLAYED
void netvsc_forget(void) {
  netvsc_on = 0; ch = -1; nvsp_ver = ndis_ver = recv_sections = 0; link_up = 1; nowed = 0; next_req = 1;
  memset((void *)busy, 0, sizeof busy); memset(answered, 0, sizeof answered); memset(netvsc_counts, 0, sizeof netvsc_counts);
  netvsc_why = "no Hyper-V synthetic network adapter"; netvsc_reason = "";
}
u32 netvsc_link(void) { return link_up; }
#endif
