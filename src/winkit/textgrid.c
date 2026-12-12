// textgrid.c -- a VT100 text grid, with scrollback and a line editor.
// docs/grin-plan.md 3.5; it was the C4IX desktop's term.c.
//
// Output is drawn through the VT100 and xterm sequences the c4ix terminfo
// entry names (docs/c4ix-terminal.md): SGR colours (the 16, xterm's 256,
// and 24-bit as the nearest of those), cursor movement, erasing, a scroll
// region, lines and characters put in and taken out, the cursor saved,
// the alternate screen, line drawing, autowrap, and the cursor's place
// reported (g->reply). ESC _ ... ESC \ commands are handed to the
// window's code (g->apc): the desktop's Terminal draws window.h programs'
// canvases with them.
//
// Typing is edited here a line at a time, as a tty in cooked mode does:
// the cursor keys move within the line, Backspace and Delete take out a
// character, Up and Down bring back earlier lines, and Enter hands the
// line to the window's code to send. The line is drawn straight into the
// grid -- the window is its own tty -- from where it began.

#include "winkit.h"
#include "textgrid.h"

enum { CW = TG_CW, CH = TG_CH, RUNMAX = TG_RUNMAX,
       HIST_N = TG_HIST, HIST_W = TG_HIST_W, SB_ROWS = TG_SB_ROWS };

int tg_pal[256];
static char tmp[TG_MAXC + 8];

// xterm's 256 colours: the 16 VGA ones, a 6x6x6 cube, 24 greys.
static int vga[16] = { 0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xc0c0c0,
                       0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff };
static int level(int v) { if (!v) return 0; return 55 + 40 * v; }
static void palette() {
    int i, r, g, b, v;
    if (tg_pal[15]) return;
    i = 0;
    while (i < 16) { tg_pal[i] = vga[i]; ++i; }
    while (i < 232) {
        r = (i - 16) / 36; g = ((i - 16) / 6) % 6; b = (i - 16) % 6;
        tg_pal[i] = (level(r) << 16) | (level(g) << 8) | level(b);
        ++i;
    }
    while (i < 256) { v = 8 + 10 * (i - 232); tg_pal[i] = (v << 16) | (v << 8) | v; ++i; }
}

// A 24-bit colour, as the nearest step of the cube.
static int cube_step(int c) { if (c < 48) return 0; if (c < 115) return 1; return (c - 35) / 40; }

// ---- the grid -------------------------------------------------------------------

static void clear(struct tgrid *t, int from, int to) {
    int k;
    if (from >= to) return;
    k = from;
    while (k < to) { t->cell[k] = ' ' | (7 << 8) | (t->bg << 16); ++k; }
    k = from / t->cols;
    while (k <= (to - 1) / t->cols) { t->rowok[k] = 0; ++k; }
}

// The cells, the row cache and its counts for ROWS by COLS, as one block
// at P (cell's)
static void grid_point(struct tgrid *t, int *p, int cols, int rows) {
    t->cell = p;
    t->rowok = p + rows * cols;
    t->rowk = t->rowok + rows;
    t->runs = t->rowk + rows;
    t->cols = cols; t->rows = rows;
}

// ... a new block, every row's cache to be built
static int grid_alloc(struct tgrid *t, int cols, int rows) {
    int *p, k;
    if (!(p = (int *)wk_alloc((rows * cols + 2 * rows + rows * RUNMAX * 3) * sizeof(int)))) return 0;
    grid_point(t, p, cols, rows);
    k = 0;
    while (k < rows) { t->rowok[k] = 0; ++k; }
    return 1;
}

struct tgrid *tg_new(int win) {
    struct tgrid *t;
    palette();
    if (!(t = (struct tgrid *)wk_alloc(sizeof(struct tgrid)))) return 0;
    if (!grid_alloc(t, TG_COLS, TG_ROWS)) { wk_free((char *)t); return 0; }
    if (!(t->sb = (int *)wk_alloc(SB_ROWS * t->cols * sizeof(int)))) { wk_free((char *)t->cell); wk_free((char *)t); return 0; }
    t->win = win;
    clear(t, 0, t->rows * t->cols);
    t->fg = 7; t->cursor = 1;
    t->bot = t->rows - 1; t->sfg = 7;
    return t;
}

void tg_free(struct tgrid *t) {
    if (!t) return;
    if (t->other) wk_free((char *)t->other);
    wk_free((char *)t->sb);
    wk_free((char *)t->cell);
    wk_free((char *)t);
}

// A row of SC cells as one of DC: cut, or padded with blanks.
static void row_fit(int *dst, int dc, int *src, int sc) {
    int c;
    c = 0;
    while (c < dc) { dst[c] = c < sc ? src[c] : ' ' | (7 << 8); ++c; }
}

// Row K back in the scrollback, 1 the newest.
static int *sb_row(struct tgrid *t, int k) {
    return t->sb + ((t->sbhead - k + SB_ROWS) % SB_ROWS) * t->cols;
}

static void ed_tail(struct tgrid *t, int from, int extra);

// To the alternate screen (on 1), cleared, or back to the one it hid (0):
// the cells change places with other's. Not when there is no memory for
// other; nor does the scrollback take what scrolls on the alternate one.
static void tg_screen(struct tgrid *t, int on) {
    int k, x, n;
    if (on == t->alt) return;
    n = t->rows * t->cols;
    if (!t->other && !(t->other = (int *)wk_alloc(n * sizeof(int)))) return;
    k = 0;
    while (k < n) { x = t->cell[k]; t->cell[k] = t->other[k]; t->other[k] = x; ++k; }
    t->alt = on;
    if (on) clear(t, 0, n);
    k = 0;
    while (k < t->rows) { t->rowok[k] = 0; ++k; }
    t->view = 0; t->wrap = 0;
}

