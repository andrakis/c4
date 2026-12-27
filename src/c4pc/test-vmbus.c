/* test-vmbus.c -- c4pc's Hyper-V guest side (plan-hvweb W9) against a
 * Hyper-V played here, on Linux (make test-vmbus): hyperv.c built with
 * HV_PLAYED calls this file's hv_cpuid, hv_rdmsr, hv_wrmsr and hv_hcall.
 * The played side follows the same published documents (the TLFS, VMBus,
 * NVSP, RNDIS) as the driver: it checks what the driver does against them,
 * and a Hyper-V host is where it meets the real thing.
 *
 * W9.1: Hyper-V found (and not, when CPUID says otherwise), the guest OS ID
 * before the hypercall page, the SynIC's pages and SINT2; a message posted
 * reaches the host whole; the host's messages read from SINT2's slot one at
 * a time, EOM written only when more were waiting.
 *
 * W9.2: VMBus. InitiateContact with the newest version first, down to the
 * host's (5.0 and later naming SINT2, posted to connection 4, then to the
 * connection the host says); the offers; a GPADL that needs bodies and one
 * that does not; a channel opened over its two rings; packets each way,
 * round the rings' ends, the host's interrupt mask, a ring full, a packet
 * too big for the buffer; a channel rescinded.
 *
 * W9.3: netvsc. NVSP's version (the newest the host takes), NDIS's config
 * and version, the receive buffer; RNDIS initialized, the MAC, the filter;
 * frames out (an RNDIS packet by its page) and in (a transfer-page packet of
 * three, each completed); the send slots all out until the host completes
 * them; promiscuous and back; the link down and up; a range outside the
 * receive buffer.
 *
 * W10.4: storvsc. vstor's version (the newest the host takes; packets at
 * the pre-Windows 8 size until one of 5.1 or later is agreed), its
 * properties (the most a transfer); the LUNs asked what they are: a disk, a
 * DVD drive, a disk of 4 KB sectors refused, none; a UNIT ATTENTION asked
 * again; sectors written and read in commands of the host's most; the
 * disk's end; SYNCHRONIZE CACHE; a disc's blocks.
 *
 * W10.5: the synthetic keyboard. Its protocol asked (1.0) and answered, or
 * refused, or not answered; keystrokes made the 8042's bytes: a press and a
 * release, E0's and E1's; a character (unicode) not a key.
 *
 * The synthetic mouse: its protocol asked (2.0), the device's information
 * and HID descriptor taken and acknowledged; the report's layout read from
 * the descriptor (Hyper-V's, one with a report ID and 12-bit axes, one with
 * no X: assumed); reports made the display's position and buttons, the
 * wheel's clicks summed; refused, no information, no answer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "pc/hyperv.h"
#include "pc/vmbus.h"
#include "c4pc.h"

static int fail, oks;
static void ok(int c, const char *m) { printf("  %s %s\n", c ? "ok   " : "FAIL ", m); if (c) oks++; else fail = 1; }

/* ---- the played hypervisor ---- */
static int is_hyperv = 1, old_cpuid = 0, no_hc_msrs = 0;
static uint64_t msr[0x200];             /* 0x40000000 + N */
static int msr_order[16], nmsr_order;   /* the first writes, in order */
static uint64_t *msrp(uint32_t r) { return r >= 0x40000000 && r < 0x40000200 ? &msr[r - 0x40000000] : 0; }
void hv_cpuid(uint32_t l, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d) {
  *a = *b = *c = *d = 0;
  if (l == 1) { *c = is_hyperv ? 1u << 31 : 0; return; }
  if (!is_hyperv) return;
  if (l == 0x40000000) { *a = old_cpuid ? 0x40000002 : 0x4000000a; *b = 0x7263694d; *c = 0x666f736f; *d = 0x76482074; }
  if (l == 0x40000003) *a = (no_hc_msrs ? 0 : 1u << 5) | 1u << 2 | 1u << 1;
}
uint64_t hv_rdmsr(uint32_t r) { uint64_t *p = msrp(r); return p ? *p : 0; }
static int eoms;
static void host_deliver(void);
void hv_wrmsr(uint32_t r, uint64_t v) {
  uint64_t *p = msrp(r);
  if (nmsr_order < 16) msr_order[nmsr_order++] = (int)(r - 0x40000000);
  if (r == HV_MSR_EOM) { eoms++; host_deliver(); return; }
  /* the hypercall page enables only after a guest OS ID */
  if (r == HV_MSR_HYPERCALL && !msr[0]) v &= ~1ull;
  if (p) *p = v;
}
uint64_t hv_addr(const void *p) { return (uint64_t)(uintptr_t)p; }
/* what the guest posted and signalled */
static struct { uint32_t conn, type, len; uint8_t data[240]; } posted[256];
static int nposted, signals, busy_once;
static uint32_t signalled[64];
uint64_t hv_hcall(uint64_t control, uint64_t in, uint64_t out) {
  (void)out;
  if (!(msr[1] & 1)) return 2;          /* no hypercall page: an invalid hypercall code */
  if ((control & 0xffff) == HVCALL_POST_MESSAGE) {
    const uint32_t *w = (const uint32_t *)(uintptr_t)in;
    if (busy_once) { busy_once--; return HV_STATUS_INSUFFICIENT_BUFFERS; }
    if (w[3] > 240) return 5;
    if (nposted < 256) { posted[nposted].conn = w[0]; posted[nposted].type = w[2]; posted[nposted].len = w[3]; memcpy(posted[nposted].data, w + 4, w[3]); nposted++; }
    if (w[2] == 1) { extern void host_vmbus(uint32_t conn, const uint8_t *m, uint32_t len); host_vmbus(w[0], (const uint8_t *)(w + 4), w[3]); }
    return 0;
  }
  if ((control & 0xffff) == HVCALL_SIGNAL_EVENT && (control & HVCALL_FAST)) {
    if (signals < 64) signalled[signals] = (uint32_t)in;
    signals++;
    extern void host_signal(uint32_t conn);
    host_signal((uint32_t)in);
    return 0;
  }
  return 2;
}
/* the host's messages: the slot, then a queue behind it (TLFS: one in the
 * slot; the next once the guest has taken it and written EOM) */
static struct hv_message queue[64];
static int qhead, qtail;
static struct hv_message *slot(void) { return msr[0x83] & 1 ? (struct hv_message *)(uintptr_t)(msr[0x83] & ~0xfffull) + HV_MSG_SINT : 0; }
static void host_deliver(void) {
  struct hv_message *s = slot();
  if (!s || s->type || qhead == qtail) return;
  *s = queue[qhead++ % 64];
  if (qhead != qtail) s->flags |= 1;     /* more waiting */
}
static void host_send(uint32_t type, const void *payload, int len) {
  struct hv_message m;
  memset(&m, 0, sizeof m);
  m.type = type; m.size = (uint8_t)len; memcpy(m.payload, payload, len);
  queue[qtail++ % 64] = m;
  struct hv_message *s = slot();
  if (s && s->type) s->flags |= 1; else host_deliver();
}

static void reset(void) {
  hyperv_forget();
  memset(msr, 0, sizeof msr); nmsr_order = 0; nposted = signals = busy_once = 0; qhead = qtail = 0; eoms = 0;
  is_hyperv = 1; old_cpuid = no_hc_msrs = 0;
}


