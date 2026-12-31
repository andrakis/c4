/* gui.c -- the display: libjs/gui-device.js's registers at 0x400, its
 * command and event rings (src/c4bb/sim/mbox.js), and in place of the
 * page's canvas (libjs/display.js) a canvas of c4pc's own, drawn here.
 *
 * A guest draws by writing command frames into a ring in its memory and
 * ringing the bell; events (mouse, keys, resize, focus) go back to it in
 * the other half of the same region. libjs queues the commands for the
 * page, which draws them later; c4pc draws each as it is taken from the
 * ring, into a back buffer, and a PRESENT (or a framebuffer frame) copies
 * what changed to the front, which the platform shows (pc.c: a VBE
 * framebuffer; host.c: a PNG when asked). A guest that never presents is
 * drawing in immediate mode, and each batch is shown as it is drawn, as
 * display.js shows it.
 *
 * The device's side is gui-device.js's, register for register: the same
 * answers to the same reads, the same frames in the rings, the same IRQ,
 * so that C4IX does on c4pc what it does on libjs. The drawing is
 * display.js's canvas calls done by hand: rectangles and lines on whole
 * pixels as a canvas strokes them at +0.5, circles and text with coverage,
 * images over what is there by their alpha, scaled frames by the nearest
 * pixel (imageSmoothingEnabled false). Text is in c4pc's faces (font.c),
 * not the browser's, so a string's width is the face's, near what the
 * window kit guesses. */
#include "c4pc.h"
#include "clib.h"
#include "font.h"

enum {
  CAPS = 0x400, W = 0x404, H = 0x408, RINGLEN = 0x40c, RING = 0x410, BELL = 0x414,
  EVMASK = 0x418, IRQ = 0x41c, MOUSE = 0x420, BUTTONS = 0x424, TICKS = 0x428, DROPPED = 0x42c,
  FB = 0x430, FBPITCH = 0x434, FBFLIP = 0x438, FBMODE = 0x43c, CLOCK = 0x440,
  SCREEN = 0x444, SCRDROP = 0x448, SWITCH = 0x44c, MODE = 0x450, MODEIX = 0x454, MODEWH = 0x458,
};
/* CAPS: the command ring, events, a framebuffer, text; screens (SCREEN,
 * SCRDROP, SWITCH); modes of the screen's own (MODE: a platform with them) */
enum { CAPS_BASE = 1 | 2 | 4 | 8, CAPS_SCREENS = 16, CAPS_MODES = 32, CAPS_GUEST = 64, CAPS_BLIT32 = 128 };
enum { NSCREENS = 4, NMODES = 32, KEY_TAB = 9, MOD_ALT = 4 };
enum {
  C_CLEAR = 1, C_RECT = 2, C_RECTO = 3, C_LINE = 4, C_CIRCLE = 5, C_TEXT = 6, C_PIXEL = 7, C_PRESENT = 8,
  C_SIZE = 9, C_IMGDEF = 10, C_IMG = 11, C_CLIP = 12, C_NOCLIP = 13, C_TEXT2 = 14, C_CURSOR = 15, C_BLIT8 = 16, C_BLIT32 = 18,
  C_GUEST = 17,
};
enum { EV_MOVE = 1, EV_DOWN = 2, EV_UP = 3, EV_KEYDOWN = 4, EV_KEYUP = 5, EV_RESIZE = 6, EV_FOCUS = 7, EV_WHEEL = 8, EV_REL = 9 };
static const i32 MASK[10] = {0, 1, 2, 2, 4, 4, 8, 8, 16, 32};
#define PTR_NONE 7
#define PTR_LOCK 8

/* TEXT2's fonts (display.js FONTS) as faces by family and weight (font.c:
 * the faces c4pc was given, c4fonts.tar; a family it was not given is the
 * fallback, face 0, DejaVu Sans Mono), and display.js's scale for each */
static const struct { const char *family; int weight, k100; } FONTMAP[9] = {
  {"DejaVu Sans Mono", 400, 100}, {"Liberation Sans", 400, 100}, {"Liberation Sans", 700, 100},
  {"Liberation Mono", 400, 100}, {"DejaVu Sans Mono", 400, 100}, {"DejaVu Sans", 400, 95},
  {"DejaVu Sans", 700, 95}, {"Liberation Serif", 400, 100}, {"Liberation Serif", 700, 100},
};
/* ... each one's face, found again when the faces change (c4pc-host may
 * load them after the first text) */
static int fm_face[9], fm_count = -1;
static int fm_of(int font) {
  int n = font_count();
  if (n != fm_count) {
    for (int i = 0; i < 9; i++) fm_face[i] = font_named(FONTMAP[i].family, FONTMAP[i].weight, 0);
    fm_count = n;
  }
  return fm_face[font];
}

typedef struct { int w, h; u32 *px; u8 *alpha; } image;
enum { IMAGES_MAX = 64 << 20, IMAGES_N = 65536 };   /* a screen's pictures: bytes, and how many */

/* A screen: everything one program set the display to -- its rings, its
 * canvas, its pictures, its pointer, its size -- from w to scr_end, which
 * SCREEN puts away whole and brings back whole. The kernel has a screen
 * for each program that has had the whole display (src/c4ix/sys.c, "The
 * display"): the desktop's, a game's. Put away, a screen is neither drawn
 * on nor sent events; brought back, it is shown as it was, and its program
 * goes on drawing where it left off. */
struct gui {
  machine *m;
  machine *ask;                        /* the CPU whose load or store this is (gui_rd, gui_wr), or 0 */
  int w, h;                            /* W and H: the display's size */
  i32 ring_len, ring_base; u32 ring_space;
  int mb; u32 tg_at, tg_cap, th_at, th_cap; i32 seq;   /* the rings, by word index */
  u32 tg_slot, th_slot;                                /* where in each the host is (mb_send, mb_drain) */
  uint64_t cmd_words, ev_words; u32 ev_sent;          /* the words through each ring, the skips too; events put (INFO's ring) */
  i32 evmask, irq_on, irq_count;
  i32 fb_base, fb_pitch, fb_mode;
  int size_req;
  /* the canvas */
  u32 *back, *front; int cw, ch;
  int present_mode;
  int cx0, cy0, cx1, cy1;              /* the clip, inside the canvas */
  imap *images; u32 ibytes;            /* the pictures, and the bytes they hold */
  int cursor;
  int bx0, by0, bx1, by1;              /* the back drawn on since the last present */
  int fx0, fy0, fx1, fy1;              /* the front changed since the platform last looked */
  u8 keys[32];                         /* the keys it was told are down, a bit each */
  int scr_end;
  /* ---- the display's own ---- */
  i32 mouse_x, mouse_y, buttons, dropped;
  i64 t0;
  /* the pointer, in the canvas */
  int px, py, pfx, pfy;                /* and its fraction, in 1/256 */
  u32 commands, presents, events, lost, flips;
  i32 *frames; u32 fcap;               /* frames taken from the ring, to draw */
  /* the screens: the one shown, the others put away; Alt+Tab, watched for
   * (SWITCH armed), pressed, and its Tab's release still to be swallowed */
  int screen; u8 *saved[NSCREENS];
  int sw_armed, sw_req, sw_tab;
  u32 switches;
  /* the platform's modes (pc.c, screen.c), the one it is in, one asked for */
  int nmodes, mode_w[NMODES], mode_h[NMODES], mode_ix, mode_cw, mode_ch, mode_req, req_w, req_h;
  int wsh;                             /* its machine's word: log2 of its bytes (eng_of), 0 until looked at */
};
#define SCR_AT __builtin_offsetof(struct gui, w)
#define SCR_LEN (__builtin_offsetof(struct gui, scr_end) - SCR_AT)

