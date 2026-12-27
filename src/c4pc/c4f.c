/* c4f.c -- outline faces from .c4f files (c4f.h says what it does; plan-fonts).
 *
 * A glyph is filled with 4 x 4 samples a pixel under the nonzero rule, as
 * coverage (anti-aliased, unhinted). Its points are scaled to 1/64 pixels,
 * rounded; each sample row's crossings are found by integer division; a
 * sample is in when its centre is. Nothing is floating point, and no
 * product passes 2^30 (MAXDIM), so gcc's and c4lc's builds, at either word
 * size, fill a glyph to the same bytes.
 *
 * A caller that has no malloc of the C library's own defines C4F_MALLOC and
 * C4F_FREE (c4pc: xmalloc, xfree) before it includes or compiles this; and
 * memset with them. */
#ifndef C4F_MALLOC
#include <stdlib.h>
#include <string.h>
#define C4F_MALLOC malloc
#define C4F_FREE free
#endif
#include "c4f.h"

#define C4F_SS 4            /* samples a pixel, each way */
#define C4F_MAXDIM 256      /* pixels: a glyph bigger than this is not filled */

static int c4f_u16(const unsigned char *p) { return p[0] | (p[1] << 8); }
static int c4f_i16(const unsigned char *p) { int v = c4f_u16(p); return v >= 0x8000 ? v - 0x10000 : v; }
static long c4f_u32(const unsigned char *p) { return (long)p[0] | ((long)p[1] << 8) | ((long)p[2] << 16) | ((long)p[3] << 24); }

