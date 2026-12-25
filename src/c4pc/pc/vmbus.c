/* vmbus.c -- Hyper-V's VMBus, the guest's side (plan-hvweb W9.2, vmbus.h).
 * Messages go to the host with HvPostMessage and come back in SINT2's slot
 * (hyperv.c); a channel's packets go through two rings in pages of ours the
 * host maps (a GPADL). Messages are built byte by byte at the offsets the
 * protocol gives, little-endian, so nothing depends on a compiler's layout. */
#include "vmbus.h"
#include "hyperv.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

struct vmbus_chan vmbus_chans[VMBUS_MAXCHAN];
int vmbus_nchan;
uint32_t vmbus_version;
const char *vmbus_why = "";
unsigned long long vmbus_counts[6];

static uint32_t msg_conn = 1;          /* the host's message connection: 1, or what 5.0 and later say */
static uint32_t next_gpadl = 0xe1e10;
static uint8_t monitor1[HV_PAGE] __attribute__((aligned(HV_PAGE)));
static uint8_t monitor2[HV_PAGE] __attribute__((aligned(HV_PAGE)));
static uint8_t intr_page[HV_PAGE] __attribute__((aligned(HV_PAGE)));   /* before 5.0 */

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }
static uint32_t get16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

/* ---- channel messages ---- */
static uint8_t got[CM_UNLOAD_RESPONSE + 1][HV_MSG_PAYLOAD];
static int have[CM_UNLOAD_RESPONSE + 1];

static int post(uint8_t *m, int len, uint32_t type) {
  put32(m, type); put32(m + 4, 0);
  return hyperv_post(msg_conn, 1, m, (uint32_t)len) ? -1 : 0;
}
static int chan_of(uint32_t relid) {
  for (int k = 0; k < vmbus_nchan; k++) if (vmbus_chans[k].relid == relid) return k;
  return -1;
}
void vmbus_poll(void) {
  const struct hv_message *h;
  while ((h = hyperv_msg())) {
    const uint8_t *p = h->payload;
    uint32_t t = h->size >= 8 ? get32(p) : 0;
    vmbus_counts[5]++;
    if (t == CM_OFFER && h->size >= 196 && vmbus_nchan < VMBUS_MAXCHAN) {
      int k = chan_of(get32(p + 184));
      struct vmbus_chan *c = &vmbus_chans[k >= 0 ? k : vmbus_nchan++];
      memset(c, 0, sizeof *c);
      memcpy(c->type, p + 8, 16); memcpy(c->inst, p + 24, 16);
      c->relid = get32(p + 184); c->monitor = p[188]; c->dedicated = (p[189] >> 1) & 1;
      c->conn = get32(p + 192);
    } else if (t == CM_RESCIND && h->size >= 12) {
      int k = chan_of(get32(p + 8));
      if (k >= 0) vmbus_chans[k].gone = 1;
    } else if (t && t <= CM_UNLOAD_RESPONSE) {
      memcpy(got[t], p, h->size);
      have[t] = 1;
    }
    hyperv_msg_done();
  }
}
/* message TYPE from the host within MS (whose word at OFF is V, if OFF): 1, or 0 */
static int wait_for(uint32_t type, int off, uint32_t v, uint32_t ms) {
  uint64_t t0 = hv_ms();
  do {
    vmbus_poll();
    if (have[type] && (!off || get32(got[type] + off) == v)) return 1;
  } while (hv_ms() - t0 < ms);
  return 0;
}