int tg_resize(struct tgrid *t, int nc, int nr) {
    int *sb, *ocell, k, r, drop, pull, ocols, orows, alt;
    if (nc < TG_MINC) nc = TG_MINC;
    if (nc > TG_MAXC) nc = TG_MAXC;
    if (nr < TG_MINR) nr = TG_MINR;
    if (nr > TG_MAXR) nr = TG_MAXR;
    if (nc == t->cols && nr == t->rows) return 1;
    // On the alternate screen the main one is fitted, and a cleared
    // alternate one made at the new size: the program draws again at its
    // SIGWINCH. The scroll region is the whole grid again.
    alt = t->alt;
    if (alt) tg_screen(t, 0);
    if (t->other) { wk_free((char *)t->other); t->other = 0; }
    t->top = 0; t->bot = nr - 1;
    ocell = t->cell; ocols = t->cols; orows = t->rows;
    if (!grid_alloc(t, nc, nr)) { t->bot = orows - 1; if (alt) tg_screen(t, 1); return 0; }
    sb = t->sb;
    if (nc != ocols) {
        // the scrollback again, oldest first from its start, each row cut or padded
        if (!(sb = (int *)wk_alloc(SB_ROWS * nc * sizeof(int)))) {
            wk_free((char *)t->cell);
            grid_point(t, ocell, ocols, orows);
            t->bot = orows - 1;
            if (alt) tg_screen(t, 1);
            return 0;
        }
        k = 0;
        while (k < t->sbn) {
            row_fit(sb + k * nc, nc, t->sb + ((t->sbhead - t->sbn + k + SB_ROWS) % SB_ROWS) * ocols, ocols);
            ++k;
        }
        wk_free((char *)t->sb);
        t->sbhead = t->sbn % SB_ROWS;
    }
    t->sb = sb;
    // Fewer rows: those above the cursor that no longer fit go to the
    // scrollback. More, with the text at the foot: rows come back from it.
    drop = t->cy + 1 - nr;
    if (drop < 0) drop = 0;
    pull = 0;
    if (nr > orows && t->cy == orows - 1) pull = nr - orows < t->sbn ? nr - orows : t->sbn;
    k = 0;
    while (k < drop) {
        row_fit(t->sb + t->sbhead * nc, nc, ocell + k * ocols, ocols);
        t->sbhead = (t->sbhead + 1) % SB_ROWS;
        if (t->sbn < SB_ROWS) ++t->sbn;
        ++k;
    }
    r = 0;
    while (r < nr) {
        k = r - pull + drop;   // the old row this one is
        if (r < pull) row_fit(t->cell + r * nc, nc, sb_row(t, pull - r), nc);
        else if (k < orows) row_fit(t->cell + r * nc, nc, ocell + k * ocols, ocols);
        else row_fit(t->cell + r * nc, nc, ocell, 0);
        ++r;
    }
    t->sbn = t->sbn - pull;
    t->sbhead = (t->sbhead - pull + SB_ROWS) % SB_ROWS;
    wk_free((char *)ocell);
    t->nscr = t->nscr + drop - pull;
    t->cy = t->cy - drop + pull;
    if (t->cx >= nc) t->cx = nc - 1;
    t->wrap = 0;
    t->view = 0; t->sel = 0; t->selecting = 0;
    // a line being typed: drawn again from where it began, at the new width
    if (t->llen) {
        t->erow = t->erow - drop + pull;
        if (t->erow < 0) { t->erow = 0; t->ecol = 0; }
        if (t->ecol >= nc) t->ecol = nc - 1;
        clear(t, t->erow * nc + t->ecol, nr * nc);
        ed_tail(t, 0, 0);
    }
    if (alt) tg_screen(t, 1);
    wk_invalidate(t->win, 0, 0, 0, 0);
    return 1;
}

// A scroll moves the cache with the cells: the rows are the same rows.
// (The copies overlap; MCPY copies forwards, to a lower address, so each
// word is read before it is written.)
//
// Rows a to b (inclusive) up by n, blanks coming in at b: a row at a time,
// each copied whole, and their caches built again.
static void tg_rows_up(struct tgrid *t, int a, int b, int n) {
    int r;
    if (n > b - a + 1) n = b - a + 1;
    if (n <= 0) return;
    r = a;
    while (r <= b - n) { memcpy(t->cell + r * t->cols, t->cell + (r + n) * t->cols, t->cols * sizeof(int)); ++r; }
    clear(t, (b + 1 - n) * t->cols, (b + 1) * t->cols);
    r = a;
    while (r <= b) { t->rowok[r] = 0; ++r; }
}

// ... down by n, blanks at a: from the foot up, so no row is written before it is read
static void tg_rows_down(struct tgrid *t, int a, int b, int n) {
    int r;
    if (n > b - a + 1) n = b - a + 1;
    if (n <= 0) return;
    r = b;
    while (r >= a + n) { memcpy(t->cell + r * t->cols, t->cell + (r - n) * t->cols, t->cols * sizeof(int)); --r; }
    clear(t, a * t->cols, (a + n) * t->cols);
    r = a;
    while (r <= b) { t->rowok[r] = 0; ++r; }
}

// Down a row (LF, ESC D). At the scroll region's foot the region scrolls;
// when that is the whole grid, and not the alternate screen, the top row
// goes to the scrollback. Below the region the cursor stops at the grid's foot.
static void tg_index(struct tgrid *t) {
    t->wrap = 0;
    if (t->cy != t->bot) { if (t->cy < t->rows - 1) ++t->cy; return; }
    if (t->top || t->bot != t->rows - 1 || t->alt) { tg_rows_up(t, t->top, t->bot, 1); return; }
    ++t->cy;
    if (t->cy >= t->rows) {
        memcpy(t->sb + t->sbhead * t->cols, t->cell, t->cols * sizeof(int));
        t->sbhead = (t->sbhead + 1) % SB_ROWS;
        if (t->sbn < SB_ROWS) ++t->sbn;
        ++t->nscr;
        // looking back: stay on the same rows while new ones arrive
        if (t->view && t->view < t->sbn) ++t->view;
        if (t->llen) --t->erow;
        memcpy(t->cell, t->cell + t->cols, (t->rows - 1) * t->cols * sizeof(int));
        memcpy(t->runs, t->runs + RUNMAX * 3, (t->rows - 1) * RUNMAX * 3 * sizeof(int));
        memcpy(t->rowok, t->rowok + 1, (t->rows - 1) * sizeof(int));
        memcpy(t->rowk, t->rowk + 1, (t->rows - 1) * sizeof(int));
        clear(t, (t->rows - 1) * t->cols, t->rows * t->cols);
        t->cy = t->rows - 1;
    }
}

