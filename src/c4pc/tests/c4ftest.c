/* c4ftest.c -- test-c4f's program (src/c4pc/tests/test-c4f.sh): every glyph
 * of a .c4f filled at three sizes by c4f.c, and a CRC-32 of what came out
 * (each glyph's box, advance and coverage), so that builds by gcc (64 and 32
 * bits) and by c4lc (in C4IX) can be compared.
 *   c4ftest FILE */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "c4f.c"

static unsigned int crc_tab[256];
static unsigned int crc = 0xffffffffu;

static void crc_init(void)
{
	unsigned int c;
	int n, k;
	for (n = 0; n < 256; n++) {
		c = (unsigned int)n;
		for (k = 0; k < 8; k++)
			c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1;
		crc_tab[n] = c;
	}
}

static void crc_byte(int b)
{
	crc = crc_tab[(crc ^ (unsigned int)b) & 0xff] ^ (crc >> 8);
	crc = crc & 0xffffffffu;
}

static void crc_int(int v)
{
	crc_byte(v & 0xff);
	crc_byte((v >> 8) & 0xff);
	crc_byte((v >> 16) & 0xff);
	crc_byte((v >> 24) & 0xff);
}

int main(int argc, char **argv)
{
	static int sizes[3] = { 11 * 64, 16 * 64, 40 * 64 };
	FILE *fp;
	long len;
	unsigned char *data;
	c4f_face f;
	c4f_glyph g;
	int s, k, n, rs, filled = 0, empty = 0;

	if (argc < 2) {
		printf("usage: c4ftest FILE\n");
		return 2;
	}
	fp = fopen(argv[1], "rb");
	if (fp == NULL) {
		printf("c4ftest: cannot open %s\n", argv[1]);
		return 1;
	}
	fseek(fp, 0, SEEK_END);
	len = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	data = malloc(len);
	if (data == NULL || fread(data, 1, len, fp) != (size_t)len) {
		printf("c4ftest: cannot read %s\n", argv[1]);
		return 1;
	}
	fclose(fp);
	if (!c4f_open(&f, data, len)) {
		printf("c4ftest: %s is not a .c4f\n", argv[1]);
		return 1;
	}
	crc_init();
	rs = f.version == 1 ? 12 : 16;
	for (s = 0; s < 3; s++) {
		for (k = 0; k < f.nglyphs; k++) {
			if (!c4f_fill(&f, f.glyphs + (long)rs * k, sizes[s], &g)) {
				printf("c4ftest: glyph %d at %d: no memory, or too big\n", k, sizes[s]);
				return 1;
			}
			crc_int(g.x0); crc_int(g.y0); crc_int(g.w); crc_int(g.h); crc_int(g.adv64);
			if (g.a) {
				for (n = 0; n < g.w * g.h; n++)
					crc_byte(g.a[n]);
				filled++;
			} else
				empty++;
			c4f_glyph_free(&g);
		}
	}
	printf("c4ftest: %s v%d %s %s: %d glyphs, %d filled, %d empty, crc %08x\n", argv[1], f.version,
	       f.version == 2 ? f.family : "-", f.version == 2 ? f.style : "-", f.nglyphs, filled, empty,
	       (crc ^ 0xffffffffu) & 0xffffffffu);
	c4f_close(&f);
	return 0;
}