/* ---- memory ----
 * The rings, the pixels and the palettes are the guest's words (libjs/
 * guest/gui.c): on the 64-bit machine 8 bytes each, a value in the low 32
 * bits, and text still four characters to a word. Indexes are words. */
/* The machine whose task's space the device reaches into: the CPU that
 * asked. Another CPU's register access is served on CPU 0's thread with
 * the asker's machine (par.c), whose dma_ctx is the asking task's; CPU 0's
 * own (g->m) is whatever CPU 0 runs. With it a program on another CPU --
 * splash, on the 8-processor desktop in VMware -- had its ring's address
 * checked against CPU 0's task's space, and was refused */
static inline machine *dm(gui *g) { return g->ask ? g->ask : g->m; }
/* the machine's word, its own: in c4pcw64.elf's hypervisor a 32-bit
 * guest's display is this one, its words 4 bytes (plan-mixedword) */
static inline int gwsh(gui *g) { if (!g->wsh) g->wsh = eng_of(g->m)->wsh; return g->wsh; }
#define GWB(g) (1 << gwsh(g))
static inline i32 rdw(gui *g, u32 idx) {
  int s = gwsh(g);
  if (idx >= (g->m->size >> s)) return 0;
  return s == 3 ? (i32)((const int64_t *)g->m->u8)[idx] : ((const i32 *)g->m->u8)[idx];
}
static inline void wrw(gui *g, u32 idx, i32 v) {
  int s = gwsh(g);
  if (idx >= (g->m->size >> s)) return;
  if (s == 3) ((int64_t *)g->m->u8)[idx] = v; else ((i32 *)g->m->u8)[idx] = v;
}
/* a ring's head or tail, a whole word: the guest's count of words (gui.c's
 * gui_out[1], a long) never stops rising, and past 2^31 words a 32-bit
 * read lost its top and a 32-bit write gave a 64-bit guest a negative
 * tail -- its room then far below nothing, every command dropped, nothing
 * drawn again: the control on Cyron after a day or so of its desktop
 * (vm0-frozen-1229, -1231). A 32-bit guest's word is 32 bits, and its
 * counts wrap there: their differences are taken in 32 bits (mb_used) */
static inline i64 rdq(gui *g, u32 idx) {
  int s = gwsh(g);
  if (idx >= (g->m->size >> s)) return 0;
  return s == 3 ? (i64)((const int64_t *)g->m->u8)[idx] : (i64)((const i32 *)g->m->u8)[idx];
}
static inline void wrq(gui *g, u32 idx, i64 v) {
  int s = gwsh(g);
  if (idx >= (g->m->size >> s)) return;
  if (s == 3) ((int64_t *)g->m->u8)[idx] = v; else ((i32 *)g->m->u8)[idx] = (i32)v;
}
/* the words between TAIL and HEAD, in the guest's word */
static inline uint64_t mb_used(gui *g, i64 head, i64 tail) { return gwsh(g) == 3 ? (uint64_t)(head - tail) : (uint64_t)(u32)((u32)head - (u32)tail); }
/* n words' low 32 bits, from the bytes of n words of WB bytes as read */
static void words32(u32 *out, const u8 *in, u32 n, int wb) {
  for (u32 k = 0; k < n; k++) out[k] = (u32)in[k * wb] | (u32)in[k * wb + 1] << 8 | (u32)in[k * wb + 2] << 16 | (u32)in[k * wb + 3] << 24;
}

/* ---- the canvas ---- */
static void dirty(gui *g, int x0, int y0, int x1, int y1) {
  { if (x0 < g->bx0) g->bx0 = x0; }
  { if (y0 < g->by0) g->by0 = y0; }
  { if (x1 > g->bx1) g->bx1 = x1; }
  { if (y1 > g->by1) g->by1 = y1; }
}
static void no_dirty(gui *g) { g->bx0 = g->by0 = 1 << 30; g->bx1 = g->by1 = -(1 << 30); }
static void noclip(gui *g) { g->cx0 = 0; g->cy0 = 0; g->cx1 = g->cw; g->cy1 = g->ch; }

static void canvas_new(gui *g, int w, int h) {
  if (g->back) { xfree(g->back); xfree(g->front); }
  g->cw = w; g->ch = h;
  g->back = xmalloc((size_t)w * h * 4);
  g->front = xmalloc((size_t)w * h * 4);
  noclip(g);
  no_dirty(g);
  g->fx0 = 0; g->fy0 = 0; g->fx1 = w; g->fy1 = h;
  g->present_mode = 0;
  if (g->px >= w) g->px = w - 1;
  if (g->py >= h) g->py = h - 1;
}

static void present(gui *g) {
  if (g->bx1 <= g->bx0 || g->by1 <= g->by0) return;
  int x0 = g->bx0 < 0 ? 0 : g->bx0, y0 = g->by0 < 0 ? 0 : g->by0;
  int x1 = g->bx1 > g->cw ? g->cw : g->bx1, y1 = g->by1 > g->ch ? g->ch : g->by1;
  /* all of it off the canvas, to the right or below: nothing to copy (a
   * run of fewer than no bytes was, until 2026-12-18) */
  if (x1 <= x0 || y1 <= y0) { no_dirty(g); return; }
  for (int y = y0; y < y1; y++) memcpy(g->front + (size_t)y * g->cw + x0, g->back + (size_t)y * g->cw + x0, (size_t)(x1 - x0) * 4);
  { if (x0 < g->fx0) g->fx0 = x0; }
  { if (y0 < g->fy0) g->fy0 = y0; }
  { if (x1 > g->fx1) g->fx1 = x1; }
  { if (y1 > g->fy1) g->fy1 = y1; }
  no_dirty(g);
}