// Up a row (ESC M): at the region's head it scrolls down
static void tg_rindex(struct tgrid *t) {
    t->wrap = 0;
    if (t->cy == t->top) tg_rows_down(t, t->top, t->bot, 1);
    else if (t->cy > 0) --t->cy;
}

static void newline(struct tgrid *t) { t->cx = 0; tg_index(t); }

static int attr(struct tgrid *t) {
    int f, b, x;
    f = t->fg; b = t->bg;
    if (t->bold && f < 8) f = f + 8;
    if (t->rev) { x = f; f = b; b = x; }
    return (f << 8) | (b << 16);
}

// DEC's line drawing (ESC ( 0), ` to ~: the lines, corners, tees, scan
// lines and boards as themselves with TG_ACS, drawn as lines (tg_acs_glyph);
// the rest as the Latin-1 or ASCII character nearest them
static char *tg_acs_lines = "`ahjklmnopqrstuvwx";
static int tg_acs_cell(int c) {
    int k;
    k = 0;
    while (tg_acs_lines[k]) { if (tg_acs_lines[k] == c) return c | TG_ACS; ++k; }
    if (c == 'f') return 176;          // degree
    if (c == 'g') return 177;          // plus or minus
    if (c == 'i') return '#';          // lantern
    if (c == 'y') return '<';
    if (c == 'z') return '>';
    if (c == '{') return '*';          // pi
    if (c == '|') return '!';          // not equal
    if (c == '}') return 163;          // pound
    if (c == '~') return 183;          // bullet
    return ' ';                        // b to e: control pictures
}
// ... and as ASCII, where a line can only be text (a copy, a selection)
static int tg_acs_ascii(int c) {
    if (c == 'q' || c == 'o' || c == 'p' || c == 'r' || c == 's') return '-';
    if (c == 'x') return '|';
    if (c == '`' || c == 'a' || c == 'h') return '#';
    return '+';
}

static void putc_(struct tgrid *t, int c) {
    c = c & 255;
    if (t->g0 && c >= 96 && c <= 126) c = tg_acs_cell(c);
    if (t->wrap) newline(t);
    t->cell[t->cy * t->cols + t->cx] = c | attr(t);
    t->rowok[t->cy] = 0;
    ++t->cx;
    if (t->cx >= t->cols) { t->cx = t->cols - 1; t->wrap = !t->nowrap; }
}

// ESC 7 and ESC 8 (CSI s and u): the cursor, its colours and its character set
static void tg_save(struct tgrid *t) {
    t->sx = t->cx; t->sy = t->cy; t->sfg = t->fg; t->sbg = t->bg; t->sbold = t->bold; t->srev = t->rev; t->sg0 = t->g0;
}
static void tg_restore(struct tgrid *t) {
    t->cx = t->sx; t->cy = t->sy; t->fg = t->sfg; t->bg = t->sbg; t->bold = t->sbold; t->rev = t->srev; t->g0 = t->sg0;
    t->wrap = 0;
    if (t->cx >= t->cols) t->cx = t->cols - 1;
    if (t->cy >= t->rows) t->cy = t->rows - 1;
}

// ESC [ ? N h and l
static void tg_mode(struct tgrid *t, int n, int on) {
    if (n == 1) t->appcur = on;
    else if (n == 7) { t->nowrap = !on; t->wrap = 0; }
    else if (n == 25) t->cursor = on;
    else if (n == 47 || n == 1047) tg_screen(t, on);
    else if (n == 1049) {
        if (on) { tg_save(t); tg_screen(t, 1); }
        else { tg_screen(t, 0); tg_restore(t); }
    }
}

// What the grid says back, through the window's code: ESC [ ROW ; COL R
static void tg_report(struct tgrid *t) {
    char b[24];
    int n, v, k, d;
    if (!t->reply) return;
    b[0] = 27; b[1] = '['; n = 2;
    k = 0;
    while (k < 2) {
        v = k ? t->cx + 1 : t->cy + 1;
        d = 100;
        while (d > v && d > 1) d = d / 10;
        while (d) { b[n] = '0' + (v / d) % 10; ++n; d = d / 10; }
        b[n] = k ? 'R' : ';'; ++n;
        ++k;
    }
    b[n] = 0;
    t->reply(t->ctx, b, n);
}

static void sgr(struct tgrid *t) {
    int k, p, v;
    if (!t->np) { t->np = 1; t->param[0] = 0; }
    k = 0;
    while (k < t->np) {
        p = t->param[k];
        if (p == 0) { t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0; }
        else if (p == 1) t->bold = 1;
        else if (p == 22) t->bold = 0;
        else if (p == 7) t->rev = 1;
        else if (p == 27) t->rev = 0;
        else if (p >= 30 && p <= 37) t->fg = p - 30;
        else if (p == 39) t->fg = 7;
        else if (p >= 40 && p <= 47) t->bg = p - 40;
        else if (p == 49) t->bg = 0;
        else if (p >= 90 && p <= 97) t->fg = p - 90 + 8;
        else if (p >= 100 && p <= 107) t->bg = p - 100 + 8;
        else if (p == 38 || p == 48) {
            // 38;5;N / 48;5;N: one of the 256; 38;2;R;G;B: the nearest of them
            if (k + 2 < t->np && t->param[k + 1] == 5) {
                v = t->param[k + 2] & 255;
                if (p == 38) t->fg = v; else t->bg = v;
                k = k + 2;
            } else if (k + 4 < t->np && t->param[k + 1] == 2) {
                v = 16 + 36 * cube_step(t->param[k + 2]) + 6 * cube_step(t->param[k + 3]) + cube_step(t->param[k + 4]);
                if (p == 38) t->fg = v; else t->bg = v;
                k = k + 4;
            }
        }
        ++k;
    }
}

