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
int wk_now() { return 0; }

// --kitty's keys: W pressed, repeated, let go; Up pressed, let go; Shift; Ctrl-C; Esc; F5; Enter (code, ch, mods, event)
static int kkeys[40] = { 87, 'w', 0, 1,  87, 'w', 0, 2,  87, 'w', 0, 3,  KEY_UP, 0, 0, 1,  KEY_UP, 0, 0, 3,
                         16, 0, M_SHIFT, 1,  'C', 3, M_CTRL, 1,  KEY_ESC, 27, 0, 1,  KEY_F5, 0, 0, 1,  KEY_ENTER, 13, 0, 1 };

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

// a symbol cell (TG_S_*) as the Unicode character it came from
static void sym(int c) {
    if (c < 32) { u3(226, 150, 128 + c); return; }                 // U+2580 to U+259F
    if (c == TG_S_SQUARE) { u3(226, 150, 160); return; }
    if (c == TG_S_UP) { u3(226, 150, 178); return; }
    if (c == TG_S_DOWN) { u3(226, 150, 188); return; }
    if (c >= TG_S_LEFTA && c <= TG_S_DOWNA) { u3(226, 134, 144 + c - TG_S_LEFTA); return; }
    if (c == TG_S_RETURN) { u3(226, 134, 181); return; }
    if (c >= TG_S_ARC && c < TG_S_ARC + 4) { u3(226, 149, 173 + c - TG_S_ARC); return; }
    if (c >= TG_S_SUP + 1 && c <= TG_S_SUP + 3) { putchar(194); putchar(c == TG_S_SUP + 1 ? 185 : 176 + c - TG_S_SUP); return; }
    if (c >= TG_S_SUP && c < TG_S_SUP + 10) { u3(226, 129, 176 + c - TG_S_SUP); return; }
    putchar('?');
}

int main(int argc, char **argv) {
    struct tgrid *t;
    char *buf;
    int fd, n, i, k, r, end, c, *row, mouse, kit, j;
    char kb[24];
    // --mouse: after the script, the mouse as a person moves it, and the reports
    mouse = argc > 2 && argv[1][0] == 45 && argv[1][1] == 45 && argv[1][2] == 109;
    // --kitty: after the script, what it said and a few keys as tg_kitty_key has them
    kit = argc > 2 && argv[1][0] == 45 && argv[1][1] == 45 && argv[1][2] == 107;
    k = argc > 2 && argv[1][0] == 45 && argv[1][1] == 45 && (argv[1][2] == 99 || mouse || kit);   // --cat
    if (argc < 2 + k) { printf("usage: vtgrid [--cat] SCRIPT\n"); return 2; }
    if ((fd = open(argv[1 + k], 0)) < 0) { printf("vtgrid: cannot open %s\n", argv[1 + k]); return 2; }
    buf = malloc(65536);
    n = read(fd, buf, 65536);
    close(fd);
    // --cat: the script as it is, to the console (c4pc-host --vt draws it on vterm.h)
    if (k && !mouse && !kit) { i = 0; while (i < n) { putchar(buf[i] & 255); ++i; } return 0; }
    if (!(t = tg_new(1))) { printf("vtgrid: no memory\n"); return 2; }
    t->reply = answer;
    // five bytes a feed: sequences cut between feeds, as a pipe cuts them
    i = 0;
    while (i < n) { k = n - i < 5 ? n - i : 5; tg_feed(t, buf + i, k); i = i + k; }
    if (kit) {
        printf("-- said ");
        i = 0;
        while (i < nsaid) { if (said[i] == 27) printf("\\e"); else if (said[i] >= 32 && said[i] < 127) putchar(said[i]); else printf("<%d>", said[i] & 255); ++i; }
        printf("\n-- keys");
        i = 0;
        while (i < 10) {
            n = tg_kitty_key(t, kkeys[4 * i], kkeys[4 * i + 1], kkeys[4 * i + 2], kkeys[4 * i + 3], kb);
            printf(" ");
            if (n == 0) printf("xterm");
            else if (n < 0) printf("none");
            else { j = 0; while (j < n) { if (kb[j] == 27) printf("\\e"); else putchar(kb[j]); ++j; } }
            ++i;
        }
        printf("\n");
        return 0;
    }
    if (mouse) {
        // the left button down at column 3 of row 2, dragged to column 5 (a
        // move within the cell first: no report), let go there; then the
        // wheel down one step, and up with Ctrl held
        tg_mouse_report(t, E_DOWN, 2 * TG_CW + 1, TG_CH + 1, 0, 0);
        tg_mouse_report(t, E_MOVE, 2 * TG_CW + 3, TG_CH + 1, 0, 0);
        tg_mouse_report(t, E_MOVE, 4 * TG_CW, TG_CH + 4, 0, 0);
        tg_mouse_report(t, E_UP, 4 * TG_CW, TG_CH + 4, 0, 0);
        tg_mouse_report(t, E_WHEEL, 0, 1, 0, 0);
        tg_mouse_report(t, E_WHEEL, 0, 0 - 1, 0, 16);
        said[nsaid] = 0;
        i = 0;
        printf("-- mouse ");
        while (i < nsaid) { if (said[i] == 27) printf("\\e"); else if (said[i] >= 32 && said[i] < 127) putchar(said[i]); else printf("<%d>", said[i] & 255); ++i; }
        printf("\n");
        return 0;
    }
    r = 0;
    while (r < t->rows) {
        row = t->cell + r * t->cols;
        end = t->cols;
        while (end > 0 && (row[end - 1] & 255) == ' ' && !(row[end - 1] & TG_ACS)) --end;
        k = 0;
        while (k < end) {
            c = row[k] & 255;
            if (row[k] & TG_BRL) u3(226, 160 + (c >> 6), 128 + (c & 63));      // U+2800 and the dots
            else if (row[k] & TG_SYM) sym(c);
            else if (row[k] & TG_ACS) box(c);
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
    // blanks underlined: the row, the first and last column, the colour (SGR's 30s)
    i = 0;
    while (i < t->rows * t->cols) {
        c = t->cell[i];
        k = i;
        if ((c & TG_UL) && (c & 255) == ' ') {
            while ((k + 1) % t->cols && t->cell[k + 1] == c) ++k;
            printf("-- underlined %d,%d-%d 3%d\n", i / t->cols + 1, i % t->cols + 1, k % t->cols + 1, (c >> 8) & 7);
        }
        i = k + 1;
    }
    printf("-- said ");
    i = 0;
    while (i < nsaid) { if (said[i] == 27) printf("\\e"); else putchar(said[i]); ++i; }
    putchar(10);
    return 0;
}