/* ---- the played host's VMBus (W9.2) ---- */
static uint64_t clock_ms;
uint64_t hv_ms(void) { return clock_ms += 5; }      /* each look at the clock, 5 ms on */
static uint32_t g32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t g64(const uint8_t *p) { return g32(p) | (uint64_t)g32(p + 4) << 32; }
static void p32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t host_max = 5 << 16 | 2, host_conn = 7;
static uint32_t tried[16]; static int ntried;
static int contact_ok = 1;               /* InitiateContact's fields as the version wants */
static uint32_t contact_conn[16];
static const uint8_t NETVSC[16] = { 0x63, 0x51, 0x61, 0xf8, 0x3e, 0xdf, 0xc5, 0x46, 0x91, 0x3f, 0xf2, 0xd2, 0xf9, 0x65, 0xed, 0x0e };
static const uint8_t STORVSC[16] = { 0xd9, 0x63, 0x61, 0xba, 0xa1, 0x04, 0x29, 0x4d, 0xb6, 0x05, 0x72, 0xe2, 0xff, 0xb1, 0xdc, 0x7f };
struct hgpadl { uint32_t handle, relid, want, n; uint64_t pfn[600]; int done; };
static struct hgpadl gp[16]; static int ngp;
struct hchan { uint32_t relid, conn; uint8_t *out, *in; uint32_t out_size, in_size; uint8_t user[120]; int open; };
static struct hchan hc[8]; static int nhc;
static int offers_on = 1;
static int kbd_offer;                    /* W10.5's: the synthetic keyboard offered too */
static int mouse_offer;                  /* ... and the synthetic mouse */
static const uint8_t MOUSECLASS[16] = { 0x9e, 0xb6, 0xa8, 0xcf, 0x4a, 0x5b, 0xc0, 0x4c, 0xb9, 0x8b, 0x8b, 0xa1, 0xa1, 0xf3, 0xf9, 0x5a };
static const uint8_t KBDCLASS[16] = { 0x6d, 0xad, 0x12, 0xf9, 0x17, 0x2b, 0xea, 0x48, 0xbd, 0x65, 0xf9, 0x27, 0xa6, 0x1c, 0x76, 0x84 };
static void host_msg(uint32_t type, const uint8_t *body, int len) {
  uint8_t m[240];
  memset(m, 0, sizeof m);
  p32(m, type); memcpy(m + 8, body, len);
  host_send(1, m, 8 + len);
}
static void host_offer(const uint8_t *type, uint32_t relid, uint32_t conn, int dedicated) {
  uint8_t b[188];
  memset(b, 0, sizeof b);
  memcpy(b, type, 16); b[16] = (uint8_t)relid;          /* the instance: its relid */
  p32(b + 176, relid); b[180] = 0; b[181] = (uint8_t)(1 | dedicated << 1); p32(b + 184, conn);
  host_msg(CM_OFFER, b, 188);
}
void host_vmbus(uint32_t conn, const uint8_t *m, uint32_t len) {
  uint32_t t = g32(m);
  if (t == CM_INITIATE) {
    uint32_t v = g32(m + 8);
    uint8_t r[8];
    contact_conn[ntried] = conn;
    if (ntried < 16) tried[ntried++] = v;
    if (v >= 5 << 16) { if (conn != 4 || m[16] != HV_MSG_SINT) contact_ok = 0; }
    else if (conn != 1 || !g64(m + 16)) contact_ok = 0;
    if (!g64(m + 24) || !g64(m + 32) || g64(m + 24) == g64(m + 32) || (g64(m + 24) & 0xfff)) contact_ok = 0;
    memset(r, 0, sizeof r);
    r[0] = v <= host_max;                                /* version_supported */
    r[1] = 1;
    p32(r + 4, v <= host_max && v >= 5 << 16 ? host_conn : 0);
    host_msg(CM_VERSION, r, 8);
  } else if (t == CM_REQUESTOFFERS) {
    if (offers_on) {
      host_offer(NETVSC, 14, 0x100e, 1);
      host_offer(STORVSC, 15, 0x100f, 1);
      host_offer(NETVSC, 16, 0x1010, 1);
      if (kbd_offer) host_offer(KBDCLASS, 17, 0x1011, 1);
      if (mouse_offer) host_offer(MOUSECLASS, 18, 0x1012, 1);
    }
    host_msg(CM_ALLOFFERS, (const uint8_t *)"", 0);
  } else if (t == CM_GPADL_HEADER) {
    struct hgpadl *g = &gp[ngp++ % 16];
    memset(g, 0, sizeof *g);
    g->relid = g32(m + 8); g->handle = g32(m + 12);
    uint32_t buflen = m[16] | m[17] << 8;
    g->want = (buflen - 8) / 8;
    for (uint32_t k = 28; k + 8 <= len && g->n < g->want; k += 8) g->pfn[g->n++] = g64(m + k);
    if (g32(m + 20) != g->want * 4096 || g32(m + 24) != 0 || (m[18] | m[19] << 8) != 1) g->want = 0;
  } else if (t == CM_GPADL_BODY) {
    struct hgpadl *g = 0;
    for (int k = 0; k < ngp; k++) if (gp[k].handle == g32(m + 12)) g = &gp[k];
    if (g) for (uint32_t k = 16; k + 8 <= len && g->n < g->want; k += 8) g->pfn[g->n++] = g64(m + k);
  } else if (t == CM_OPEN) {
    struct hchan *c = &hc[nhc++ % 8];
    memset(c, 0, sizeof *c);
    c->relid = g32(m + 8);
    struct hgpadl *g = 0;
    for (int k = 0; k < ngp; k++) if (gp[k].handle == g32(m + 16) && gp[k].done) g = &gp[k];
    uint32_t off = g32(m + 24);
    uint8_t r[12];
    memset(r, 0, sizeof r);
    p32(r, c->relid); p32(r + 4, g32(m + 12));
    if (!g || off < 2 || g->n - off < 2) p32(r + 8, 0xc0000001);
    else {
      c->out = (uint8_t *)(uintptr_t)(g->pfn[0] << 12); c->in = (uint8_t *)(uintptr_t)(g->pfn[off] << 12);
      c->out_size = off * 4096 - 4096; c->in_size = (g->n - off) * 4096 - 4096;
      memcpy(c->user, m + 28, 120);
      c->open = 1;
    }
    host_msg(CM_OPENRESULT, r, 12);
  }
  /* a GPADL whose pages are all in: created, if they are one run */
  for (int k = 0; k < ngp; k++) {
    struct hgpadl *g = &gp[k];
    if (g->done || !g->want || g->n < g->want) continue;
    int run = 1;
    for (uint32_t j = 1; j < g->n; j++) if (g->pfn[j] != g->pfn[0] + j) run = 0;
    uint8_t r[12];
    p32(r, g->relid); p32(r + 4, g->handle); p32(r + 8, run ? 0 : 0xc0000001);
    g->done = 1;
    host_msg(CM_GPADL_CREATED, r, 12);
  }
}
/* the host's side of a ring: the packet the guest wrote (its bytes, the
 * descriptor on), or 0; one the host writes for the guest */
static uint32_t RD(uint8_t *r, int k) { return ((volatile uint32_t *)r)[k]; }
static void WR(uint8_t *r, int k, uint32_t v) { ((volatile uint32_t *)r)[k] = v; }
static int host_read(struct hchan *c, uint8_t *buf, uint64_t *trailer) {
  uint32_t w = RD(c->out, 0), r = RD(c->out, 1), avail = w >= r ? w - r : c->out_size - r + w;
  if (avail < 24) return 0;
  uint8_t *d = c->out + 4096;
  for (uint32_t k = 0; k < 16; k++) buf[k] = d[(r + k) % c->out_size];
  uint32_t len = (buf[4] | buf[5] << 8) * 8;
  for (uint32_t k = 0; k < len; k++) buf[k] = d[(r + k) % c->out_size];
  uint8_t t[8];
  for (uint32_t k = 0; k < 8; k++) t[k] = d[(r + len + k) % c->out_size];
  *trailer = g64(t);
  WR(c->out, 1, (r + len + 8) % c->out_size);
  return (int)len;
}
static int host_write(struct hchan *c, uint16_t type, uint64_t trans, const uint8_t *data, uint32_t n) {
  uint32_t len = (16 + n + 7) & ~7u, w = RD(c->in, 0), r = RD(c->in, 1), room = r > w ? r - w : c->in_size - w + r;
  if (len + 8 >= room) return 1;
  uint8_t pk[8192];
  memset(pk, 0, sizeof pk);
  pk[0] = type; pk[2] = 2; pk[4] = (uint8_t)(len / 8); pk[5] = (uint8_t)(len / 8 >> 8);
  for (int k = 0; k < 8; k++) pk[8 + k] = (uint8_t)(trans >> (8 * k));
  memcpy(pk + 16, data, n);
  uint64_t tw = (uint64_t)w << 32;
  memcpy(pk + len, &tw, 8);
  uint8_t *d = c->in + 4096;
  for (uint32_t k = 0; k < len + 8; k++) d[(w + k) % c->in_size] = pk[k];
  WR(c->in, 0, (w + len + 8) % c->in_size);
  return 0;
}
static struct hchan *hchan_of(uint32_t relid) { for (int k = 0; k < nhc; k++) if (hc[k].relid == relid) return &hc[k]; return 0; }
static void vreset(void) {
  vmbus_forget();
  ntried = 0; contact_ok = 1; ngp = 0; nhc = 0; host_max = 5 << 16 | 2; offers_on = 1;
  extern int host_auto_off(void); host_auto_off();
}
static uint8_t ring[4][4 * 4096] __attribute__((aligned(4096)));
static uint8_t big[40 * 4096] __attribute__((aligned(4096)));

