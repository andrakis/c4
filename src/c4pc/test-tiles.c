/* test-tiles.c -- tiles.h (hv.c's SCREEN, plan-hvweb W2) on Linux: screens
 * packed, every message unpacked as hvweb's page will, and compared with the
 * screen (make test-c4pc-tiles):
 *   - a first ask sends every tile, and what it unpacks to is the screen
 *   - a second with nothing changed sends none
 *   - a window moved sends exactly the tiles it touched
 *   - a message too small for the change says so, stops at a tile, and the
 *     asks after go on from there until the screen is whole
 *   - each kind where it is the shortest: one colour, a few, runs, raw
 *   - edges (a width and height not of 16), a new size, a pixel's top byte
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc/tiles.h"

static int fails;
static void ok(int c, const char *m) { printf("  %s  %s\n", c ? "ok   " : "FAIL ", m); if (!c) fails++; }

static unsigned g16(const unsigned char *p) { return p[0] | p[1] << 8; }
static unsigned g32(const unsigned char *p) { return g16(p) | g16(p + 2) << 16; }

/* a message applied to SCR (its W x H): -1 if it is not well formed; the
 * kinds seen counted in KINDS */
static int unpack(const unsigned char *m, unsigned len, unsigned *scr, int w, int h, int *kinds, int *ntiles) {
  unsigned pos = T_HEAD, n, t;
  if (len < T_HEAD || g32(m) != 0x31535648u || (int)g16(m + 4) != w || (int)g16(m + 6) != h || m[15] != 16) return -1;
  n = g16(m + 12);
  *ntiles = (int)n;
  for (t = 0; t < n; t++) {
    int x, y, tw, th, kind, i, j, k, np, nc;
    unsigned pal[16];
    if (pos + T_THEAD > len) return -1;
    x = (int)g16(m + pos); y = (int)g16(m + pos + 2); tw = m[pos + 4]; th = m[pos + 5]; kind = m[pos + 6];
    pos += T_THEAD;
    if (x % 16 || y % 16 || tw < 1 || th < 1 || tw > 16 || th > 16 || x + tw > w || y + th > h) return -1;
    np = tw * th;
    kinds[kind & 3]++;
    if (kind == T_SOLID) {
      unsigned c = (unsigned)m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2];
      pos += 3;
      for (j = 0; j < th; j++) for (i = 0; i < tw; i++) scr[(y + j) * w + x + i] = c;
    } else if (kind == T_RAW) {
      for (k = 0; k < np; k++, pos += 3) scr[(y + k / tw) * w + x + k % tw] = (unsigned)m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2];
    } else if (kind == T_PALETTE || kind == T_RUNS) {
      nc = m[pos++];
      if (nc < 2 || nc > 16) return -1;
      for (k = 0; k < nc; k++, pos += 3) pal[k] = (unsigned)m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2];
      if (kind == T_RUNS) {
        for (k = 0; k < np; ) {
          int ix = m[pos] & 15, l = (m[pos] >> 4) + 1;
          pos++;
          if (ix >= nc || k + l > np) return -1;
          while (l--) { scr[(y + k / tw) * w + x + k % tw] = pal[ix]; k++; }
        }
      } else {
        int bits = nc <= 2 ? 1 : nc <= 4 ? 2 : 4, rowb = (tw * bits + 7) / 8;
        for (j = 0; j < th; j++, pos += (unsigned)rowb)
          for (i = 0; i < tw; i++) {
            int b = i * bits, ix = (m[pos + (b >> 3)] >> (8 - bits - (b & 7))) & ((1 << bits) - 1);
            if (ix >= nc) return -1;
            scr[(y + j) * w + x + i] = pal[ix];
          }
      }
    } else return -1;
    if (pos > len) return -1;
  }
  return pos == len ? 0 : -1;
}

static unsigned seed = 12345;
static unsigned rnd(void) { seed = seed * 1103515245u + 12345u; return seed >> 8; }

