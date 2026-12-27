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
    t->bot = t->rows - 1; t->sfg[0] = 7; t->sfg[1] = 7;
    t->u8n = 0; t->u8got = 0;
    t->mmode = 0; t->msgr = 0; t->mbtn = 0 - 1; t->mcol = 1; t->mrow = 1;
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
    return (f << 8) | (b << 16) | (t->ul ? TG_UL : 0);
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
int tg_cell_text(int c) {
    if (!(c & TG_ACS)) return c & 255;
    if (c & TG_BRL) return c & 255 ? '.' : ' ';
    if (c & TG_SYM) {
        c = c & 255;
        if (c == TG_S_UP || c == TG_S_UPA) return '^';
        if (c == TG_S_DOWN || c == TG_S_DOWNA) return 'v';
        if (c == TG_S_LEFTA || c == TG_S_RETURN) return '<';
        if (c == TG_S_RIGHTA) return '>';
        if (c >= TG_S_ARC && c < TG_S_ARC + 4) return '+';
        if (c >= TG_S_SUP) return '0' + c - TG_S_SUP;
        if (c >= 17 && c <= 19) return ':';                        // shades
        return '#';
    }
    return tg_acs_ascii(c & 255);
}

// a cell, its character and its kind (TG_ACS and the rest) in C
static void put_cell(struct tgrid *t, int c) {
    if (t->wrap) newline(t);
    t->cell[t->cy * t->cols + t->cx] = c | attr(t);
    t->rowok[t->cy] = 0;
    ++t->cx;
    if (t->cx >= t->cols) { t->cx = t->cols - 1; t->wrap = !t->nowrap; }
}
static void putc_(struct tgrid *t, int c) {
    c = c & 255;
    if (t->g0 && c >= 96 && c <= 126) c = tg_acs_cell(c);
    put_cell(t, c);
}

