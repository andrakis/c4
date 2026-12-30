/* font.h -- the display's text (font.c): faces from .c4f files (c4f.h),
 * filled at any size with coverage, kept once made (plan-fonts) */
#ifndef C4PC_FONT_H
#define C4PC_FONT_H

/* The faces: 0 is the one compiled in (mkfont.py --fallback: DejaVu Sans
 * Mono, 0-255), always there; the others are the ones c4pc was given --
 * the boot module c4fonts.tar on a PC (pc.c), c4pc-host's --fonts -- each
 * a .c4f file kept in memory where it was loaded. */
#define FONT_MAX 48
/* a .c4f's bytes, kept by the caller: 1 when it is one and there is room */
int font_add(const u8 *data, u32 len);
/* every .c4f file in a ustar archive (kept by the caller): how many */
int font_add_tar(const u8 *p, u32 n);
/* how many faces, 0 included */
int font_count(void);
/* the face of FAMILY nearest in weight (CSS, 100-900) and slant, or 0, the
 * fallback, when no face is of that family */
int font_named(const char *family, int weight, int italic);
/* a face's family and style names */
const char *font_family(int face);
const char *font_style(int face);

/* a glyph at a size, as coverage: w x h bytes (0-255), its top left
 * (x0, y0) from the pen on the baseline, y down */
typedef struct { int x0, y0, w, h; u8 *a; } glyph;

/* size: the em in 1/16 pixels. The glyph, made once and kept; 0 for one
 * with nothing to draw. A character the face has not got is face 0's, and
 * one that has not got it either face 0's '?' */
const glyph *font_glyph(int face, int size16, int ch);
/* how far the pen moves after ch, in 1/64 pixels */
int font_advance(int face, int size16, int ch);
/* from the em square's top (canvas's textBaseline 'top') to the baseline,
 * in pixels */
int font_top(int face, int size16);

#endif
