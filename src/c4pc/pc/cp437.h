/* cp437.h -- a text screen's character drawn into a cell of pixels, as a
 * PC's text mode draws it. The cells (pc.c's VGA text, vterm.h's for a
 * guest's console) keep CP437: vterm.h turns UTF-8 into CP437's nearest
 * glyph, so tdoom's half blocks are 0xDF and 0xDC. font.c's 256 glyphs are
 * Latin-1's though (mkfont.py takes code points 0-255 from DejaVu Sans
 * Mono), and drawn by the byte itself 0xDF was Latin-1's sharp s and 0xDC
 * its capital U with diaeresis (Machines' Console and hvweb's view,
 * 2026-12-27). So: CP437's blocks, shades and box drawing are drawn as
 * shapes that fill the cell, as a text mode's font has them, so that
 * neighbours meet; its letters and signs that Latin-1 has are font.c's
 * glyph of that code; the rest ASCII's nearest. Static, for screen.c and
 * its test (src/c4pc/tests/test-cp437.c) alike. */
#ifndef CP437_H
#define CP437_H
/* (font.h first: its glyph and font_glyph) */

/* what font.c draws for each byte: its Latin-1 code (ASCII's nearest where
 * Latin-1 has none: Greek letters, arrows, card suits, maths signs), 0 for
 * a shape (cp437_shape) */
static const unsigned char CP437_MAP[256] = {
  0x20, 0x6f, 0x6f, 0x2a, 0x2a, 0x2a, 0x2a, 0xb7, 0x23, 0x6f, 0x6f, 0x6f, 0x2b, 0x64, 0x64, 0x2a,
  0x3e, 0x3c, 0x7c, 0x21, 0xb6, 0xa7, 0x00, 0x7c, 0x5e, 0x76, 0x3e, 0x3c, 0x4c, 0x2d, 0x5e, 0x76,
  0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f,
  0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f,
  0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4c, 0x4d, 0x4e, 0x4f,
  0x50, 0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5b, 0x5c, 0x5d, 0x5e, 0x5f,
  0x60, 0x61, 0x62, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x6b, 0x6c, 0x6d, 0x6e, 0x6f,
  0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x5e,
  0xc7, 0xfc, 0xe9, 0xe2, 0xe4, 0xe0, 0xe5, 0xe7, 0xea, 0xeb, 0xe8, 0xef, 0xee, 0xec, 0xc4, 0xc5,
  0xc9, 0xe6, 0xc6, 0xf4, 0xf6, 0xf2, 0xfb, 0xf9, 0xff, 0xd6, 0xdc, 0xa2, 0xa3, 0xa5, 0x50, 0x66,
  0xe1, 0xed, 0xf3, 0xfa, 0xf1, 0xd1, 0xaa, 0xba, 0xbf, 0xac, 0xac, 0xbd, 0xbc, 0xa1, 0xab, 0xbb,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x61, 0xdf, 0x47, 0x70, 0x45, 0x73, 0xb5, 0x74, 0x4f, 0x4f, 0x4f, 0x64, 0x38, 0x6f, 0x65, 0x6e,
  0x3d, 0xb1, 0x3e, 0x3c, 0x7c, 0x7c, 0xf7, 0x7e, 0xb0, 0xb7, 0xb7, 0x76, 0x6e, 0xb2, 0x00, 0x20,
};
/* box drawing, 0xB3-0xDA: its strokes up, down, left and right, 0 none,
 * 1 single, 2 double, a hex digit each (U D L R) */
static const unsigned short CP437_BOX[40] = {
  0x1100, 0x1110, 0x1120, 0x2210, 0x0210, 0x0120, 0x2220, 0x2200, 0x0220, 0x2020, 0x2010, 0x1020, 0x0110,
  0x1001, 0x1011, 0x0111, 0x1101, 0x0011, 0x1111, 0x1102, 0x2201, 0x2002, 0x0202, 0x2022, 0x0222, 0x2202,
  0x0022, 0x2222, 0x1022, 0x2011, 0x0122, 0x0211, 0x2001, 0x1002, 0x0102, 0x0201, 0x2211, 0x1122, 0x1010,
  0x0101 };

/* FG over BG by A (0-255), each of the three bytes */
static inline unsigned cp437_mix(unsigned fg, unsigned bg, int a) {
  unsigned o = 0;
  for (int s = 0; s < 24; s += 8) {
    unsigned f = (fg >> s) & 255, b = (bg >> s) & 255;
    o |= ((b * (255 - (unsigned)a) + f * (unsigned)a + 127) / 255) << s;
  }
  return o;
}
static inline void cp437_fill(unsigned *cell, int stride, int w, int h, int x0, int y0, int x1, int y1, unsigned c) {
  if (x0 < 0) x0 = 0;
  if (y0 < 0) y0 = 0;
  if (x1 > w) x1 = w;
  if (y1 > h) y1 = h;
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) cell[y * stride + x] = c;
}
/* CH as a shape into the cell (W x H, rows STRIDE apart; its background
 * already there): 1, or 0 not one */
