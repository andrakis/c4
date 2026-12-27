/* test-cp437.c -- a text screen's characters as c4pc draws them
 * (src/c4pc/pc/cp437.h, which screen.c's console and the guests' text
 * screens use; make test-cp437, gcc only): CP437's blocks, shades and box
 * drawing as shapes that fill their cell, its letters as font.c's Latin-1
 * glyph of the same letter. Before, the byte was font.c's glyph itself:
 * 0xDF (the upper half block) was Latin-1's sharp s, 0xDC (the lower half)
 * its U with diaeresis (Machines' Console, tdoom, 2026-12-27). */
#include "c4pc.h"
#include "clib.h"
#include "font.h"
#include "pc/cp437.h"
#include "pc/vterm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* font.c's allocations, here alone (util.c would want the platform) */
void *xmalloc(size_t n) { void *p = calloc(1, n ? n : 1); if (!p) abort(); return p; }
void xfree(void *p) { free(p); }

enum { W = 8, H = 16 };
static const unsigned FG = 0xffff55, BG = 0x0000aa;
static unsigned px[H * W];
static int size16, base, fails;
static void ok(int c, const char *what) { printf("  %s  %s\n", c ? "ok  " : "FAIL", what); if (!c) fails = 1; }
static void draw(int ch) {
  for (int i = 0; i < W * H; i++) px[i] = BG;
  cp437_cell(px, W, W, H, ch, FG, BG, size16, base);
}
/* rows Y0..Y1-1, columns X0..X1-1 all C */
static int all(int x0, int y0, int x1, int y1, unsigned c) {
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (px[y * W + x] != c) return 0;
  return 1;
}
static int any(int x0, int y0, int x1, int y1, unsigned c) {
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) if (px[y * W + x] == c) return 1;
  return 0;
}
/* the cell as font.c's glyph of Latin-1 code C would draw it, compared */
static int as_glyph(int c) {
  static unsigned want[W * H];
  for (int i = 0; i < W * H; i++) want[i] = BG;
  const glyph *gl = font_glyph(0, size16, c);
  if (!gl) return 0;
  int inked = 0;
  for (int j = 0; j < gl->h; j++) for (int i = 0; i < gl->w; i++) {
    int x = gl->x0 + i, y = base + gl->y0 + j, a = gl->a[j * gl->w + i];
    if (x < 0 || x >= W || y < 0 || y >= H || !a) continue;
    want[y * W + x] = cp437_mix(FG, BG, a); inked = 1;
  }
  return inked && !memcmp(want, px, sizeof px);
}
int main(void) {
  /* as screen.c's screen_text_pixels sizes it: 8 x 16 a cell */
  size16 = W * 16 * 2048 / 1233;
  while (size16 > 64 && font_advance(0, size16, 'M') > W * 64) size16 -= 4;
  base = (H - size16 / 16) / 2 + font_top(0, size16);
  printf("test-cp437: cells %d x %d, the face at %d/16 px\n", W, H, size16);

  draw(0xdf); ok(all(0, 0, W, H / 2, FG) && all(0, H / 2, W, H, BG), "0xDF, the upper half block: the top half ink, the bottom background");
  ok(!as_glyph(0xdf), "0xDF is no longer Latin-1's sharp s");
  draw(0xdc); ok(all(0, 0, W, H / 2, BG) && all(0, H / 2, W, H, FG), "0xDC, the lower half block: the bottom half ink");
  ok(!as_glyph(0xdc), "0xDC is no longer Latin-1's U with diaeresis");
  draw(0xdb); ok(all(0, 0, W, H, FG), "0xDB, the full block");
  draw(0xdd); ok(all(0, 0, W / 2, H, FG) && all(W / 2, 0, W, H, BG), "0xDD, the left half");
  draw(0xde); ok(all(0, 0, W / 2, H, BG) && all(W / 2, 0, W, H, FG), "0xDE, the right half");
  draw(0xb1); ok(all(0, 0, W, H, cp437_mix(FG, BG, 128)), "0xB1, the half shade: every pixel half ink");
  draw(0xc4); ok(any(0, H / 2 - 1, 1, H / 2 + 1, FG) && any(W - 1, H / 2 - 1, W, H / 2 + 1, FG) && all(0, 0, W, 4, BG) && all(0, H - 4, W, H, BG),
                 "0xC4, the horizontal line: edge to edge across the middle, nothing above or below");
  draw(0xb3); ok(any(0, 0, W, 1, FG) && any(0, H - 1, W, H, FG) && all(0, 0, 2, H, BG) && all(W - 2, 0, W, H, BG),
                 "0xB3, the vertical line: top to bottom down the middle");
  draw(0xc5); ok(any(0, 0, W, 1, FG) && any(0, H - 1, W, H, FG) && any(0, 0, 1, H, FG) && any(W - 1, 0, W, H, FG), "0xC5, the cross: all four edges reached");
  draw(0xda); ok(all(0, 0, W, 4, BG) && all(0, 0, 2, H, BG) && any(W - 1, 0, W, H, FG) && any(0, H - 1, W, H, FG), "0xDA, the top-left corner: right and down only");
  draw(0xcd); { int rows = 0; for (int y = 0; y < H; y++) if (px[y * W] == FG) rows++; ok(rows >= 2 && px[(H / 2) * W] != FG, "0xCD, the double line: two strokes, apart"); }
  draw(0xc9); ok(all(0, 0, 2, 4, BG) && any(W - 1, 0, W, H, FG) && any(0, H - 1, W, H, FG), "0xC9, the double top-left corner: right and down only");
  /* letters: font.c's Latin-1 glyph of the same letter */
  draw(0x81); ok(as_glyph(0xfc), "0x81 is u with diaeresis (Latin-1 0xFC)");
  draw(0xe1); ok(as_glyph(0xdf), "0xE1 is the sharp s (Latin-1 0xDF), where CP437 has it");
  draw(0x82); ok(as_glyph(0xe9), "0x82 is e with acute (Latin-1 0xE9)");
  draw('A'); ok(as_glyph('A'), "ASCII as it was");
  draw(0xf8); ok(as_glyph(0xb0), "0xF8 is the degree sign (Latin-1 0xB0)");
  draw(0xe0); ok(as_glyph('a'), "0xE0, alpha: ASCII's a, where Latin-1 has none");
  draw(' '); ok(all(0, 0, W, H, BG), "a space: nothing drawn");
  /* vterm.h: 256-colour and 24-bit SGR as the nearest VGA colours (they were
   * skipped, and a 256-colour program came out grey) */
  {
    static vterm v;
    vt_init(&v, 0);
    const char *seq = "\033[38;5;196mA\033[48;5;21mB\033[0m\033[38;5;46;48;5;226mC\033[38;5;244mD\033[38;2;255;255;255mE\033[38;5;9mF\033[48;5;12mG";
    for (const char *p = seq; *p; p++) vt_put(&v, (unsigned char)*p);
    int a[7]; for (int k = 0; k < 7; k++) a[k] = v.cells[k] >> 8;
    ok((a[0] & 15) == 4, "SGR 38;5;196 (255,0,0): red, the nearest (170,0,0)");
    ok((a[1] & 15) == 4 && (a[1] >> 4) == 1, "SGR 48;5;21 (0,0,255) on it: the blue background, the red foreground kept");
    ok((a[2] & 15) == 2 && (a[2] >> 4) == 6, "SGR 38;5;46 and 48;5;226: green on brown (the nearest of the 8 backgrounds to yellow)");
    ok((a[3] & 15) == 8 || (a[3] & 15) == 7, "SGR 38;5;244 (a grey): a grey");
    ok((a[4] & 15) == 15, "SGR 38;2;255;255;255: white");
    ok((a[5] & 15) == 12, "SGR 38;5;9 (the 16's bright red): bright red");
    ok((a[6] >> 4) == 1, "SGR 48;5;12 (the 16's bright blue) as a background: blue");
  }
  printf("test-cp437: %s\n", fails ? "FAILED" : "passed");
  return fails;
}