static int done, result;
#ifdef HV_PLAYED
/* the played host's tests start again (test-vmbus.c) */
void vmbus_forget(void) {
  done = result = 0; vmbus_nchan = 0; vmbus_version = 0; vmbus_why = ""; msg_conn = 1;
  memset(vmbus_chans, 0, sizeof vmbus_chans); memset(have, 0, sizeof have); memset(vmbus_counts, 0, sizeof vmbus_counts);
}
#endif
int vmbus_init(void) {
  /* the newest first; 5.0 and later name SINT2 instead of an interrupt page */
  static const uint32_t versions[] = { 5 << 16 | 3, 5 << 16 | 2, 5 << 16 | 1, 5 << 16 | 0, 4 << 16 | 1, 4 << 16 | 0, 3 << 16 | 0 };
  uint8_t m[48];
  int r;
  if (done) return result;
  done = 1;
  if ((r = hyperv_init()) <= 0) { vmbus_why = hyperv_why; return result = r; }
  for (unsigned k = 0; k < sizeof versions / sizeof versions[0]; k++) {
    uint32_t v = versions[k];
    memset(m, 0, sizeof m);
    put32(m + 8, v);
    put32(m + 12, 0);                                  /* CPU 0: the SynIC's is set up there */
    if (v >= 5 << 16) { m[16] = HV_MSG_SINT; msg_conn = 4; }
    else { put64(m + 16, hv_addr(intr_page)); msg_conn = 1; }
    put64(m + 24, hv_addr(monitor1));
    put64(m + 32, hv_addr(monitor2));
    have[CM_VERSION] = 0;
    if (post(m, 40, CM_INITIATE) < 0) { vmbus_why = "VMBus: the host took no message"; return result = -1; }
    if (!wait_for(CM_VERSION, 0, 0, 2000)) { vmbus_why = "VMBus: no answer to InitiateContact"; return result = -1; }
    if (got[CM_VERSION][8]) {
      vmbus_version = v;
      if (v >= 5 << 16 && get32(got[CM_VERSION] + 12)) msg_conn = get32(got[CM_VERSION] + 12);
      break;
    }
  }
  if (!vmbus_version) { vmbus_why = "VMBus: the host took none of our versions (3.0-5.3)"; return result = -1; }
  /* every channel it offers */
  have[CM_ALLOFFERS] = 0;
  memset(m, 0, 8);
  if (post(m, 8, CM_REQUESTOFFERS) < 0 || !wait_for(CM_ALLOFFERS, 0, 0, 5000)) { vmbus_why = "VMBus: the offers never all came"; return result = -1; }
  return result = 1;
}

int vmbus_find(const uint8_t *type, int nth) {
  for (int k = 0; k < vmbus_nchan; k++)
    if (!vmbus_chans[k].gone && !memcmp(vmbus_chans[k].type, type, 16) && nth-- == 0) return k;
  return -1;
}

/* ---- GPADLs: a header with what pages fit, then bodies ---- */
uint32_t vmbus_gpadl(int ch, const void *buf, uint32_t bytes) {
  enum { HEAD_PFNS = (HV_MSG_PAYLOAD - 28) / 8, BODY_PFNS = (HV_MSG_PAYLOAD - 16) / 8 };
  uint8_t m[HV_MSG_PAYLOAD];
  uint32_t pages = (bytes + HV_PAGE - 1) / HV_PAGE, h = next_gpadl++, k = 0, n, msgno = 0;
  uint64_t pfn0 = hv_addr(buf) >> 12;
  struct vmbus_chan *c = &vmbus_chans[ch];
  n = pages < HEAD_PFNS ? pages : HEAD_PFNS;
  memset(m, 0, sizeof m);
  put32(m + 8, c->relid); put32(m + 12, h);
  put16(m + 16, 8 + pages * 8);                       /* the range's bytes: its count, offset and pages */
  put16(m + 18, 1);
  put32(m + 20, pages * HV_PAGE); put32(m + 24, 0);
  for (; k < n; k++) put64(m + 28 + 8 * k, pfn0 + k);
  have[CM_GPADL_CREATED] = 0;
  if (post(m, 28 + 8 * (int)n, CM_GPADL_HEADER) < 0) return 0;
  while (k < pages) {
    n = pages - k < BODY_PFNS ? pages - k : BODY_PFNS;
    memset(m, 0, sizeof m);
    put32(m + 8, msgno++); put32(m + 12, h);
    for (uint32_t j = 0; j < n; j++) put64(m + 16 + 8 * j, pfn0 + k + j);
    if (post(m, 16 + 8 * (int)n, CM_GPADL_BODY) < 0) return 0;
    k += n;
  }
  if (!wait_for(CM_GPADL_CREATED, 12, h, 5000) || get32(got[CM_GPADL_CREATED] + 16)) return 0;
  return h;
}

/* ---- a channel opened ---- */
int vmbus_open(int ch, void *ring, uint32_t out, uint32_t in, const void *user, int ulen) {
  struct vmbus_chan *c = &vmbus_chans[ch];
  uint8_t m[148];
  if (ch < 0 || ch >= vmbus_nchan || c->gone || out < 2 * HV_PAGE || in < 2 * HV_PAGE || (out | in) % HV_PAGE || ulen > 120) return -1;
  memset(ring, 0, out + in);
  c->out = (uint8_t *)ring; c->in = (uint8_t *)ring + out;
  c->out_size = out - HV_PAGE; c->in_size = in - HV_PAGE;
  if (!(c->gpadl = vmbus_gpadl(ch, ring, out + in))) return -1;
  memset(m, 0, sizeof m);
  put32(m + 8, c->relid); put32(m + 12, c->relid);    /* openid: its relid, as an answer's key */
  put32(m + 16, c->gpadl); put32(m + 20, 0);
  put32(m + 24, out / HV_PAGE);                       /* the host's ring starts there */
  if (ulen) memcpy(m + 28, user, (size_t)ulen);
  have[CM_OPENRESULT] = 0;
  if (post(m, 148, CM_OPEN) < 0 || !wait_for(CM_OPENRESULT, 8, c->relid, 5000) || get32(got[CM_OPENRESULT] + 16)) return -1;
  c->open = 1;
  return 0;
}