static void w92(void) {
  uint8_t buf[9000], pay[4000];
  printf("test-vmbus: W9.2, VMBus (vmbus.c)\n");
  reset(); vreset();
  ok(vmbus_init() == 1, "VMBus up against a 5.2 host");
  ok(ntried == 2 && tried[0] == (5u << 16 | 3) && tried[1] == (5u << 16 | 2) && vmbus_version == (5u << 16 | 2), "... 5.3 tried first, refused; 5.2 taken");
  ok(contact_ok, "... InitiateContact: SINT2 named, on connection 4, two monitor pages, CPU 0");
  ok(nposted >= 3 && posted[nposted - 1].conn == host_conn, "... after it, messages to the connection the host said (7)");
  ok(vmbus_nchan == 3 && vmbus_find(NETVSC, 0) >= 0 && vmbus_chans[vmbus_find(NETVSC, 0)].relid == 14 &&
     vmbus_chans[vmbus_find(NETVSC, 1)].relid == 16 && vmbus_find(NETVSC, 2) < 0 && vmbus_find(STORVSC, 0) >= 0,
     "... the offers: 2 netvsc (relids 14, 16), 1 storvsc; no third netvsc");
  int ch = vmbus_find(NETVSC, 0);
  ok(vmbus_chans[ch].conn == 0x100e && vmbus_chans[ch].dedicated, "... a channel's doorbell connection and its dedicated interrupt, as offered");
  /* GPADLs */
  int before = nposted;
  uint32_t h = vmbus_gpadl(ch, big, sizeof big);
  ok(h && ngp == 1 && gp[0].n == 40 && gp[0].pfn[0] == hv_addr(big) >> 12 && nposted - before == 2,
     "a GPADL of 40 pages: a header (26 pages) and a body (14); the host has all 40, in order; created");
  before = nposted;
  uint32_t h1 = vmbus_gpadl(ch, ring[3], 4096);
  ok(h1 && h1 != h && nposted - before == 1, "... one of 1 page: a header alone, another handle");
  /* open */
  uint8_t user[120];
  for (int k = 0; k < 120; k++) user[k] = (uint8_t)(k + 1);
  ok(vmbus_open(ch, ring[0], 2 * 4096, 2 * 4096, user, 120) == 0 && vmbus_chans[ch].open, "the channel opened over 2 + 2 pages of ring");
  struct hchan *c = hchan_of(14);
  ok(c && c->open && c->out == ring[0] && c->in == ring[0] + 8192 && c->out_size == 4096 && c->in_size == 4096 && !memcmp(c->user, user, 120),
     "... the host has the rings where they are (its own starts 2 pages on), and the 120 bytes for the device");
  /* send */
  for (int k = 0; k < 100; k++) pay[k] = (uint8_t)(k * 3);
  int sig0 = signals;
  uint64_t tr;
  ok(vmbus_send(ch, VMPKT_INBAND, VMPKT_COMPLETION_REQUESTED, 0x1234, 0, 0, pay, 100) == 0, "a packet of 100 bytes sent");
  int n = host_read(c, buf, &tr);
  ok(n == 120 && buf[0] == VMPKT_INBAND && buf[2] == 2 && buf[4] == 15 && buf[6] == 1 && g64(buf + 8) == 0x1234 && !memcmp(buf + 16, pay, 100) && tr == 0,
     "... the host reads it: inband, header 2 units, 15 in all, completion asked, its transaction, the bytes, the trailer's start");
  ok(signals == sig0 + 1 && signalled[sig0] == 0x100e, "... and was told, on the channel's connection");
  WR(c->out, 2, 1);
  vmbus_send(ch, VMPKT_INBAND, 0, 1, 0, 0, pay, 8);
  ok(signals == sig0 + 1, "the host's interrupt mask set: sent, not told");
  host_read(c, buf, &tr);
  WR(c->out, 2, 0);
  /* round the end */
  int good = 1, sent = 0;
  for (int k = 0; k < 40; k++) {
    for (int j = 0; j < 600; j++) pay[j] = (uint8_t)(k + j);
    if (vmbus_send(ch, VMPKT_INBAND, 0, (uint64_t)k, 0, 0, pay, 600) != 0) { good = 0; break; }
    if (host_read(c, buf, &tr) != 616 || g64(buf + 8) != (uint64_t)k || memcmp(buf + 16, pay, 600)) good = 0;
    sent++;
  }
  ok(good && sent == 40, "40 packets of 600 bytes through a ring of 4 KB (round its end 6 times): each whole");
  /* full */
  int k = 0, r = 0;
  while (k < 20 && (r = vmbus_send(ch, VMPKT_INBAND, 0, 0, 0, 0, pay, 600)) == 0) k++;
  ok(r == 1 && k == 6 && vmbus_counts[3] == 1, "the host not reading: 6 packets fit, the 7th waits (1, ring full)");
  while (host_read(c, buf, &tr)) {}
  ok(vmbus_send(ch, VMPKT_INBAND, 0, 0, 0, 0, pay, 600) == 0, "... read: room again");
  host_read(c, buf, &tr);
  ok(vmbus_send(ch, VMPKT_INBAND, 0, 0, 0, 0, pay, 4100) == -1, "a packet bigger than the ring: refused");
  /* receive */
  ok(vmbus_recv(ch, buf, sizeof buf) == 0, "nothing from the host: nothing received");
  good = 1;
  for (int j = 0; j < 30; j++) {
    for (int i = 0; i < 500; i++) pay[i] = (uint8_t)(j * 5 + i);
    host_write(c, VMPKT_COMP, 100 + j, pay, 500);
    n = vmbus_recv(ch, buf, sizeof buf);
    if (n != 520 || buf[0] != VMPKT_COMP || g64(buf + 8) != (uint64_t)(100 + j) || memcmp(buf + 16, pay, 500)) good = 0;
  }
  ok(good, "30 packets of 500 bytes from the host, round the end: each received whole");
  host_write(c, VMPKT_INBAND, 7, pay, 900);
  host_write(c, VMPKT_INBAND, 8, pay, 20);
  ok(vmbus_recv(ch, buf, 512) == -1 && vmbus_recv(ch, buf, 512) == 40 && g64(buf + 8) == 8, "one too big for the buffer: skipped (-1), the next whole");
  WR(c->in, 3, 64);
  sig0 = signals;
  host_write(c, VMPKT_INBAND, 9, pay, 20);
  vmbus_recv(ch, buf, sizeof buf);
  ok(signals == sig0 + 1, "the host waiting for room (pending send size): told once the guest read");
  WR(c->in, 3, 0);
  /* a rescind */
  uint8_t rb[4]; p32(rb, 16);
  host_msg(CM_RESCIND, rb, 4);
  vmbus_poll();
  ok(vmbus_find(NETVSC, 1) < 0 && vmbus_find(NETVSC, 0) == ch, "a channel rescinded (16): gone; the other stays");
  /* an older host */
  reset(); vreset(); host_max = 4 << 16 | 0;
  ok(vmbus_init() == 1 && vmbus_version == (4u << 16) && ntried == 6 && contact_ok, "a 4.0 host: down to 4.0, its InitiateContact with an interrupt page on connection 1");
  ok(posted[nposted - 1].conn == 1, "... then messages on connection 1");
  reset(); vreset(); host_max = 2 << 16;
  ok(vmbus_init() == -1 && strstr(vmbus_why, "none of our versions"), "a host older than 3.0: refused, said why");
  reset(); vreset(); is_hyperv = 0;
  ok(vmbus_init() == 0, "no Hyper-V: no VMBus");
}