/* a/b rounded, floored, ceiled; b > 0 */
static int c4f_div_round(int a, int b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
static int c4f_div_floor(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
static int c4f_div_ceil(int a, int b) { return a >= 0 ? (a + b - 1) / b : -((-a) / b); }

static int c4f_names(c4f_face *f, long *at)
{
	int k, n;
	char *dst[2];
	dst[0] = f->family;
	dst[1] = f->style;
	for (k = 0; k < 2; k++) {
		if (*at >= f->len)
			return 0;
		n = f->data[*at];
		*at += 1;
		if (*at + n > f->len)
			return 0;
		memset(dst[k], 0, 64);
		memcpy(dst[k], f->data + *at, n < 63 ? n : 63);
		*at += n;
	}
	*at = (*at + 3) & ~3L;
	return 1;
}

int c4f_open(c4f_face *f, const unsigned char *data, long len)
{
	long at, k, sum;
	memset(f, 0, sizeof(*f));
	f->data = data;
	f->len = len;
	if (len < 24 || data[0] != 'C' || data[1] != '4' || data[2] != 'F' || (data[3] != '1' && data[3] != '2'))
		return 0;
	f->version = data[3] - '0';
	f->upem = c4f_u16(data + 4);
	f->ascent = c4f_i16(data + 6);
	f->descent = c4f_i16(data + 8);
	if (f->version == 1) {
		f->weight = 400;
		f->nglyphs = (int)c4f_u32(data + 12);
		f->ncontours = (int)c4f_u32(data + 16);
		f->npoints = (int)c4f_u32(data + 20);
		at = 24;
		f->glyphs = data + at;
		at += (long)f->nglyphs * 12;
	} else {
		if (len < 32)
			return 0;
		f->linegap = c4f_i16(data + 10);
		f->weight = c4f_u16(data + 12);
		f->flags = c4f_u16(data + 14);
		f->nglyphs = (int)c4f_u32(data + 16);
		f->ncontours = (int)c4f_u32(data + 20);
		f->npoints = (int)c4f_u32(data + 24);
		f->ptslen = c4f_u32(data + 28);
		at = 32;
		if (!c4f_names(f, &at))
			return 0;
		f->glyphs = data + at;
		at += (long)f->nglyphs * 16;
	}
	if (f->upem <= 0 || f->nglyphs < 0 || f->ncontours < 0 || f->npoints < 0 || at > len)
		return 0;
	f->cnt = data + at;
	at += ((long)f->ncontours * 2 + 3) & ~3L;
	f->pts = data + at;
	if (f->version == 1)
		f->ptslen = (long)f->npoints * 4;
	if (at + f->ptslen > len)
		return 0;
	if (f->version == 1) {
		/* each contour's first point, for a glyph's points */
		f->cstart = C4F_MALLOC(sizeof(int) * (f->ncontours ? f->ncontours : 1));
		if (f->cstart == 0)
			return 0;
		for (k = 0, sum = 0; k < f->ncontours; k++) {
			f->cstart[k] = (int)sum;
			sum += c4f_u16(f->cnt + 2 * k);
		}
	}
	return 1;
}

void c4f_close(c4f_face *f)
{
	if (f->cstart)
		C4F_FREE(f->cstart);
	f->cstart = 0;
}

const unsigned char *c4f_find(const c4f_face *f, int ch)
{
	int lo = 0, hi = f->nglyphs - 1, mid, rs = f->version == 1 ? 12 : 16;
	long c;
	while (lo <= hi) {
		mid = (lo + hi) / 2;
		c = c4f_u32(f->glyphs + (long)rs * mid);
		if (c == ch)
			return f->glyphs + (long)rs * mid;
		if (c < ch)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return 0;
}

int c4f_advance64(const c4f_face *f, const unsigned char *g, int em)
{
	return c4f_div_round(c4f_u16(g + 4) * em, f->upem);
}

int c4f_ascent64(const c4f_face *f, int em)
{
	return c4f_div_round(f->ascent * em, f->upem);
}

/* the glyph's points, in font units, as x, y pairs: N of them, in its
 * contours' order; NC contours, from C0. 0 when memory is short */
static int *c4f_points(const c4f_face *f, const unsigned char *g, int *n_out)
{
	int nc = c4f_u16(g + 6), c0 = (int)c4f_u32(g + 8), c, n = 0, k, x = 0, y = 0;
	int *p;
	long at;
	for (c = 0; c < nc; c++)
		n += c4f_u16(f->cnt + 2 * (c0 + c));
	p = C4F_MALLOC(sizeof(int) * 2 * (n ? n : 1));
	if (p == 0)
		return 0;
	if (f->version == 1) {
		at = (long)f->cstart[c0] * 4;
		for (k = 0; k < n; k++, at += 4) {
			p[2 * k] = c4f_i16(f->pts + at);
			p[2 * k + 1] = c4f_i16(f->pts + at + 2);
		}
	} else {
		at = c4f_u32(g + 12);
		for (k = 0; k < n; k++) {
			if (at < f->ptslen && f->pts[at] == 0x80) {
				x += c4f_i16(f->pts + at + 1);
				y += c4f_i16(f->pts + at + 3);
				at += 5;
			} else {
				x += (signed char)f->pts[at];
				y += (signed char)f->pts[at + 1];
				at += 2;
			}
			p[2 * k] = x;
			p[2 * k + 1] = y;
		}
	}
	*n_out = n;
	return p;
}

struct c4f_edge { int x0, y0, x1, y1, dir; };

int c4f_fill(const c4f_face *f, const unsigned char *g, int em, c4f_glyph *out)
{
	int nc = c4f_u16(g + 6), c0 = (int)c4f_u32(g + 8), c, k, n, st, m, np;
	int minx = 0, maxx = 0, miny = 0, maxy = 0, x0, y0, w, h;
	int row, sub, i, j, nx, wind, ca, cb, x, yc;
	int *pts, *xs, *ds, *acc;
	struct c4f_edge *e;

	out->adv64 = c4f_advance64(f, g, em);
	out->a = 0;
	out->x0 = out->y0 = out->w = out->h = 0;
	if (nc == 0)
		return 1;
	pts = c4f_points(f, g, &np);
	if (pts == 0)
		return 0;
	/* scaled to 1/64 pixels, y down; the bounds */
	for (k = 0; k < np; k++) {
		pts[2 * k] = c4f_div_round(pts[2 * k] * em, f->upem);
		pts[2 * k + 1] = -c4f_div_round(pts[2 * k + 1] * em, f->upem);
		if (k == 0 || pts[2 * k] < minx) minx = pts[2 * k];
		if (k == 0 || pts[2 * k] > maxx) maxx = pts[2 * k];
		if (k == 0 || pts[2 * k + 1] < miny) miny = pts[2 * k + 1];
		if (k == 0 || pts[2 * k + 1] > maxy) maxy = pts[2 * k + 1];
	}
	x0 = c4f_div_floor(minx, 64);
	y0 = c4f_div_floor(miny, 64);
	w = c4f_div_ceil(maxx, 64) - x0 + 1;
	h = c4f_div_ceil(maxy, 64) - y0 + 1;
	if (np == 0 || w <= 0 || h <= 0 || w > C4F_MAXDIM || h > C4F_MAXDIM) {
		C4F_FREE(pts);
		return np == 0;
	}
	e = C4F_MALLOC(sizeof(*e) * np);
	xs = C4F_MALLOC(sizeof(int) * np);
	ds = C4F_MALLOC(sizeof(int) * np);
	acc = C4F_MALLOC(sizeof(int) * w);
	out->a = C4F_MALLOC(w * h);
	if (e == 0 || xs == 0 || ds == 0 || acc == 0 || out->a == 0) {
		if (e) C4F_FREE(e);
		if (xs) C4F_FREE(xs);
		if (ds) C4F_FREE(ds);
		if (acc) C4F_FREE(acc);
		if (out->a) C4F_FREE(out->a);
		C4F_FREE(pts);
		out->a = 0;
		return 0;
	}
	/* the edges, from the box's corner; the flat ones left out */
	m = 0;
	st = 0;
	for (c = 0; c < nc; c++) {
		n = c4f_u16(f->cnt + 2 * (c0 + c));
		for (k = 0; k < n; k++) {
			int a = st + k, b = st + (k + 1 == n ? 0 : k + 1);
			int ax = pts[2 * a] - x0 * 64, ay = pts[2 * a + 1] - y0 * 64;
			int bx = pts[2 * b] - x0 * 64, by = pts[2 * b + 1] - y0 * 64;
			if (ay == by)
				continue;
			if (ay < by) {
				e[m].x0 = ax; e[m].y0 = ay; e[m].x1 = bx; e[m].y1 = by; e[m].dir = 1;
			} else {
				e[m].x0 = bx; e[m].y0 = by; e[m].x1 = ax; e[m].y1 = ay; e[m].dir = -1;
			}
			m++;
		}
		st += n;
	}
	for (row = 0; row < h; row++) {
		memset(acc, 0, sizeof(int) * w);
		for (sub = 0; sub < C4F_SS; sub++) {
			yc = row * 64 + sub * (64 / C4F_SS) + (32 / C4F_SS);
			nx = 0;
			for (i = 0; i < m; i++) {
				if (yc < e[i].y0 || yc >= e[i].y1)
					continue;
				x = e[i].x0 + (yc - e[i].y0) * (e[i].x1 - e[i].x0) / (e[i].y1 - e[i].y0);
				/* in order by x, as they come */
				j = nx++;
				while (j > 0 && xs[j - 1] > x) {
					xs[j] = xs[j - 1];
					ds[j] = ds[j - 1];
					j--;
				}
				xs[j] = x;
				ds[j] = e[i].dir;
			}
			/* nonzero: inside while the winding is not 0; a sample is
			 * in when its centre is in [xa, xb) */
			wind = 0;
			for (i = 0; i + 1 < nx; i++) {
				wind += ds[i];
				if (wind == 0)
					continue;
				ca = c4f_div_ceil(xs[i] - 32 / C4F_SS, 64 / C4F_SS);
				cb = c4f_div_ceil(xs[i + 1] - 32 / C4F_SS, 64 / C4F_SS);
				if (ca < 0) ca = 0;
				if (cb > w * C4F_SS) cb = w * C4F_SS;
				for (k = ca; k < cb; k++)
					acc[k / C4F_SS]++;
			}
		}
		for (x = 0; x < w; x++) {
			int v = acc[x] * 255 / (C4F_SS * C4F_SS);
			out->a[row * w + x] = (unsigned char)(v > 255 ? 255 : v);
		}
	}
	C4F_FREE(e);
	C4F_FREE(xs);
	C4F_FREE(ds);
	C4F_FREE(acc);
	C4F_FREE(pts);
	out->x0 = x0;
	out->y0 = y0;
	out->w = w;
	out->h = h;
	return 1;
}

void c4f_glyph_free(c4f_glyph *g)
{
	if (g->a)
		C4F_FREE(g->a);
	g->a = 0;
}