static inline void put(gui *g, int x, int y, u32 rgb) {
  if (x < g->cx0 || y < g->cy0 || x >= g->cx1 || y >= g->cy1) return;
  g->back[(size_t)y * g->cw + x] = rgb & 0xffffff;
}
static inline void blend(gui *g, int x, int y, u32 rgb, int a) {
  if (a <= 0 || x < g->cx0 || y < g->cy0 || x >= g->cx1 || y >= g->cy1) return;
  u32 *p = &g->back[(size_t)y * g->cw + x];
  if (a >= 255) { *p = rgb & 0xffffff; return; }
  u32 d = *p;
  u32 r = (((rgb >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a) + 127) / 255;
  u32 gg = (((rgb >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a) + 127) / 255;
  u32 b = ((rgb & 255) * a + (d & 255) * (255 - a) + 127) / 255;
  *p = r << 16 | gg << 8 | b;
}

static void fill(gui *g, int x, int y, int w, int h, u32 rgb) {
  if (w < 0) { x += w; w = -w; }
  if (h < 0) { y += h; h = -h; }
  int x0 = x < g->cx0 ? g->cx0 : x, y0 = y < g->cy0 ? g->cy0 : y;
  int x1 = x + w > g->cx1 ? g->cx1 : x + w, y1 = y + h > g->cy1 ? g->cy1 : y + h;
  if (x1 <= x0 || y1 <= y0) return;
  rgb &= 0xffffff;
  for (int yy = y0; yy < y1; yy++) {
    u32 *p = g->back + (size_t)yy * g->cw + x0;
    for (int xx = x0; xx < x1; xx++) *p++ = rgb;
  }
  dirty(g, x0, y0, x1, y1);
}

static void line(gui *g, int x0, int y0, int x1, int y1, u32 rgb) {
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
  int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  dirty(g, (x0 < x1 ? x0 : x1), (y0 < y1 ? y0 : y1), (x0 > x1 ? x0 : x1) + 1, (y0 > y1 ? y0 : y1) + 1);
  for (int n = 0; n < 1 << 16; n++) {
    put(g, x0, y0, rgb);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

static double dsqrt(double v) {
#ifdef C4PC_BARE
  double r; __asm__("fsqrt" : "=t"(r) : "0"(v)); return r;
#else
  extern double sqrt(double); return sqrt(v);
#endif
}

/* arc() filled or stroked 1 wide, centred on (cx, cy): coverage by the
 * distance from the centre */
static void circle(gui *g, int cx, int cy, int r, u32 rgb, int filled) {
  if (r < 0) r = 0;
  if (r > 16384) r = 16384;
  int x0 = cx - r - 2, y0 = cy - r - 2, x1 = cx + r + 2, y1 = cy + r + 2;
  dirty(g, x0, y0, x1, y1);
  /* the canvas's part of it alone looked at */
  if (x0 < g->cx0) x0 = g->cx0;
  if (y0 < g->cy0) y0 = g->cy0;
  if (x1 > g->cx1) x1 = g->cx1;
  if (y1 > g->cy1) y1 = g->cy1;
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
    double ddx = x + 0.5 - cx, ddy = y + 0.5 - cy, d = dsqrt(ddx * ddx + ddy * ddy);
    double e = d - r, c = filled ? 0.5 - e : 1.0 - (e < 0 ? -e : e);
    if (c <= 0) continue;
    blend(g, x, y, rgb, c >= 1 ? 255 : (int)(c * 255));
  }
}

/* a string's bytes from a frame's words */
static int text_bytes(const i32 *w, int n, char *out) {
  for (int k = 0; k < n; k++) out[k] = (char)(((u32)w[k >> 2] >> ((k & 3) * 8)) & 0xff);
  return n;
}
static void glyph_at(gui *g, const glyph *gl, int x, int y, u32 rgb) {
  if (!gl) return;
  int ox = x + gl->x0, oy = y + gl->y0;
  dirty(g, ox, oy, ox + gl->w, oy + gl->h);
  for (int j = 0; j < gl->h; j++) for (int i = 0; i < gl->w; i++) {
    int a = gl->a[j * gl->w + i];
    if (a) blend(g, ox + i, oy + j, rgb, a);
  }
}
/* fillText at (x, y), textBaseline 'top'; or, with an advance, each
 * character that far after the last and spaces not drawn */
/* every string drawn, for a test (c4pc-host --texts; display.js recordText) */
void (*gui_text_hook)(int x, int y, const char *s, int n);
static void text(gui *g, int x, int y, u32 rgb, int size16, int font, int adv, const char *s, int n) {
  if (gui_text_hook) gui_text_hook(x, y, s, n);
  if (font < 0 || font > 8) font = font ? 1 : 0;
  int face = fm_of(font);
  if (size16 < 64) size16 = 64;                 /* Math.max(4, size) * k */
  if (size16 > 1 << 16) size16 = 1 << 16;       /* a glyph past 256 pixels is not drawn (c4f.c) */
  size16 = size16 * FONTMAP[font].k100 / 100;
  int base = y + font_top(face, size16);
  i32 pen = x * 64;
  for (int k = 0; k < n; k++) {
    int c = (u8)s[k];
    if (adv) { if (c != ' ') glyph_at(g, font_glyph(face, size16, c), x + k * adv, base, rgb); continue; }
    glyph_at(g, font_glyph(face, size16, c), (pen + 32) >> 6, base, rgb);
    pen += font_advance(face, size16, c);
  }
}

/* ---- the rings (mbox.js HostMailbox) ---- */
#define HDR 3
static void mb_layout(gui *g) {
  wrw(g, g->tg_at, (i32)g->tg_cap); wrw(g, g->tg_at + 1, 0); wrw(g, g->tg_at + 2, 0);
  wrw(g, g->th_at, (i32)g->th_cap); wrw(g, g->th_at + 1, 0); wrw(g, g->th_at + 2, 0);
  g->tg_slot = 0; g->th_slot = 0;
}
/* Each side keeps its own place in a ring, as the guest's gui_at is
 * (libjs/guest/gui.c): the place is not the count modulo the size, which
 * jumps when a 32-bit count wraps (2^32 is no multiple of the size) */
static int mb_send(gui *g, i32 type, const i32 *pl, int n) {
  u32 at0 = g->tg_at, cap = g->tg_cap;
  i32 len = HDR + n;
  i64 head = rdq(g, at0 + 1), tail = rdq(g, at0 + 2);
  uint64_t used = mb_used(g, head, tail);
  if (used > cap || g->tg_slot >= cap) return 0;
  i32 at = (i32)g->tg_slot;
  i64 free_ = (i64)cap - (i64)used;
  if (at + len > (i32)cap) {
    if (free_ < ((i32)cap - at) + len) return 0;
    wrw(g, at0 + 3 + at, -1);
    head += (i32)cap - at;
    free_ -= (i32)cap - at;
    at = 0;
  }
  if (free_ < len) return 0;
  u32 f = at0 + 3 + at;
  wrw(g, f + 1, type);
  wrw(g, f + 2, g->seq++);
  for (int i = 0; i < n; i++) wrw(g, f + HDR + i, pl[i]);
  wrw(g, f, len);
  g->tg_slot = (u32)(at + len) >= cap ? (u32)(at + len) - cap : (u32)(at + len);
  g->ev_words += (uint64_t)mb_used(g, head + len, rdq(g, at0 + 1));
  g->ev_sent++;
  wrq(g, at0 + 1, head + len);
  return 1;
}
/* every frame the guest has written, copied out as [len, type, ...] in
 * g->frames; the words in all, or -1 for a corrupt ring */
static i32 mb_drain(gui *g) {
  u32 at0 = g->th_at, cap = g->th_cap;
  i64 head = rdq(g, at0 + 1), tail = rdq(g, at0 + 2), tail0 = tail;
  u32 n = 0;
  /* more than the ring holds: the same words would come round again, and
   * what they are copied to would grow until its size wrapped */
  while (mb_used(g, head, tail)) {
    if (mb_used(g, head, tail) > cap || g->th_slot >= cap) return -1;   /* (looked at each turn: a frame can step past the head) */
    i32 at = (i32)g->th_slot;
    if (rdw(g, at0 + 3 + at) == -1) {
      tail += (i32)cap - at;
      g->th_slot = 0;
      if (!mb_used(g, head, tail)) break;
      if (mb_used(g, head, tail) > cap) return -1;
      at = 0;
    }
    u32 f = at0 + 3 + at;
    i32 len = rdw(g, f);
    if (len < HDR || len > (i32)cap - at) return -1;      /* (at + len can wrap) */
    u32 need = n + (u32)len - 1;
    if (need > g->fcap) { g->fcap = need * 2 + 1024; i32 *nf = xmalloc(g->fcap * 4); if (n) memcpy(nf, g->frames, n * 4); xfree(g->frames); g->frames = nf; }
    g->frames[n] = len - 1;                    /* [len, type, payload...]: the seq is dropped */
    g->frames[n + 1] = rdw(g, f + 1);
    for (i32 i = HDR; i < len; i++) g->frames[n + 2 + (i - HDR)] = rdw(g, f + (u32)i);
    n += (u32)len - 1;
    tail += len;
    g->th_slot = (u32)(at + len) >= cap ? (u32)(at + len) - cap : (u32)(at + len);
  }
  wrq(g, at0 + 2, tail);
  g->cmd_words += mb_used(g, tail, tail0);
  return (i32)n;
}

/* ---- the guest's memory, as the device reaches it (dev.c's dma) ---- */
/* a copy of a run of bytes; under a task's MMU checked page by page (its
 * fault, if it may not), or against the space that attached the ring when
 * the host drains on its own: 0 if that refuses it */
static int guest_read(gui *g, u32 addr, u32 len, u8 *out) {
  machine *m = dm(g);
  if (!m->dma_ctx && g->ring_space) {
    for (u32 k = 0; k < len;) {
      u32 va = addr + k, r = len - k < 4096 - (va & 4095) ? len - k : 4096 - (va & 4095);
      i64 p = eng_of(m)->mmu_dma_space(m, g->ring_space, va, (i32)r, 0);
      if (p < 0 || p + r > m->size) return 0;
      memcpy(out + k, m->u8 + p, r);
      k += r;
    }
    return 1;
  }
  return dev_dma_read(m, addr, len, out) == len;
}

/* BLIT8 (x, y, w, h, src, pitch, pal, dw, dh): w x h bytes through the
 * palette, scaled to dw x dh by the nearest pixel */
static void blit8(gui *g, const i32 *p) {
  i32 x = p[0], y = p[1], w = p[2], h = p[3], src = p[4], pitch = p[5], pal = p[6], dw = p[7], dh = p[8];
  int wb = GWB(g);
  /* the palette's low bit: its words are 4 bytes, a 32-bit program's whose
   * frame the 64-bit desktop draws (plan-compat32; c4ix term.c) */
  if (pal & 1) { wb = 4; pal &= ~1; }
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || pitch < w || (pal & (wb - 1))) return;
  u32 lut[256];
  if (wb == 4) { if (!guest_read(g, (u32)pal, 1024, (u8 *)lut)) { g->lost++; return; } }
  else { u8 raw[256 * 8]; if (!guest_read(g, (u32)pal, 256u * wb, raw)) { g->lost++; return; } words32(lut, raw, 256, wb); }
  u8 *px = xmalloc((size_t)w * h);
  for (i32 j = 0; j < h; j++)
    if (!guest_read(g, (u32)src + (u32)j * (u32)pitch, (u32)w, px + (size_t)j * w)) { xfree(px); g->lost++; return; }
  if (dw <= 0) dw = w;
  if (dh <= 0) dh = h;
  int x0 = x < g->cx0 ? g->cx0 : x, y0 = y < g->cy0 ? g->cy0 : y;
  int x1 = x + dw > g->cx1 ? g->cx1 : x + dw, y1 = y + dh > g->cy1 ? g->cy1 : y + dh;
  /* each column's source column once, and a row whose source row is the
   * last one's copied: a 320 x 200 frame on 1024 x 768 is 200 rows looked
   * up, not 786432 pixels with two divisions each (a third of a guest's
   * frame time in Quake, 2026-11-26) */
  if (x1 > x0) {
    for (int c = 0; c < 256; c++) lut[c] &= 0xffffff;
    int *xs = xmalloc((size_t)(x1 - x0) * sizeof(int));
    for (int xx = x0; xx < x1; xx++) xs[xx - x0] = (int)(((i64)(xx - x) * 2 + 1) * w / (2 * (i64)dw));
    int last = -1; u32 *prev = 0; size_t n = (size_t)(x1 - x0);
    for (int yy = y0; yy < y1; yy++) {
      int sy = (int)(((i64)(yy - y) * 2 + 1) * h / (2 * (i64)dh));
      u32 *d = g->back + (size_t)yy * g->cw + x0;
      if (sy == last) { memcpy(d, prev, n * 4); continue; }
      const u8 *row = px + (size_t)sy * w;
      for (size_t i = 0; i < n; i++) d[i] = lut[row[xs[i]]];
      last = sy; prev = d;
    }
    xfree(xs);
  }
  if (x1 > x0 && y1 > y0) dirty(g, x0, y0, x1, y1);
  xfree(px);
  g->commands++;
}

/* BLIT32 (x, y, w, h, src, pitch, dw, dh): w x h pixels of 0x00RRGGBB, 4
 * bytes each in either word (plan-native-windows), scaled to dw x dh by the
 * nearest pixel as blit8 scales them, or (dw, dh 0 or the size) drawn as
 * they are. Only the rows and columns the clip leaves are read: a window's
 * surface is drawn by its damaged rectangles, each a part of it. */
static void blit32(gui *g, const i32 *p) {
  i32 x = p[0], y = p[1], w = p[2], h = p[3], src = p[4], pitch = p[5], dw = p[6], dh = p[7];
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || pitch < w * 4 || (src & 3) || (pitch & 3)) return;
  if (dw <= 0) dw = w;
  if (dh <= 0) dh = h;
  int x0 = x < g->cx0 ? g->cx0 : x, y0 = y < g->cy0 ? g->cy0 : y;
  int x1 = x + dw > g->cx1 ? g->cx1 : x + dw, y1 = y + dh > g->cy1 ? g->cy1 : y + dh;
  g->commands++;
  if (x1 <= x0 || y1 <= y0) return;
  size_t n = (size_t)(x1 - x0);
  if (dw == w && dh == h) {
    /* as they are: each row's visible part straight into the back buffer */
    for (int yy = y0; yy < y1; yy++) {
      u32 *d = g->back + (size_t)yy * g->cw + x0;
      if (!guest_read(g, (u32)src + (u32)(yy - y) * (u32)pitch + (u32)(x0 - x) * 4u, (u32)n * 4u, (u8 *)d)) { g->lost++; dirty(g, x0, y0, x1, yy); return; }
      for (size_t i = 0; i < n; i++) d[i] &= 0xffffff;
    }
  } else {
    int *xs = xmalloc(n * sizeof(int));
    u32 *row = xmalloc((size_t)w * 4);
    for (int xx = x0; xx < x1; xx++) xs[xx - x0] = (int)(((i64)(xx - x) * 2 + 1) * w / (2 * (i64)dw));
    int last = -1; u32 *prev = 0;
    for (int yy = y0; yy < y1; yy++) {
      int sy = (int)(((i64)(yy - y) * 2 + 1) * h / (2 * (i64)dh));
      u32 *d = g->back + (size_t)yy * g->cw + x0;
      if (sy == last) { memcpy(d, prev, n * 4); continue; }
      if (!guest_read(g, (u32)src + (u32)sy * (u32)pitch, (u32)w * 4u, (u8 *)row)) { g->lost++; xfree(xs); xfree(row); dirty(g, x0, y0, x1, yy); return; }
      for (size_t i = 0; i < n; i++) d[i] = row[xs[i]] & 0xffffff;
      last = sy; prev = d;
    }
    xfree(xs);
    xfree(row);
  }
  dirty(g, x0, y0, x1, y1);
}

/* FBFLIP: w x h pixels from guest memory (rows, or columns), scaled to the
 * whole canvas, then presented */
static void flip(gui *g, int w, int h) {
  /* no bigger than a display can be, as blit8's: w x h x 4 is a size then */
  if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || !g->fb_base) return;
  int mode = g->fb_mode, lines = mode ? w : h, run = mode ? h : w;
  int wb = GWB(g);
  i32 pitch = g->fb_pitch ? g->fb_pitch : run * wb;
  if ((g->fb_base & (wb - 1)) || (pitch & (wb - 1))) return;
  u32 *buf = xmalloc((size_t)w * h * 4);
  if (wb == 4) {
    for (int l = 0; l < lines; l++)
      if (dev_dma_read(dm(g), (u32)g->fb_base + (u32)l * (u32)pitch, (u32)run * 4, (u8 *)(buf + (size_t)l * run)) != (u32)run * 4) { xfree(buf); return; }
  } else {
    u8 *raw = xmalloc((size_t)run * wb);
    for (int l = 0; l < lines; l++) {
      if (dev_dma_read(dm(g), (u32)g->fb_base + (u32)l * (u32)pitch, (u32)run * (u32)wb, raw) != (u32)run * (u32)wb) { xfree(raw); xfree(buf); return; }
      words32(buf + (size_t)l * run, raw, (u32)run, wb);
    }
    xfree(raw);
  }
  /* as blit8: each column's source once, a repeated row copied */
  int *xs = xmalloc((size_t)g->cw * sizeof(int));
  for (int xx = 0; xx < g->cw; xx++) xs[xx] = (int)(((i64)xx * 2 + 1) * w / (2 * (i64)g->cw));
  int last = -1; u32 *prev = 0;
  for (int yy = 0; yy < g->ch; yy++) {
    int sy = (int)(((i64)yy * 2 + 1) * h / (2 * (i64)g->ch));
    u32 *d = g->back + (size_t)yy * g->cw;
    if (sy == last) { memcpy(d, prev, (size_t)g->cw * 4); continue; }
    if (mode) for (int xx = 0; xx < g->cw; xx++) d[xx] = buf[(size_t)xs[xx] * h + sy] & 0xffffff;
    else { const u32 *row = buf + (size_t)sy * w; for (int xx = 0; xx < g->cw; xx++) d[xx] = row[xs[xx]] & 0xffffff; }
    last = sy; prev = d;
  }
  xfree(xs);
  xfree(buf);
  dirty(g, 0, 0, g->cw, g->ch);
  g->flips++;
  g->present_mode = 1;
  present(g);
}

