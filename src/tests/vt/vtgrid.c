// vtgrid.c -- test-vt's run of the desktop Terminal's grid (src/winkit/
// textgrid.c): the script's bytes through tg_feed, a few at a time as a
// pipe brings them, then the grid as test-vt reads it (README.md here):
// its rows, line drawing as Unicode's box drawing in UTF-8, the cursor,
// the modes, and what the grid said back.
//
//   node libjs/cli.js -d DIR .vt/vtgrid.c4r SCRIPT
//
// A bare c4 program, built by c4lc as the desktop's modules are; the
// window kit's calls the grid makes are stubs here, and nothing is drawn.

#include "winkit.h"
#include "textgrid.h"
#include "textgrid.c"

char *wk_alloc(int n) { char *p; if (!(p = malloc(n))) return 0; memset(p, 0, n); return p; }
void wk_free(char *p) { free(p); }
void wk_invalidate(int w, int x, int y, int ww, int hh) { }
void wk_redraw_all() { }
int wk_clip_set(char *s, int n) { return 1; }
int ui_len(char *s) { int n; n = 0; while (s[n]) ++n; return n; }
void ui_scrollbar(int x, int y, int h, int total, int visible, int top) { }
int ui_scroll_click(int px, int py, int x, int y, int h, int total, int visible, int top) { return 0 - 1; }
int ui_scroll_drag(int x, int y, int py) { return 0 - 1; }
void d_rect(int x, int y, int w, int h, int rgb) { }
void d_textn(int x, int y, int rgb, int size, int font, int advance, char *s, int n) { }

static char said[256];
static int nsaid;
static void answer(char *ctx, char *s, int n) {
    int i;
    i = 0;
    while (i < n && nsaid < 255) { said[nsaid] = s[i]; ++nsaid; ++i; }
}

static void u3(int a, int b, int c) { putchar(a); putchar(b); putchar(c); }

// a cell of line drawing: its DEC character as Unicode's
static void box(int c) {
    int lo;
    lo = 0 - 1;
    if (c == 'q') lo = 128;            // U+2500 and on: E2 94 xx
    if (c == 'x') lo = 130;
    if (c == 'l') lo = 140;
    if (c == 'k') lo = 144;
    if (c == 'm') lo = 148;
    if (c == 'j') lo = 152;
    if (c == 't') lo = 156;
    if (c == 'u') lo = 164;
    if (c == 'w') lo = 172;
    if (c == 'v') lo = 180;
    if (c == 'n') lo = 188;
    if (lo >= 0) { u3(226, 148, lo); return; }
    if (c == '`') { u3(226, 151, 134); return; }      // diamond
    if (c == 'a') { u3(226, 150, 146); return; }      // checker board
    if (c == 'h') { u3(226, 150, 145); return; }      // board
    if (c >= 'o' && c <= 's') { u3(226, 142, 186 + (c == 'p') + 2 * (c == 'r') + 3 * (c == 's')); return; }
    putchar('?');
}

int main(int argc, char **argv) {
    struct tgrid *t;
    char *buf;
    int fd, n, i, k, r, end, c, *row;
    k = argc > 2 && argv[1][0] == 45 && argv[1][1] == 45 && argv[1][2] == 99;   // --cat
    if (argc < 2 + k) { printf("usage: vtgrid [--cat] SCRIPT\n"); return 2; }
    if ((fd = open(argv[1 + k], 0)) < 0) { printf("vtgrid: cannot open %s\n", argv[1 + k]); return 2; }
    buf = malloc(65536);
    n = read(fd, buf, 65536);
    close(fd);
    // --cat: the script as it is, to the console (c4pc-host --vt draws it on vterm.h)
    if (k) { i = 0; while (i < n) { putchar(buf[i] & 255); ++i; } return 0; }
    if (!(t = tg_new(1))) { printf("vtgrid: no memory\n"); return 2; }
    t->reply = answer;
    // five bytes a feed: sequences cut between feeds, as a pipe cuts them
    i = 0;
    while (i < n) { k = n - i < 5 ? n - i : 5; tg_feed(t, buf + i, k); i = i + k; }
    r = 0;
    while (r < t->rows) {
        row = t->cell + r * t->cols;
        end = t->cols;
        while (end > 0 && (row[end - 1] & 255) == ' ' && !(row[end - 1] & TG_ACS)) --end;
        k = 0;
        while (k < end) {
            c = row[k] & 255;
            if (row[k] & TG_ACS) box(c);
            else if (c >= 32 && c < 127) putchar(c);
            else if (c >= 160) { putchar(192 | (c >> 6)); putchar(128 | (c & 63)); }
            else putchar('?');
            ++k;
        }
        putchar(10);
        ++r;
    }
    printf("-- cursor %d,%d\n", t->cy + 1, t->cx + 1);
    printf("-- modes appcur=%d hidden=%d alt=%d autowrap=%d\n", t->appcur, !t->cursor, t->alt, !t->nowrap);
    printf("-- said ");
    i = 0;
    while (i < nsaid) { if (said[i] == 27) printf("\\e"); else putchar(said[i]); ++i; }
    putchar(10);
    return 0;
}