// ---- UTF-8 (B6 of plan-btop.md) ----
// Output is UTF-8. A character past ASCII is the cell nearest it: Latin-1
// as itself (the font has it), box drawing as DEC's line drawing (heavy
// and double lines as light), braille, blocks, shades, quadrants, arrows,
// triangles, rounded corners and superscript digits as drawn cells
// (TG_BRL, TG_SYM), a few punctuation marks as ASCII, and any other as
// "?", two for a wide one (wcwidth's East Asian ranges). Bytes that are
// not UTF-8 are Latin-1, as all bytes were before.
// U+2552 to U+256C, the double lines' corners, tees and cross
static char *tg_dbl = "lllkkkmmmjjjtttuuuwwwvvvnnn";
static int tg_box(int u) {
    if (u == 0x2500 || u == 0x2501 || u == 0x2550 || u == 0x2504 || u == 0x2505 || u == 0x2508 || u == 0x2509 || u == 0x254c || u == 0x254d) return 'q';
    if (u == 0x2502 || u == 0x2503 || u == 0x2551 || u == 0x2506 || u == 0x2507 || u == 0x250a || u == 0x250b || u == 0x254e || u == 0x254f) return 'x';
    if (u >= 0x250c && u <= 0x250f) return 'l';
    if (u >= 0x2510 && u <= 0x2513) return 'k';
    if (u >= 0x2514 && u <= 0x2517) return 'm';
    if (u >= 0x2518 && u <= 0x251b) return 'j';
    if (u >= 0x251c && u <= 0x2523) return 't';
    if (u >= 0x2524 && u <= 0x252b) return 'u';
    if (u >= 0x252c && u <= 0x2533) return 'w';
    if (u >= 0x2534 && u <= 0x253b) return 'v';
    if (u >= 0x253c && u <= 0x254b) return 'n';
    if (u >= 0x2552 && u <= 0x256c) return tg_dbl[u - 0x2552];
    if (u >= 0x2574 && u <= 0x257f) return (u & 1) ? 'x' : 'q';    // half lines
    return 0;
}
static int tg_symbol(int u) {
    if (u >= 0x2580 && u <= 0x259f) return u - 0x2580;
    if (u == 0x25a0 || u == 0x25aa) return TG_S_SQUARE;
    if (u == 0x25b2 || u == 0x25b4) return TG_S_UP;
    if (u == 0x25bc || u == 0x25be) return TG_S_DOWN;
    if (u >= 0x2190 && u <= 0x2193) return TG_S_LEFTA + u - 0x2190;
    if (u == 0x21b5) return TG_S_RETURN;
    if (u >= 0x256d && u <= 0x2570) return TG_S_ARC + u - 0x256d;
    if (u == 0x2070) return TG_S_SUP;
    if (u >= 0x2074 && u <= 0x2079) return TG_S_SUP + u - 0x2070;
    return 0 - 1;
}
static int tg_wide(int u) {
    return (u >= 0x1100 && u <= 0x115f) || (u >= 0x2e80 && u <= 0xa4cf && u != 0x303f) ||
        (u >= 0xac00 && u <= 0xd7a3) || (u >= 0xf900 && u <= 0xfaff) || (u >= 0xfe30 && u <= 0xfe4f) ||
        (u >= 0xff00 && u <= 0xff60) || (u >= 0xffe0 && u <= 0xffe6) || (u >= 0x1f300 && u <= 0x1f64f) ||
        (u >= 0x1f900 && u <= 0x1f9ff) || (u >= 0x20000 && u <= 0x3fffd);
}
static void tg_putu(struct tgrid *t, int u) {
    int k;
    if (u < 256) { putc_(t, u); return; }
    if (u >= 0x2800 && u <= 0x28ff) { put_cell(t, (u & 255) | TG_ACS | TG_BRL); return; }
    if ((k = tg_box(u))) { put_cell(t, k | TG_ACS); return; }
    if ((k = tg_symbol(u)) >= 0) { put_cell(t, k | TG_ACS | TG_SYM); return; }
    if ((u >= 0x300 && u <= 0x36f) || (u >= 0x200b && u <= 0x200f) || (u >= 0xfe00 && u <= 0xfe0f)) return;   // no width
    if (u == 0x2022 || u == 0x2219 || u == 0x22c5) { putc_(t, 183); return; }   // bullets: the middle dot
    if (u == 0x2010 || u == 0x2011 || u == 0x2013 || u == 0x2014 || u == 0x2212) { putc_(t, '-'); return; }
    if (u == 0x2018 || u == 0x2019) { putc_(t, 39); return; }
    if (u == 0x201c || u == 0x201d) { putc_(t, 34); return; }
    putc_(t, '?');
    if (tg_wide(u)) putc_(t, '?');
}
// the bytes of a character cut short: as Latin-1
static void tg_u8flush(struct tgrid *t) {
    int k;
    k = 0;
    while (k < t->u8got) { putc_(t, t->u8b[k]); ++k; }
    t->u8n = 0; t->u8got = 0;
}

// ESC 7 and ESC 8 (CSI s and u): the cursor, its colours and its character
// set, each screen's own, as xterm has them: ncurses saves one on the
// alternate screen, and ESC [ ? 1049 l brings back the main one's
static void tg_save(struct tgrid *t) {
    int a;
    a = t->alt != 0;
    t->sx[a] = t->cx; t->sy[a] = t->cy; t->sfg[a] = t->fg; t->sbg[a] = t->bg; t->sbold[a] = t->bold; t->srev[a] = t->rev; t->sul[a] = t->ul; t->sg0[a] = t->g0;
}
static void tg_restore(struct tgrid *t) {
    int a;
    a = t->alt != 0;
    t->cx = t->sx[a]; t->cy = t->sy[a]; t->fg = t->sfg[a]; t->bg = t->sbg[a]; t->bold = t->sbold[a]; t->rev = t->srev[a]; t->ul = t->sul[a]; t->g0 = t->sg0[a];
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
    else if (n == 1000 || n == 1002 || n == 1003) { t->mmode = on ? n : 0; t->mbtn = 0 - 1; }
    else if (n == 1006) t->msgr = on;
    else if (n == 1016) t->mpix = on;
    else if (n == 2026) { t->sync = on; if (on) t->syncat = wk_now(); else t->syncend = 1; }
}