static void send(gui *g, i32 type, const i32 *pl, int n);

/* a frame drawn by a register write (BELL, FBFLIP): the platform told, on
 * the processor that drew it (pc.c: an attached guest's, to the screen) */
void (*gui_frame_hook)(gui *g);
static void framed(gui *g, u32 before) { if (gui_frame_hook && g->presents + g->flips != before) gui_frame_hook(g); }

static void resize(gui *g, int w, int h) {
  { if (w < 1) w = 1; }
  { if (h < 1) h = 1; }
  { if (w > 4096) w = 4096; }
  { if (h > 4096) h = 4096; }
  if (w == g->cw && h == g->ch) return;
  canvas_new(g, w, h);
  /* the page tells the guest (Display.resize), and the device takes the size */
  i32 pl[2] = {w, h};
  send(g, EV_RESIZE, pl, 2);
}

static void image_def(gui *g, const i32 *p, int len) {
  i32 id = p[0], w = p[1], h = p[2];
  if (w <= 0 || h <= 0 || (i64)w * h > len - 5) return;
  image *im = imap_get(g->images, (u32)id);
  if (im) { g->ibytes -= (u32)im->w * (u32)im->h * 5; imap_del(g->images, (u32)id); xfree(im->px); xfree(im->alpha); xfree(im); }
  /* a program may not fill its host's memory with pictures */
  if ((u32)w * (u32)h * 5 > IMAGES_MAX - g->ibytes || imap_count(g->images) >= IMAGES_N) return;
  g->ibytes += (u32)w * (u32)h * 5;
  im = xmalloc(sizeof *im);
  im->w = w; im->h = h;
  im->px = xmalloc((size_t)w * h * 4);
  im->alpha = xmalloc((size_t)w * h);
  for (i32 k = 0; k < w * h; k++) {
    u32 v = (u32)p[3 + k];
    im->px[k] = v & 0xffffff;
    im->alpha[k] = (u8)(255 - (v >> 24));
  }
  imap_set(g->images, (u32)id, im);
}
static void image_draw(gui *g, i32 id, int x, int y) {
  image *im = imap_get(g->images, (u32)id);
  if (!im) return;
  dirty(g, x, y, x + im->w, y + im->h);
  for (int j = 0; j < im->h; j++) for (int i = 0; i < im->w; i++) {
    int a = im->alpha[j * im->w + i];
    if (a) blend(g, x + i, y + j, im->px[j * im->w + i], a);
  }
}

