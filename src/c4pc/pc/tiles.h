/* tiles.h -- a screen's changes packed as 16x16 tiles (plan-hvweb W2,
 * docs/c4pc-hvweb.md "The screen"): what hv.c's SCREEN gives hvweb for a
 * viewer in a browser. For hv.c and for test-tiles.c, which plays it on
 * Linux; static, so each has its own copy.
 *
 * A viewer keeps the last frame it was sent. tiles_pack compares the screen
 * to it 16x16 pixels at a time, and packs only the tiles that differ, each
 * the shortest of:
 *   0 solid    one colour: R G B
 *   1 palette  N (2-16) colours, R G B each, then the index of each pixel,
 *              row by row, at 1, 2 or 4 bits (2, 4 or 16 colours), the high
 *              bits first, each row ending on a byte
 *   2 runs     N colours as 1, then runs in the tile's order of pixels, a
 *              byte each: the index in its low 4 bits, the run's length less
 *              one in its high 4 (1-16 pixels)
 *   3 raw      each pixel's R G B
 * A message: 16 bytes of head, then the tiles.
 *   0  u32  "HVS1" (0x31535648)       8  u32  the screen's frame count
 *   4  u16  width                     12 u16  tiles in this message
 *   6  u16  height                    14 u8   1 more changed than fit, 2 a text
 *                                             screen, 4 everything anew (a
 *                                             new size or a new viewer)
 *                                     15 u8   16, the tile's size
 * a tile: u16 x, u16 y (its top left, in pixels), u8 w, u8 h (16, or less at
 * the right and bottom edges), u8 kind, then its bytes. All little-endian.
 * When the room runs out, the message says 1 and stops at a tile: the next
 * ask starts at that tile, so every part of the screen gets its turn.
 */
#ifndef C4PC_TILES_H
#define C4PC_TILES_H

enum { T_SIZE = 16, T_HEAD = 16, T_THEAD = 7, T_MAXBYTES = T_THEAD + 1 + T_SIZE * T_SIZE * 3,
       T_MORE = 1, T_TEXT = 2, T_ANEW = 4,
       T_SOLID = 0, T_PALETTE = 1, T_RUNS = 2, T_RAW = 3 };

typedef struct tview {
  int id, w, h;                    /* whose screen, and its size, when last sent */
  unsigned *last;                  /* what it was sent, 0x00RRGGBB a pixel */
  unsigned start;                  /* the tile the next ask starts at */
  unsigned calls, tiles;           /* counts, for INFO */
  unsigned long long bytes;
} tview;