/* a desktop-like screen: a background, a gradient, windows of few colours, "text",
 * and a photo-like area; every pixel with a top byte set */
static void desktop(unsigned *s, int w, int h, int wx) {
  int x, y;
  for (y = 0; y < h; y++) for (x = 0; x < w; x++) s[y * w + x] = 0xff000000u | 0x204060;
  for (y = 0; y < h / 8; y++) for (x = 0; x < w; x++) s[y * w + x] = 0xff000000u | (unsigned)(x * 255 / w) << 8 | 0x40;
  for (y = 200; y < 500 && y < h; y++)
    for (x = wx; x < wx + 400 && x < w; x++) {
      unsigned c = 0xe0e0e0;
      if (y < 222) c = 0x0000a0;                                  /* its title bar */
      else if ((x / 3 + y / 5) % 7 == 0 && y > 240) c = 0x101010; /* its "text" */
      s[y * w + x] = 0xff000000u | c;
    }
  for (y = h - 160; y < h - 10; y++)
    for (x = 20; x < 260; x++) s[y * w + x] = 0xff000000u | (rnd() & 0xffffff);   /* a photo */
}

static int same(const unsigned *a, const unsigned *b, int n) {
  int k;
  for (k = 0; k < n; k++) if ((a[k] & 0xffffff) != (b[k] & 0xffffff)) return 0;
  return 1;
}

