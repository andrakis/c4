/* hvmouse.c -- Hyper-V's synthetic mouse (a Generation 2 VM's pointer, which
 * has no 8042): its VMBus channel (vmbus.c), the synthetic HID protocol in
 * the channel's packets, each message in a pipe's header: the protocol
 * asked (2.0), the device's information and HID report descriptor taken and
 * acknowledged, then input reports -- an absolute pointer, its buttons and
 * wheel. The report's layout is read from the descriptor (its buttons, X, Y
 * and wheel, their sizes and the report's ID); where that cannot be read,
 * Hyper-V's own layout is assumed. Polled from the tick (pc.c's isr), the
 * latest state kept: screen.c's mouse_poll takes it to the display, as it
 * takes VirtualBox's absolute pointer. From the published synthetic HID
 * protocol (Linux's hid-hyperv.c follows the same). */
#include "../c4pc.h"
#include "hyperv.h"
#include "vmbus.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

/* the mouse's class: cfa8b69e-5b4a-4cc0-b98b-8ba1a1f3f95a, as the wire has it */
static const u8 HVMOUSE_TYPE[16] = { 0x9e, 0xb6, 0xa8, 0xcf, 0x4a, 0x5b, 0xc0, 0x4c, 0xb9, 0x8b, 0x8b, 0xa1, 0xa1, 0xf3, 0xf9, 0x5a };

enum {
  RING_OUT = 8 * HV_PAGE, RING_IN = 8 * HV_PAGE,
  PIPE_DATA = 1,
  /* synthetic HID's messages */
  H_PROTOCOL_REQUEST = 0, H_PROTOCOL_RESPONSE = 1, H_DEVICE_INFO = 2, H_DEVICE_INFO_ACK = 3, H_INPUT_REPORT = 4,
  VERSION = 2 << 16 | 0,
};

static u8 ring[RING_OUT + RING_IN] __attribute__((aligned(HV_PAGE)));
static u8 pk[2048];
static int ch = -1, answered, approved, got_info, done, result;

int hvmouse_on;
const char *hvmouse_why = "no Hyper-V synthetic mouse";
/* the latest state: X and Y 0-65535 across the screen, the buttons (the
 * display's: 1 left, 2 middle, 4 right), the wheel's clicks not yet taken;
 * news: set by a report, cleared by hvmouse_take */
static volatile u32 m_x, m_y, m_b;
static volatile int m_wheel, m_news;
unsigned long long hvmouse_reports, hvmouse_packets[5];

/* the report's layout: bit offsets and sizes (0 none), X's and Y's largest */
static struct { int id, b_at, b_n, x_at, x_n, y_at, y_n, w_at, w_n; u32 x_max, y_max; } L;
int hvmouse_layout_read;                 /* 1 the descriptor's, 0 Hyper-V's assumed */

static u32 get16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2) << 16; }
static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* Hyper-V's mouse: 5 buttons and 3 bits' padding, X and Y absolute 16 bits
 * (0-32767), a wheel of 8 */
static void layout_default(void) {
  memset(&L, 0, sizeof L);
  L.b_at = 0; L.b_n = 5; L.x_at = 8; L.x_n = 16; L.y_at = 24; L.y_n = 16; L.w_at = 40; L.w_n = 8;
  L.x_max = L.y_max = 32767;
}
/* the report descriptor's input items: where the buttons, X, Y and the
 * wheel are. 1 if X and Y were found */