// Characters at the cursor's row: n in at the cursor (ins), pushing the
// rest right and off; or n taken out, the rest coming left and blanks in
// at the end
static void tg_chars(struct tgrid *t, int n, int ins) {
    int *row, k, w;
    row = t->cell + t->cy * t->cols;
    w = t->cols - t->cx;
    if (n > w) n = w;
    if (ins) {
        k = t->cols - 1;
        while (k >= t->cx + n) { row[k] = row[k - n]; --k; }
        clear(t, t->cy * t->cols + t->cx, t->cy * t->cols + t->cx + n);
    } else {
        k = t->cx;
        while (k < t->cols - n) { row[k] = row[k + n]; ++k; }
        clear(t, t->cy * t->cols + t->cols - n, (t->cy + 1) * t->cols);
    }
    t->rowok[t->cy] = 0;
}

static void csi(struct tgrid *t, int fin) {
    int p0, p1, n, k, lim;
    p0 = t->np > 0 ? t->param[0] : 0;
    p1 = t->np > 1 ? t->param[1] : 0;
    n = p0 ? p0 : 1;
    if (t->priv == 2) return;                  // ESC [ > ... and the like: not ours
    if (fin == 'h' || fin == 'l') {
        // ESC [ ? N h: the private modes, any number of them; ANSI's: none
        k = 0;
        while (t->priv && k < t->np) { tg_mode(t, t->param[k], fin == 'h'); ++k; }
        return;
    }
    if (t->priv) return;
    t->wrap = 0;
    if (fin == 'm') sgr(t);
    else if (fin == 'H' || fin == 'f') { t->cy = (p0 ? p0 : 1) - 1; t->cx = (p1 ? p1 : 1) - 1; }
    // up and down stop at the scroll region's edge, from inside it
    else if (fin == 'A') { lim = t->cy >= t->top ? t->top : 0; t->cy = t->cy - n; if (t->cy < lim) t->cy = lim; }
    else if (fin == 'B') { lim = t->cy <= t->bot ? t->bot : t->rows - 1; t->cy = t->cy + n; if (t->cy > lim) t->cy = lim; }
    else if (fin == 'C') t->cx = t->cx + n;
    else if (fin == 'D') t->cx = t->cx - n;
    else if (fin == 'E') { t->cx = 0; t->cy = t->cy + n; }
    else if (fin == 'F') { t->cx = 0; t->cy = t->cy - n; }
    else if (fin == 'G' || fin == '`') t->cx = n - 1;
    else if (fin == 'd') t->cy = n - 1;
    else if (fin == 'J') {
        if (p0 == 2 || p0 == 3) clear(t, 0, t->rows * t->cols);
        else if (p0 == 1) clear(t, 0, t->cy * t->cols + t->cx + 1);
        else clear(t, t->cy * t->cols + t->cx, t->rows * t->cols);
    }
    else if (fin == 'K') {
        if (p0 == 2) clear(t, t->cy * t->cols, (t->cy + 1) * t->cols);
        else if (p0 == 1) clear(t, t->cy * t->cols, t->cy * t->cols + t->cx + 1);
        else clear(t, t->cy * t->cols + t->cx, (t->cy + 1) * t->cols);
    }
    // lines in and out, inside the scroll region, the cursor to its row's start
    else if (fin == 'L') { if (t->cy >= t->top && t->cy <= t->bot) { tg_rows_down(t, t->cy, t->bot, n); t->cx = 0; } }
    else if (fin == 'M') { if (t->cy >= t->top && t->cy <= t->bot) { tg_rows_up(t, t->cy, t->bot, n); t->cx = 0; } }
    else if (fin == 'S') tg_rows_up(t, t->top, t->bot, n);
    else if (fin == 'T') tg_rows_down(t, t->top, t->bot, n);
    else if (fin == '@') tg_chars(t, n, 1);
    else if (fin == 'P') tg_chars(t, n, 0);
    else if (fin == 'X') { if (n > t->cols - t->cx) n = t->cols - t->cx; clear(t, t->cy * t->cols + t->cx, t->cy * t->cols + t->cx + n); }
    else if (fin == 'r') {
        // the scroll region, rows p0 to p1 (the whole grid without them); the cursor home
        k = (p1 ? p1 : t->rows) - 1;
        if (k >= t->rows) k = t->rows - 1;
        if ((p0 ? p0 : 1) - 1 < k) { t->top = (p0 ? p0 : 1) - 1; t->bot = k; t->cx = 0; t->cy = 0; }
    }
    else if (fin == 's') tg_save(t);
    else if (fin == 'u') tg_restore(t);
    else if (fin == 'n' && p0 == 6) tg_report(t);
    if (t->cx < 0) t->cx = 0;
    if (t->cy < 0) t->cy = 0;
    if (t->cx >= t->cols) t->cx = t->cols - 1;
    if (t->cy >= t->rows) t->cy = t->rows - 1;
}

// ESC c: as new, but for the scrollback and the line being typed
static void tg_reset(struct tgrid *t) {
    tg_screen(t, 0);
    t->top = 0; t->bot = t->rows - 1;
    t->nowrap = 0; t->appcur = 0; t->g0 = 0; t->cursor = 1;
    t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0;
    clear(t, 0, t->rows * t->cols);
    t->cx = 0; t->cy = 0; t->wrap = 0;
    tg_save(t);
}

