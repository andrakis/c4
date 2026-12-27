// termfb-vt.c STREAM GRID COLS ROWS -- termfb's TF_16 bytes (games/common/termfb.c) on
// C4IX's own text console: c4pc's vterm.h (src/c4pc/pc/vterm.h), the 80 x 25 VGA cells
// the PC's console and every hypervisor guest's text screen keep, fed the stream as
// the console is, a byte at a time. After each frame (ESC [ ? 2026 l in the stream)
// every cell of the view is held to the grid termfb meant (GRID: COLS x (ROWS - 1)
// cells of two bytes, top and bottom colour, ANSI's 0-15, a frame after another):
// its CP437 character an upper (0xDF) or lower (0xDC) half block, a full block
// (0xDB) or a space, and its VGA colours those two. The HUD row's characters must be
// ASCII. Built by gcc (test-doom-term); COLS x ROWS at most the console's 80 x 25.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "vterm.h"

static unsigned char *slurp(const char *p, long *n) {
    FILE *f = fopen(p, "rb");
    unsigned char *b;
    if (!f) { perror(p); exit(1); }
    fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
    b = malloc(*n + 1);
    if (!b || fread(b, 1, *n, f) != (size_t)*n) { fprintf(stderr, "termfb-vt: cannot read %s\n", p); exit(1); }
    fclose(f);
    return b;
}

int main(int argc, char **argv) {
    static vterm v;
    long sn, gn, i;
    int cols, rows, grows, fsize, frame = 0, vga2ansi[16], k, r, c, bad = 0, blocks = 0;
    unsigned char *s, *g;
    if (argc != 5) { fprintf(stderr, "usage: termfb-vt STREAM GRID COLS ROWS\n"); return 2; }
    s = slurp(argv[1], &sn); g = slurp(argv[2], &gn);
    cols = atoi(argv[3]); rows = atoi(argv[4]); grows = rows - 1;
    if (cols > VT_COLS || rows > VT_ROWS) { fprintf(stderr, "termfb-vt: %dx%d is more than the console's %dx%d\n", cols, rows, VT_COLS, VT_ROWS); return 2; }
    fsize = cols * grows * 2;
    // the console's colours back to ANSI's: vterm.h's ansi_vga (a table inside its SGR
    // code: ANSI's black, red, green, brown, blue, magenta, cyan, grey as the VGA's
    // numbers), the other way
    static const int ansi_vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };
    for (k = 0; k < 8; k++) { vga2ansi[ansi_vga[k]] = k; vga2ansi[ansi_vga[k] | 8] = k + 8; }
    vt_init(&v, 0);
    for (i = 0; i < sn; i++) {
        vt_put(&v, s[i]);
        if (i >= 7 && s[i] == 'l' && !memcmp(s + i - 7, "\033[?2026l", 8)) {
            unsigned char *want = g + (long)frame * fsize;
            if ((long)(frame + 1) * fsize > gn) { printf("termfb-vt: FAIL: more frames than the grid file has\n"); return 1; }
            for (r = 0; r < grows && bad < 5; r++) for (c = 0; c < cols && bad < 5; c++) {
                uint16_t cell = v.cells[r * VT_COLS + c];
                int ch = cell & 0xff, fg = vga2ansi[(cell >> 8) & 15], bg = vga2ansi[(cell >> 12) & 15], t, b;
                if (ch == 0xdf) { t = fg; b = bg; ++blocks; }
                else if (ch == 0xdc) { t = bg; b = fg; ++blocks; }
                else if (ch == 0xdb) { t = b = fg; ++blocks; }
                else if (ch == ' ') { t = b = bg; }
                else { printf("termfb-vt: FAIL: frame %d cell %d,%d is character 0x%02x\n", frame, r, c, ch); ++bad; continue; }
                if (t != want[2 * (r * cols + c)] || b != want[2 * (r * cols + c) + 1]) {
                    printf("termfb-vt: FAIL: frame %d cell %d,%d shows %d over %d, meant %d over %d (0x%02x, attr 0x%02x)\n",
                           frame, r, c, t, b, want[2 * (r * cols + c)], want[2 * (r * cols + c) + 1], ch, cell >> 8);
                    ++bad;
                }
            }
            for (c = 0; c < cols - 1 && !bad; c++) {
                int ch = v.cells[grows * VT_COLS + c] & 0xff;
                if (ch < 32 || ch > 126) { printf("termfb-vt: FAIL: frame %d HUD column %d is 0x%02x\n", frame, c, ch); ++bad; }
            }
            if (bad) return 1;
            ++frame;
        }
    }
    if ((long)frame * fsize != gn) { printf("termfb-vt: FAIL: %d frames shown, the grid file has %ld\n", frame, gn / fsize); return 1; }
    printf("termfb-vt: ok: %d frames on c4pc's console (vterm.h), every cell as meant, %d blocks, %dx%d\n", frame, blocks, cols, rows);
    return 0;
}