/* ---- the rings: each a header (write index, read index, interrupt mask,
 * pending send size) and its data; a packet is its bytes, 8-aligned, then a
 * word of the write index it started at ---- */
#define RW(r) ((volatile uint32_t *)(r))
static void ring_copy_in(uint8_t *data, uint32_t size, uint32_t at, const void *src, uint32_t n) {
  uint32_t first = size - at < n ? size - at : n;
  memcpy(data + at, src, first);
  if (n > first) memcpy(data, (const uint8_t *)src + first, n - first);
}
static void ring_copy_out(const uint8_t *data, uint32_t size, uint32_t at, void *dst, uint32_t n) {
  uint32_t first = size - at < n ? size - at : n;
  memcpy(dst, data + at, first);
  if (n > first) memcpy((uint8_t *)dst + first, data, n - first);
}
int vmbus_send(int ch, uint16_t type, uint16_t flags, uint64_t trans, const void *extra, uint32_t elen, const void *data, uint32_t dlen) {
  struct vmbus_chan *c = &vmbus_chans[ch];
  uint8_t hd[16], pad[8] = { 0 }, tail[8];
  uint32_t hlen = 16 + elen, len = (hlen + dlen + 7) & ~7u, total = len + 8, w, r, room;
  if (ch < 0 || ch >= vmbus_nchan || !c->open || c->gone || (hlen & 7)) return -1;
  if (total >= c->out_size) return -1;
  w = RW(c->out)[0]; r = RW(c->out)[1];
  room = r > w ? r - w : c->out_size - w + r;
  if (total >= room) { vmbus_counts[3]++; return 1; }  /* never full: write == read means empty */
  put16(hd, type); put16(hd + 2, hlen / 8); put16(hd + 4, len / 8); put16(hd + 6, flags); put64(hd + 8, trans);
  uint8_t *d = c->out + HV_PAGE;
  uint32_t at = w;
  ring_copy_in(d, c->out_size, at, hd, 16); at = (at + 16) % c->out_size;
  if (elen) { ring_copy_in(d, c->out_size, at, extra, elen); at = (at + elen) % c->out_size; }
  if (dlen) { ring_copy_in(d, c->out_size, at, data, dlen); at = (at + dlen) % c->out_size; }
  if (len > hlen + dlen) { ring_copy_in(d, c->out_size, at, pad, len - hlen - dlen); at = (at + len - hlen - dlen) % c->out_size; }
  put64(tail, (uint64_t)w << 32);
  ring_copy_in(d, c->out_size, at, tail, 8); at = (at + 8) % c->out_size;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  RW(c->out)[0] = at;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  vmbus_counts[0]++;
  /* the host told when it is not reading already */
  if (!RW(c->out)[2]) { vmbus_counts[2]++; hyperv_signal(c->conn); }
  return 0;
}
int vmbus_recv(int ch, void *buf, uint32_t max) {
  struct vmbus_chan *c = &vmbus_chans[ch];
  uint8_t hd[16];
  uint32_t w, r, avail, len;
  if (ch < 0 || ch >= vmbus_nchan || !c->open) return 0;
  w = RW(c->in)[0]; r = RW(c->in)[1];
  avail = w >= r ? w - r : c->in_size - r + w;
  if (avail < 16 + 8) return 0;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  ring_copy_out(c->in + HV_PAGE, c->in_size, r, hd, 16);
  len = get16(hd + 4) * 8;
  if (len < 16 || len + 8 > avail) {               /* not a packet: everything there dropped */
    vmbus_counts[4]++;
    RW(c->in)[1] = w;
    return 0;
  }
  int got_len = (int)len;
  if (len <= max) ring_copy_out(c->in + HV_PAGE, c->in_size, r, buf, len);
  else { vmbus_counts[4]++; got_len = -1; }
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  RW(c->in)[1] = (r + len + 8) % c->in_size;
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  vmbus_counts[1]++;
  /* the host waiting for room to write: told there is some now */
  if (RW(c->in)[3]) { vmbus_counts[2]++; hyperv_signal(c->conn); }
  return got_len;
}