/* GUEST (CAPS_GUEST): a hypervisor machine's screen (id, x, y, w, h),
 * scaled into that rectangle inside the clip, as blit8 scales -- Machines'
 * view of a machine (hv.c's guest_pixels gives the pixels). Only on the
 * display of gui_guest_ctl, the hypervisor's VM 0 */
int (*gui_guest_hook)(gui *g, int id, int x, int y, int w, int h, const u32 **px, int *pw, int *ph);
machine *gui_guest_ctl;
static void guest_draw(gui *g, const i32 *p) {
  int x = p[1], y = p[2], dw = p[3], dh = p[4], w, h;
  const u32 *src;
  if (!gui_guest_hook || g->m != gui_guest_ctl || dw <= 0 || dh <= 0 || dw > 8192 || dh > 8192) return;
  if (gui_guest_hook(g, p[0], x, y, dw, dh, &src, &w, &h) < 0 || !src || w <= 0 || h <= 0) return;
  int x0 = x < g->cx0 ? g->cx0 : x, y0 = y < g->cy0 ? g->cy0 : y;
  int x1 = x + dw > g->cx1 ? g->cx1 : x + dw, y1 = y + dh > g->cy1 ? g->cy1 : y + dh;
  if (x1 <= x0 || y1 <= y0) return;
  int *xs = xmalloc((size_t)(x1 - x0) * sizeof(int));
  for (int xx = x0; xx < x1; xx++) xs[xx - x0] = (int)(((i64)(xx - x) * 2 + 1) * w / (2 * (i64)dw));
  int last = -1; u32 *prev = 0; size_t n = (size_t)(x1 - x0);
  for (int yy = y0; yy < y1; yy++) {
    int sy = (int)(((i64)(yy - y) * 2 + 1) * h / (2 * (i64)dh));
    u32 *d = g->back + (size_t)yy * g->cw + x0;
    if (sy == last) { memcpy(d, prev, n * 4); continue; }
    const u32 *row = src + (size_t)sy * w;
    for (size_t i = 0; i < n; i++) d[i] = row[xs[i]] & 0xffffff;
    last = sy; prev = d;
  }
  xfree(xs);
  dirty(g, x0, y0, x1, y1);
}

