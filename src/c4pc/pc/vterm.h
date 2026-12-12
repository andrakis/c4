/* vterm.h -- an 80 x 25 text screen as the VGA keeps it (a 16-bit cell
 * each: the character, then its colours), written as a terminal: CR, LF,
 * backspace, tab, and the escapes the c4ix terminfo entry names
 * (docs/c4ix-terminal.md): cursor moves, erases, colours, a scroll region,
 * lines and characters put in and taken out, the cursor saved, the
 * alternate screen, cursor keys as ESC O, line drawing (as CP437's
 * glyphs), autowrap, and the cursor's place reported. The PC's own
 * console is one (pc.c, shown on the VGA's text screen, or drawn on the
 * framebuffer by screen.c's screen_console), and so is each hypervisor
 * guest's (hv.c: a guest with no display ring shows it when attached, and
 * in Machines). Static, for both to include; c4pc-host's --vt runs its
 * console through one (test-vt). */
#ifndef C4PC_VTERM_H
#define C4PC_VTERM_H

enum { VT_COLS = 80, VT_ROWS = 25, VT_CELLS = VT_COLS * VT_ROWS };

typedef struct vterm {
  uint16_t cells[VT_CELLS];
  int x, y;
  uint16_t attr;
  int esc, args[8], n, priv;
  volatile uint16_t *mirror;           /* also written here (the VGA's text memory), or 0 */
  /* 0 in a vterm not yet vt_init'd (pc.c's is static) means what vt_init sets */
  int top, bot1;                       /* the scroll region: rows top to bot1 - 1 (0: the last row) */
  int wrap;                            /* the last column written: the next character wraps first */
  int nowrap;                          /* ESC [ ? 7 l: the last column is written over */
  int appcur;                          /* ESC [ ? 1 h: the cursor keys send ESC O A (the keyboard asks) */
  int hide;                            /* ESC [ ? 25 l */
  int g0;                              /* ESC ( 0: line drawing */
  int sx, sy, sg0; uint16_t sattr;     /* ESC 7 / ESC [ s: the cursor saved */
  int alt;                             /* on the alternate screen (ESC [ ? 1049 h) ... */
  uint16_t other[VT_CELLS];            /* ... and the screen it is not on */
  /* what the terminal says back (ESC [ 6 n): to the program's keyboard, or 0 for nowhere */
  void (*reply)(void *ctx, const char *s, int n);
  void *ctx;
} vterm;

