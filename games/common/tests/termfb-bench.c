// termfb-bench.c FRAMES N COLSxROWS MODE -- termfb's cost in c4 code: N frames
// from FRAMES (doom-host -termraw: 320x200 pixels, then 256 palette words,
// little-endian, a frame after another) read, and with MODE "enc" encoded
// into a buffer as termfb_frame would send them ("load": read only). Run
// both under libjs's cli.js -s and the cycles between them are the
// encoder's. Bare machine, c4lc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "termfb.h"

enum { W = 320, H = 200 };

int main(int argc, char **argv) {
    FILE *f;
    unsigned char *px, *pb;
    int *pal;
    char *out;
    int n, i, k, cols, rows, enc, bytes, cap;
    if (argc < 5) { printf("usage: termfb-bench FRAMES N COLSxROWS enc|load\n"); return 1; }
    n = atoi(argv[2]);
    cols = atoi(argv[3]);
    rows = 0;
    k = 0;
    while (argv[3][k] && argv[3][k] != 'x') ++k;
    if (argv[3][k]) rows = atoi(argv[3] + k + 1);
    enc = !strcmp(argv[4], "enc");
    px = (unsigned char *)malloc(W * H);
    pb = (unsigned char *)malloc(1024);
    pal = (int *)malloc(256 * sizeof(int));
    cap = cols * rows * 40 + 64;
    out = (char *)malloc(cap);
    if (!px || !pb || !pal || !out || !(f = fopen(argv[1], "rb"))) { printf("termfb-bench: cannot start\n"); return 1; }
    if (!termfb_init(1, cols, rows, 0)) { printf("termfb-bench: no memory\n"); return 1; }
    termfb_out(out, cap);
    bytes = 0;
    i = 0;
    while (i < n) {
        if (fread(px, 1, W * H, f) != W * H || fread(pb, 1, 1024, f) != 1024) break;
        k = 0;
        while (k < 256) { pal[k] = pb[4 * k] | (pb[4 * k + 1] << 8) | (pb[4 * k + 2] << 16); ++k; }
        if (enc) bytes += termfb_frame(px, W, H, pal);
        ++i;
    }
    printf("termfb-bench: %s %dx%d: %d frames, %d bytes\n", argv[4], cols, rows, i, bytes);
    return 0;
}