/* one frame's command (display.js draw), payload p of n words */
static void draw(gui *g, i32 type, const i32 *p, int len) {
  char s[4096];
  switch (type) {
    case C_CLEAR: fill(g, 0, 0, g->cw, g->ch, (u32)p[0]); break;     /* inside any clip, as a canvas's fillRect */
    case C_RECT: fill(g, p[0], p[1], p[2], p[3], (u32)p[4]); break;
    case C_RECTO: {
      /* strokeRect(x + .5, y + .5, w - 1, h - 1): the pixels on its edge */
      i32 x = p[0], y = p[1], w = p[2], h = p[3]; u32 c = (u32)p[4];
      if (w <= 0 || h <= 0) break;
      fill(g, x, y, w, 1, c); fill(g, x, y + h - 1, w, 1, c);
      fill(g, x, y, 1, h, c); fill(g, x + w - 1, y, 1, h, c);
      break;
    }
    case C_LINE: line(g, p[0], p[1], p[2], p[3], (u32)p[4]); break;
    case C_CIRCLE: circle(g, p[0], p[1], p[2], (u32)p[3], p[4] != 0); break;
    case C_TEXT: {
      int n = p[4]; if (n < 0) n = 0; if (n > (len - 7) * 4) n = (len - 7) * 4; if (n > 4095) n = 4095;
      text_bytes(p + 5, n, s);
      text(g, p[0], p[1], (u32)p[2], p[3] * 16, 0, 0, s, n);
      break;
    }
    case C_TEXT2: {
      int n = p[6]; if (n < 0) n = 0; if (n > (len - 9) * 4) n = (len - 9) * 4; if (n > 4095) n = 4095;
      text_bytes(p + 7, n, s);
      text(g, p[0], p[1], (u32)p[2], p[3] * 16, p[4], p[5], s, n);
      break;
    }
    case C_PIXEL: fill(g, p[0], p[1], 1, 1, (u32)p[2]); break;
    case C_PRESENT: g->present_mode = 1; present(g); g->presents++; break;
    case C_SIZE: resize(g, p[0] > 1 ? p[0] : 1, p[1] > 1 ? p[1] : 1); break;
    case C_CURSOR: g->cursor = p[0]; break;
    case C_IMGDEF: image_def(g, p, len); break;
    case C_IMG: image_draw(g, p[0], p[1], p[2]); break;
    case C_CLIP: {
      i32 x = p[0], y = p[1], w = p[2], h = p[3];
      g->cx0 = x < 0 ? 0 : x; g->cy0 = y < 0 ? 0 : y;
      g->cx1 = x + w > g->cw ? g->cw : x + w; g->cy1 = y + h > g->ch ? g->ch : y + h;
      if (w <= 0 || h <= 0) { g->cx1 = g->cx0; g->cy1 = g->cy0; }
      break;
    }
    case C_NOCLIP: noclip(g); break;
    case C_GUEST: if (len >= 7) guest_draw(g, p); break;
  }
}

/* gui-device.js pull: every command the guest has written, drawn */
static void pull(gui *g) {
  if (!g->mb) return;
  i32 n = mb_drain(g);
  if (n < 0) { mb_layout(g); return; }
  for (i32 i = 0; i < n;) {
    i32 len = g->frames[i], type = g->frames[i + 1];
    if (len < 2 || i + len > n) break;
    if (type == C_BLIT8) { if (len - 2 >= 9) blit8(g, g->frames + i + 2); }
    else if (type == C_BLIT32) { if (len - 2 >= 8) blit32(g, g->frames + i + 2); }
    else { draw(g, type, g->frames + i + 2, len); g->commands++; }
    i += len;
  }
  if (!g->present_mode) present(g);
}

/* ---- events (gui-device.js event) ---- */
void (*gui_trace)(i32 type, const i32 *pl, int n, int sent);
static void send(gui *g, i32 type, const i32 *pl, int n) {
  if (gui_trace) gui_trace(type, pl, n, g->mb && (g->evmask & MASK[type]));
  if (!g->mb || !(g->evmask & MASK[type])) return;
  g->events++;
  if (!mb_send(g, type, pl, n)) { g->dropped++; return; }
  if ((type == EV_KEYDOWN || type == EV_KEYUP) && pl[0] >= 0 && pl[0] < 256) {
    u8 bit = (u8)(1 << (pl[0] & 7));
    if (type == EV_KEYDOWN) g->keys[pl[0] >> 3] |= bit; else g->keys[pl[0] >> 3] &= (u8)~bit;
  }
  if (g->irq_on) g->irq_count++;
}

/* ---- the screens ---- */
/* the one shown is put away: the keys and buttons it was told are down
 * let go, and its focus gone, so that it finds nothing held when it is
 * back; what it drew and did not ring for, drawn */
static void screen_leave(gui *g) {
  pull(g);
  for (int c = 0; c < 256; c++)
    if (g->keys[c >> 3] & (1 << (c & 7))) { i32 pl[3] = {c, 0, 0}; send(g, EV_KEYUP, pl, 3); }
  memset(g->keys, 0, sizeof g->keys);
  for (int b = 0; b < 3; b++)
    if ((g->buttons >> b) & 1) { i32 pl[3] = {g->px, g->py, b}; send(g, EV_UP, pl, 3); }
  i32 f = 0; send(g, EV_FOCUS, &f, 1);
}
static void image_free(void *p) { image *im = p; xfree(im->px); xfree(im->alpha); xfree(im); }
/* a screen put away, forgotten: its canvas and pictures freed */
static void screen_free(u8 *saved) {
  gui t;
  memcpy((u8 *)&t + SCR_AT, saved, SCR_LEN);
  xfree(t.back); xfree(t.front);
  imap_free(t.images, image_free);
  xfree(saved);
}
/* screen N shown: the one shown put away, N's brought back as it was (a
 * new one, the size the display was, if it has none) and all of it shown */
static void screen_to(gui *g, int n) {
  if (n < 0 || n >= NSCREENS || n == g->screen) return;
  int w = g->cw, h = g->ch;
  screen_leave(g);
  u8 *keep = xmalloc(SCR_LEN);
  memcpy(keep, (u8 *)g + SCR_AT, SCR_LEN);
  g->saved[g->screen] = keep;
  if (g->saved[n]) {
    memcpy((u8 *)g + SCR_AT, g->saved[n], SCR_LEN); xfree(g->saved[n]); g->saved[n] = 0;
    /* its ring still its program's, where it was: a program that gave the
     * display way and freed its ring meanwhile, the frames someone else's
     * now, has it dropped -- the kernel's detach (mmu.c) is of the screen
     * shown alone (gui-device.js screenTo; 2026-12-18, the review) */
    if (g->mb && g->ring_space &&
        eng_of(g->m)->mmu_dma_space(g->m, g->ring_space, (u32)g->ring_base, g->ring_len & ~(2 * GWB(g) - 1), 1) != (i64)g->tg_at << gwsh(g)) { g->ring_base = 0; g->mb = 0; }
  }
  else {
    memset((u8 *)g + SCR_AT, 0, SCR_LEN);
    g->w = w; g->h = h;
    g->evmask = 2 | 4 | 8;
    g->images = imap_new();
    canvas_new(g, w, h);
  }
  g->screen = n;
  g->switches++;
  if (g->px >= g->cw) g->px = g->cw - 1;
  if (g->py >= g->ch) g->py = g->ch - 1;
  g->fx0 = 0; g->fy0 = 0; g->fx1 = g->cw; g->fy1 = g->ch;
  i32 f = 1; send(g, EV_FOCUS, &f, 1);
}

/* ---- the platform's side ---- */
/* A frame of W x H RGB565 pixels, big-endian (Linux on OpenRISC's ocfb,
 * pc/hvor1k.c: a display with no machine and no ring), as the canvas,
 * shown as a framebuffer's flip is: 0, or 1 when nothing changed */