// The window is drawn again only when the grid changed. The ESC _ commands
// are the window's code's (t->apc), which says itself what they changed: a
// game's frames come that way, each only a part of the window (term.c's 'p').
void tg_feed(struct tgrid *t, char *buf, int n) {
    int i, c, grid;
    i = 0; grid = 0;
    while (i < n) {
        c = buf[i] & 255;
        ++i;
        if (t->esc == 1) {
            t->esc = 0;
            if (c == '[') { t->esc = 2; t->np = 0; t->priv = 0; t->param[0] = 0; }
            else if (c == '_') { t->esc = 3; t->alen = 0; }
            else if (c == '(') t->esc = 5;                 // G0's character set: next
            else if (c == ')' || c == '*' || c == '+' || c == '#' || c == '%') t->esc = 6;   // one more, not kept
            else {
                grid = 1;
                if (c == '7') tg_save(t);
                else if (c == '8') tg_restore(t);
                else if (c == 'D') tg_index(t);
                else if (c == 'E') newline(t);
                else if (c == 'M') tg_rindex(t);
                else if (c == 'c') tg_reset(t);
                else grid = 0;                             // ESC = and ESC >, the keypad's: nothing here
            }
            continue;
        }
        if (t->esc == 5) { t->esc = 0; t->g0 = c == '0'; continue; }
        if (t->esc == 6) { t->esc = 0; continue; }
        if (t->esc == 3) {                         // inside ESC _ ... ESC \
            if (c == 27) t->esc = 4;
            else if (t->alen < TG_APC) { t->abuf[t->alen] = c; ++t->alen; }
            continue;
        }
        if (t->esc == 4) {
            t->esc = 0;
            if (c == '\\') { t->abuf[t->alen] = 0; if (t->apc) t->apc(t->ctx, t->abuf, t->alen); }
            continue;
        }
        if (t->esc == 2) {
            if (c == '?') { t->priv = 1; continue; }
            if (c >= '0' && c <= '9') {
                if (!t->np) t->np = 1;
                t->param[t->np - 1] = t->param[t->np - 1] * 10 + (c - '0');
                continue;
            }
            if (c == ';') { if (!t->np) t->np = 1; if (t->np < 8) { t->param[t->np] = 0; ++t->np; } continue; }
            if (c >= 32 && c < 64) { t->priv = 2; continue; }   // > = < and intermediates: not ours
            t->esc = 0;
            if (c >= 64 && c <= 126) csi(t, c);
            grid = 1;
            continue;
        }
        if (c != 27) grid = 1;
        if (c == 27) t->esc = 1;
        else if (c == 10) newline(t);              // a tty turns \n into \r\n
        else if (c == 13) { t->cx = 0; t->wrap = 0; }
        else if (c == 8) { if (t->cx > 0) --t->cx; t->wrap = 0; }
        else if (c == 9) { t->cx = (t->cx + 8) & ~7; if (t->cx >= t->cols) t->cx = t->cols - 1; }
        else if (c >= 32) putc_(t, c);
    }
    if (grid) wk_invalidate(t->win, 0, 0, 0, 0);
}

void tg_echo(struct tgrid *t, int c) { tmp[0] = c; tg_feed(t, tmp, 1); }
void tg_say(struct tgrid *t, char *s) { tg_feed(t, s, ui_len(s)); }

// ---- line editing -------------------------------------------------------------------

// Put the cursor at character i of the line being typed.
static void ed_goto(struct tgrid *t, int i) {
    int k;
    k = t->erow * t->cols + t->ecol + i;
    if (k < 0) k = 0;
    if (k >= t->rows * t->cols) { t->cy = t->rows - 1; t->cx = t->cols - 1; t->wrap = 1; return; }
    t->cy = k / t->cols; t->cx = k % t->cols; t->wrap = 0;
}

// Draw the line from character `from` to its end, then `extra` blanks
// over what a longer line left there, and put the cursor back at lpos.
static void ed_tail(struct tgrid *t, int from, int extra) {
    int i;
    ed_goto(t, from);
    i = from;
    while (i < t->llen) { putc_(t, t->line[i]); ++i; }
    while (extra > 0) { putc_(t, ' '); --extra; }
    ed_goto(t, t->lpos);
    wk_redraw_all();
}

// Show s (n characters) as the line, as Up and Down do.
static void ed_replace(struct tgrid *t, char *src, int n) {
    int old, i;
    old = t->llen;
    i = 0;
    while (i < n) { t->line[i] = src[i]; ++i; }
    t->llen = n;
    t->lpos = n;
    ed_tail(t, 0, old > n ? old - n : 0);
}

// The line is done: remember it, unless it is empty or the last one again.
static void ed_remember(struct tgrid *t) {
    int i, same;
    char *h;
    if (!t->llen) return;
    if (t->hn) {
        h = t->hist + (t->hn - 1) * HIST_W;
        same = 1;
        i = 0;
        while (i < t->llen && same) { if (h[i] != t->line[i]) same = 0; ++i; }
        if (same && !h[t->llen]) return;
    }
    if (t->hn == HIST_N) {
        memcpy(t->hist, t->hist + HIST_W, (HIST_N - 1) * HIST_W);
        --t->hn;
    }
    h = t->hist + t->hn * HIST_W;
    i = 0;
    while (i < t->llen) { h[i] = t->line[i]; ++i; }
    h[i] = 0;
    ++t->hn;
}

static void ed_history(struct tgrid *t, int dir) {
    char *h;
    int n;
    if (dir < 0) {
        if (t->hpos <= 0) return;
        if (t->hpos == t->hn) {                // leaving the line being typed: keep it
            memcpy(t->saved, t->line, t->llen);
            t->slen = t->llen;
        }
        --t->hpos;
    } else {
        if (t->hpos >= t->hn) return;
        ++t->hpos;
    }
    if (t->hpos == t->hn) { ed_replace(t, t->saved, t->slen); return; }
    h = t->hist + t->hpos * HIST_W;
    n = 0;
    while (h[n]) ++n;
    ed_replace(t, h, n);
}