// a mode's state, as DECRQM answers it: 1 set, 2 reset, 0 one not known
static int tg_modeis(struct tgrid *t, int n) {
    int v;
    v = 0 - 1;
    if (n == 1) v = t->appcur;
    else if (n == 7) v = !t->nowrap;
    else if (n == 25) v = t->cursor;
    else if (n == 1049 || n == 1047 || n == 47) v = t->alt != 0;
    else if (n == 1000 || n == 1002 || n == 1003) v = t->mmode == n;
    else if (n == 1006) v = t->msgr;
    else if (n == 1016) v = t->mpix;
    else if (n == 2026) v = t->sync;
    if (v < 0) return 0;
    return v ? 1 : 2;
}

static int put_dec(char *b, int n, int v) {
    int d;
    d = 1;
    while (d * 10 <= v) d = d * 10;
    while (d) { b[n] = '0' + v / d % 10; ++n; d = d / 10; }
    return n;
}

// ESC [ ? A u (the kitty flags), or ESC [ ? A ; B $ y (a mode's state)
static void tg_answer(struct tgrid *t, int a, int b, int fin) {
    char s[32];
    int n;
    if (!t->reply) return;
    s[0] = 27; s[1] = '['; s[2] = '?'; n = 3;
    n = put_dec(s, n, a);
    if (b >= 0) { s[n] = ';'; ++n; n = put_dec(s, n, b); s[n] = '$'; ++n; }
    s[n] = fin; ++n;
    t->reply(t->ctx, s, n);
}