int gui_put565(gui *g, const u8 *p, int w, int h) {
  if (w != g->cw || h != g->ch) canvas_new(g, w, h);
  int changed = 0;
  for (int y = 0; y < h; y++) {
    u32 *d = g->back + (size_t)y * w;
    const u8 *s = p + (size_t)y * w * 2;
    for (int x = 0; x < w; x++) {
      u32 v = (u32)s[2 * x] << 8 | s[2 * x + 1];
      u32 r = v >> 11 & 31, gg = v >> 5 & 63, b = v & 31;
      u32 rgb = (r << 3 | r >> 2) << 16 | (gg << 2 | gg >> 4) << 8 | (b << 3 | b >> 2);
      if (d[x] != rgb) { d[x] = rgb; changed = 1; }
    }
  }
  if (!changed) return 1;
  dirty(g, 0, 0, w, h);
  g->flips++;
  g->present_mode = 1;
  present(g);
  return 0;
}
gui *gui_new(machine *m, int w, int h) {
  gui *g = xmalloc(sizeof *g);
  g->m = m;
  g->w = w; g->h = h;
  g->evmask = 2 | 4 | 8;
  g->images = imap_new();
  g->t0 = plat_now_ms();
  canvas_new(g, w, h);
  g->px = w / 2; g->py = h / 2;
  return g;
}

/* a display no longer wanted (a hypervisor guest halted): its canvas and
 * itself freed; its images' map is left (small) */
void gui_release(gui *g) {
  if (!g) return;
  if (g->back) xfree(g->back);
  if (g->front && g->front != g->back) xfree(g->front);
  xfree(g);
}

i32 gui_read32(gui *g, u32 a) {
  switch (a) {
    case CAPS: return CAPS_BASE | CAPS_SCREENS | CAPS_BLIT32 | (g->nmodes ? CAPS_MODES : 0) | (gui_guest_hook && g->m == gui_guest_ctl ? CAPS_GUEST : 0);
    case FB: return g->fb_base;
    case FBPITCH: return g->fb_pitch;
    case FBMODE: return g->fb_mode;
    case W: return g->w;
    case H: return g->h;
    case RINGLEN: return g->ring_len;
    case RING: return g->ring_base;
    case BELL: return g->mb && rdw(g, g->tg_at + 1) != rdw(g, g->tg_at + 2) ? 1 : 0;
    case EVMASK: return g->evmask;
    case IRQ: return g->irq_on;
    case MOUSE: return (i32)(((u32)g->mouse_x & 0xffff) << 16 | ((u32)g->mouse_y & 0xffff));
    case BUTTONS: return g->buttons;
    case TICKS: return (i32)(guest_now_ms(g->m) - g->t0);
    case DROPPED: return g->dropped;
    case CLOCK: return plat_clock_secs();
    case SCREEN: return g->screen;
    case SWITCH: return g->sw_req;
    case MODE: return g->nmodes ? (i32)((u32)g->mode_cw << 16 | (u32)g->mode_ch) : 0;
    case MODEWH: return g->mode_ix >= 0 && g->mode_ix < g->nmodes ? (i32)((u32)g->mode_w[g->mode_ix] << 16 | (u32)g->mode_h[g->mode_ix]) : 0;
    default: return 0;
  }
}

void gui_write32(gui *g, u32 a, i32 v) {
  switch (a) {
    case W: g->w = v < 1 ? 1 : v > 4096 ? 4096 : v; g->size_req = 1; return;
    case H: g->h = v < 1 ? 1 : v > 4096 ? 4096 : v; g->size_req = 1; return;
    case RINGLEN: g->ring_len = v; return;
    case RING: {
      if (!v) { g->ring_base = 0; g->mb = 0; g->wsh = 0; return; }
      /* the ring's words are its task's: a 32-bit program's are 4 bytes on
       * the 64-bit machine too (plan-compat32), whoever drew last */
      g->wsh = 0;
#if WB == 8
      if (dm(g)->mmu && dm(g)->mmu->w32) g->wsh = 2;
#endif
      int wb = GWB(g), wsh = gwsh(g);
      i32 len = g->ring_len & ~(2 * wb - 1);
      if ((v & (wb - 1)) || len < 256) { g->ring_base = 0; g->mb = 0; return; }
      /* the task's own memory to write, or its page fault */
      i64 pa = dev_dma(dm(g), (u32)v, len, 1, 1);
      if (pa < 0x1000 || pa + len > g->m->size) { g->ring_base = 0; g->mb = 0; return; }
      g->ring_base = v;
      g->ring_space = dm(g)->dma_ctx ? (u32)eng_of(dm(g))->mmu_ptbr(dm(g)->dma_ctx) : 0;
      u32 half = (u32)len >> 1;
      g->tg_at = (u32)pa >> wsh; g->tg_cap = (half >> wsh) - 3;
      g->th_at = ((u32)pa + half) >> wsh; g->th_cap = (half >> wsh) - 3;
      g->seq = 0;
      g->mb = 1;
      mb_layout(g);
      return;
    }
    case BELL: { u32 b = g->presents + g->flips; pull(g); framed(g, b); return; }
    case EVMASK: g->evmask = v; return;
    case FB: g->fb_base = v; return;
    case FBPITCH: g->fb_pitch = v; return;
    case FBMODE: g->fb_mode = v & 1; return;
    case FBFLIP: { u32 b = g->presents + g->flips; pull(g); flip(g, (int)(((u32)v >> 16) & 0xffff), (int)(v & 0xffff)); framed(g, b); return; }
    case IRQ: g->irq_on = v ? 1 : 0; return;
    case SCREEN: screen_to(g, v); return;
    case SCRDROP: if (v >= 0 && v < NSCREENS && v != g->screen && g->saved[v]) { screen_free(g->saved[v]); g->saved[v] = 0; } return;
    case SWITCH: g->sw_armed = v & 1; g->sw_req = 0; return;
    case MODE: {
      int w = (int)(((u32)v >> 16) & 0xffff), h = (int)(v & 0xffff);
      for (int i = 0; i < g->nmodes; i++) if (g->mode_w[i] == w && g->mode_h[i] == h) { g->req_w = w; g->req_h = h; g->mode_req = 1; }
      return;
    }
    case MODEIX: g->mode_ix = v; return;
    default: return;
  }
}

int gui_irq_pending(gui *g) { return g->irq_count > 0; }
void gui_irq_taken(gui *g) { g->irq_count = 0; }

/* after a slice (the worker's drain and its size request): what the guest
 * wrote and did not ring for, and a size it asked for */
void gui_tick(gui *g) {
  g->ask = 0;                          /* CPU 0's own (an asker's fault may have unwound past gui_wr) */
  pull(g);
  if (g->size_req) { g->size_req = 0; resize(g, g->w, g->h); }
}

static void pointer_event(gui *g, i32 type, const i32 *pl, int n) {
  g->mouse_x = g->px; g->mouse_y = g->py;
  send(g, type, pl, n);
}

int (*gui_click_hook)(gui *g, int x, int y, int button, int down);
/* every key and button the display was told is down, let go (Machines'
 * view of a machine losing the keys: hv.c INPUT) */
void gui_let_go(gui *g) {
  for (int c = 0; c < 256; c++)
    if (g->keys[c >> 3] & (1 << (c & 7))) { i32 pl[3] = {c, 0, 0}; send(g, EV_KEYUP, pl, 3); }
  memset(g->keys, 0, sizeof g->keys);
  for (int b = 0; b < 3; b++)
    if ((g->buttons >> b) & 1) { i32 pl[3] = {g->px, g->py, b}; send(g, EV_UP, pl, 3); }
  g->buttons = 0;
}
/* the mouse moved by dx, dy (canvas pixels in 1/256) with these buttons
 * down (bit 0 left, 1 middle, 2 right) and the wheel turned */
