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
  int ul;                              /* ESC [ 4 m: blanks are written underlined (VT_UL) */
  int sx[2], sy[2], sg0[2], sul[2]; uint16_t sattr[2];  /* ESC 7 / ESC [ s: the cursor saved, each screen's own */
  int alt;                             /* on the alternate screen (ESC [ ? 1049 h) ... */
  uint16_t other[VT_CELLS];            /* ... and the screen it is not on */
  /* what the terminal says back (ESC [ 6 n): to the program's keyboard, or 0 for nowhere */
  void (*reply)(void *ctx, const char *s, int n);
  void *ctx;
  int u8n, u8got, u8cp; uint8_t u8b[4];   /* a UTF-8 character being read (vt_putu) */
} vterm;

static inline int vt_bot(vterm *v) { return v->bot1 ? v->bot1 - 1 : VT_ROWS - 1; }
/* an underlined blank: a 16-bit cell has no room for the attribute, so it is a
 * character, the one CP437 has blank a second time (its no-break space, which
 * vt_lat1 gives as a plain one). screen.c draws it as a line, in the cell's
 * colour; the VGA's own text screen gets an underscore. Other characters are
 * not underlined here */
enum { VT_UL = 0xff };
static inline uint16_t vt_vga(uint16_t c) { return (c & 0xff) == VT_UL ? (uint16_t)((c & 0xff00) | '_') : c; }
static inline void vt_set(vterm *v, int i, uint16_t c) { v->cells[i] = c; if (v->mirror) v->mirror[i] = vt_vga(c); }
static inline void vt_show(vterm *v, int from, int to) { if (v->mirror) for (int i = from; i < to; i++) v->mirror[i] = vt_vga(v->cells[i]); }
/* a blank as an erase leaves it: in the colours now */
static inline uint16_t vt_blank(vterm *v) { return (uint16_t)(v->attr | ' '); }
static inline void vt_clear(vterm *v, int from, int to) { uint16_t b = vt_blank(v); for (int i = from; i < to; i++) vt_set(v, i, b); }
static inline void vt_init(vterm *v, volatile uint16_t *mirror) {
  v->x = v->y = 0; v->attr = 0x0700; v->esc = v->n = v->priv = 0; v->mirror = mirror;
  v->top = 0; v->bot1 = 0; v->wrap = v->nowrap = v->appcur = v->hide = v->g0 = v->ul = v->alt = 0;
  for (int i = 0; i < 2; i++) { v->sx[i] = v->sy[i] = v->sg0[i] = v->sul[i] = 0; v->sattr[i] = 0x0700; }
  v->u8n = v->u8got = v->u8cp = 0;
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
static inline void vt_save(vterm *v) { int a = v->alt; v->sx[a] = v->x; v->sy[a] = v->y; v->sattr[a] = v->attr; v->sg0[a] = v->g0; v->sul[a] = v->ul; }
static inline void vt_restore(vterm *v) {
  int a = v->alt;
  v->x = v->sx[a]; v->y = v->sy[a]; v->attr = v->sattr[a]; v->g0 = v->sg0[a]; v->ul = v->sul[a]; v->wrap = 0;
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
/* a 256-colour (SGR 38;5;N, 48;5;N) or 24-bit (38;2;R;G;B) colour as the
 * nearest of the VGA's: 16 for the foreground, the first 8 for the
 * background (its bit 3 is not bright here), so that a program that
 * paints in 256 colours (btop, tdoom's 256-colour mode) comes out in
 * colour rather than in the grey it was given before, when they were
 * skipped. RGB < 0: palette entry N */
static inline int vt_nearest(int n, int r, int g, int b, int bg) {
  static const uint8_t vga[16][3] = { {0,0,0}, {0,0,170}, {0,170,0}, {0,170,170}, {170,0,0}, {170,0,170}, {170,85,0}, {170,170,170},
    {85,85,85}, {85,85,255}, {85,255,85}, {85,255,255}, {255,85,85}, {255,85,255}, {255,255,85}, {255,255,255} };
  static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
  static const uint8_t ansi16[16] = { 0, 4, 2, 6, 1, 5, 3, 7, 8, 12, 10, 14, 9, 13, 11, 15 };
  if (r < 0) {
    if (n < 0 || n > 255) return 7;
    if (n < 16) return bg ? ansi16[n] & 7 : ansi16[n];          /* the 16: the ANSI order, as SGR 30-37, 90-97 */
    if (n < 232) { n -= 16; r = lv[n / 36]; g = lv[n / 6 % 6]; b = lv[n % 6]; }
    else r = g = b = 8 + 10 * (n - 232);
  }
  int best = 0, bd = 1 << 30;
  for (int k = 0; k < (bg ? 8 : 16); k++) {
    int dr = r - vga[k][0], dg = g - vga[k][1], db = b - vga[k][2], d = dr * dr + dg * dg + db * db;
    if (d < bd) { bd = d; best = k; }
  }
  return best;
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
      if (!v->n) { v->attr = 0x0700; v->ul = 0; break; }
      for (int i = 0; i < v->n; i++) {
        int a = v->args[i];
        if (a == 0) { v->attr = 0x0700; v->ul = 0; }
        else if (a == 4) v->ul = 1;
        else if (a == 24) v->ul = 0;
        else if (a == 1) v->attr |= 0x0800;
        else if (a == 22) v->attr &= 0xf7ff;
        else if (a == 7) v->attr = (uint16_t)(((v->attr & 0x0f00) << 4) | ((v->attr & 0xf000) >> 4));
        else if (a >= 30 && a <= 37) v->attr = (uint16_t)((v->attr & 0xf800) | ansi_vga[a - 30] << 8);
        else if (a >= 40 && a <= 47) v->attr = (uint16_t)((v->attr & 0x0fff) | ansi_vga[a - 40] << 12);
        else if (a >= 90 && a <= 97) v->attr = (uint16_t)((v->attr & 0xf000) | (ansi_vga[a - 90] | 8) << 8);
        else if (a >= 100 && a <= 107) v->attr = (uint16_t)((v->attr & 0x0fff) | ansi_vga[a - 100] << 12);
        else if (a == 39) v->attr = (uint16_t)((v->attr & 0xf800) | 0x0700);
        else if (a == 49) v->attr &= 0x0fff;
        else if ((a == 38 || a == 48) && i + 1 < v->n) {
          int k = -1;
          if (v->args[i + 1] == 5 && i + 2 < v->n) k = vt_nearest(v->args[i + 2], -1, 0, 0, a == 48);
          else if (v->args[i + 1] == 2 && i + 4 < v->n) k = vt_nearest(0, v->args[i + 2], v->args[i + 3], v->args[i + 4], a == 48);
          if (k >= 0 && a == 38) v->attr = (uint16_t)((v->attr & 0xf000) | k << 8);
          else if (k >= 0) v->attr = (uint16_t)((v->attr & 0x0fff) | k << 12);
          i += v->args[i + 1] == 5 ? 2 : v->args[i + 1] == 2 ? 4 : 1;
        }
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
  if ((c & 0xff) == VT_UL) c = ' ';
  if (v->ul && c == ' ') c = VT_UL;
  if (v->wrap) { v->x = 0; vt_index(v); }
  vt_set(v, v->y * VT_COLS + v->x, (uint16_t)(v->attr | (uint8_t)c));
  if (v->x < VT_COLS - 1) v->x++;
  else if (!v->nowrap) v->wrap = 1;
}
/* UTF-8 (B6 of plan-btop.md): a character past ASCII as CP437's nearest
 * glyph -- Latin-1's letters and signs that CP437 has; box drawing, single
 * lines (heavy and rounded ones as light and square) and double; blocks,
 * shades, quadrants and braille by how much of the cell they fill; the
 * square, triangles and arrows -- and "?" for the rest, two for a wide
 * one. Bytes that are not UTF-8 are CP437's own, as all bytes were before. */
static const uint8_t vt_lat1[96] = {   /* U+00A0 to U+00FF */
  ' ', 0xad, 0x9b, 0x9c, '?', 0x9d, '|', 0x15, '"', 'c', 0xa6, 0xae, 0xaa, '-', 'r', '-',
  0xf8, 0xf1, 0xfd, '3', '\'', 0xe6, 0x14, 0xfa, ',', '1', 0xa7, 0xaf, 0xac, 0xab, '?', 0xa8,
  'A', 'A', 'A', 'A', 0x8e, 0x8f, 0x92, 0x80, 'E', 0x90, 'E', 'E', 'I', 'I', 'I', 'I',
  'D', 0xa5, 'O', 'O', 'O', 'O', 0x99, 'x', 'O', 'U', 'U', 'U', 0x9a, 'Y', '?', 0xe1,
  0x85, 0xa0, 0x83, 'a', 0x84, 0x86, 0x91, 0x87, 0x8a, 0x82, 0x88, 0x89, 0x8d, 0xa1, 0x8c, 0x8b,
  '?', 0xa4, 0x95, 0xa2, 0x93, 'o', 0x94, 0xf6, 'o', 0x97, 0xa3, 0x96, 0x81, 'y', '?', 0x98 };
static const uint8_t vt_box2[27] = {   /* U+2552 to U+256C: the double lines' corners, tees, cross */
  0xd5, 0xd6, 0xc9, 0xb8, 0xb7, 0xbb, 0xd4, 0xd3, 0xc8, 0xbe, 0xbd, 0xbc, 0xc6, 0xc7, 0xcc,
  0xb5, 0xb6, 0xb9, 0xd1, 0xd2, 0xcb, 0xcf, 0xd0, 0xca, 0xd8, 0xd7, 0xce };
static const uint8_t vt_blocks[32] = {   /* U+2580 to U+259F */
  0xdf, '_', '_', 0xdc, 0xdc, 0xdc, 0xdb, 0xdb, 0xdb, 0xdb, 0xdb, 0xdd, 0xdd, 0xdd, 0xdd, '|',
  0xde, 0xb0, 0xb1, 0xb2, 0xdf, 0xde, 0xdc, 0xdc, 0xdf, 0xdb, 0xb1, 0xdb, 0xdb, 0xdf, 0xb1, 0xdb };
static inline int vt_cp437(int u) {
  if (u < 0xa0) return u < 0x80 ? u : '?';
  if (u < 0x100) return vt_lat1[u - 0xa0];
  if (u == 0x2500 || u == 0x2501 || u == 0x2504 || u == 0x2505 || u == 0x2508 || u == 0x2509 || u == 0x254c || u == 0x254d) return 0xc4;
  if (u == 0x2502 || u == 0x2503 || u == 0x2506 || u == 0x2507 || u == 0x250a || u == 0x250b || u == 0x254e || u == 0x254f) return 0xb3;
  if ((u >= 0x250c && u <= 0x250f) || u == 0x256d) return 0xda;
  if ((u >= 0x2510 && u <= 0x2513) || u == 0x256e) return 0xbf;
  if ((u >= 0x2514 && u <= 0x2517) || u == 0x2570) return 0xc0;
  if ((u >= 0x2518 && u <= 0x251b) || u == 0x256f) return 0xd9;
  if (u >= 0x251c && u <= 0x2523) return 0xc3;
  if (u >= 0x2524 && u <= 0x252b) return 0xb4;
  if (u >= 0x252c && u <= 0x2533) return 0xc2;
  if (u >= 0x2534 && u <= 0x253b) return 0xc1;
  if (u >= 0x253c && u <= 0x254b) return 0xc5;
  if (u == 0x2550) return 0xcd;
  if (u == 0x2551) return 0xba;
  if (u >= 0x2552 && u <= 0x256c) return vt_box2[u - 0x2552];
  if (u >= 0x2574 && u <= 0x257f) return u & 1 ? 0xb3 : 0xc4;
  if (u >= 0x2580 && u <= 0x259f) return vt_blocks[u - 0x2580];
  if (u >= 0x2800 && u <= 0x28ff) {   /* braille: by its dots */
    int n = 0; for (int d = u & 0xff; d; d >>= 1) n += d & 1;   /* no libgcc on the bare PC: no popcount */
    return n == 0 ? ' ' : n <= 2 ? 0xb0 : n <= 5 ? 0xb1 : n <= 7 ? 0xb2 : 0xdb;
  }
  if (u == 0x25a0 || u == 0x25aa) return 0xfe;
  if (u == 0x25b2 || u == 0x25b4) return 0x1e;
  if (u == 0x25bc || u == 0x25be) return 0x1f;
  if (u == 0x25ba || u == 0x25b6) return 0x10;
  if (u == 0x25c4 || u == 0x25c0) return 0x11;
  if (u == 0x2190) return 0x1b;
  if (u == 0x2191) return 0x18;
  if (u == 0x2192) return 0x1a;
  if (u == 0x2193) return 0x19;
  if (u == 0x21b5) return 0x11;
  if (u == 0x2022) return 0x07;
  if (u == 0x2219 || u == 0x22c5) return 0xfa;
  if (u == 0x2070) return '0';
  if (u >= 0x2074 && u <= 0x2079) return '0' + u - 0x2070;
  if (u == 0x207f) return 0xfc;
  if (u == 0x2010 || u == 0x2011 || u == 0x2013 || u == 0x2014 || u == 0x2212) return '-';
  if (u == 0x2018 || u == 0x2019) return '\'';
  if (u == 0x201c || u == 0x201d) return '"';
  return '?';
}
static inline void vt_char(vterm *v, int c);
static inline void vt_putu(vterm *v, int u) {
  if ((u >= 0x300 && u <= 0x36f) || (u >= 0x200b && u <= 0x200f) || (u >= 0xfe00 && u <= 0xfe0f)) return;
  vt_char(v, vt_cp437(u));
  if ((u >= 0x1100 && u <= 0x115f) || (u >= 0x2e80 && u <= 0xa4cf && u != 0x303f) ||
      (u >= 0xac00 && u <= 0xd7a3) || (u >= 0xf900 && u <= 0xfaff) || (u >= 0xfe30 && u <= 0xfe4f) ||
      (u >= 0xff00 && u <= 0xff60) || (u >= 0xffe0 && u <= 0xffe6) || (u >= 0x1f300 && u <= 0x1f64f) ||
      (u >= 0x1f900 && u <= 0x1f9ff) || (u >= 0x20000 && u <= 0x3fffd)) vt_char(v, '?');
}
/* the bytes of a character cut short: CP437's */
static inline void vt_u8flush(vterm *v) {
  for (int k = 0; k < v->u8got; k++) vt_char(v, v->u8b[k]);
  v->u8n = v->u8got = 0;
}

/* C written: 1 when it ended an escape sequence (the cursor may have moved) */
static inline int vt_put(vterm *v, int c) {
  if (v->u8n) {                        /* only between sequences: see below */
    int b = c & 0xff;
    if (b >= 0x80 && b < 0xc0) {
      v->u8cp = (v->u8cp << 6) | (b & 63);
      v->u8b[v->u8got++] = (uint8_t)b;
      if (v->u8got == v->u8n) {
        int u = v->u8cp, b0 = v->u8b[0];
        v->u8n = v->u8got = 0;
        vt_putu(v, u > 0x10ffff || (b0 == 0xe0 && u < 0x800) || (b0 == 0xf0 && u < 0x10000) ? '?' : u);
      }
      return 0;
    }
    vt_u8flush(v);
  }
  if (v->esc == 1) {
    v->esc = 0;
    switch (c) {
      case '[': v->esc = 2; v->n = 0; v->priv = 0; v->args[0] = 0; return 0;
      case '(': v->esc = 3; return 0;
      case ')': case '*': case '+': case '#': case '%': v->esc = 4; return 0;
      case ']': case 'P': case '^': case '_': v->esc = 5; v->n = 0; return 0;   /* a string: a title, ... */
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
  if (v->esc == 5) {                   /* ... dropped, to its BEL or ESC \ (or 512 bytes) */
    if (c == 7 || ++v->n > 512) v->esc = 0;
    else if (c == 27) v->esc = 4;
    if (!v->esc) v->n = 0;
    return 0;
  }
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
  else if ((c & 0xff) >= 0xc2 && (c & 0xff) <= 0xf4) {   /* a UTF-8 character's first byte */
    int b = c & 0xff;
    v->u8n = b < 0xe0 ? 2 : b < 0xf0 ? 3 : 4;
    v->u8got = 1; v->u8b[0] = (uint8_t)b;
    v->u8cp = b & (b < 0xe0 ? 31 : b < 0xf0 ? 15 : 7);
  }
  else if (c >= 32 || c < 0) vt_char(v, c);
  return 0;
}
/* the cursor's cell; VT_CELLS, off the screen, while it is hidden (ESC [ ? 25 l) */
static inline int vt_cursor(vterm *v) { return v->hide ? VT_CELLS : v->y * VT_COLS + v->x; }

#endif