static inline int cp437_shape(unsigned *cell, int stride, int w, int h, int ch, unsigned fg, unsigned bg) {
  int t = w >= 12 ? 2 : 1;                              /* a stroke's width */
  int g = w / 4 < 2 ? 2 : w / 4;                         /* a double's two strokes, from the middle */
  int cx = (w - t) / 2, cy = (h - t) / 2;
  switch (ch) {
  case 0xb0: case 0xb1: case 0xb2:                      /* the shades: a quarter, a half, three quarters */
    cp437_fill(cell, stride, w, h, 0, 0, w, h, cp437_mix(fg, bg, ch == 0xb0 ? 64 : ch == 0xb1 ? 128 : 192));
    return 1;
  case 0xdb: cp437_fill(cell, stride, w, h, 0, 0, w, h, fg); return 1;            /* the full block */
  case 0xdc: cp437_fill(cell, stride, w, h, 0, h / 2, w, h, fg); return 1;        /* the lower half */
  case 0xdd: cp437_fill(cell, stride, w, h, 0, 0, w / 2, h, fg); return 1;        /* the left half */
  case 0xde: cp437_fill(cell, stride, w, h, w / 2, 0, w, h, fg); return 1;        /* the right half */
  case 0xdf: cp437_fill(cell, stride, w, h, 0, 0, w, h / 2, fg); return 1;        /* the upper half */
  case 0xfe: cp437_fill(cell, stride, w, h, w / 4, h / 2 - w / 4, w - w / 4, h / 2 + w / 4, fg); return 1;   /* the small square */
  case 0x16: cp437_fill(cell, stride, w, h, 0, h - h / 4, w, h - h / 12, fg); return 1;                      /* the thick bar */
  }
  if (ch < 0xb3 || ch > 0xda) return 0;
  int b = CP437_BOX[ch - 0xb3], u = b >> 12 & 15, d = b >> 8 & 15, l = b >> 4 & 15, r = b & 15;
  /* where the strokes cross: a double's spread, so that the others reach it */
  int vx0 = (u == 2 || d == 2) ? cx - g : cx, vx1 = (u == 2 || d == 2) ? cx + g + t : cx + t;
  int hy0 = (l == 2 || r == 2) ? cy - g : cy, hy1 = (l == 2 || r == 2) ? cy + g + t : cy + t;
  if (u) {
    int ye = l || r ? hy1 : cy + t;
    if (u == 1) cp437_fill(cell, stride, w, h, cx, 0, cx + t, ye, fg);
    else { cp437_fill(cell, stride, w, h, cx - g, 0, cx - g + t, ye, fg); cp437_fill(cell, stride, w, h, cx + g, 0, cx + g + t, ye, fg); }
  }
  if (d) {
    int ys = l || r ? hy0 : cy;
    if (d == 1) cp437_fill(cell, stride, w, h, cx, ys, cx + t, h, fg);
    else { cp437_fill(cell, stride, w, h, cx - g, ys, cx - g + t, h, fg); cp437_fill(cell, stride, w, h, cx + g, ys, cx + g + t, h, fg); }
  }
  if (l) {
    int xe = u || d ? vx1 : cx + t;
    if (l == 1) cp437_fill(cell, stride, w, h, 0, cy, xe, cy + t, fg);
    else { cp437_fill(cell, stride, w, h, 0, cy - g, xe, cy - g + t, fg); cp437_fill(cell, stride, w, h, 0, cy + g, xe, cy + g + t, fg); }
  }
  if (r) {
    int xs = u || d ? vx0 : cx;
    if (r == 1) cp437_fill(cell, stride, w, h, xs, cy, w, cy + t, fg);
    else { cp437_fill(cell, stride, w, h, xs, cy - g, w, cy - g + t, fg); cp437_fill(cell, stride, w, h, xs, cy + g, w, cy + g + t, fg); }
  }
  return 1;
}
/* CH (CP437) into the cell: a shape, else font.c's glyph of its Latin-1
 * code at SIZE16 with its baseline BASE rows down, anti-aliased over BG */
static inline void cp437_cell(unsigned *cell, int stride, int w, int h, int ch, unsigned fg, unsigned bg, int size16, int base) {
  ch &= 255;
  if (cp437_shape(cell, stride, w, h, ch, fg, bg)) return;
  int c = CP437_MAP[ch];
  if (c <= 32) return;
  const glyph *gl = font_glyph(0, size16, c);
  if (!gl) return;
  for (int j = 0; j < gl->h; j++) {
    int y = base + gl->y0 + j;
    if (y < 0 || y >= h) continue;
    for (int i = 0; i < gl->w; i++) {
      int x = gl->x0 + i, a = gl->a[j * gl->w + i];
      if (x < 0 || x >= w || !a) continue;
      cell[y * stride + x] = cp437_mix(fg, bg, a);
    }
  }
}
#endif