static int layout_parse(const u8 *d, u32 n) {
  u32 page = 0, rsize = 0, rcount = 0, at = 0, k = 0, nu = 0, umin = 0, umax = 0;
  i32 lmax = 0;
  u32 usages[16];
  int x = 0, y = 0;
  memset(&L, 0, sizeof L);
  while (k < n) {
    u8 b = d[k++];
    if (b == 0xFE) { if (k + 1 < n) k += 2 + d[k]; continue; }   /* a long item */
    u32 sz = b & 3; if (sz == 3) sz = 4;
    if (k + sz > n) break;
    u32 v = 0; for (u32 j = 0; j < sz; j++) v |= (u32)d[k + j] << (8 * j);
    i32 sv = sz == 1 ? (i32)(signed char)v : sz == 2 ? (i32)(short)v : (i32)v;
    k += sz;
    u32 type = (b >> 2) & 3, tag = b >> 4;
    if (type == 1) {                                       /* global */
      if (tag == 0) page = v;
      else if (tag == 2) lmax = sv;
      else if (tag == 7) rsize = v;
      else if (tag == 8) { if (!L.id) L.id = (int)v; else if (L.id != (int)v) break; at = 8; }   /* the first report's alone */
      else if (tag == 9) rcount = v;
    } else if (type == 2) {                                /* local */
      if (tag == 0 && nu < 16) usages[nu++] = v;
      else if (tag == 1) umin = v;
      else if (tag == 2) umax = v;
    } else if (type == 0) {                                /* main */
      if (tag == 8) {                                      /* input */
        int constant = v & 1;
        if (!constant && page == 9 && !L.b_n) { L.b_at = (int)at; L.b_n = (int)(rcount < 8 ? rcount : 8); }
        else if (!constant && page == 1) {
          for (u32 j = 0; j < rcount; j++) {
            u32 u = j < nu ? usages[j] : nu ? usages[nu - 1] : umin + j;
            if (umax && !nu && umin + j > umax) break;
            int pos = (int)(at + j * rsize);
            if (u == 0x30 && !x) { L.x_at = pos; L.x_n = (int)rsize; L.x_max = (u32)lmax; x = 1; }
            else if (u == 0x31 && !y) { L.y_at = pos; L.y_n = (int)rsize; L.y_max = (u32)lmax; y = 1; }
            else if (u == 0x38 && !L.w_n) { L.w_at = pos; L.w_n = (int)rsize; }
          }
        }
        at += rsize * rcount;
      }
      nu = umin = umax = 0;                                /* a main item ends the locals */
    }
  }
  if (!x || !y || L.x_n > 32 || L.y_n > 32 || !L.x_max || !L.y_max) return 0;
  return 1;
}
/* N bits at bit AT of the report R (LEN bytes), unsigned */
static u32 bits(const u8 *r, u32 len, int at, int n) {
  u32 v = 0;
  for (int j = 0; j < n; j++) { int p = at + j; if ((u32)(p >> 3) < len && (r[p >> 3] >> (p & 7) & 1)) v |= 1u << j; }
  return v;
}
/* an input report: the state now */
static void report(const u8 *r, u32 len) {
  if (L.id) { if (!len || r[0] != L.id) return; }
  u32 x = bits(r, len, L.x_at, L.x_n), y = bits(r, len, L.y_at, L.y_n);
  if (x > L.x_max) x = L.x_max;
  if (y > L.y_max) y = L.y_max;
  u32 hb = L.b_n ? bits(r, len, L.b_at, L.b_n) : 0;
  /* left, right, middle (HID's 1, 2, 3) to the display's left, middle, right */
  m_b = (hb & 1) | (hb & 4 ? 2 : 0) | (hb & 2 ? 4 : 0);
  m_x = (u32)((uint64_t)x * 65535 / L.x_max); m_y = (u32)((uint64_t)y * 65535 / L.y_max);
  if (L.w_n) { u32 w = bits(r, len, L.w_at, L.w_n); int sw = (int)(w << (32 - L.w_n)) >> (32 - L.w_n); m_wheel += sw; }
  hvmouse_reports++;
  m_news = 1;
}
/* one packet from the host */
static void packet_in(const u8 *p, int n) {
  u32 off = get16(p + 2) * 8;
  if (n < 16 || off + 16 > (u32)n) return;
  const u8 *pipe = p + off;
  u32 plen = get32(pipe + 4);
  if (get32(pipe) != PIPE_DATA || plen + 8 > (u32)n - off || plen < 8) return;
  const u8 *m = pipe + 8;
  u32 t = get32(m), size = get32(m + 4);
  if (size + 8 > plen) return;
  hvmouse_packets[t <= 4 ? t : 0]++;
  if (t == H_PROTOCOL_RESPONSE && size >= 5) { approved = m[12]; answered = 1; }
  else if (t == H_DEVICE_INFO && size >= 32 + 9) {
    const u8 *hd = m + 8 + 32;                           /* past hv_input_dev_info: the HID descriptor */
    u32 dl = hd[0], rl = get16(hd + 7);
    hvmouse_layout_read = dl >= 9 && 32 + dl + rl <= size && layout_parse(hd + dl, rl);
    if (!hvmouse_layout_read) layout_default();
    got_info = 1;
  } else if (t == H_INPUT_REPORT && got_info) report(m + 8, size);
}
/* what the host sent, taken: how many packets */
int hvmouse_poll(void) {
  int n, k = 0;
  if (ch < 0) return 0;
  while (k < 32 && (n = vmbus_recv(ch, pk, sizeof pk)) != 0) { k++; if (n > 0) packet_in(pk, n); }
  return k;
}
/* the state, if a report came since the last take: 1 (X and Y 0-65535,
 * the display's buttons, the wheel's clicks since), else 0 */