void tg_scroll(struct tgrid *t, int rows) {
    t->view = t->view + rows;
    if (t->view > t->sbn) t->view = t->sbn;
    if (t->view < 0) t->view = 0;
    wk_redraw_all();
}

void tg_interrupt(struct tgrid *t) {
    t->view = 0;
    if (t->llen) ed_goto(t, t->llen);
    tg_say(t, "^C\n");
    t->llen = 0; t->lpos = 0; t->hpos = t->hn;
}

void tg_clear_screen(struct tgrid *t) {
    clear(t, 0, t->rows * t->cols); t->cx = 0; t->cy = 0; wk_redraw_all();
    if (t->llen) { t->erow = 0; t->ecol = 0; ed_tail(t, 0, 0); }
}

int tg_key(struct tgrid *t, int code, int ch, int mods) {
    int i, n;
    // the scrollback: PgUp and PgDn, a screen at a time
    if (!ch && code == KEY_PGUP) { tg_scroll(t, t->rows - 1); return 0; }
    if (!ch && code == KEY_PGDN) { tg_scroll(t, 1 - t->rows); return 0; }
    // anything else is typing, which happens at the bottom
    if (t->view) { t->view = 0; wk_redraw_all(); }
    // a line starts where the cursor is when its first key comes
    if (!t->llen) {
        if (t->wrap) newline(t);
        t->erow = t->cy; t->ecol = t->cx; t->lpos = 0;
    }
    if (mods & M_CTRL) {
        if (ch == 'a' || ch == 'A' || code == 'A') { t->lpos = 0; ed_goto(t, 0); wk_redraw_all(); }
        else if (ch == 'e' || ch == 'E' || code == 'E') { t->lpos = t->llen; ed_goto(t, t->llen); wk_redraw_all(); }
        else if (ch == 'u' || ch == 'U' || code == 'U') ed_replace(t, t->line, 0);
        return 0;
    }
    if (code == KEY_ENTER || ch == 10) {
        ed_goto(t, t->llen);
        ed_remember(t);
        t->hpos = t->hn;
        t->line[t->llen] = 10;
        n = t->llen + 1;
        t->llen = 0; t->lpos = 0;
        tg_echo(t, 10);
        return n;
    }
    if (!ch) {
        if (code == KEY_LEFT) { if (t->lpos > 0) { --t->lpos; ed_goto(t, t->lpos); wk_redraw_all(); } return 0; }
        if (code == KEY_RIGHT) { if (t->lpos < t->llen) { ++t->lpos; ed_goto(t, t->lpos); wk_redraw_all(); } return 0; }
        if (code == KEY_HOME) { t->lpos = 0; ed_goto(t, 0); wk_redraw_all(); return 0; }
        if (code == KEY_END) { t->lpos = t->llen; ed_goto(t, t->llen); wk_redraw_all(); return 0; }
        if (code == KEY_UP) { ed_history(t, 0 - 1); return 0; }
        if (code == KEY_DOWN) { ed_history(t, 1); return 0; }
        if (code == KEY_DEL) {
            if (t->lpos < t->llen) {
                i = t->lpos;
                while (i < t->llen - 1) { t->line[i] = t->line[i + 1]; ++i; }
                --t->llen;
                ed_tail(t, t->lpos, 1);
            }
            return 0;
        }
    }
    if (code == KEY_BACK) {
        if (t->lpos > 0) {
            i = t->lpos - 1;
            while (i < t->llen - 1) { t->line[i] = t->line[i + 1]; ++i; }
            --t->llen;
            --t->lpos;
            ed_tail(t, t->lpos, 1);
        }
        return 0;
    }
    if (ch >= 32 && ch < 127 && t->llen < TG_LINE) {
        i = t->llen;
        while (i > t->lpos) { t->line[i] = t->line[i - 1]; --i; }
        t->line[t->lpos] = ch;
        ++t->llen;
        ++t->lpos;
        ed_tail(t, t->lpos - 1, 0);
    }
    return 0;
}

// the scroll bar beside the grid: its top is the oldest row kept
void tg_mouse(struct tgrid *t, int ev, int x, int y) {
    int r, bx, bh;
    bx = t->cols * CW + 4; bh = t->rows * CH + 4;
    if (ev == E_WHEEL) { tg_scroll(t, 0 - 3 * y); return; }
    if (ev == E_MOVE) {
        r = ui_scroll_drag(bx, 0, y);
        if (r >= 0) { t->view = t->sbn - r; wk_redraw_all(); }
        return;
    }
    if (ev == E_DOWN) {
        r = ui_scroll_click(x, y, bx, 0, bh, t->sbn + t->rows, t->rows, t->sbn - t->view);
        if (r >= 0) { t->view = t->sbn - r; if (t->view < 0) t->view = 0; if (t->view > t->sbn) t->view = t->sbn; wk_redraw_all(); }
    }
}

// ---- the selection --------------------------------------------------------------------
//
// Lines are numbered from the grid's first: line nscr is the grid's top
// row now, and those before it are the scrollback's, as far back as it
// keeps. A selection is two places, where it began and where it was
// dragged to, in whichever order; a run takes every column between them,
// a block only the columns between theirs.

// the cells of line l, or 0 for one the scrollback no longer holds
static int *row_of(struct tgrid *t, int l) {
    int d;
    d = t->nscr - l;
    if (d > 0) {
        if (d > t->sbn) return 0;
        return t->sb + ((t->sbhead - d + SB_ROWS) % SB_ROWS) * t->cols;
    }
    if (0 - d >= t->rows) return 0;
    return t->cell + (0 - d) * t->cols;
}

// the columns of line l the selection takes, a to b: 0 if none
static int sel_cols(struct tgrid *t, int l, int *a, int *b) {
    int l0, c0, l1, c1, k;
    if (!t->sel) return 0;
    l0 = t->sl0; c0 = t->sc0; l1 = t->sl1; c1 = t->sc1;
    if (l1 < l0 || (l1 == l0 && c1 < c0)) { k = l0; l0 = l1; l1 = k; k = c0; c0 = c1; c1 = k; }
    if (l < l0 || l > l1) return 0;
    if (t->sel == 2) { *a = c0 < c1 ? c0 : c1; *b = c0 < c1 ? c1 : c0; return 1; }
    *a = l == l0 ? c0 : 0;
    *b = l == l1 ? c1 : t->cols - 1;
    return 1;
}

