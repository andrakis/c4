// termfb-nearest.c -- termfb_nearest (games/common/termfb.c) against a
// search of all 240 colours, xterm's 16-255, at every RGB555 value and
// at every grey: the cube's per-channel shortcut and the greys' two
// candidates must find a colour as near as the search's. gcc only.
#include <stdio.h>
#include "termfb.h"

static int lv[6] = { 0, 95, 135, 175, 215, 255 };

static void rgb(int i, int *r, int *g, int *b) {
    int k;
    if (i >= 232) { *r = *g = *b = 8 + 10 * (i - 232); return; }
    k = i - 16;
    *r = lv[k / 36]; *g = lv[k / 6 % 6]; *b = lv[k % 6];
}

static int dist(int r, int g, int b, int i) {
    int R, G, B;
    rgb(i, &R, &G, &B);
    return 2 * (r - R) * (r - R) + 4 * (g - G) * (g - G) + 3 * (b - B) * (b - B);
}

static int check(int r, int g, int b) {
    int i, best, n;
    best = 1 << 30;
    for (i = 16; i < 256; i++) if (dist(r, g, b, i) < best) best = dist(r, g, b, i);
    n = termfb_nearest(r, g, b);
    if (n < 16 || n > 255 || dist(r, g, b, n) != best) {
        printf("termfb-nearest: FAIL: %d,%d,%d gives %d (distance %d), the nearest is %d away\n",
               r, g, b, n, n >= 16 && n <= 255 ? dist(r, g, b, n) : -1, best);
        return 1;
    }
    return 0;
}

int main(void) {
    int i, bad;
    bad = 0;
    for (i = 0; i < 32768 && !bad; i++)
        bad = check(((i >> 10) & 31) * 255 / 31, ((i >> 5) & 31) * 255 / 31, (i & 31) * 255 / 31);
    for (i = 0; i < 256 && !bad; i++) bad = check(i, i, i);
    if (!bad) printf("termfb-nearest: ok: 32768 RGB555 values and 256 greys, each as near as a search of 240 colours\n");
    return bad;
}