// CSI > F u, CSI < N u, CSI = F ; M u (KIND 3, 4, 5)
static void tg_kflags(struct tgrid *t, int kind, int a, int m) {
    if (kind == 3) {
        if (t->kdepth < 8) { t->kstack[t->kdepth] = t->kflags; ++t->kdepth; }
        t->kflags = a & 31;
    } else if (kind == 4) {
        if (a < 1) a = 1;
        while (a > 0) {
            if (t->kdepth > 0) { --t->kdepth; t->kflags = t->kstack[t->kdepth]; }
            else t->kflags = 0;
            --a;
        }
    } else {
        if (m == 2) t->kflags = t->kflags | (a & 31);
        else if (m == 3) t->kflags = t->kflags & ~a;
        else t->kflags = a & 31;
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
        if (p == 0) { t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0; t->ul = 0; }
        else if (p == 1) t->bold = 1;
        else if (p == 22) t->bold = 0;
        else if (p == 4) t->ul = 1;
        else if (p == 24) t->ul = 0;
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
    // the kitty protocol's flags, and the questions: its flags, a mode's state
    if (t->priv >= 3 && t->priv <= 5 && fin == 'u') { tg_kflags(t, t->priv, p0, t->np > 1 ? p1 : 1); return; }
    if (t->priv == 1 && fin == 'u') { tg_answer(t, t->kflags, 0 - 1, 'u'); return; }
    if (t->priv == 6 && fin == 'p') { tg_answer(t, p0, tg_modeis(t, p0), 'y'); return; }
    if (t->priv >= 3) return;
    if (fin == 'h' || fin == 'l') {
        // ESC [ ? N h: the private modes, any number of them; ANSI's: none
        k = 0;
        while (t->priv == 1 && k < t->np) { tg_mode(t, t->param[k], fin == 'h'); ++k; }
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
    t->fg = 7; t->bg = 0; t->bold = 0; t->rev = 0; t->ul = 0;
    t->u8n = 0; t->u8got = 0;
    t->mmode = 0; t->msgr = 0; t->mbtn = 0 - 1;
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
        if (t->u8n) {
            if (c >= 128 && c < 192) {
                t->u8cp = (t->u8cp << 6) | (c & 63);
                t->u8b[t->u8got] = c;
                ++t->u8got;
                if (t->u8got == t->u8n) {
                    t->u8n = 0; t->u8got = 0;
                    // too long a form, or past Unicode: its bytes as Latin-1 would be
                    // as wrong; "?"
                    tg_putu(t, t->u8cp > 0x10ffff || (t->u8b[0] == 224 && t->u8cp < 0x800) || (t->u8b[0] == 240 && t->u8cp < 0x10000) ? '?' : t->u8cp);
                }
                grid = 1;
                continue;
            }
            tg_u8flush(t);
            grid = 1;
        }
        if (t->esc == 1) {
            t->esc = 0;
            if (c == '[') { t->esc = 2; t->np = 0; t->priv = 0; t->param[0] = 0; }
            else if (c == '_') { t->esc = 3; t->alen = 0; }
            else if (c == ']' || c == 'P' || c == '^') { t->esc = 7; t->alen = 0; }   // a title and the like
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
        if (t->esc == 7) {                         // a string, dropped to its BEL or ESC \ (or 512 bytes)
            if (c == 27) t->esc = 6;
            else if (c == 7 || ++t->alen > 512) t->esc = 0;
            continue;
        }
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
            // CSI > u, CSI < u, CSI = u (the kitty protocol's) and CSI ? N $ p (DECRQM)
            if ((c == '>' || c == '<' || c == '=') && !t->np && !t->priv) { t->priv = c == '>' ? 3 : c == '<' ? 4 : 5; continue; }
            if (c == '$' && t->priv == 1) { t->priv = 6; continue; }
            if (c >= 32 && c < 64) { t->priv = 2; continue; }   // other prefixes and intermediates: not ours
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
        else if (c >= 194 && c <= 244) {        // a UTF-8 character's first byte
            t->u8n = c < 224 ? 2 : c < 240 ? 3 : 4;
            t->u8got = 1; t->u8b[0] = c;
            t->u8cp = c & (c < 224 ? 31 : c < 240 ? 15 : 7);
        }
        else if (c >= 32) putc_(t, c);
    }
    // synchronized output: the window waits for ESC [ ? 2026 l, or 200 ms
    if (t->sync && wk_now() - t->syncat > 200) { t->sync = 0; t->syncend = 1; }
    if ((grid && !t->sync) || t->syncend) { t->syncend = 0; wk_invalidate(t->win, 0, 0, 0, 0); }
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

// ---- mouse reports (B6 of plan-btop.md) ----------------------------------------------
//
// xterm's: a press as button 0, 1 or 2, a release as 3 (or, in the
// ESC [ < form, as the button with "m" for "M"), a move with a button held
// as 32 + it (1002) and with none as 35 (1003 only), the wheel as 64 up and
// 65 down; with 8 for Alt and 16 for Ctrl added. Columns and rows from 1.
// The plain form, ESC [ M and three bytes of 32 + each, stops at 223.
static int tg_dec(char *b, int n, int v) {
    int d;
    d = 1;
    while (d * 10 <= v) d = d * 10;
    while (d) { b[n] = '0' + v / d % 10; ++n; d = d / 10; }
    return n;
}
int tg_mouse_report(struct tgrid *t, int ev, int x, int y, int b, int mods) {
    char s[32];
    int n, code, col, row;
    if (!t->mmode) return 0;
    if (!t->reply) return 1;
    if (ev == E_WHEEL) {
        if (!y) return 1;
        code = y < 0 ? 64 : 65;
        col = t->mcol; row = t->mrow;
    }
    else {
        if (t->msgr && t->mpix) {
            // 1016: pixels from 1, within the grid
            col = x + 1; row = y + 1;
            if (col > t->cols * CW) col = t->cols * CW;
            if (row > t->rows * CH) row = t->rows * CH;
        } else {
            col = x / CW + 1; row = y / CH + 1;
            if (col > t->cols) col = t->cols;
            if (row > t->rows) row = t->rows;
        }
        if (col < 1) col = 1;
        if (row < 1) row = 1;
        if (ev == E_MOVE && col == t->mcol && row == t->mrow) return 1;   // the same cell
        t->mcol = col; t->mrow = row;
        if (ev == E_DOWN || ev == E_DBL) { code = b; t->mbtn = b; }
        else if (ev == E_UP) {
            if (t->mbtn < 0) return 1;
            code = t->msgr ? t->mbtn : 3;
            b = t->mbtn;
            t->mbtn = 0 - 1;
        }
        else if (ev == E_MOVE) {
            if (t->mmode == 1000 || (t->mmode == 1002 && t->mbtn < 0)) return 1;
            code = 32 + (t->mbtn >= 0 ? t->mbtn : 3);
        }
        else return 1;
    }
    code = code | mods;
    s[0] = 27; s[1] = '[';
    if (t->msgr) {
        s[2] = '<'; n = 3;
        n = tg_dec(s, n, code); s[n] = ';'; ++n;
        n = tg_dec(s, n, col); s[n] = ';'; ++n;
        n = tg_dec(s, n, row);
        s[n] = ev == E_UP ? 'm' : 'M'; ++n;
    }
    else {
        if (col > 223 || row > 223) return 1;
        s[2] = 'M'; s[3] = 32 + code; s[4] = 32 + col; s[5] = 32 + row; n = 6;
    }
    t->reply(t->ctx, s, n);
    return 1;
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
                v = tg_cell_text(row[a]);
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
        while (c < t->cols && ((row[c] >> 8) & 255) == f && ((row[c] >> 24) & 1) == g) { if ((row[c] & 255) != ' ' || g) blank = 0; ++c; }
        if (!blank) {
            if (k == RUNMAX) { t->rowk[r] = 0 - 1; t->rowok[r] = 1; return; }
            run[3 * k] = start; run[3 * k + 1] = c - start; run[3 * k + 2] = ((1 + g) << 8) | f;
            ++k;
        }
    }
    // underlines (kind 3), each in one colour, over the text
    c = 0;
    while (c < t->cols) {
        f = (row[c] >> 8) & 255;
        g = row[c] & TG_UL;
        start = c;
        while (c < t->cols && ((row[c] >> 8) & 255) == f && (row[c] & TG_UL) == g) ++c;
        if (g) {
            if (k == RUNMAX) { t->rowk[r] = 0 - 1; t->rowok[r] = 1; return; }
            run[3 * k] = start; run[3 * k + 1] = c - start; run[3 * k + 2] = (3 << 8) | f;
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
// A braille cell: its dots, two across and four down (U+2800's bits: 1,
// 2, 4 and 64 the left column, 8, 16, 32 and 128 the right)
static void tg_braille(int x, int y, int d, int rgb) {
    int w, h, x0, x1, k;
    w = CW / 4; if (w < 1) w = 1;
    h = CH / 8; if (h < 1) h = 1;
    x0 = x + CW / 4 - w / 2; x1 = x + 3 * CW / 4 - w / 2;
    k = 0;
    while (k < 3) {
        if (d & (1 << k)) d_rect(x0, y + (2 * k + 1) * CH / 8 - h / 2, w, h, rgb);
        if (d & (8 << k)) d_rect(x1, y + (2 * k + 1) * CH / 8 - h / 2, w, h, rgb);
        ++k;
    }
    if (d & 64) d_rect(x0, y + 7 * CH / 8 - h / 2, w, h, rgb);
    if (d & 128) d_rect(x1, y + 7 * CH / 8 - h / 2, w, h, rgb);
}
// The quadrants U+2596 to U+259F, as 'a' + their quarters: 1 upper left,
// 2 upper right, 4 lower left, 8 lower right
static char *tg_quads = "eibnjhlcgo";
static char tg_sup[2];
// A symbol cell (TG_S_*)
static void tg_symbol_glyph(int x, int y, int k, int rgb) {
    int w2, h2, e, i, n, w, mx, my;
    w2 = CW / 2; h2 = CH / 2;
    mx = x + CW / 2 - 1; my = y + CH / 2 - 1;
    if (k == 0) { d_rect(x, y, CW, h2, rgb); return; }                          // upper half
    if (k >= 1 && k <= 8) { e = CH * k / 8; d_rect(x, y + CH - e, CW, e, rgb); return; }   // lower eighths to full
    if (k >= 9 && k <= 15) { e = CW * (16 - k) / 8; d_rect(x, y, e, CH, rgb); return; }   // left seven eighths to one
    if (k == 16) { d_rect(x + w2, y, CW - w2, CH, rgb); return; }               // right half
    if (k >= 17 && k <= 19) {                  // light, medium, dark shade: 1, 2 or 3 rows in 4
        i = 0;
        while (i < CH) { d_rect(x, y + i, CW, k - 16, rgb); i = i + 4; }
        return;
    }
    if (k == 20) { d_rect(x, y, CW, CH / 8, rgb); return; }                     // upper eighth
    if (k == 21) { d_rect(x + CW - CW / 8, y, CW / 8, CH, rgb); return; }       // right eighth
    if (k >= 22 && k <= 31) {
        e = tg_quads[k - 22] - 'a';
        if (e & 1) d_rect(x, y, w2, h2, rgb);
        if (e & 2) d_rect(x + w2, y, CW - w2, h2, rgb);
        if (e & 4) d_rect(x, y + h2, w2, CH - h2, rgb);
        if (e & 8) d_rect(x + w2, y + h2, CW - w2, CH - h2, rgb);
        return;
    }
    if (k == TG_S_SQUARE) { e = CW - 2; d_rect(x + 1, y + (CH - e) / 2, e, e, rgb); return; }
    if (k == TG_S_UP || k == TG_S_DOWN) {
        n = CW / 2; e = CH / 8; if (e < 1) e = 1;
        i = 0;
        while (i < n) {
            w = 2 * (k == TG_S_UP ? i + 1 : n - i);
            d_rect(x + w2 - w / 2, y + h2 - n * e / 2 + i * e, w, e, rgb);
            ++i;
        }
        return;
    }
    if (k == TG_S_UPA || k == TG_S_DOWNA) {
        d_rect(mx, y + 3, 1, CH - 6, rgb);
        i = 1;
        while (i < 4) {
            d_rect(mx - i, k == TG_S_UPA ? y + 3 + i : y + CH - 4 - i, 2 * i + 1, 1, rgb);
            ++i;
        }
        return;
    }
    if (k == TG_S_LEFTA || k == TG_S_RIGHTA || k == TG_S_RETURN) {
        d_rect(x + 1, my, CW - 2, 1, rgb);
        if (k == TG_S_RETURN) d_rect(x + CW - 2, y + 3, 1, my - y - 2, rgb);
        i = 1;
        while (i < 4) {
            d_rect(k == TG_S_RIGHTA ? x + CW - 2 - i : x + 1 + i, my - i, 1, 2 * i + 1, rgb);
            ++i;
        }
        return;
    }
    if (k >= TG_S_ARC && k < TG_S_ARC + 4) {
        // a corner with its point cut: down and right, down and left, up
        // and left, up and right
        k = k - TG_S_ARC;
        if (k == 0 || k == 3) d_rect(mx + 1, my, x + CW - mx - 1, 1, rgb);
        else d_rect(x, my, mx - x, 1, rgb);
        if (k == 0 || k == 1) d_rect(mx, my + 1, 1, y + CH - my - 1, rgb);
        else d_rect(mx, y, 1, my - y, rgb);
        return;
    }
    if (k >= TG_S_SUP && k < TG_S_SUP + 10) {     // a superscript: the digit small and high
        tg_sup[0] = '0' + k - TG_S_SUP; tg_sup[1] = 0;
        d_textn(x + 1, y, rgb, TG_FONT * 2 / 3, F_MONO, CW, tg_sup, 1);
    }
}
static void tg_acs_cells(int *row, int n, int x, int y, int rgb) {
    int i, c;
    i = 0;
    while (i < n) {
        c = row[i];
        if (c & TG_BRL) tg_braille(x + i * CW, y, c & 255, rgb);
        else if (c & TG_SYM) tg_symbol_glyph(x + i * CW, y, c & 255, rgb);
        else tg_acs_glyph(x + i * CW, y, c & 255, rgb);
        ++i;
    }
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
    c = 0;
    while (c < cols) {
        f = (row[c] >> 8) & 255;
        g = row[c] & TG_UL;
        start = c;
        while (c < cols && ((row[c] >> 8) & 255) == f && (row[c] & TG_UL) == g) ++c;
        if (g) d_rect(ox + start * CW, oy + r * CH + CH - 2, (c - start) * CW, 1, tg_pal[f]);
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
            else if ((run[2] >> 8) == 3) d_rect(ox + run[0] * CW, oy + r * CH + CH - 2, run[1] * CW, 1, tg_pal[run[2] & 255]);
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
                tmp[g] = tg_cell_text(run[k + g]);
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

// ---- the kitty keyboard protocol's keys (plan-termgame T5) ----
//
// A key with no character of its own: the cursor keys, Home, End and F1-F4 as
// CSI 1 ; MODS : EV and their letter, the rest as CSI N ; MODS : EV ~, as
// xterm numbers them. A key that types: its code point, unshifted (a letter
// in lower case), as CSI CP ; MODS : EV u -- every such key with flag 8,
// with 1 only Esc and those with Ctrl or Alt held; without 8 a key with no
// character pressed with nothing held goes as an xterm sends it; the modifiers alone are
// 57441-57443 (left Shift, Ctrl, Alt), with 8 only. MODS is 1 + Shift 1, Alt
// 2, Ctrl 4; it and EV are left out when they are 1.
static int kitty_fn(int code, int *num) {
    *num = 1;
    if (code == KEY_UP) return 'A';
    if (code == KEY_DOWN) return 'B';
    if (code == KEY_RIGHT) return 'C';
    if (code == KEY_LEFT) return 'D';
    if (code == KEY_HOME) return 'H';
    if (code == KEY_END) return 'F';
    if (code >= KEY_F2 - 1 && code <= KEY_F4) return 'P' + code - (KEY_F2 - 1);
    if (code == KEY_INS) *num = 2;
    else if (code == KEY_DEL) *num = 3;
    else if (code == KEY_PGUP) *num = 5;
    else if (code == KEY_PGDN) *num = 6;
    else if (code >= KEY_F5 && code <= KEY_F5 + 4) *num = 15 + (code - KEY_F5) + (code > KEY_F5);
    else if (code == KEY_F5 + 5) *num = 21;
    else if (code == KEY_F5 + 6) *num = 23;
    else if (code == KEY_F5 + 7) *num = 24;
    else return 0;
    return '~';
}
static int kitty_cp(int code, int ch) {
    if (code >= 'A' && code <= 'Z') return code + 32;
    if (code >= '0' && code <= '9') return code;
    if (code == KEY_ENTER) return 13;
    if (code == KEY_TAB) return 9;
    if (code == KEY_BACK) return 127;
    if (code == KEY_ESC) return 27;
    if (code == 32) return 32;
    if (code == 16) return 57441;
    if (code == 17) return 57442;
    if (code == 18) return 57443;
    if (code == 186) return ';';
    if (code == 187) return '=';
    if (code == 188) return ',';
    if (code == 189) return '-';
    if (code == 190) return '.';
    if (code == 191) return '/';
    if (code == 192) return '`';
    if (code == 219) return '[';
    if (code == 220) return 92;
    if (code == 221) return ']';
    if (code == 222) return 39;
    if (ch > 32 && ch < 127) return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
    return 0;
}
int tg_kitty_key(struct tgrid *t, int code, int ch, int mods, int ev, char *out) {
    int f, m, cp, num, n, fin;
    f = t->kflags;
    if (!f) return 0;
    if (!(f & 2)) { if (ev == 3) return 0 - 1; ev = 1; }
    m = 1 + ((mods & M_SHIFT) ? 1 : 0) + ((mods & M_ALT) ? 2 : 0) + ((mods & M_CTRL) ? 4 : 0);
    fin = kitty_fn(code, &num);
    cp = 0;
    // a key with no character, pressed with nothing held: as an xterm sends it
    // (ESC O A in the cursor keys' application mode) unless every key is to be
    // an escape
    if (fin && !(f & 8) && ev == 1 && m == 1) return 0;
    if (!fin) {
        if (!(cp = kitty_cp(code, ch))) return 0;
        if (!(f & 8)) {
            if (cp >= 57441 || ev == 3) return 0 - 1;
            if (!((f & 1) && (cp == 27 || (mods & (M_CTRL | M_ALT))))) return 0;
        }
    }
    out[0] = 27; out[1] = '['; n = 2;
    if (fin && fin != '~') {
        if (m != 1 || ev != 1) {
            out[n] = '1'; ++n; out[n] = ';'; ++n; n = put_dec(out, n, m);
            if (ev != 1) { out[n] = ':'; ++n; n = put_dec(out, n, ev); }
        }
        out[n] = fin; ++n;
        return n;
    }
    n = put_dec(out, n, fin ? num : cp);
    if (m != 1 || ev != 1) {
        out[n] = ';'; ++n; n = put_dec(out, n, m);
        if (ev != 1) { out[n] = ':'; ++n; n = put_dec(out, n, ev); }
    }
    out[n] = fin ? '~' : 'u'; ++n;
    return n;
}