/* ---- the played host's netvsc (W9.3) ---- */
extern const struct netcard netvsc_card;
extern u8 netvsc_mac[6];
extern unsigned long long netvsc_counts[CARD_NCOUNTS];
extern const char *netvsc_why;
void netvsc_forget(void);
u32 netvsc_link(void);
static uint32_t host_nvsp_max = 0x60001, nvsp_tried[8], n_nvsp, h_mtu, h_ndis, h_filter, h_rndis[8], n_rndis;
static uint8_t *h_recv; static uint32_t h_recv_bytes, h_recv_at;
static uint8_t h_frames[40][1600]; static int h_flen[40], n_hframes;
static int h_hold, n_held; static uint64_t held[64];
static int comps_seen, short_nvsp; static uint64_t comp_trans[64];
static const uint8_t HMAC[6] = { 0x00, 0x15, 0x5d, 0xc4, 0x01, 0x02 };
static int host_write2(struct hchan *c, uint16_t type, uint64_t trans, const uint8_t *ex, uint32_t elen, const uint8_t *data, uint32_t n) {
  uint32_t hl = 16 + elen, len = (hl + n + 7) & ~7u, w = RD(c->in, 0), r = RD(c->in, 1), room = r > w ? r - w : c->in_size - w + r;
  if (len + 8 >= room) return 1;
  uint8_t pk[8192];
  memset(pk, 0, sizeof pk);
  pk[0] = type; pk[2] = (uint8_t)(hl / 8); pk[4] = (uint8_t)(len / 8); pk[5] = (uint8_t)(len / 8 >> 8);
  for (int k = 0; k < 8; k++) pk[8 + k] = (uint8_t)(trans >> (8 * k));
  memcpy(pk + 16, ex, elen); memcpy(pk + hl, data, n);
  uint64_t tw = (uint64_t)w << 32;
  memcpy(pk + len, &tw, 8);
  uint8_t *d = c->in + 4096;
  for (uint32_t k = 0; k < len + 8; k++) d[(w + k) % c->in_size] = pk[k];
  WR(c->in, 0, (w + len + 8) % c->in_size);
  return 0;
}
static void host_comp(struct hchan *c, uint64_t trans, const uint8_t *nvsp, uint32_t n) { host_write2(c, VMPKT_COMP, trans, 0, 0, nvsp, n); }
/* RNDIS messages to the guest: into the receive buffer, then one transfer-page packet naming them */
static uint64_t xfer_trans = 0x7000;
static void host_rndis_out(struct hchan *c, uint8_t **msgs, uint32_t *lens, int n, uint32_t kind, int bad) {
  uint8_t ex[8 + 8 * 8], nv[16];
  memset(ex, 0, sizeof ex);
  ex[0] = 0xfe; ex[1] = 0xca;                          /* the receive buffer's ID */
  p32(ex + 4, (uint32_t)n);
  for (int k = 0; k < n; k++) {
    if (h_recv_at + lens[k] > h_recv_bytes) h_recv_at = 0;
    memcpy(h_recv + h_recv_at, msgs[k], lens[k]);
    p32(ex + 8 + 8 * k, lens[k]); p32(ex + 12 + 8 * k, bad && k == 0 ? h_recv_bytes + 64 : h_recv_at);
    h_recv_at += (lens[k] + 2047) & ~2047u;
  }
  memset(nv, 0, sizeof nv); p32(nv, 107); p32(nv + 4, kind);
  host_write2(c, VMPKT_XFER_PAGES, xfer_trans++, ex, 8 + 8 * (uint32_t)n, nv, 16);
}
static void host_rndis_one(struct hchan *c, const uint8_t *m, uint32_t len) {
  uint8_t *ms[1] = { (uint8_t *)m }; uint32_t ls[1] = { len };
  host_rndis_out(c, ms, ls, 1, 1, 0);
}
static void host_rndis_in(struct hchan *c, const uint8_t *m, uint32_t n, uint32_t kind) {
  uint32_t t = g32(m), id = g32(m + 8);
  uint8_t r[64];
  memset(r, 0, sizeof r);
  if (n_rndis < 8 && t != 1) h_rndis[n_rndis++] = t;
  if (t == 1 && kind == 0) {                           /* a frame */
    uint32_t off = 8 + g32(m + 8), dl = g32(m + 12);
    if (n_hframes < 40 && off + dl <= n) { memcpy(h_frames[n_hframes], m + off, dl); h_flen[n_hframes++] = (int)dl; }
  } else if (t == 2) {
    p32(r, 0x80000002); p32(r + 4, 52); p32(r + 8, id); p32(r + 12, 0); p32(r + 16, 1); p32(r + 24, 1); p32(r + 36, 0x4000);
    host_rndis_one(c, r, 52);
  } else if (t == 4 && g32(m + 12) == 0x01010101) {
    p32(r, 0x80000004); p32(r + 4, 30); p32(r + 8, id); p32(r + 12, 0); p32(r + 16, 6); p32(r + 20, 16); memcpy(r + 24, HMAC, 6);
    host_rndis_one(c, r, 30);
  } else if (t == 5 && g32(m + 12) == 0x0001010e) {
    h_filter = g32(m + 8 + g32(m + 20));
    p32(r, 0x80000005); p32(r + 4, 16); p32(r + 8, id); p32(r + 12, 0);
    host_rndis_one(c, r, 16);
  }
}
static void host_process(struct hchan *c) {
  uint8_t buf[9000]; uint64_t tr; int n;
  while ((n = host_read(c, buf, &tr)) > 0) {
    uint32_t type = buf[0] | buf[1] << 8, off = (buf[2] | buf[3] << 8) * 8;
    uint64_t trans = g64(buf + 8);
    const uint8_t *nv = buf + off;
    uint32_t t = g32(nv);
    uint8_t r[16];
    memset(r, 0, sizeof r);
    /* NVSP's messages at the union's whole size, 40 bytes, as Hyper-V is sent them */
    if (n - (int)off < 40) { short_nvsp++; continue; }
    if (type == VMPKT_COMP) { if (comps_seen < 64) comp_trans[comps_seen] = trans; comps_seen++; continue; }
    if (type == VMPKT_INBAND && t == 1) {
      uint32_t v = g32(nv + 4);
      if (n_nvsp < 8) nvsp_tried[n_nvsp++] = v;
      p32(r, 2); p32(r + 4, v); p32(r + 12, v <= host_nvsp_max ? 1 : 2);
      host_comp(c, trans, r, 16);
    } else if (type == VMPKT_INBAND && t == 125) h_mtu = g32(nv + 4);
    else if (type == VMPKT_INBAND && t == 100) h_ndis = g32(nv + 4) << 16 | g32(nv + 8);
    else if (type == VMPKT_INBAND && t == 101) {
      struct hgpadl *g = 0;
      for (int k = 0; k < ngp; k++) if (gp[k].handle == g32(nv + 4) && gp[k].done) g = &gp[k];
      uint8_t q[28]; memset(q, 0, sizeof q);
      p32(q, 102);
      if (g && (nv[8] | nv[9] << 8) == 0xcafe) {
        h_recv = (uint8_t *)(uintptr_t)(g->pfn[0] << 12); h_recv_bytes = g->n * 4096; h_recv_at = 0;
        p32(q + 4, 1); p32(q + 8, 1); p32(q + 16, 2048); p32(q + 20, h_recv_bytes / 2048); p32(q + 24, h_recv_bytes);
      } else p32(q + 4, 2);
      host_comp(c, trans, q, 28);
    } else if (type == VMPKT_GPA_DIRECT && t == 107) {
      uint32_t ranges = g32(buf + 20);
      if (ranges == 1) {
        uint32_t bc = g32(buf + 24), bo = g32(buf + 28);
        uint8_t *m = (uint8_t *)(uintptr_t)(g64(buf + 32) << 12) + bo;
        host_rndis_in(c, m, bc, g32(nv + 4));
      }
      p32(r, 108); p32(r + 4, 1);
      if (h_hold) { if (n_held < 64) held[n_held++] = trans; }
      else host_comp(c, trans, r, 8);
    }
  }
}
static int host_auto;                    /* W9.3's: the host reads its ring when told */
static int s_auto;                       /* W10.4's: the storvsc host reads its ring when told */
static int k_auto;                       /* W10.5's: the keyboard's host */
static void host_kbd(struct hchan *c);
static int m_auto;                       /* ... the mouse's */
static void host_mouse(struct hchan *c);
static void host_vstor(struct hchan *c);
void host_signal(uint32_t conn) {
  struct hchan *c = hchan_of(14);
  if (host_auto && conn == 0x100e && c && c->open) host_process(c);
  struct hchan *s = hchan_of(15);
  if (s_auto && conn == 0x100f && s && s->open) host_vstor(s);
  struct hchan *k = hchan_of(17);
  if (k_auto && conn == 0x1011 && k && k->open) host_kbd(k);
  struct hchan *mo = hchan_of(18);
  if (m_auto && conn == 0x1012 && mo && mo->open) host_mouse(mo);
}
static void host_release(void) {
  struct hchan *c = hchan_of(14);
  uint8_t r[8]; p32(r, 108); p32(r + 4, 1);
  for (int k = 0; k < n_held; k++) host_comp(c, held[k], r, 8);
  n_held = 0;
}
static uint8_t *frame_msg(uint8_t *m, const uint8_t *f, uint32_t n) {
  memset(m, 0, 44);
  p32(m, 1); p32(m + 4, 44 + n); p32(m + 8, 36); p32(m + 12, n); memcpy(m + 44, f, n);
  return m;
}
static uint8_t got_f[8][1600]; static uint32_t got_n[8]; static int n_got;
static void take_frame(const u8 *f, u32 n) { if (n_got < 8 && n <= 1600) { memcpy(got_f[n_got], f, n); got_n[n_got] = n; } n_got++; }
/* the router's way: a frame answered from inside the poll (ARP, DHCP) */
static int answered_in_poll;
static void answer_frame(const u8 *f, u32 n) { take_frame(f, n); if (netvsc_card.send(f, n) == 0) answered_in_poll++; }
int host_auto_off(void) { s_auto = k_auto = m_auto = 0; return host_auto = 0; }
static void nreset(void) {
  netvsc_forget(); vreset(); host_auto = 1;
  host_nvsp_max = 0x60001; n_nvsp = 0; short_nvsp = 0; h_mtu = h_ndis = h_filter = 0; n_rndis = 0; n_hframes = 0; h_hold = n_held = 0; comps_seen = 0; n_got = 0;
}

