/* font.c -- glyphs for the display's text (gui.c, pc/screen.c), from .c4f
 * faces (plan-fonts): read and filled by c4f.c, the core NetSurf's
 * font_c4.c shares -- 4 x 4 samples a pixel under the nonzero rule, as
 * coverage (anti-aliased, unhinted, as a browser draws a canvas's text),
 * integer arithmetic throughout -- and kept in a table: text is most of
 * what a desktop draws, again and again in the same few sizes.
 *
 * Face 0 is compiled in (font_fallback: mkfont.py --fallback, DejaVu Sans
 * Mono, 0-255), so text is drawn when c4pc was given no faces; the others
 * are the .c4f files it was given -- c4fonts.tar, a boot module (pc.c), or
 * c4pc-host's --fonts -- read where they lie, which stays theirs. */
#include "c4pc.h"
#include "clib.h"
#include "font.h"
#define C4F_MALLOC xmalloc
#define C4F_FREE xfree
#include "c4f.c"

extern const unsigned char font_fallback[];
extern const unsigned long font_fallback_len;

static c4f_face faces[FONT_MAX];
static int nfaces;

static void fallback(void) {
  if (!nfaces && c4f_open(&faces[0], font_fallback, (long)font_fallback_len)) nfaces = 1;
}

int font_add(const u8 *data, u32 len) {
  fallback();
  if (nfaces >= FONT_MAX || !c4f_open(&faces[nfaces], data, (long)len)) return 0;
  nfaces++;
  return 1;
}

static u32 octal(const u8 *p, int n) {
  u32 v = 0;
  for (int i = 0; i < n && p[i] >= '0' && p[i] <= '7'; i++) v = v * 8 + (u32)(p[i] - '0');
  return v;
}

int font_add_tar(const u8 *p, u32 n) {
  int k = 0;
  for (u32 at = 0; at + 512 <= n; ) {
    const u8 *h = p + at;
    if (!h[0]) break;                                  /* the end's zero blocks */
    u32 sz = octal(h + 124, 12);
    if (at + 512 + sz > n) break;
    int nl = 0; while (nl < 100 && h[nl]) nl++;
    if ((h[156] == '0' || !h[156]) && nl > 4 && !memcmp(h + nl - 4, ".c4f", 4))
      k += font_add(h + 512, sz);
    at += 512 + ((sz + 511) & ~511u);
  }
  return k;
}

int font_count(void) { fallback(); return nfaces; }
const char *font_family(int face) { fallback(); return face >= 0 && face < nfaces ? faces[face].family : ""; }
const char *font_style(int face) { fallback(); return face >= 0 && face < nfaces ? faces[face].style : ""; }

static int same_name(const char *a, const char *b) {
  for (; *a && *b; a++, b++) {
    int x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
    if (x != y) return 0;
  }
  return *a == *b;
}

int font_named(const char *family, int weight, int italic) {
  fallback();
  int best = -1, score = 0;
  for (int i = 0; i < nfaces; i++) {
    if (!same_name(faces[i].family, family)) continue;
    int d = faces[i].weight - weight;
    int s = (d < 0 ? -d : d) + (!(faces[i].flags & C4F_ITALIC) != !italic) * 1000;
    if (best < 0 || s < score) { best = i; score = s; }
  }
  return best < 0 ? 0 : best;
}

/* the face and glyph record a character is drawn from */
static const c4f_face *pick(int face, int ch, const unsigned char **g) {
  fallback();
  if (face < 0 || face >= nfaces) face = 0;
  if ((*g = c4f_find(&faces[face], ch))) return &faces[face];
  if (nfaces && (*g = c4f_find(&faces[0], ch))) return &faces[0];
  if (nfaces && ch >= 0x20 && ch != 0x7f && !(ch >= 0x80 && ch < 0xa0) && (*g = c4f_find(&faces[0], '?'))) return &faces[0];
  return 0;
}

int font_advance(int face, int size16, int ch) {
  const unsigned char *g;
  const c4f_face *f = pick(face, ch & 255, &g);
  return f ? c4f_advance64(f, g, size16 * 4) : 0;
}

int font_top(int face, int size16) {
  fallback();
  if (face < 0 || face >= nfaces) face = 0;
  if (!nfaces) return 0;
  const c4f_face *f = &faces[face];
  int span = f->ascent - f->descent;
  return span > 0 ? (size16 * f->ascent * 2 / span + 16) / 32 : 0;
}

/* ---- the table of glyphs made ---- */
typedef struct { int face, size16, ch; glyph *g; } slot;
#define SLOTS 8192
static slot *tab;
static int used;
static glyph empty;

static void flush_all(void) {
  for (int i = 0; i < SLOTS; i++) if (tab[i].g) { if (tab[i].g != &empty) { xfree(tab[i].g->a); xfree(tab[i].g); } tab[i].g = 0; }
  used = 0;
}

static glyph *make(int face, int size16, int ch) {
  const unsigned char *rec;
  const c4f_face *f = pick(face, ch, &rec);
  c4f_glyph cg;
  if (!f || !c4f_fill(f, rec, size16 * 4, &cg) || !cg.a) return &empty;
  glyph *g = xmalloc(sizeof *g);
  g->x0 = cg.x0; g->y0 = cg.y0; g->w = cg.w; g->h = cg.h; g->a = cg.a;
  return g;
}

const glyph *font_glyph(int face, int size16, int ch) {
  if (size16 <= 0) return 0;
  ch &= 255;
  if (!tab) tab = xmalloc(sizeof *tab * SLOTS);
  u32 hsh = ((u32)face * 2654435761u) ^ ((u32)size16 * 40503u) ^ ((u32)ch * 2246822519u);
  for (u32 i = 0; i < SLOTS; i++) {
    slot *sl = &tab[(hsh + i) & (SLOTS - 1)];
    if (!sl->g) break;
    if (sl->face == face && sl->size16 == size16 && sl->ch == ch) return sl->g == &empty ? 0 : sl->g;
  }
  if (used >= SLOTS * 3 / 4) flush_all();
  glyph *g = make(face, size16, ch);
  for (u32 i = 0; ; i++) {
    slot *sl = &tab[(hsh + i) & (SLOTS - 1)];
    if (sl->g) continue;
    sl->face = face; sl->size16 = size16; sl->ch = ch; sl->g = g;
    used++;
    break;
  }
  return g == &empty ? 0 : g;
}
