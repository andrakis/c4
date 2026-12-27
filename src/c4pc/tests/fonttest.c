/* fonttest.c -- c4pc's faces (font.c; plan-fonts F3), built with gcc, 64
 * and 32 bits, by test-c4pc-fonts.sh: the face compiled in, faces from a
 * tar (c4fonts.tar), TEXT2's families found by name, and glyphs filled --
 * printed, so that the two builds' outputs are compared whole.
 *   fonttest [c4fonts.tar] */
#include "c4pc.h"
#include "font.h"
#include <stdio.h>
#include <stdlib.h>

void *xmalloc(size_t n) { void *p = calloc(1, n ? n : 1); if (!p) { fprintf(stderr, "fonttest: no memory\n"); exit(2); } return p; }
void xfree(void *p) { free(p); }

static u32 crc(u32 c, const u8 *p, long n) {
  c = ~c;
  while (n-- > 0) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xedb88320u & -(c & 1)); }
  return ~c;
}
static u32 crc_int(u32 c, int v) { u8 b[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)}; return crc(c, b, 4); }

int main(int argc, char **argv) {
  printf("faces %d: %s, %s\n", font_count(), font_family(0), font_style(0));
  if (argc > 1) {
    FILE *f = fopen(argv[1], "rb");
    if (!f) { printf("no %s\n", argv[1]); return 1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n);
    if (fread(b, 1, n, f) != (size_t)n) return 1;
    fclose(f);
    printf("tar: %d faces\n", font_add_tar(b, (u32)n));
  }
  static const char *fams[] = {"DejaVu Sans Mono", "Liberation Sans", "Liberation Mono", "DejaVu Sans",
                               "Liberation Serif", "liberation serif", "DejaVu Serif", "No Such Font"};
  for (int i = 0; i < 8; i++)
    for (int w = 400; w <= 700; w += 300)
      for (int it = 0; it < 2; it++) {
        int f = font_named(fams[i], w, it);
        printf("named %s %d%s: %d %s, %s\n", fams[i], w, it ? " italic" : "", f, font_family(f), font_style(f));
      }
  static const char s[] = "The quick brown fox, caf\xe9 0-9 \xff\xc6 ?\x80";
  for (int f = 0; f < font_count(); f++) {
    u32 c = 0; int nz = 0;
    for (int size = 6 * 16; size <= 64 * 16; size += 5 * 16 + 4)
      for (int k = 0; s[k]; k++) {
        int ch = (u8)s[k];
        c = crc_int(c, font_advance(f, size, ch));
        const glyph *g = font_glyph(f, size, ch);
        if (!g) { c = crc_int(c, -1); continue; }
        c = crc_int(crc_int(crc_int(crc_int(c, g->x0), g->y0), g->w), g->h);
        c = crc(c, g->a, (long)g->w * g->h);
        nz++;
      }
    printf("face %d %s, %s: top %d, %d glyphs, crc %08x\n", f, font_family(f), font_style(f), font_top(f, 16 * 16), nz, (unsigned)c);
  }
  /* 0x80 is in no face: no advance, no glyph; '?' for one in the range */
  printf("0x80: advance %d, glyph %s\n", font_advance(1, 256, 0x80), font_glyph(1, 256, 0x80) ? "yes" : "none");
  printf("i/M in face 0: %d %d\n", font_advance(0, 256, 'i'), font_advance(0, 256, 'M'));
  return 0;
}
