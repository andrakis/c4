/* hvkbd.c -- Hyper-V's synthetic keyboard (plan-hvweb W10.5,
 * ~/gate/plans/plan-hvweb-w10.md): a Generation 2 VM's keyboard, which has
 * no 8042. Its VMBus channel (vmbus.c), a protocol request (version 1.0)
 * and the host's answer, then the host's keystrokes: each a scancode of set
 * 1 and whether it was E0's or E1's and a release, given on as the 8042's
 * bytes would be (hvkbd_sink, pc.c's: E1 or E0 first, then the code, with
 * 0x80 for a release). Polled: the local APIC's tick (pc.c's isr) calls
 * hvkbd_poll. From the published synthetic keyboard protocol (Linux's
 * hyperv-keyboard.c follows the same). */
#include "../c4pc.h"
#include "hyperv.h"
#include "vmbus.h"
#include "../clib.h"     /* not <string.h>: a fortified one (Ubuntu gcc's _FORTIFY_SOURCE) calls __memcpy_chk, which the bare libc has not */

/* the keyboard's class: f912ad6d-2b17-48ea-bd65-f927a61c7684, as the wire has it */
static const u8 HVKBD_TYPE[16] = { 0x6d, 0xad, 0x12, 0xf9, 0x17, 0x2b, 0xea, 0x48, 0xbd, 0x65, 0xf9, 0x27, 0xa6, 0x1c, 0x76, 0x84 };

enum {
  RING_OUT = 8 * HV_PAGE, RING_IN = 8 * HV_PAGE,
  /* its messages: a type, then what the type has */
  MSG_PROTOCOL_REQUEST = 1, MSG_PROTOCOL_RESPONSE = 2, MSG_EVENT = 3,
  VERSION = 1 << 16 | 0, ACCEPTED = 1,
  /* a keystroke's info */
  K_UNICODE = 1, K_BREAK = 2, K_E0 = 4, K_E1 = 8,
};

static u8 ring[RING_OUT + RING_IN] __attribute__((aligned(HV_PAGE)));
static u8 pk[256];
static int ch = -1, answered, accepted, done, result;

int hvkbd_on;
const char *hvkbd_why = "no Hyper-V synthetic keyboard";
void (*hvkbd_sink)(u8 scancode);
unsigned long long hvkbd_keys;
/* every packet from the host, by its message's type (0 none or another,
 * 1-3 the protocol's), the keystrokes of them that were characters
 * (Unicode), and the last keystroke's code and info: what Hyper-V sends */
unsigned long long hvkbd_packets[4], hvkbd_unicode;
u32 hvkbd_last_code, hvkbd_last_info;

/* a character of printable ASCII (and Enter, Tab, Backspace, Escape) as the
 * US layout's set-1 key: its make code, 0x100 with Shift; 0 none */
static u32 ascii_key(u32 c) {
  static const char lo[] = "\0\0331234567890-=\0\tqwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./";
  static const char hi[] = "\0\0!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
  if (c == '\n' || c == '\r') return 0x1c;
  if (c == '\t') return 0x0f;
  if (c == 8 || c == 127) return 0x0e;
  if (c == 27) return 0x01;
  if (c == ' ') return 0x39;
  if (c < 33 || c > 126) return 0;
  for (u32 k = 1; k < sizeof lo - 1; k++) {
    if ((u8)lo[k] == c) return k;
    if ((u8)hi[k] == c) return k | 0x100;
  }
  return 0;
}

static u32 get16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return get16(p) | get16(p + 2) << 16; }
static void put32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

/* one packet from the host: a keystroke given on, the protocol's answer kept */
static void packet_in(const u8 *p, int n) {
  u32 off = get16(p + 2) * 8;
  if (n < 16 || off + 4 > (u32)n) return;
  const u8 *m = p + off;
  u32 len = (u32)n - off, t = get32(m);
  hvkbd_packets[t <= 3 ? t : 0]++;
  if (t == MSG_PROTOCOL_RESPONSE && len >= 8) { accepted = get32(m + 4) & ACCEPTED; answered = 1; return; }
  if (t == MSG_EVENT && len >= 12) {
    u32 code = get16(m + 4), info = get32(m + 8);
    hvkbd_last_code = code; hvkbd_last_info = info;
    if (info & K_UNICODE) {
      /* a character (code its UTF-16): printable ASCII made its key, pressed
       * and let go, Shift around it where the US layout wants it; its
       * release, and every other character, let be */
      hvkbd_unicode++;
      u32 k = ascii_key(code);
      if ((info & K_BREAK) || !k || !hvkbd_sink) return;
      hvkbd_keys++;
      if (k & 0x100) hvkbd_sink(0x2a);
      hvkbd_sink((u8)k); hvkbd_sink((u8)(k | 0x80));
      if (k & 0x100) hvkbd_sink(0xaa);
      return;
    }
    if (code > 0x7f || !hvkbd_sink) return;
    hvkbd_keys++;
    if (info & K_E1) hvkbd_sink(0xE1);
    if (info & K_E0) hvkbd_sink(0xE0);
    hvkbd_sink((u8)(code | (info & K_BREAK ? 0x80 : 0)));
  }
}
/* what the host sent, taken: how many packets */
int hvkbd_poll(void) {
  int n, k = 0;
  if (ch < 0) return 0;
  while (k < 32 && (n = vmbus_recv(ch, pk, sizeof pk)) != 0) { k++; if (n > 0) packet_in(pk, n); }
  return k;
}

/* the keyboard up: 1, 0 not Hyper-V or none offered, -1 failed (hvkbd_why) */
int hvkbd_init(void) {
  u8 m[8];
  int r;
  if (done) return result;
  done = 1;
  if ((r = vmbus_init()) <= 0) { if (r < 0) hvkbd_why = vmbus_why; return result = 0; }
  if ((ch = vmbus_find(HVKBD_TYPE, 0)) < 0) { hvkbd_why = "Hyper-V, but no synthetic keyboard offered"; return result = 0; }
  if (vmbus_open(ch, ring, RING_OUT, RING_IN, 0, 0)) { ch = -1; hvkbd_why = "hvkbd: its channel would not open"; return result = -1; }
  put32(m, MSG_PROTOCOL_REQUEST); put32(m + 4, VERSION);
  answered = accepted = 0;
  if (vmbus_send(ch, VMPKT_INBAND, VMPKT_COMPLETION_REQUESTED, 0x6b62, 0, 0, m, 8)) { ch = -1; hvkbd_why = "hvkbd: the request was not sent"; return result = -1; }
  uint64_t t0 = hv_ms();
  void (*sink)(u8) = hvkbd_sink;
  hvkbd_sink = 0;                         /* no keys before the answer */
  while (!answered && hv_ms() - t0 < 3000) hvkbd_poll();
  hvkbd_sink = sink;
  if (!answered) { ch = -1; hvkbd_why = "hvkbd: no answer to the protocol's request"; return result = -1; }
  if (!accepted) { ch = -1; hvkbd_why = "hvkbd: the host refused version 1.0"; return result = -1; }
  hvkbd_on = 1;
  hvkbd_why = "Hyper-V's synthetic keyboard (hvkbd), version 1.0";
  return result = 1;
}
#ifdef HV_PLAYED
void hvkbd_forget(void) { ch = -1; answered = accepted = hvkbd_on = done = result = 0; hvkbd_keys = 0; hvkbd_unicode = 0; memset(hvkbd_packets, 0, sizeof hvkbd_packets); hvkbd_why = "no Hyper-V synthetic keyboard"; }
#endif