void tg_select(struct tgrid *t, int ev, int x, int y, int block) {
    int l, c, r;
    c = x / CW; r = y / CH;
    if (x < 0 || c < 0) c = 0;
    if (c >= t->cols) c = t->cols - 1;
    if (y < 0 || r < 0) r = 0;
    if (r >= t->rows) r = t->rows - 1;
    l = t->nscr - t->view + r;
    if (ev == E_DOWN) {
        if (t->sel) wk_invalidate(t->win, 0, 0, 0, 0);
        t->sel = 0;
        t->selecting = block ? 2 : 1;
        t->sl0 = l; t->sc0 = c; t->sl1 = l; t->sc1 = c;
    } else if (ev == E_MOVE && t->selecting) {
        if (l == t->sl1 && c == t->sc1) return;
        t->sl1 = l; t->sc1 = c;
        t->sel = l != t->sl0 || c != t->sc0 ? t->selecting : 0;
        wk_invalidate(t->win, 0, 0, 0, 0);
    } else if (ev == E_UP) t->selecting = 0;
}

void tg_select_all(struct tgrid *t) {
    t->sel = 1; t->selecting = 0;
    t->sl0 = t->nscr - t->sbn; t->sc0 = 0;
    t->sl1 = t->nscr + t->rows - 1; t->sc1 = t->cols - 1;
    wk_invalidate(t->win, 0, 0, 0, 0);
}

void tg_unselect(struct tgrid *t) {
    if (t->sel) wk_invalidate(t->win, 0, 0, 0, 0);
    t->sel = 0; t->selecting = 0;
}

// Each line's text, its trailing spaces gone, a newline between lines;
// everything (all) ends at its last line with something on it.
int tg_copy(struct tgrid *t, int all) {
    int l, la, lb, a, b, n, end, start, v, *row;
    char *s;
    if (all) { la = t->nscr - t->sbn; lb = t->nscr + t->rows - 1; }
    else {
        if (!t->sel) return 0;
        la = t->sl0 < t->sl1 ? t->sl0 : t->sl1;
        lb = t->sl0 < t->sl1 ? t->sl1 : t->sl0;
    }
    if (!(s = wk_alloc((lb - la + 1) * (t->cols + 1) + 1))) return 0;
    n = 0; end = 0;
    l = la;
    while (l <= lb) {
        a = 0; b = t->cols - 1;
        if ((row = row_of(t, l)) && (all || sel_cols(t, l, &a, &b))) {
            start = n;
            while (a <= b) {
                v = row[a] & 255;
                if (row[a] & TG_ACS) v = tg_acs_ascii(v);
                s[n] = v >= 32 && v < 127 ? v : ' ';
                ++n; ++a;
            }
            while (n > start && s[n - 1] == ' ') --n;
            if (!all) end = n;
            else if (n > start) end = n + 1;
            if (l < lb || all) { s[n] = 10; ++n; }
        }
        ++l;
    }
    wk_clip_set(s, end);
    wk_free(s);
    return 1;
}

// ---- drawing ----------------------------------------------------------------------

// Work out row r's runs: its rectangles of background, and its stretches
// of text in one colour that are not all blank -- what tg_draw would
// draw for it -- into the row cache. A row with more than RUNMAX gets
// rowk -1 and is drawn from its cells every time.
static void row_build(struct tgrid *t, int r) {
    int c, k, f, b, g, start, blank, *row, *run;
    row = t->cell + r * t->cols;
    run = t->runs + r * RUNMAX * 3;
    k = 0;
    c = 0;
    while (c < t->cols) {
        b = (row[c] >> 16) & 255;
        start = c;
        while (c < t->cols && ((row[c] >> 16) & 255) == b) ++c;
        if (b) {
            if (k == RUNMAX) { t->rowk[r] = 0 - 1; t->rowok[r] = 1; return; }
            run[3 * k] = start; run[3 * k + 1] = c - start; run[3 * k + 2] = b;
            ++k;
        }
    }
    // text runs (kind 1), and runs of line drawing (kind 2), each in one colour
    c = 0;
    while (c < t->cols) {
        f = (row[c] >> 8) & 255;
        g = (row[c] >> 24) & 1;
        start = c;
        blank = 1;
        while (c < t->cols && ((row[c] >> 8) & 255) == f && ((row[c] >> 24) & 1) == g) { if ((row[c] & 255) != ' ') blank = 0; ++c; }
        if (!blank) {
            if (k == RUNMAX) { t->rowk[r] = 0 - 1; t->rowok[r] = 1; return; }
            run[3 * k] = start; run[3 * k + 1] = c - start; run[3 * k + 2] = ((1 + g) << 8) | f;
            ++k;
        }
    }
    t->rowk[r] = k;
    t->rowok[r] = 1;
}

// n characters of row r from column c, into tmp
static void row_text(struct tgrid *t, int r, int c, int n) {
    int i, *row;
    row = t->cell + r * t->cols + c;
    i = 0;
    while (i < n) { tmp[i] = row[i] & 255; ++i; }
    tmp[n] = 0;
}