static void t_put16(unsigned char *p, unsigned v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void t_put32(unsigned char *p, unsigned v) { t_put16(p, v & 0xffff); t_put16(p + 2, v >> 16); }

/* the tile at X, Y of TW x TH pixels of CUR (W wide), masked: its bytes at
 * OUT (T_MAXBYTES at most), head and all; how many */
static unsigned t_one(const unsigned *cur, int w, int x, int y, int tw, int th, unsigned char *out) {
  unsigned px[T_SIZE * T_SIZE], pal[16];
  unsigned char ix[T_SIZE * T_SIZE];
  int n = 0, i, j, k, np = tw * th, bits, rowb, runs;
  unsigned packed, runlen, raw, best;
  for (j = 0; j < th; j++)
    for (i = 0; i < tw; i++) px[j * tw + i] = cur[(y + j) * w + x + i] & 0xffffff;
  for (k = 0; k < np; k++) {
    int c;
    for (c = 0; c < n && pal[c] != px[k]; c++) {}
    if (c == n) { if (n == 16) { n = 17; break; } pal[n++] = px[k]; }
    ix[k] = (unsigned char)c;
  }
  t_put16(out, (unsigned)x); t_put16(out + 2, (unsigned)y);
  out[4] = (unsigned char)tw; out[5] = (unsigned char)th;
  if (n == 1) {
    out[6] = T_SOLID;
    out[7] = (unsigned char)(pal[0] >> 16); out[8] = (unsigned char)(pal[0] >> 8); out[9] = (unsigned char)pal[0];
    return 10;
  }
  raw = (unsigned)np * 3;
  best = raw;
  packed = runlen = 0xffffffff;
  bits = n <= 2 ? 1 : n <= 4 ? 2 : 4;
  if (n <= 16) {
    rowb = (tw * bits + 7) / 8;
    packed = 1 + (unsigned)n * 3 + (unsigned)(rowb * th);
    runs = 0;
    for (k = 0; k < np; ) { int l = 1; while (k + l < np && l < 16 && ix[k + l] == ix[k]) l++; runs++; k += l; }
    runlen = 1 + (unsigned)n * 3 + (unsigned)runs;
    if (packed < best) best = packed;
    if (runlen < best) best = runlen;
  }
  if (best == raw) {
    unsigned char *o = out + T_THEAD;
    out[6] = T_RAW;
    for (k = 0; k < np; k++) { *o++ = (unsigned char)(px[k] >> 16); *o++ = (unsigned char)(px[k] >> 8); *o++ = (unsigned char)px[k]; }
    return T_THEAD + raw;
  }
  {
    unsigned char *o = out + T_THEAD;
    *o++ = (unsigned char)n;
    for (k = 0; k < n; k++) { *o++ = (unsigned char)(pal[k] >> 16); *o++ = (unsigned char)(pal[k] >> 8); *o++ = (unsigned char)pal[k]; }
    if (best == runlen) {
      out[6] = T_RUNS;
      for (k = 0; k < np; ) { int l = 1; while (k + l < np && l < 16 && ix[k + l] == ix[k]) l++; *o++ = (unsigned char)(ix[k] | (l - 1) << 4); k += l; }
    } else {
      out[6] = T_PALETTE;
      rowb = (tw * bits + 7) / 8;
      for (j = 0; j < th; j++) {
        memset(o, 0, (size_t)rowb);
        for (i = 0; i < tw; i++) {
          int b = i * bits;
          o[b >> 3] |= (unsigned char)(ix[j * tw + i] << (8 - bits - (b & 7)));
        }
        o += rowb;
      }
    }
    return (unsigned)(o - out);
  }
}

/* whether the tile at X, Y (TW x TH) of CUR differs from what V was sent */
static int t_differs(const tview *v, const unsigned *cur, int x, int y, int tw, int th) {
  int i, j;
  for (j = 0; j < th; j++) {
    const unsigned *a = cur + (y + j) * v->w + x, *b = v->last + (y + j) * v->w + x;
    for (i = 0; i < tw; i++) if ((a[i] & 0xffffff) != b[i]) return 1;
  }
  return 0;
}

/* viewer V's message for screen ID (CUR, W x H; TEXT: a text screen drawn
 * as pixels; FRAME its count) into OUT, MAX bytes (T_HEAD at least): its
 * length, or 0 if no room or no memory. ALLOC and FREE are the caller's
 * (c4pc's may fail: no memory is no screen, never fatal) */
static unsigned tiles_pack(tview *v, int id, const unsigned *cur, int w, int h, int text, unsigned frame,
                           unsigned char *out, unsigned max, void *(*alloc)(size_t), void (*release)(void *)) {
  unsigned char tb[T_MAXBYTES];
  unsigned pos = T_HEAD, nt, k, t, n = 0;
  int flags = text ? T_TEXT : 0, ntx, nty;
  /* 2560 x 1600 at most: 16 MB a viewer, of four (a guest's 4096 x 4096 would ask 256 MB) */
  if (max < T_HEAD || w <= 0 || h <= 0 || w > 2560 || h > 1600) return 0;
  if (!v->last || v->id != id || v->w != w || v->h != h) {
    if (v->last) release(v->last);
    if (!(v->last = (unsigned *)alloc((size_t)w * (size_t)h * 4))) { v->w = v->h = 0; return 0; }
    memset(v->last, 0xff, (size_t)w * (size_t)h * 4);   /* no masked pixel is 0xffffffff: every tile differs */
    v->id = id; v->w = w; v->h = h; v->start = 0;
    flags |= T_ANEW;
  }
  ntx = (w + T_SIZE - 1) / T_SIZE;
  nty = (h + T_SIZE - 1) / T_SIZE;
  nt = (unsigned)(ntx * nty);
  if (v->start >= nt) v->start = 0;
  for (k = 0; k < nt; k++) {
    int x, y, tw, th, j;
    unsigned len;
    t = (v->start + k) % nt;
    x = (int)(t % (unsigned)ntx) * T_SIZE; y = (int)(t / (unsigned)ntx) * T_SIZE;
    tw = w - x < T_SIZE ? w - x : T_SIZE; th = h - y < T_SIZE ? h - y : T_SIZE;
    if (!t_differs(v, cur, x, y, tw, th)) continue;
    len = t_one(cur, w, x, y, tw, th, tb);
    if (pos + len > max || n == 65535) { flags |= T_MORE; v->start = t; break; }
    memcpy(out + pos, tb, len);
    pos += len;
    n++;
    for (j = 0; j < th; j++) {
      int i;
      for (i = 0; i < tw; i++) v->last[(y + j) * w + x + i] = cur[(y + j) * w + x + i] & 0xffffff;
    }
  }
  if (!(flags & T_MORE)) v->start = 0;
  t_put32(out, 0x31535648u);
  t_put16(out + 4, (unsigned)w); t_put16(out + 6, (unsigned)h);
  t_put32(out + 8, frame);
  t_put16(out + 12, n);
  out[14] = (unsigned char)flags; out[15] = T_SIZE;
  v->calls++; v->tiles += n; v->bytes += pos;
  return pos;
}

#endif