static void w93(void) {
  printf("test-vmbus: W9.3, netvsc (netvsc.c)\n");
  reset(); nreset();
  const char *d = netvsc_card.init();
  ok(d && strstr(d, "netvsc") && strstr(d, "MAC 00:15:5d:c4:01:02") && strstr(d, "VMBus 5.2") && strstr(d, "NVSP 6.1"),
     d ? d : netvsc_why);
  ok(!memcmp(netvsc_mac, HMAC, 6) && netvsc_card.mac == netvsc_mac, "... its MAC, the host's (RNDIS's permanent address)");
  ok(n_nvsp == 1 && nvsp_tried[0] == 0x60001 && h_mtu == 1514 && h_ndis == (6u << 16 | 30), "... NVSP 6.1 at once; NDIS's config (1514) and version 6.30");
  ok(h_recv && h_recv_bytes == 512 * 4096, "... the receive buffer: 2 MB, a GPADL of 512 pages");
  ok(short_nvsp == 0, "... every NVSP message 40 bytes (the union's size)");
  ok(n_rndis == 3 && h_rndis[0] == 2 && h_rndis[1] == 4 && h_rndis[2] == 5 && h_filter == (1 | 4 | 8),
     "... RNDIS: initialized, the MAC asked, the filter set (directed, all-multicast, broadcast)");
  /* a frame out */
  uint8_t f[1514];
  for (int k = 0; k < 60; k++) f[k] = (uint8_t)(k * 11);
  ok(netvsc_card.send(f, 60) == 0 && n_hframes == 1 && h_flen[0] == 60 && !memcmp(h_frames[0], f, 60), "a frame of 60 bytes sent: the host has it whole (an RNDIS packet, by its page)");
  for (int k = 0; k < 1514; k++) f[k] = (uint8_t)(k * 13);
  ok(netvsc_card.send(f, 1514) == 0 && n_hframes == 2 && h_flen[1] == 1514 && !memcmp(h_frames[1], f, 1514), "... one of 1514: whole");
  ok(netvsc_card.send(f, 1515) == -1 && netvsc_card.send(f, 13) == -1, "... 1515 and 13 bytes: refused");
  /* frames in: three in one transfer-page packet */
  struct hchan *c = hchan_of(14);
  static uint8_t m0[1600], m1[1600], m2[1600];
  uint8_t a[100], b[1000], e[1514];
  for (int k = 0; k < 100; k++) a[k] = (uint8_t)k;
  for (int k = 0; k < 1000; k++) b[k] = (uint8_t)(k ^ 0x5a);
  for (int k = 0; k < 1514; k++) e[k] = (uint8_t)(k * 7);
  uint8_t *ms[3] = { frame_msg(m0, a, 100), frame_msg(m1, b, 1000), frame_msg(m2, e, 1514) };
  uint32_t ls[3] = { 144, 1044, 1558 };
  int comps = comps_seen;
  host_rndis_out(c, ms, ls, 3, 0, 0);
  ok(netvsc_card.waiting(), "the host's packet waiting: waiting() says so");
  n_got = 0;
  int got = netvsc_card.poll(take_frame);
  ok(got == 3 && n_got == 3 && got_n[0] == 100 && !memcmp(got_f[0], a, 100) && got_n[1] == 1000 && !memcmp(got_f[1], b, 1000) && got_n[2] == 1514 && !memcmp(got_f[2], e, 1514),
     "... three frames in one transfer-page packet: polled, in order, each whole");
  host_process(c);
  ok(comps_seen == comps + 1 && comp_trans[comps] == xfer_trans - 1, "... and the packet completed, its transaction: the host may use the room again");
  ok(!netvsc_card.waiting(), "... nothing waiting after");
  /* answered from inside the poll, as the router answers ARP and DHCP */
  int hf = n_hframes;
  uint8_t *ms2[1] = { frame_msg(m0, a, 100) }; uint32_t ls2[1] = { 144 };
  host_rndis_out(c, ms2, ls2, 1, 0, 0);
  n_got = 0; answered_in_poll = 0;
  ok(netvsc_card.poll(answer_frame) == 1 && answered_in_poll == 1 && n_hframes == hf + 1 && !memcmp(h_frames[hf], a, 100),
     "a frame answered from inside the poll (the router's ARP and DHCP): sent, the poll not waited for (Cyron's hang)");
  /* the slots out */
  h_hold = 1;
  int k = 0;
  while (k < 40 && netvsc_card.send(f, 60) == 0) k++;
  ok(k == 32 && netvsc_counts[CARD_TXFULL] == 1, "the host completing nothing: 32 frames out, the 33rd refused (txfull)");
  h_hold = 0; host_release();
  netvsc_card.poll(take_frame);
  ok(netvsc_card.send(f, 60) == 0, "... completed: a frame goes again");
  /* promiscuous */
  netvsc_card.promisc(1);
  ok(h_filter == (1 | 4 | 8 | 0x20), "promiscuous (bridged): the filter adds it");
  netvsc_card.promisc(0);
  ok(h_filter == (1 | 4 | 8), "... and back");
  /* the link */
  uint8_t ind[20]; memset(ind, 0, sizeof ind);
  p32(ind, 7); p32(ind + 4, 20); p32(ind + 8, 0x4001000c);
  host_rndis_one(c, ind, 20);
  netvsc_card.poll(take_frame);
  ok(!netvsc_link() && netvsc_card.send(f, 60) == -1, "the host says the link went down: frames refused");
  p32(ind + 8, 0x4001000b);
  host_rndis_one(c, ind, 20);
  netvsc_card.poll(take_frame);
  ok(netvsc_link() && netvsc_card.send(f, 60) == 0, "... up again: they go");
  /* a range outside the receive buffer */
  unsigned long long bad = netvsc_counts[CARD_RXBAD];
  comps = comps_seen;
  uint8_t *ms1[1] = { frame_msg(m0, a, 100) }; uint32_t ls1[1] = { 144 };
  host_rndis_out(c, ms1, ls1, 1, 0, 1);
  n_got = 0;
  netvsc_card.poll(take_frame);
  host_process(c);
  ok(n_got == 0 && netvsc_counts[CARD_RXBAD] == bad + 1 && comps_seen == comps + 1, "a range past the receive buffer: not read (rxbad), still completed");
  char line[600];
  ok(netvsc_card.info(line, sizeof line) > 0 && strstr(line, "card netvsc rx 4 tx "), "the card line: card netvsc rx 4 tx ...");
  /* older hosts */
  reset(); nreset(); host_nvsp_max = 0x50000;
  ok(netvsc_card.init() && n_nvsp == 3 && nvsp_tried[2] == 0x50000 && h_ndis == (6u << 16 | 30), "a host of NVSP 5: 6.1 and 6 refused, 5 taken; NDIS 6.30");
  reset(); nreset(); host_nvsp_max = 0x40000;
  ok(netvsc_card.init() && nvsp_tried[n_nvsp - 1] == 0x40000 && h_ndis == (6u << 16 | 1), "a host of NVSP 4: NDIS 6.1");
  reset(); nreset(); offers_on = 0;
  ok(!netvsc_card.init() && strstr(netvsc_why, "no synthetic network adapter"), "Hyper-V offering no netvsc: no card, said why");
  reset(); nreset(); is_hyperv = 0;
  ok(!netvsc_card.init(), "not Hyper-V: no card");
}