int hvmouse_take(int *x, int *y, int *b, int *wheel) {
  if (!m_news) return 0;
  m_news = 0;
  *x = (int)m_x; *y = (int)m_y; *b = (int)m_b; *wheel = m_wheel; m_wheel = 0;
  return 1;
}
int hvmouse_pending(void) { return m_news; }
/* the state as it is, nothing taken (pc.c's line about it) */
void hvmouse_peek(int *x, int *y, int *b) { *x = (int)m_x; *y = (int)m_y; *b = (int)m_b; }

/* a message to the host: TYPE and its SIZE bytes of BODY, in a pipe's header */
static int msg(u32 type, const u8 *body, u32 size) {
  u8 b[64];
  if (size > sizeof b - 16) return -1;
  put32(b, PIPE_DATA); put32(b + 4, 8 + size);
  put32(b + 8, type); put32(b + 12, size);
  memcpy(b + 16, body, size);
  return vmbus_send(ch, VMPKT_INBAND, VMPKT_COMPLETION_REQUESTED, 0x6d73 + type, 0, 0, b, 16 + size);
}
/* the mouse up: 1, 0 not Hyper-V or none offered, -1 failed (hvmouse_why) */
int hvmouse_init(void) {
  u8 v[4], ack[1] = { 0 };
  int r;
  if (done) return result;
  done = 1;
  if ((r = vmbus_init()) <= 0) { if (r < 0) hvmouse_why = vmbus_why; return result = 0; }
  if ((ch = vmbus_find(HVMOUSE_TYPE, 0)) < 0) { hvmouse_why = "Hyper-V, but no synthetic mouse offered"; return result = 0; }
  if (vmbus_open(ch, ring, RING_OUT, RING_IN, 0, 0)) { ch = -1; hvmouse_why = "hvmouse: its channel would not open"; return result = -1; }
  answered = approved = got_info = 0;
  put32(v, VERSION);
  if (msg(H_PROTOCOL_REQUEST, v, 4)) { ch = -1; hvmouse_why = "hvmouse: the request was not sent"; return result = -1; }
  uint64_t t0 = hv_ms();
  while ((!answered || (approved && !got_info)) && hv_ms() - t0 < 3000) hvmouse_poll();
  if (!answered) { ch = -1; hvmouse_why = "hvmouse: no answer to the protocol's request"; return result = -1; }
  if (!approved) { ch = -1; hvmouse_why = "hvmouse: the host refused version 2.0"; return result = -1; }
  if (!got_info) { ch = -1; hvmouse_why = "hvmouse: the device's information never came"; return result = -1; }
  if (msg(H_DEVICE_INFO_ACK, ack, 1)) { ch = -1; hvmouse_why = "hvmouse: the device's information was not acknowledged"; return result = -1; }
  hvmouse_on = 1;
  hvmouse_why = hvmouse_layout_read ? "Hyper-V's synthetic mouse (hvmouse), version 2.0, an absolute pointer"
                                    : "Hyper-V's synthetic mouse (hvmouse), version 2.0, an absolute pointer (its report's layout assumed)";
  return result = 1;
}
#ifdef HV_PLAYED
void hvmouse_forget(void) {
  ch = -1; answered = approved = got_info = done = result = hvmouse_on = 0; m_news = m_wheel = 0; m_x = m_y = m_b = 0;
  hvmouse_reports = 0; memset(hvmouse_packets, 0, sizeof hvmouse_packets); hvmouse_layout_read = 0;
  hvmouse_why = "no Hyper-V synthetic mouse";
}
int hvmouse_layout(int *v) { v[0] = L.id; v[1] = L.b_at; v[2] = L.b_n; v[3] = L.x_at; v[4] = L.x_n; v[5] = L.y_at; v[6] = L.y_n; v[7] = L.w_at; v[8] = L.w_n; v[9] = (int)L.x_max; return 0; }
#endif