static inline int vt_bot(vterm *v) { return v->bot1 ? v->bot1 - 1 : VT_ROWS - 1; }
static inline void vt_set(vterm *v, int i, uint16_t c) { v->cells[i] = c; if (v->mirror) v->mirror[i] = c; }
static inline void vt_show(vterm *v, int from, int to) { if (v->mirror) for (int i = from; i < to; i++) v->mirror[i] = v->cells[i]; }
/* a blank as an erase leaves it: in the colours now */
static inline uint16_t vt_blank(vterm *v) { return (uint16_t)(v->attr | ' '); }
static inline void vt_clear(vterm *v, int from, int to) { uint16_t b = vt_blank(v); for (int i = from; i < to; i++) vt_set(v, i, b); }
static inline void vt_init(vterm *v, volatile uint16_t *mirror) {
  v->x = v->y = 0; v->attr = 0x0700; v->esc = v->n = v->priv = 0; v->mirror = mirror;
  v->top = 0; v->bot1 = 0; v->wrap = v->nowrap = v->appcur = v->hide = v->g0 = v->alt = 0;
  v->sx = v->sy = v->sg0 = 0; v->sattr = 0x0700;
  for (int i = 0; i < VT_CELLS; i++) v->cells[i] = v->other[i] = 0x0700 | ' ';
  vt_show(v, 0, VT_CELLS);
}
/* rows a to b (inclusive) up by n: what leaves at a is gone, blanks come in at b */
static inline void vt_up(vterm *v, int a, int b, int n) {
  if (n > b - a + 1) n = b - a + 1;
  if (n <= 0) return;
  memmove(v->cells + a * VT_COLS, v->cells + (a + n) * VT_COLS, (size_t)(b - a + 1 - n) * VT_COLS * 2);
  for (int i = (b + 1 - n) * VT_COLS; i < (b + 1) * VT_COLS; i++) v->cells[i] = vt_blank(v);
  vt_show(v, a * VT_COLS, (b + 1) * VT_COLS);
}
/* ... down by n: blanks in at a */
static inline void vt_down(vterm *v, int a, int b, int n) {
  if (n > b - a + 1) n = b - a + 1;
  if (n <= 0) return;
  memmove(v->cells + (a + n) * VT_COLS, v->cells + a * VT_COLS, (size_t)(b - a + 1 - n) * VT_COLS * 2);
  for (int i = a * VT_COLS; i < (a + n) * VT_COLS; i++) v->cells[i] = vt_blank(v);
  vt_show(v, a * VT_COLS, (b + 1) * VT_COLS);
}
/* LF and ESC D: down a row, the region scrolling at its foot */
static inline void vt_index(vterm *v) {
  v->wrap = 0;
  if (v->y == vt_bot(v)) vt_up(v, v->top, vt_bot(v), 1);
  else if (v->y < VT_ROWS - 1) v->y++;
}
/* ESC M: up a row, the region scrolling at its head */
static inline void vt_rindex(vterm *v) {
  v->wrap = 0;
  if (v->y == v->top) vt_down(v, v->top, vt_bot(v), 1);
  else if (v->y > 0) v->y--;
}
static inline void vt_reply(vterm *v, const char *s) { int n = 0; while (s[n]) n++; if (v->reply) v->reply(v->ctx, s, n); }
static inline void vt_save(vterm *v) { v->sx = v->x; v->sy = v->y; v->sattr = v->attr; v->sg0 = v->g0; }
static inline void vt_restore(vterm *v) {
  v->x = v->sx; v->y = v->sy; v->attr = v->sattr; v->g0 = v->sg0; v->wrap = 0;
}
/* to the alternate screen (on 1) or back (0) */
static inline void vt_screen(vterm *v, int on) {
  if (on == v->alt) return;
  for (int i = 0; i < VT_CELLS; i++) { uint16_t t = v->cells[i]; v->cells[i] = v->other[i]; v->other[i] = t; }
  v->alt = on;
  if (on) vt_clear(v, 0, VT_CELLS); else vt_show(v, 0, VT_CELLS);
}
static inline void vt_mode(vterm *v, int a, int on) {
  if (!v->priv) return;                /* ANSI modes (insert, ...): none */
  switch (a) {
    case 1: v->appcur = on; break;
    case 7: v->nowrap = !on; v->wrap = 0; break;
    case 25: v->hide = !on; break;
    case 47: case 1047: vt_screen(v, on); break;
    case 1049: if (on) { vt_save(v); vt_screen(v, 1); } else { vt_screen(v, 0); vt_restore(v); } break;
  }
}
static inline void vt_csi(vterm *v, int c) {
  static const uint8_t ansi_vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
  int a0 = v->n > 0 ? v->args[0] : 0, a1 = v->n > 1 ? v->args[1] : 0;
  int n = a0 ? a0 : 1, row = v->y * VT_COLS, bot = vt_bot(v);
  if (v->priv && c != 'h' && c != 'l') return;   /* ESC [ ? ...: only the modes */
  if (c != 'm') v->wrap = 0;
  switch (c) {
    /* up and down stop at the region's edge, from inside it */
    case 'A': { int lim = v->y >= v->top ? v->top : 0; v->y -= n; if (v->y < lim) v->y = lim; break; }
    case 'B': { int lim = v->y <= bot ? bot : VT_ROWS - 1; v->y += n; if (v->y > lim) v->y = lim; break; }
    case 'C': v->x += n; if (v->x > VT_COLS - 1) v->x = VT_COLS - 1; break;
    case 'D': v->x -= n; if (v->x < 0) v->x = 0; break;
    case 'E': v->x = 0; v->y += n; if (v->y > VT_ROWS - 1) v->y = VT_ROWS - 1; break;
    case 'F': v->x = 0; v->y -= n; if (v->y < 0) v->y = 0; break;
    case 'G': case '`': v->x = n - 1; if (v->x > VT_COLS - 1) v->x = VT_COLS - 1; break;
    case 'd': v->y = n - 1; if (v->y > VT_ROWS - 1) v->y = VT_ROWS - 1; break;
    case 'H': case 'f': v->y = n - 1; v->x = (a1 ? a1 : 1) - 1;
      if (v->y > VT_ROWS - 1) v->y = VT_ROWS - 1;
      if (v->x > VT_COLS - 1) v->x = VT_COLS - 1;
      break;
    case 'J':
      if (a0 == 2 || a0 == 3) vt_clear(v, 0, VT_CELLS);
      else if (a0 == 1) vt_clear(v, 0, row + v->x + 1);
      else vt_clear(v, row + v->x, VT_CELLS);
      break;
    case 'K':
      if (a0 == 2) vt_clear(v, row, row + VT_COLS);
      else if (a0 == 1) vt_clear(v, row, row + v->x + 1);
      else vt_clear(v, row + v->x, row + VT_COLS);
      break;
    case 'L': if (v->y >= v->top && v->y <= bot) { vt_down(v, v->y, bot, n); v->x = 0; } break;
    case 'M': if (v->y >= v->top && v->y <= bot) { vt_up(v, v->y, bot, n); v->x = 0; } break;
    case 'S': vt_up(v, v->top, bot, n); break;
    case 'T': vt_down(v, v->top, bot, n); break;
    case '@': case 'P': {
      int k = VT_COLS - v->x;
      if (n > k) n = k;
      uint16_t *r = v->cells + row;
      if (c == '@') memmove(r + v->x + n, r + v->x, (size_t)(k - n) * 2);
      else memmove(r + v->x, r + v->x + n, (size_t)(k - n) * 2);
      for (int i = 0; i < n; i++) r[c == '@' ? v->x + i : VT_COLS - n + i] = vt_blank(v);
      vt_show(v, row, row + VT_COLS);
      break;
    }
    case 'X': if (n > VT_COLS - v->x) n = VT_COLS - v->x; vt_clear(v, row + v->x, row + v->x + n); break;
    case 'r': {
      int t = (a0 ? a0 : 1) - 1, b = (a1 ? a1 : VT_ROWS) - 1;
      if (b > VT_ROWS - 1) b = VT_ROWS - 1;
      if (t >= b) break;
      v->top = t; v->bot1 = b + 1;
      v->x = 0; v->y = 0;
      break;
    }
    case 's': vt_save(v); break;
    case 'u': vt_restore(v); break;
    case 'h': case 'l': for (int i = 0; i < (v->n ? v->n : 1); i++) vt_mode(v, v->n ? v->args[i] : 0, c == 'h'); break;
    case 'n':
      if (a0 == 5) vt_reply(v, "\033[0n");
      else if (a0 == 6) {
        char b[16]; int k = 0, y = v->y + 1, x = v->x + 1;
        b[k++] = 27; b[k++] = '[';
        if (y >= 10) b[k++] = (char)('0' + y / 10);
        b[k++] = (char)('0' + y % 10); b[k++] = ';';
        if (x >= 10) b[k++] = (char)('0' + x / 10);
        b[k++] = (char)('0' + x % 10); b[k++] = 'R'; b[k] = 0;
        vt_reply(v, b);
      }
      break;
    case 'm':
      if (!v->n) { v->attr = 0x0700; break; }
      for (int i = 0; i < v->n; i++) {
        int a = v->args[i];
        if (a == 0) v->attr = 0x0700;
        else if (a == 1) v->attr |= 0x0800;
        else if (a == 22) v->attr &= 0xf7ff;
        else if (a == 7) v->attr = (uint16_t)(((v->attr & 0x0f00) << 4) | ((v->attr & 0xf000) >> 4));
        else if (a >= 30 && a <= 37) v->attr = (uint16_t)((v->attr & 0xf800) | ansi_vga[a - 30] << 8);
        else if (a >= 40 && a <= 47) v->attr = (uint16_t)((v->attr & 0x0fff) | ansi_vga[a - 40] << 12);
        else if (a >= 90 && a <= 97) v->attr = (uint16_t)((v->attr & 0xf000) | (ansi_vga[a - 90] | 8) << 8);
        else if (a >= 100 && a <= 107) v->attr = (uint16_t)((v->attr & 0x0fff) | ansi_vga[a - 100] << 12);
        else if (a == 39) v->attr = (uint16_t)((v->attr & 0xf800) | 0x0700);
        else if (a == 49) v->attr &= 0x0fff;
        else if ((a == 38 || a == 48) && i + 1 < v->n) i += v->args[i + 1] == 5 ? 2 : v->args[i + 1] == 2 ? 4 : 1;
      }
      break;
  }
}
/* DEC's line drawing (ESC ( 0), ` to ~, as CP437's glyphs */
static const uint8_t vt_acs[31] = {
  0x04, 0xb1, 'b', 'c', 'd', 'e', 0xf8, 0xf1, 0xb0, 0x0f, 0xd9, 0xbf, 0xda, 0xc0, 0xc5, 0xc4,
  0xc4, 0xc4, 0xc4, '_', 0xc3, 0xb4, 0xc1, 0xc2, 0xb3, 0xf3, 0xf2, 0xe3, '!', 0x9c, 0xfa };