/* ---- the played host's storvsc (W10.4) ---- */
extern int storvsc_init(void (*)(const char *));
extern void storvsc_disks(blkdev **, int *, int);
extern int storvsc_ncd(void);
extern void *storvsc_cd(int, u32 *, const char **);
extern int storvsc_cd_rd(void *, u32, u32, u8 *);
extern const char *storvsc_why;
extern unsigned long long storvsc_counts[4];
void storvsc_forget(void);
static uint32_t s_max = 0x0602, s_tried[8], n_stried, s_maxxfer = 0x10000;
static int s_short, s_long, s_agreed, s_ua, s_syncs, s_cmds, s_badlba, s_badsense;
static uint32_t s_cmdlen[64];
static uint8_t s_disk[8 << 20], s_cd[1 << 20];
static char s_said[2000];
static void s_say(const char *t) { strncat(s_said, t, sizeof s_said - strlen(s_said) - 1); }
static uint32_t sbe(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void sput_be(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static void host_vstor(struct hchan *c) {
  uint8_t buf[9000]; uint64_t tr; int n;
  while ((n = host_read(c, buf, &tr)) > 0) {
    uint32_t type = buf[0] | buf[1] << 8, off = (buf[2] | buf[3] << 8) * 8, len = (uint32_t)n - off;
    uint64_t trans = g64(buf + 8);
    uint8_t p[64], *s = p + 12;
    /* the packet's size: 48 before a version of Windows 8 or later is agreed, 64 after */
    uint32_t want = s_agreed >= 0x0501 ? 64 : 48;
    if (len < want) s_short++;
    if (len > want + 7) s_long++;
    memset(p, 0, sizeof p);
    memcpy(p, buf + off, len < 64 ? len : 64);
    uint32_t op = g32(p);
    uint8_t r[64];
    memset(r, 0, sizeof r);
    p32(r, 1);                                             /* COMPLETE_IO */
    if (op == 9) {
      uint32_t v = p[12] | p[13] << 8;
      if (n_stried < 8) s_tried[n_stried++] = v;
      p32(r + 8, v <= s_max ? 0 : 0xc0000001);
      if (v <= s_max) s_agreed = (int)v;
    } else if (op == 10) {
      p32(r + 12 + 12, s_maxxfer);
    } else if (op == 7 || op == 8) {
    } else if (op == 3) {
      uint8_t *rs = r + 12, *cdb = s + 16;
      int lun = s[7];
      uint32_t dlen = g32(s + 12);
      uint8_t *data = 0;
      if (type == VMPKT_GPA_DIRECT && g32(buf + 20) == 1) data = (uint8_t *)(uintptr_t)(g64(buf + 32) << 12) + g32(buf + 28);
      if ((s_agreed >= 0x0501 ? 0x14 : 0x12) != s[9]) s_badsense++;
      memcpy(rs, s, 16);
      rs[2] = 1; rs[3] = 0;
      uint32_t moved = 0;
      if (s_cmds < 64) s_cmdlen[s_cmds] = dlen;
      s_cmds++;
      if (lun == 0 && s_ua && cdb[0] != 0x12) {           /* UNIT ATTENTION, once */
        s_ua = 0; rs[2] = 0x84; rs[3] = 2; rs[16] = 0x70; rs[16 + 2] = 6;
      } else if (cdb[0] == 0x12) {                         /* INQUIRY */
        if (lun > 3) { rs[2] = 0x22; }
        else {
          uint8_t q[36];
          memset(q, ' ', 36);
          q[0] = lun == 1 ? 5 : lun == 3 ? 0x7f : 0; q[4] = 31;
          memcpy(q + 8, "Msft    ", 8); memcpy(q + 16, "Virtual Disk", 12);
          if (data) memcpy(data, q, dlen < 36 ? dlen : 36);
          moved = dlen < 36 ? dlen : 36;
        }
      } else if (cdb[0] == 0x25) {                         /* READ CAPACITY(10) */
        uint32_t last = lun == 1 ? sizeof s_cd / 2048 - 1 : lun == 2 ? 1000 : sizeof s_disk / 512 - 1;
        uint32_t bl = lun == 1 ? 2048 : lun == 2 ? 4096 : 512;
        sput_be(data, last); sput_be(data + 4, bl); moved = 8;
      } else if (cdb[0] == 0x28 || cdb[0] == 0x2A) {       /* READ(10), WRITE(10) */
        uint32_t lba = sbe(cdb + 2), cnt = cdb[7] << 8 | cdb[8], bs = lun == 1 ? 2048 : 512;
        uint8_t *m = lun == 1 ? s_cd : s_disk;
        uint32_t size = lun == 1 ? sizeof s_cd : sizeof s_disk;
        if ((uint64_t)(lba + cnt) * bs > size || cnt * bs != dlen || !data || s[10] != (cdb[0] == 0x28 ? 1 : 0)) { s_badlba++; rs[2] = 4; rs[3] = 2; }
        else {
          if (cdb[0] == 0x28) memcpy(data, m + (size_t)lba * bs, dlen); else memcpy(m + (size_t)lba * bs, data, dlen);
          moved = dlen;
        }
      } else if (cdb[0] == 0x35) { s_syncs++; }
      else if (cdb[0] == 0) { }
      p32(rs + 12, moved);
    }
    host_write2(c, VMPKT_COMP, trans, 0, 0, r, s_agreed >= 0x0501 ? 64 : 48);
  }
}
static void sreset(void) {
  storvsc_forget(); vreset(); s_auto = 1;
  s_max = 0x0602; n_stried = 0; s_maxxfer = 0x10000; s_short = s_long = s_agreed = 0; s_ua = 1; s_syncs = s_cmds = s_badlba = s_badsense = 0;
  s_said[0] = 0;
}
static void w104(void) {
  printf("test-vmbus: W10.4, storvsc (storvsc.c)\n");
  reset(); sreset();
  for (size_t k = 0; k < sizeof s_cd; k++) s_cd[k] = (uint8_t)(k * 31 + (k >> 11));
  { int r = storvsc_init(s_say);
    ok(r == 1 && strstr(storvsc_why, "vstor 6.2, 1 disk, 1 DVD drive"), storvsc_why); }
  ok(n_stried == 1 && s_tried[0] == 0x0602, "... vstor 6.2 at once (Windows 10's)");
  ok(s_short == 0 && s_long == 0, "... the packets 48 bytes until the version, 64 after (Windows 8's extension)");
  ok(strstr(s_said, "LUN 0: a disk, 8 MB") && strstr(s_said, "LUN 1: a DVD drive, 1 MB on it"), "... LUN 0 a disk of 8 MB, LUN 1 a DVD drive with a disc of 1 MB");
  ok(strstr(s_said, "LUN 2: a disk not used (its sectors not 512 bytes)") && !strstr(s_said, "LUN 3"), "... LUN 2's 4 KB sectors refused, LUN 3 (no device: qualifier 3) and on not listed");
  ok(s_badsense == 0, "... every SRB's sense length the version's (20 bytes)");
  blkdev *b[8]; int nb = 0;
  storvsc_disks(b, &nb, 8);
  ok(nb == 1 && b[0]->sectors == 16384 && strstr(b[0]->what, "Hyper-V SCSI LUN 0, Virtual Disk"), "the disk: a block device of 16384 sectors, its model");
  static uint8_t w[300 * 512], rd[300 * 512];
  for (int k = 0; k < (int)sizeof w; k++) w[k] = (uint8_t)(k * 7 + 3);
  int c0 = s_cmds;
  ok(b[0]->rw(b[0], 1, 100, 300, w) == 0 && !memcmp(s_disk + 100 * 512, w, sizeof w), "300 sectors written at 100: the host's disk has them");
  ok(s_cmds - c0 == 3 && s_cmdlen[c0] == 65536 && s_cmdlen[c0 + 2] == 44 * 512, "... in 3 commands of at most 64 KB (128 + 128 + 44 sectors)");
  ok(b[0]->rw(b[0], 0, 100, 300, rd) == 0 && !memcmp(rd, w, sizeof w), "... read back: the same");
  ok(storvsc_counts[2] == 1, "... the first command's UNIT ATTENTION: asked again, once");
  ok(b[0]->rw(b[0], 0, 16380, 5, rd) == -1 && b[0]->rw(b[0], 0, 16384, 1, rd) == -1 && s_badlba == 0, "past the disk's end: refused, never sent");
  ok(b[0]->flush(b[0]) == 0 && s_syncs == 1, "flush: SYNCHRONIZE CACHE");
  u32 blocks; const char *what;
  ok(storvsc_ncd() == 1, "one DVD drive");
  void *cd = storvsc_cd(0, &blocks, &what);
  ok(blocks == 512 && !strcmp(what, "Hyper-V's DVD, LUN 1"), "... 512 blocks of 2048 bytes, its name");
  static uint8_t cdb[40 * 2048];
  c0 = s_cmds;
  ok(storvsc_cd_rd(cd, 10, 40, cdb) == 0 && !memcmp(cdb, s_cd + 10 * 2048, sizeof cdb) && s_cmds - c0 == 2, "40 blocks read from the disc at 10: the same, in 2 commands (32 + 8)");
  /* an older host */
  reset(); sreset(); s_max = 0x0402; s_maxxfer = 0x8000;
  ok(storvsc_init(s_say) == 1 && n_stried == 4 && s_tried[3] == 0x0402 && strstr(storvsc_why, "vstor 4.2"), "a host of vstor 4.2 (Windows 7's): 6.2, 6.0, 5.1 refused, 4.2 taken");
  ok(s_short == 0 && s_long == 0 && s_badsense == 0, "... every packet 48 bytes, the sense 18 (no Windows 8 extension)");
  nb = 0; storvsc_disks(b, &nb, 8);
  c0 = s_cmds;
  ok(nb == 1 && b[0]->rw(b[0], 0, 0, 100, rd) == 0 && s_cmds - c0 == 2 && s_cmdlen[c0] == 0x8000, "... its 32 KB a transfer kept to (100 sectors: 64 + 36)");
  reset(); sreset(); offers_on = 0;
  ok(storvsc_init(s_say) == 0 && strstr(storvsc_why, "no synthetic SCSI controller"), "Hyper-V offering no storvsc: nothing, said why");
  reset(); sreset(); is_hyperv = 0;
  ok(storvsc_init(s_say) == 0, "not Hyper-V: nothing");
}

/* ---- the played host's synthetic keyboard (W10.5) ---- */
extern int hvkbd_init(void), hvkbd_poll(void), hvkbd_on;
extern const char *hvkbd_why;
extern void (*hvkbd_sink)(u8);
extern unsigned long long hvkbd_keys, hvkbd_packets[4], hvkbd_unicode;
void hvkbd_forget(void);
static int k_refuse, k_mute, k_reqs, k_reqflags; static uint32_t k_reqver;
static uint8_t k_got[64]; static int n_kgot;
static void k_take(u8 sc) { if (n_kgot < 64) k_got[n_kgot++] = sc; }
static void host_kbd(struct hchan *c) {
  uint8_t buf[512]; uint64_t tr; int n;
  while ((n = host_read(c, buf, &tr)) > 0) {
    uint32_t off = (buf[2] | buf[3] << 8) * 8;
    if (g32(buf + off) != 1) continue;
    k_reqs++; k_reqver = g32(buf + off + 4); k_reqflags = buf[6] | buf[7] << 8;
    if (k_mute) continue;
    uint8_t r[8];
    p32(r, 2); p32(r + 4, k_refuse ? 0 : 1);
    host_write2(c, VMPKT_INBAND, 0, 0, 0, r, 8);
  }
}
/* a keystroke from the host: CODE, INFO (1 unicode, 2 break, 4 E0, 8 E1) */
static void k_key(struct hchan *c, uint32_t code, uint32_t info) {
  uint8_t m[12];
  memset(m, 0, sizeof m);
  p32(m, 3); m[4] = (uint8_t)code; m[5] = (uint8_t)(code >> 8); p32(m + 8, info);
  host_write2(c, VMPKT_INBAND, 0, 0, 0, m, 12);
}
static void kreset(void) {
  hvkbd_forget(); vreset(); k_auto = 1; k_refuse = k_mute = 0; k_reqs = k_reqflags = 0; k_reqver = 0; n_kgot = 0;
  kbd_offer = 1; hvkbd_sink = k_take;
}
static void w105(void) {
  printf("test-vmbus: W10.5, the synthetic keyboard (hvkbd.c)\n");
  reset(); kreset();
  { int r = hvkbd_init();
    ok(r == 1 && hvkbd_on && strstr(hvkbd_why, "synthetic keyboard (hvkbd), version 1.0"), hvkbd_why); }
  ok(k_reqs == 1 && k_reqver == 0x00010000 && (k_reqflags & 1), "... its protocol asked once: version 1.0, a completion asked for");
  struct hchan *c = hchan_of(17);
  n_kgot = 0;
  k_key(c, 0x1e, 0); k_key(c, 0x1e, 2);
  ok(hvkbd_poll() == 2 && n_kgot == 2 && k_got[0] == 0x1e && k_got[1] == 0x9e, "A pressed and let go: 1e, 9e (set 1, 0x80 a release)");
  n_kgot = 0;
  k_key(c, 0x4d, 4); k_key(c, 0x4d, 4 | 2);
  ok(hvkbd_poll() == 2 && n_kgot == 4 && k_got[0] == 0xe0 && k_got[1] == 0x4d && k_got[2] == 0xe0 && k_got[3] == 0xcd, "the right arrow (E0's): e0 4d, e0 cd");
  n_kgot = 0;
  k_key(c, 0x1d, 8);
  ok(hvkbd_poll() == 1 && n_kgot == 2 && k_got[0] == 0xe1 && k_got[1] == 0x1d, "Pause's first (E1's): e1 1d");
  n_kgot = 0;
  k_key(c, 'x', 1); k_key(c, 'x', 1 | 2); k_key(c, 0x1c, 0);
  ok(hvkbd_poll() == 3 && n_kgot == 3 && k_got[0] == 0x2d && k_got[1] == 0xad && k_got[2] == 0x1c,
     "a character (Unicode) x: its key pressed and let go, 2d ad; its release let be; Enter after it: 1c");
  n_kgot = 0;
  k_key(c, 'A', 1); k_key(c, '?', 1);
  ok(hvkbd_poll() == 2 && n_kgot == 8 && k_got[0] == 0x2a && k_got[1] == 0x1e && k_got[2] == 0x9e && k_got[3] == 0xaa
     && k_got[4] == 0x2a && k_got[5] == 0x35 && k_got[6] == 0xb5 && k_got[7] == 0xaa, "... A and ?: Shift around each (2a 1e 9e aa, 2a 35 b5 aa)");
  n_kgot = 0;
  k_key(c, 0x263a, 1); k_key(c, ' ', 1); k_key(c, '\n', 1);
  ok(hvkbd_poll() == 3 && n_kgot == 4 && k_got[0] == 0x39 && k_got[2] == 0x1c, "... one outside ASCII let be; space and Enter as keys");
  ok(hvkbd_keys == 11 && hvkbd_packets[3] == 13 && hvkbd_unicode == 7 && hvkbd_packets[2] == 1, "... counted: 13 keystrokes, 7 of them characters, 11 given on; the protocol's answer");
  ok(hvkbd_poll() == 0, "nothing waiting: nothing taken");
  reset(); kreset(); k_refuse = 1;
  ok(hvkbd_init() == -1 && !hvkbd_on && strstr(hvkbd_why, "refused"), "the host refusing version 1.0: no keyboard, said why");
  reset(); kreset(); k_mute = 1;
  ok(hvkbd_init() == -1 && strstr(hvkbd_why, "no answer"), "the host never answering: no keyboard, said why");
  reset(); kreset(); kbd_offer = 0;
  ok(hvkbd_init() == 0 && strstr(hvkbd_why, "no synthetic keyboard"), "Hyper-V offering no keyboard: none, said why");
  reset(); kreset(); is_hyperv = 0;
  ok(hvkbd_init() == 0, "not Hyper-V: none");
  kbd_offer = 0;
}

/* ---- the played host's synthetic mouse (W10, the mouse) ---- */
extern int hvmouse_init(void), hvmouse_poll(void), hvmouse_on, hvmouse_layout_read;
extern int hvmouse_take(int *, int *, int *, int *);
extern const char *hvmouse_why;
extern unsigned long long hvmouse_reports;
void hvmouse_forget(void);
int hvmouse_layout(int *v);
static int m_refuse, m_mute, m_noinfo, m_reqs, m_acks, m_reqflags; static uint32_t m_reqver;
static const uint8_t *m_desc; static uint32_t m_desc_len;
/* Hyper-V's own: 5 buttons and padding, X and Y absolute 0-32767, a wheel */
static const uint8_t HV_DESC[] = { 0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,0x05,0x09,0x19,0x01,0x29,0x05,0x15,0x00,0x25,0x01,
  0x95,0x05,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x03,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,0x26,0xff,0x7f,0x95,0x02,
  0x75,0x10,0x81,0x02,0x05,0x01,0x09,0x38,0x15,0x81,0x25,0x7f,0x75,0x08,0x95,0x01,0x81,0x06,0xc0,0xc0 };
/* another: report 2, 3 buttons and padding, X and Y of 12 bits (0-4095), no wheel */
static const uint8_t ID_DESC[] = { 0x05,0x01,0x09,0x02,0xa1,0x01,0x85,0x02,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,0x95,0x03,0x75,0x01,0x81,0x02,
  0x95,0x01,0x75,0x05,0x81,0x01,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x00,0x26,0xff,0x0f,0x75,0x0c,0x95,0x02,0x81,0x02,0xc0 };
/* one with no X: the layout assumed */
static const uint8_t BAD_DESC[] = { 0x05,0x01,0x09,0x02,0xa1,0x01,0x05,0x09,0x19,0x01,0x29,0x03,0x95,0x03,0x75,0x01,0x81,0x02,0xc0 };
/* a synthetic HID message to the guest: TYPE, BODY of N, in a pipe's header */
static void m_send(struct hchan *c, uint32_t type, const uint8_t *body, uint32_t n) {
  uint8_t b[512];
  p32(b, 1); p32(b + 4, 8 + n); p32(b + 8, type); p32(b + 12, n); memcpy(b + 16, body, n);
  host_write2(c, VMPKT_INBAND, 0, 0, 0, b, 16 + n);
}
static void m_info(struct hchan *c) {
  uint8_t b[300];
  memset(b, 0, sizeof b);
  p32(b, 32); b[4] = 0x5e; b[5] = 0x04; b[6] = 0x21; b[7] = 0x06;       /* hv_input_dev_info: size, vendor, product */
  uint8_t *hd = b + 32;                                                 /* the HID descriptor, then the report's */
  hd[0] = 9; hd[1] = 0x21; hd[2] = 0x01; hd[3] = 0x01; hd[4] = 0; hd[5] = 1; hd[6] = 0x22; hd[7] = (uint8_t)m_desc_len; hd[8] = (uint8_t)(m_desc_len >> 8);
  memcpy(hd + 9, m_desc, m_desc_len);
  m_send(c, 2, b, 32 + 9 + m_desc_len);
}
static void host_mouse(struct hchan *c) {
  uint8_t buf[512]; uint64_t tr; int n;
  while ((n = host_read(c, buf, &tr)) > 0) {
    uint32_t off = (buf[2] | buf[3] << 8) * 8;
    if (g32(buf + off) != 1) continue;                                  /* a pipe's data */
    uint32_t t = g32(buf + off + 8);
    if (t == 0) {                                                       /* the protocol asked */
      m_reqs++; m_reqver = g32(buf + off + 16); m_reqflags = buf[6] | buf[7] << 8;
      if (m_mute) continue;
      uint8_t r[5]; p32(r, m_reqver); r[4] = m_refuse ? 0 : 1;
      m_send(c, 1, r, 5);
      if (!m_refuse && !m_noinfo) m_info(c);
    } else if (t == 3 && g32(buf + off + 12) == 1) m_acks++;
  }
}
/* a report: the buttons byte, X, Y, the wheel (Hyper-V's layout) */
static void m_report(struct hchan *c, int b, int x, int y, int w) {
  uint8_t r[6] = { (uint8_t)b, (uint8_t)x, (uint8_t)(x >> 8), (uint8_t)y, (uint8_t)(y >> 8), (uint8_t)w };
  m_send(c, 4, r, 6);
}
static void mreset(const uint8_t *d, uint32_t n) {
  hvmouse_forget(); vreset(); m_auto = 1; m_refuse = m_mute = m_noinfo = 0; m_reqs = m_acks = m_reqflags = 0; m_reqver = 0;
  m_desc = d; m_desc_len = n; mouse_offer = 1;
}
static void w106(void) {
  int x, y, b, z, v[10];
  printf("test-vmbus: the synthetic mouse (hvmouse.c)\n");
  reset(); mreset(HV_DESC, sizeof HV_DESC);
  { int r = hvmouse_init();
    ok(r == 1 && hvmouse_on && hvmouse_layout_read && strstr(hvmouse_why, "synthetic mouse (hvmouse), version 2.0"), hvmouse_why); }
  ok(m_reqs == 1 && m_reqver == 0x00020000 && (m_reqflags & 1), "... its protocol asked once: version 2.0, a completion asked for");
  ok(m_acks == 1, "... the device's information acknowledged");
  hvmouse_layout(v);
  ok(!v[0] && v[1] == 0 && v[2] == 5 && v[3] == 8 && v[4] == 16 && v[5] == 24 && v[6] == 16 && v[7] == 40 && v[8] == 8 && v[9] == 32767,
     "... its report's layout read from the descriptor: 5 buttons, X at bit 8 and Y at 24 (16 bits, 0-32767), the wheel at 40");
  struct hchan *c = hchan_of(18);
  ok(!hvmouse_take(&x, &y, &b, &z), "no report yet: nothing to take");
  m_report(c, 1, 16384, 8192, 0);
  ok(hvmouse_poll() == 1 && hvmouse_take(&x, &y, &b, &z) && x == 32768 && y == 16384 && b == 1 && z == 0,
     "a report: X 16384 and Y 8192 of 32767, the left button: 32768 and 16384 of 65535, the display's left");
  ok(!hvmouse_take(&x, &y, &b, &z), "... taken: nothing new after");
  m_report(c, 2, 32767, 0, 0); hvmouse_poll(); hvmouse_take(&x, &y, &b, &z);
  int right = b, ex = x, ey = y;
  m_report(c, 4, 0, 32767, 0); hvmouse_poll(); hvmouse_take(&x, &y, &b, &z);
  ok(right == 4 && b == 2 && ex == 65535 && ey == 0 && x == 0 && y == 65535, "the right button the display's 4, the middle its 2; the corners 0 and 65535");
  m_report(c, 0, 100, 100, 1); m_report(c, 0, 200, 200, 1); m_report(c, 0, 300, 300, 0xff);
  ok(hvmouse_poll() == 3 && hvmouse_take(&x, &y, &b, &z) && z == 1 && x == 300 * 65535 / 32767, "three reports before a take: the last place, the wheel's clicks summed (+1 +1 -1)");
  ok(hvmouse_reports == 6, "... six reports counted");
  /* a report ID and 12-bit axes */
  reset(); mreset(ID_DESC, sizeof ID_DESC);
  ok(hvmouse_init() == 1 && hvmouse_layout_read, "a descriptor with report 2 and 12-bit X and Y: taken");
  hvmouse_layout(v);
  ok(v[0] == 2 && v[1] == 8 && v[2] == 3 && v[3] == 16 && v[4] == 12 && v[5] == 28 && v[6] == 12 && v[8] == 0 && v[9] == 4095,
     "... its layout: report 2, 3 buttons at bit 8, X at 16 and Y at 28 (12 bits, 0-4095), no wheel");
  c = hchan_of(18);
  { uint8_t r[5] = { 2, 1, 0xff, 0xff, 0x7f };                         /* X 4095, Y 2047, the left button */
    m_send(c, 4, r, 5); hvmouse_poll();
    ok(hvmouse_take(&x, &y, &b, &z) && x == 65535 && y == 2047 * 65535 / 4095 && b == 1, "... a report 2: X 4095 the right edge, Y 2047 the middle, the left button");
    r[0] = 3; m_send(c, 4, r, 5); hvmouse_poll();
    ok(!hvmouse_take(&x, &y, &b, &z), "... a report 3 (not the pointer's) let be"); }
  reset(); mreset(BAD_DESC, sizeof BAD_DESC);
  ok(hvmouse_init() == 1 && !hvmouse_layout_read && strstr(hvmouse_why, "layout assumed"), "a descriptor with no X: Hyper-V's layout assumed, said so");
  reset(); mreset(HV_DESC, sizeof HV_DESC); m_refuse = 1;
  ok(hvmouse_init() == -1 && strstr(hvmouse_why, "refused"), "the host refusing 2.0: no mouse, said why");
  reset(); mreset(HV_DESC, sizeof HV_DESC); m_noinfo = 1;
  ok(hvmouse_init() == -1 && strstr(hvmouse_why, "information never came"), "no device information: no mouse, said why");
  reset(); mreset(HV_DESC, sizeof HV_DESC); m_mute = 1;
  ok(hvmouse_init() == -1 && strstr(hvmouse_why, "no answer"), "the host never answering: no mouse, said why");
  reset(); mreset(HV_DESC, sizeof HV_DESC); mouse_offer = 0;
  ok(hvmouse_init() == 0 && strstr(hvmouse_why, "no synthetic mouse"), "Hyper-V offering no mouse: none, said why");
  reset(); mreset(HV_DESC, sizeof HV_DESC); is_hyperv = 0;
  ok(hvmouse_init() == 0, "not Hyper-V: none");
  mouse_offer = 0;
}

int main(void) {
  char m[100];
  printf("test-vmbus: c4pc's Hyper-V side against a played Hyper-V (W9.1: hyperv.c)\n");
  reset(); is_hyperv = 0;
  ok(hyperv_init() == 0 && !hyperv_on && nmsr_order == 0, "no hypervisor (CPUID 1's bit 31 clear): not Hyper-V, no MSR written");
  reset(); old_cpuid = 1;
  ok(hyperv_init() == -1 && strstr(hyperv_why, "too old") && nmsr_order == 0, "Hyper-V whose CPUID stops at 0x40000002: refused, said why, nothing written");
  reset(); no_hc_msrs = 1;
  ok(hyperv_init() == -1 && strstr(hyperv_why, "hypercall") && nmsr_order == 0, "Hyper-V without the hypercall MSRs: refused, said why");
  reset();
  ok(hyperv_init() == 1 && hyperv_on, "Hyper-V: found, set up");
  ok(nmsr_order >= 2 && msr_order[0] == 0 && msr_order[1] == 1, "... the guest OS ID written before the hypercall page");
  ok((msr[0] >> 63) == 1, "... the guest OS ID says an open-source OS (bit 63)");
  ok((msr[1] & 1) && !(msr[1] & 0xffe), "... the hypercall page enabled, page-aligned");
  ok((msr[0x83] & 1) && (msr[0x82] & 1) && !(msr[0x83] & 0xffe) && !(msr[0x82] & 0xffe) && msr[0x83] != msr[0x82],
     "... the SynIC's message and event pages: two pages, aligned, enabled");
  ok((msr[0x92] & 0xff) == HV_VECTOR && (msr[0x92] & (1u << 17)) && !(msr[0x92] & (1u << 16)), "... SINT2 at vector 241, auto-EOI, not masked");
  ok(msr[0x80] & 1, "... the SynIC on (SCONTROL)");
  { int was = nmsr_order;
    ok(was == 6 && hyperv_init() == 1 && nmsr_order == was, "... 6 MSRs written; asked again: the same answer, nothing written again"); }
  /* posting */
  for (int k = 0; k < 50; k++) m[k] = (char)(k * 7);
  ok(hyperv_post(4, 14, m, 50) == 0 && nposted == 1 && posted[0].conn == 4 && posted[0].type == 14 && posted[0].len == 50 && !memcmp(posted[0].data, m, 50),
     "a message posted (HvPostMessage): the host has it whole, its connection and type");
  busy_once = 3;
  ok(hyperv_post(4, 3, m, 0) == 0 && nposted == 2, "... the host's buffers full 3 times: tried again, and it went");
  ok(hyperv_post(4, 3, m, 241) != 0 && nposted == 2, "... 241 bytes (past the 240 a message holds): refused, nothing posted");
  ok(hyperv_signal(13) == 0 && signals == 1 && signalled[0] == 13, "a channel's doorbell (HvSignalEvent, fast): its connection");
  /* reading */
  ok(hyperv_msg() == 0, "nothing from the host: no message");
  host_send(15, "one", 3); host_send(1, "two", 3); host_send(4, "three", 5);
  const struct hv_message *h = hyperv_msg();
  ok(h && h->type == 15 && h->size == 3 && !memcmp(h->payload, "one", 3) && (h->flags & 1), "the host's 3 messages: the first in SINT2's slot, saying more wait");
  hyperv_msg_done();
  h = hyperv_msg();
  ok(eoms == 1 && h && h->type == 1 && !memcmp(h->payload, "two", 3), "... taken, EOM written: the second");
  hyperv_msg_done();
  h = hyperv_msg();
  ok(eoms == 2 && h && h->type == 4 && !(h->flags & 1), "... the third, the last (no more waiting)");
  hyperv_msg_done();
  ok(eoms == 2 && hyperv_msg() == 0, "... taken: no EOM (none waited), and the slot is empty");
  ok(hyperv_counts[0] == 2 && hyperv_counts[1] == 3 && hyperv_counts[2] == 1 && hyperv_counts[3] == 1, "the counts: 2 posted, 3 read, 1 refused, 1 signal");
  w92();
  w93();
  w104();
  w105();
  w106();
  printf("test-vmbus: %d ok, %s\n", oks, fail ? "FAILED" : "passed");
  return fail ? 1 : 0;
}