// A cell of line drawing at x, y: its arms out from the middle to the
// cell's left, right, top and foot (a line, a corner, a tee or a cross),
// the scan lines, or a board's stripes
static int tg_acs_arms(int c) {
    if (c == 'j') return 1 | 4;
    if (c == 'k') return 1 | 8;
    if (c == 'l') return 2 | 8;
    if (c == 'm') return 2 | 4;
    if (c == 'n') return 15;
    if (c == 'q') return 1 | 2;
    if (c == 't') return 2 | 4 | 8;
    if (c == 'u') return 1 | 4 | 8;
    if (c == 'v') return 1 | 2 | 4;
    if (c == 'w') return 1 | 2 | 8;
    if (c == 'x') return 4 | 8;
    return 0;
}
static void tg_acs_glyph(int x, int y, int c, int rgb) {
    int k, m, mx, my;
    mx = x + CW / 2 - 1; my = y + CH / 2 - 1;
    if (c == 'o') { d_rect(x, y + 1, CW, 1, rgb); return; }
    if (c == 'p') { d_rect(x, y + CH / 4, CW, 1, rgb); return; }
    if (c == 'r') { d_rect(x, y + CH - CH / 4 - 1, CW, 1, rgb); return; }
    if (c == 's') { d_rect(x, y + CH - 2, CW, 1, rgb); return; }
    if (c == '`') { d_rect(x + 2, my - 2, CW - 4, 6, rgb); return; }
    if (c == 'a' || c == 'h') {
        k = 0;
        while (k < CH) { d_rect(x, y + k, CW, 1, rgb); k = k + (c == 'a' ? 2 : 4); }
        return;
    }
    // the arms: 1 left, 2 right, 4 up, 8 down
    m = tg_acs_arms(c);
    if (m & 1) d_rect(x, my, mx - x + 1, 1, rgb);
    if (m & 2) d_rect(mx, my, x + CW - mx, 1, rgb);
    if (m & 4) d_rect(mx, y, 1, my - y + 1, rgb);
    if (m & 8) d_rect(mx, my, 1, y + CH - my, rgb);
}
static void tg_acs_cells(int *row, int n, int x, int y, int rgb) {
    int i;
    i = 0;
    while (i < n) { tg_acs_glyph(x + i * CW, y, row[i] & 255, rgb); ++i; }
}

// A row from its cells, at screen row r: the grid's own, or one from the
// scrollback.
static void row_scan(int *row, int cols, int r, int ox, int oy) {
    int c, k, a, f, b, g, start;
    char *s;
    c = 0;
    while (c < cols) {
        b = (row[c] >> 16) & 255;
        start = c;
        while (c < cols && ((row[c] >> 16) & 255) == b) ++c;
        if (b) d_rect(ox + start * CW, oy + r * CH, (c - start) * CW, CH, tg_pal[b]);
    }
    c = 0;
    while (c < cols) {
        f = (row[c] >> 8) & 255;
        g = (row[c] >> 24) & 1;
        start = c;
        s = tmp;
        while (c < cols && ((row[c] >> 8) & 255) == f && ((row[c] >> 24) & 1) == g && c - start < 90) { *s = row[c] & 255; ++s; ++c; }
        *s = 0;
        if (g) { tg_acs_cells(row + start, c - start, ox + start * CW, oy + r * CH, tg_pal[f]); continue; }
        k = 0; a = 0;
        while (tmp[k]) { if (tmp[k] != ' ') a = 1; ++k; }
        if (a) d_textn(ox + start * CW, oy + r * CH + 1, tg_pal[f], TG_FONT, F_MONO, CW, tmp, c - start);
    }
}

// The grid, a row at a time from the row cache (the scan of 2,000 cells
// twice over was a third of what an idle desktop's redraw cost), at
// ox, oy inside its sunken edge, its scroll bar beside that edge.
void tg_draw(struct tgrid *t, int ox, int oy, int focused) {
    int r, k, n, g, v, *run;
    // Looking back, the top `view` rows come from the scrollback, the
    // newest of them last; the grid's rows follow, lower by as many.
    ui_scrollbar(ox - 2 + t->cols * CW + 4, oy - 2, t->rows * CH + 4, t->sbn + t->rows, t->rows, t->sbn - t->view);
    v = t->view;
    r = 0;
    while (r < v && r < t->rows) {
        row_scan(t->sb + ((t->sbhead - v + r + 2 * SB_ROWS) % SB_ROWS) * t->cols, t->cols, r, ox, oy);
        ++r;
    }
    while (r < t->rows) {
        g = r - v;
        if (!t->rowok[g]) row_build(t, g);
        n = t->rowk[g];
        if (n < 0) row_scan(t->cell + g * t->cols, t->cols, r, ox, oy);
        run = t->runs + g * RUNMAX * 3;
        k = 0;
        while (k < n) {
            if ((run[2] >> 8) == 2) tg_acs_cells(t->cell + g * t->cols + run[0], run[1], ox + run[0] * CW, oy + r * CH, tg_pal[run[2] & 255]);
            else if (run[2] >> 8) {
                row_text(t, g, run[0], run[1]);
                d_textn(ox + run[0] * CW, oy + r * CH + 1, tg_pal[run[2] & 255], TG_FONT, F_MONO, CW, tmp, run[1]);
            } else d_rect(ox + run[0] * CW, oy + r * CH, run[1] * CW, CH, tg_pal[run[2]]);
            run = run + 3;
            ++k;
        }
        ++r;
    }
    // the selection, as a console shows it: black on the text's grey
    r = 0;
    while (t->sel && r < t->rows) {
        if (sel_cols(t, t->nscr - v + r, &k, &n) && (run = row_of(t, t->nscr - v + r))) {
            d_rect(ox + k * CW, oy + r * CH, (n - k + 1) * CW, CH, tg_pal[7]);
            g = 0;
            while (k + g <= n) {
                tmp[g] = run[k + g] & TG_ACS ? tg_acs_ascii(run[k + g] & 255) : run[k + g] & 255;
                if (tmp[g] < 32 || tmp[g] > 126) tmp[g] = ' ';
                ++g;
            }
            d_textn(ox + k * CW, oy + r * CH + 1, 0x000000, TG_FONT, F_MONO, CW, tmp, g);
        }
        ++r;
    }
    if (focused && t->cursor && !t->view)
        d_rect(ox + t->cx * CW, oy + t->cy * CH + CH - 3, CW, 2, tg_pal[7]);
}