void gui_mouse(gui *g, int dx256, int dy256, int buttons, int wheel) {
  int locked = g->cursor == PTR_LOCK;
  int fx = g->pfx + dx256, fy = g->pfy + dy256;
  int dx = fx / 256, dy = fy / 256;
  g->pfx = fx - dx * 256; g->pfy = fy - dy * 256;
  if (dx || dy) {
    g->px += dx; g->py += dy;
    { if (g->px < 0) g->px = 0; }
    { if (g->px >= g->cw) g->px = g->cw - 1; }
    { if (g->py < 0) g->py = 0; }
    { if (g->py >= g->ch) g->py = g->ch - 1; }
    /* the move with the buttons as they were: a PS/2 packet carries the
     * motion and the buttons together, where the page's mousemove never
     * changes them; taken as the new buttons here, a press or a release
     * in a packet that also moved sent no DOWN or UP, and Duke Nukem 3D
     * kept firing after the button let go */
    if (locked && (g->evmask & MASK[EV_REL])) { i32 pl[3] = {dx, dy, g->buttons}; pointer_event(g, EV_REL, pl, 3); }
    else { i32 pl[3] = {g->px, g->py, g->buttons}; pointer_event(g, EV_MOVE, pl, 3); }
  }
  for (int b = 0; b < 3; b++) {
    int was = (g->buttons >> b) & 1, now = (buttons >> b) & 1;
    if (was == now) continue;
    /* a click the platform takes for itself (pc.c: Full Screen's "Back to Machines") */
    if (gui_click_hook && gui_click_hook(g, g->px, g->py, b, now)) continue;
    i32 pl[3] = {g->px, g->py, b};
    if (now) g->buttons |= 1 << b; else g->buttons &= ~(1 << b);
    pointer_event(g, now ? EV_DOWN : EV_UP, pl, 3);
  }
  if (wheel) { i32 pl[3] = {g->px, g->py, wheel > 0 ? 1 : -1}; pointer_event(g, EV_WHEEL, pl, 3); }
}
/* ... or to x, y (a scripted test's) */
void gui_mouse_at(gui *g, int x, int y, int buttons) {
  gui_mouse(g, (x - g->px) * 256 - g->pfx, (y - g->py) * 256 - g->pfy, buttons, 0);
}
/* Alt+Tab, while the kernel watches for it (SWITCH armed: a program has
 * the whole display over the desktop), is not the program's: it asks the
 * kernel to switch (SWITCH reads 1), and its Tab's release goes nowhere */
void gui_key(gui *g, int down, int code, int ch, int mods) {
  if (code == KEY_TAB && down && (mods & MOD_ALT) && g->sw_armed) { g->sw_req = 1; g->sw_tab = 1; return; }
  if (code == KEY_TAB && !down && g->sw_tab) { g->sw_tab = 0; return; }
  i32 pl[3] = {code, ch, mods};
  send(g, down ? EV_KEYDOWN : EV_KEYUP, pl, 3);
}
void gui_focus(gui *g, int on) { i32 pl[1] = {on ? 1 : 0}; send(g, EV_FOCUS, pl, 1); }

void gui_size(gui *g, int *w, int *h) { *w = g->cw; *h = g->ch; }
int gui_locked(gui *g) { return g->cursor == PTR_LOCK; }
int gui_attached(gui *g) { return g->mb && (g->evmask & 4); }
int gui_wants_mouse(gui *g) { return g->mb && (g->evmask & MASK[EV_MOVE]); }
int gui_ring(gui *g) { return g->mb; }
u32 gui_flips(gui *g) { return g->flips; }
u32 gui_switches(gui *g) { return g->switches; }
int gui_screen(gui *g) { return g->screen; }

/* the platform's modes (screen_modes), and the one it is in */
void gui_set_modes(gui *g, const int *w, const int *h, int n, int cw, int ch) {
  if (n > NMODES) n = NMODES;
  for (int i = 0; i < n; i++) { g->mode_w[i] = w[i]; g->mode_h[i] = h[i]; }
  g->nmodes = n < 0 ? 0 : n;
  g->mode_cw = cw; g->mode_ch = ch;
}
/* a mode the guest asked for (MODE), taken: 1 and its size */
int gui_mode_request(gui *g, int *w, int *h) {
  if (!g->mode_req) return 0;
  g->mode_req = 0; *w = g->req_w; *h = g->req_h;
  return 1;
}
void gui_mode_now(gui *g, int w, int h) { g->mode_cw = w; g->mode_ch = h; }

u32 *gui_front(gui *g, int *w, int *h) { *w = g->cw; *h = g->ch; return g->front; }
/* the whole display to be shown again (pc.c: back from the text console) */
void gui_redraw_all(gui *g) { dirty(g, 0, 0, g->cw, g->ch); }
/* the canvas as last shown, scaled to W x H by the nearest pixel, into OUT
 * (0x00RRGGBB): a guest's screen in Machines (hv.c THUMB); -1 if none */
int gui_thumb(gui *g, u32 *out, int w, int h) {
  if (!g->front || g->cw <= 0 || g->ch <= 0 || w <= 0 || h <= 0) return -1;
  for (int y = 0; y < h; y++) {
    const u32 *row = g->front + (size_t)((i64)y * g->ch / h) * g->cw;
    for (int x = 0; x < w; x++) out[(size_t)y * w + x] = row[(i64)x * g->cw / w] & 0xffffff;
  }
  return 0;
}
int gui_take_dirty(gui *g, int *x0, int *y0, int *x1, int *y1) {
  if (g->fx1 <= g->fx0 || g->fy1 <= g->fy0) return 0;
  *x0 = g->fx0; *y0 = g->fy0; *x1 = g->fx1; *y1 = g->fy1;
  g->fx0 = g->fy0 = 1 << 30; g->fx1 = g->fy1 = -(1 << 30);
  return 1;
}
int gui_pointer(gui *g, int *x, int *y) {
  *x = g->px; *y = g->py;
  return g->cursor == PTR_NONE || g->cursor == PTR_LOCK ? -1 : g->cursor;
}
void gui_stats(gui *g, u32 *commands, u32 *presents, u32 *events, u32 *flips) {
  *commands = g->commands; *presents = g->presents; *events = g->events; *flips = g->flips;
}
/* the rings' counts: commands drawn and the words they came in (the
 * guest's count of words is past 2^31 after a day or so of a desktop's
 * drawing: c4pc-dispwatch), events put and their words */
void gui_rings(gui *g, u32 *commands, uint64_t *cwords, u32 *events, uint64_t *ewords) {
  *commands = g->commands; *cwords = g->cmd_words; *events = g->ev_sent; *ewords = g->ev_words;
}

/* a register read or written by machine M's CPU (engine.c): its task's
 * space is the one the device reaches into (dm). A fault in it unwinds
 * past the clearing (par.c's bus_fn, mmu_rethrow): each access sets it
 * afresh, and gui_tick clears it */
i32 gui_rd(gui *g, machine *m, u32 a) { g->ask = m; i32 v = gui_read32(g, a); g->ask = 0; return v; }
void gui_wr(gui *g, machine *m, u32 a, i32 v) { g->ask = m; gui_write32(g, a, v); g->ask = 0; }
