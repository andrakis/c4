/* c4f.h -- outline faces from .c4f files (c4f.c; plan-fonts): read one in
 * memory, find a character's glyph, fill it at a size as coverage. For
 * c4pc's display (gcc) and for C4IX programs (c4lc: NetSurf's font_c4.c);
 * every step is integer arithmetic, so both fill a glyph to the same bytes.
 *
 * A .c4f is what src/c4pc/mkfont.py --c4f writes, little-endian:
 *   C4F1  "C4F1", u16 units per em, i16 ascent, i16 descent, u16 0; u32
 *         glyphs, contours, points; each glyph (by character, ascending) u32
 *         character, u16 advance, u16 contours, u32 first contour; each
 *         contour's u16 point count (to a whole 4 bytes); the points, i16 x,
 *         i16 y in font units, y up.
 *   C4F2  "C4F2", u16 units per em, i16 ascent, i16 descent, i16 line gap,
 *         u16 weight (CSS, 100-900), u16 flags (1 italic, 2 monospaced); u32
 *         glyphs, contours, points, the points' bytes; u8 the family name's
 *         length and its bytes, u8 the style name's and its (to a whole 4
 *         bytes); each glyph u32 character, u16 advance, u16 contours, u32
 *         first contour, u32 where its points start in the points' bytes;
 *         each contour's u16 point count (to a whole 4 bytes); the points,
 *         each from the one before it in its glyph (the first from 0, 0): two
 *         i8 bytes (x, y) when both are in -127..127, else 0x80 and i16 x, i16
 *         y.
 */
#ifndef C4F_H
#define C4F_H

typedef struct c4f_face {
	const unsigned char *data;  /* the file, the caller's */
	long len;
	int version;                /* 1 or 2 */
	int upem, ascent, descent, linegap, weight, flags;
	char family[64], style[64];
	int nglyphs, ncontours, npoints;
	const unsigned char *glyphs;   /* nglyphs records (12 bytes for C4F1, 16 for C4F2) */
	const unsigned char *cnt;      /* each contour's points, u16 */
	const unsigned char *pts;      /* the points */
	long ptslen;
	int *cstart;                   /* C4F1: each contour's first point */
} c4f_face;

/* a glyph filled: w x h coverage bytes (0-255) from (x0, y0), the pen on the
 * baseline, y down; a NULL when it has nothing to draw */
typedef struct c4f_glyph {
	int x0, y0, w, h;
	int adv64;                  /* how far the pen moves, in 1/64 pixels */
	unsigned char *a;
} c4f_glyph;

enum { C4F_ITALIC = 1, C4F_MONO = 2 };

/* the face in DATA (LEN bytes, kept by the caller while the face is used):
 * 1, or 0 when it is not a .c4f */
int c4f_open(c4f_face *f, const unsigned char *data, long len);
void c4f_close(c4f_face *f);
/* a character's glyph record, or 0 when the face has none */
const unsigned char *c4f_find(const c4f_face *f, int ch);
/* its advance at EM (the em in 1/64 pixels), in 1/64 pixels */
int c4f_advance64(const c4f_face *f, const unsigned char *g, int em);
/* it filled at EM; 0 when it is too big (MAXDIM) or memory is short */
int c4f_fill(const c4f_face *f, const unsigned char *g, int em, c4f_glyph *out);
void c4f_glyph_free(c4f_glyph *g);
/* the ascent at EM, in 1/64 pixels */
int c4f_ascent64(const c4f_face *f, int em);

#endif