static inline void vt_char(vterm *v, int c) {
  if (v->g0 && c >= 0x60 && c <= 0x7e) c = vt_acs[c - 0x60];
  if (v->wrap) { v->x = 0; vt_index(v); }
  vt_set(v, v->y * VT_COLS + v->x, (uint16_t)(v->attr | (uint8_t)c));
  if (v->x < VT_COLS - 1) v->x++;
  else if (!v->nowrap) v->wrap = 1;
}
/* C written: 1 when it ended an escape sequence (the cursor may have moved) */
static inline int vt_put(vterm *v, int c) {
  if (v->esc == 1) {
    v->esc = 0;
    switch (c) {
      case '[': v->esc = 2; v->n = 0; v->priv = 0; v->args[0] = 0; return 0;
      case '(': v->esc = 3; return 0;
      case ')': case '*': case '+': case '#': case '%': v->esc = 4; return 0;
      case '7': vt_save(v); return 1;
      case '8': vt_restore(v); return 1;
      case 'D': vt_index(v); return 1;
      case 'E': v->x = 0; vt_index(v); return 1;
      case 'M': vt_rindex(v); return 1;
      case 'c': { volatile uint16_t *m = v->mirror; void (*r)(void *, const char *, int) = v->reply; void *x = v->ctx;
        vt_init(v, m); v->reply = r; v->ctx = x; return 1; }
    }
    return 0;                          /* ESC = and ESC >, the keypad's modes: nothing here */
  }
  if (v->esc == 3) { v->esc = 0; v->g0 = c == '0'; return 0; }
  if (v->esc == 4) { v->esc = 0; return 0; }   /* G1-G3, line sizes: not kept */
  if (v->esc == 2) {
    if (c >= '0' && c <= '9') { if (!v->n) v->n = 1; v->args[v->n - 1] = v->args[v->n - 1] * 10 + (c - '0'); return 0; }
    if (c == ';') { if (!v->n) v->n = 1; if (v->n < 8) v->args[v->n++] = 0; return 0; }
    if (c == '?') { v->priv = 1; return 0; }
    if (c >= 0x20 && c < 0x40) { v->priv = 2; return 0; }   /* > = and intermediates: not ours */
    v->esc = 0;
    if (v->priv == 2) return 1;
    if (c >= 0x40 && c <= 0x7e) vt_csi(v, c);
    return 1;
  }
  if (c == 27) { v->esc = 1; return 0; }
  if (c == '\n' || c == 11 || c == 12) { v->x = 0; vt_index(v); }   /* a tty turns \n into \r\n */
  else if (c == '\r') { v->x = 0; v->wrap = 0; }
  else if (c == '\b') { if (v->x) v->x--; v->wrap = 0; }
  else if (c == '\t') { v->x = (v->x + 8) & ~7; if (v->x > VT_COLS - 1) v->x = VT_COLS - 1; v->wrap = 0; }
  else if (c >= 32 || c < 0) vt_char(v, c);
  return 0;
}
/* the cursor's cell; VT_CELLS, off the screen, while it is hidden (ESC [ ? 25 l) */
static inline int vt_cursor(vterm *v) { return v->hide ? VT_CELLS : v->y * VT_COLS + v->x; }

#endif