int main(void) {
  int w = 1024, h = 768, kinds[4] = {0, 0, 0, 0}, nt, k, calls;
  unsigned *s = malloc((size_t)w * h * 4), *view = calloc((size_t)w * h, 4), len, max = 4u << 20, tot;
  unsigned char *m = malloc(max);
  tview v;
  char line[200];
  memset(&v, 0, sizeof v);
  printf("test-c4pc-tiles: tiles.h's packing against an unpacker played here (%dx%d)\n", w, h);

  desktop(s, w, h, 100);
  len = tiles_pack(&v, 3, s, w, h, 0, 1, m, max, malloc, free);
  ok(len > T_HEAD && (m[14] & T_ANEW) && !(m[14] & T_MORE), "the first ask: everything anew, and it all fit");
  ok(unpack(m, len, view, w, h, kinds, &nt) == 0, "... the message is well formed");
  snprintf(line, sizeof line, "... every tile sent (%d of %d), and they unpack to the screen (%u bytes, %u KB)", nt, 64 * 48, len, len / 1024);
  ok(nt == 64 * 48 && same(view, s, w * h), line);
  snprintf(line, sizeof line, "... of each kind: solid %d, palette %d, runs %d, raw %d", kinds[0], kinds[1], kinds[2], kinds[3]);
  ok(kinds[0] > 0 && kinds[1] + kinds[2] > 0 && kinds[3] > 0, line);
  ok(len < (unsigned)w * h * 3 / 4, "... a quarter of the raw screen's bytes or less");

  len = tiles_pack(&v, 3, s, w, h, 0, 2, m, max, malloc, free);
  ok(len == T_HEAD && g16(m + 12) == 0 && m[14] == 0 && g32(m + 8) == 2, "nothing changed: no tiles, just the head (with the frame count)");

  /* the window moved 40 pixels right: only the tiles it was in or is in now */
  {
    unsigned *old = malloc((size_t)w * h * 4);
    int want = 0, tx, ty;
    memcpy(old, s, (size_t)w * h * 4);
    seed = 12345;
    desktop(s, w, h, 140);
    for (ty = 0; ty < 48; ty++) for (tx = 0; tx < 64; tx++) {
      int i, j, d = 0;
      for (j = 0; j < 16 && !d; j++) for (i = 0; i < 16; i++) if ((old[(ty * 16 + j) * w + tx * 16 + i] ^ s[(ty * 16 + j) * w + tx * 16 + i]) & 0xffffff) { d = 1; break; }
      want += d;
    }
    len = tiles_pack(&v, 3, s, w, h, 0, 3, m, max, malloc, free);
    k = unpack(m, len, view, w, h, kinds, &nt);
    snprintf(line, sizeof line, "a window moved: exactly the %d tiles it touched (%d sent, %u bytes)", want, nt, len);
    ok(k == 0 && nt == want && want > 0 && want < 64 * 48 / 3, line);
    ok(same(view, s, w * h), "... and the screen is whole again");
    free(old);
  }

  /* a small message: the change across several asks */
  seed = 99;
  for (k = 0; k < w * h; k += 7) s[k] = rnd();
  calls = 0; tot = 0;
  do {
    len = tiles_pack(&v, 3, s, w, h, 0, 4, m, 8192, malloc, free);
    if (len > 8192 || unpack(m, len, view, w, h, kinds, &nt) < 0) { calls = -1; break; }
    calls++; tot += (unsigned)nt;
  } while ((m[14] & T_MORE) && calls < 10000);
  snprintf(line, sizeof line, "8 KB messages: %d asks (each 8 KB or less, every one but the last says more), %u tiles", calls, tot);
  ok(calls > 10 && tot == 64 * 48, line);
  ok(same(view, s, w * h), "... and then the screen is whole");

  /* each kind where it is the shortest */
  {
    unsigned *t = malloc(16 * 16 * 4);
    unsigned char b[T_MAXBYTES];
    int i;
    for (i = 0; i < 256; i++) t[i] = 0x123456;
    ok(t_one(t, 16, 0, 0, 16, 16, b) == 10 && b[6] == T_SOLID, "one colour: solid, 10 bytes");
    for (i = 0; i < 256; i++) t[i] = (i * 7 % 3) ? 0xffffff : 0;
    k = (int)t_one(t, 16, 0, 0, 16, 16, b);
    snprintf(line, sizeof line, "two colours scattered: a palette at 1 bit (%d bytes)", k);
    ok(b[6] == T_PALETTE && k == 7 + 1 + 6 + 32, line);
    for (i = 0; i < 256; i++) t[i] = (i / 32) * 0x101010;
    k = (int)t_one(t, 16, 0, 0, 16, 16, b);
    snprintf(line, sizeof line, "8 colours in bands: runs (%d bytes)", k);
    ok(b[6] == T_RUNS && k < 7 + 1 + 24 + 128, line);
    for (i = 0; i < 256; i++) t[i] = (unsigned)i * 0x10101 + 7;
    k = (int)t_one(t, 16, 0, 0, 16, 16, b);
    ok(b[6] == T_RAW && k == 7 + 768, "256 colours: raw, 775 bytes");
    free(t);
  }

  /* edges, a new size, a text screen */
  {
    int w2 = 1000, h2 = 750;
    unsigned *s2 = malloc((size_t)w2 * h2 * 4), *v2 = calloc((size_t)w2 * h2, 4);
    for (k = 0; k < w2 * h2; k++) s2[k] = (unsigned)(k % w2 / 40 + k / w2 / 30) * 0x030201;
    len = tiles_pack(&v, 3, s2, w2, h2, 1, 5, m, max, malloc, free);
    k = unpack(m, len, v2, w2, h2, kinds, &nt);
    snprintf(line, sizeof line, "a new size (1000x750): anew, the text flag, the edge tiles narrower, whole (%d tiles)", nt);
    ok(k == 0 && (m[14] & T_ANEW) && (m[14] & T_TEXT) && nt == 63 * 47 && same(v2, s2, w2 * h2), line);
    len = tiles_pack(&v, 4, s2, w2, h2, 0, 6, m, max, malloc, free);
    ok((m[14] & T_ANEW) && g16(m + 12) == 63 * 47, "another machine's screen to the same viewer: anew");
    ok(tiles_pack(&v, 4, s2, w2, h2, 0, 7, m, T_HEAD - 1, malloc, free) == 0, "no room for the head: 0");
    free(s2); free(v2);
  }
  printf("test-c4pc-tiles: %s\n", fails ? "FAILED" : "passed");
  return fails != 0;
}
