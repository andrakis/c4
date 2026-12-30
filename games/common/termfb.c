// termfb.c -- a game's 8-bit frames as a terminal's 256 colours
// (termfb.h; helios ~/gate/plans/plan-termgame.md, section 4).
//
// Each cell is two pixels: the upper half block, U+2580, its foreground
// the top pixel and its background the bottom one. The frame is shown 4:3,
// as a VGA monitor showed 320x200, fitted to the terminal and centred on
// black; a cell is taken to be twice as tall as it is wide, so a half block
// is square. A pixel is the average of up to 2x2 of the frame's (or one,
// TF_POINT), and its colour the nearest of xterm's 16 to 255: the 6x6x6
// cube and the 24 greys. 0 to 15 are left out, as terminals let people
// choose those.
//
// Only cells that differ from what the terminal already shows are sent,
// each with as little as it needs: the cursor moved by ESC [ n C along a
// row and ESC [ r ; c H elsewhere; the colours only when they change, and
// not at all when the cell can be drawn with the ones in force -- a lower
// half block (U+2584) with the colours swapped, a full block (U+2588) or
// a space for a cell both of whose pixels are one colour. A frame is one
// write, inside ESC [ ? 2026 h ... l (synchronized output: the terminal
// shows it whole; one that does not know the mode ignores it).
//
// TF_16 is for a console: C4IX's own text console (src/c4pc/pc/vterm.h, a
// VGA's 80 x 25 cells), Linux's, a VT. Its colours are the 16 ANSI ones as a
// VGA has them, set by SGR 30-37 and 90-97; its backgrounds are 40-47, the
// eight dark ones. So a cell's two colours are one of those, and a cell with
// two bright halves shows its bottom one's dark twin; the grid keeps what is
// shown. The blocks are UTF-8 still, which C4IX's console reads as CP437's
// 0xDF, 0xDC and 0xDB; TF_CP437 sends those bytes themselves, for a terminal
// that takes bytes as CP437.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "termfb.h"

enum { NQ = 32768, MAXFRAMES = 200000 };

static int tf_fd = 1, tf_flags;
static int tf_cols, tf_rows, tf_grows;      // the terminal; the grid's rows (no HUD)
static int tf_vw, tf_vh;                    // the view, in pixels
static int tf_ox, tf_oy;                    // ... its top left, in cells
static int tf_sw, tf_sh;                    // the frame size the maps are for
static int *tf_sx, *tf_sy;                  // each view pixel's two source columns, rows
static unsigned char *tf_q;                 // RGB555 to xterm colour
static unsigned char *tf_grid;              // what the terminal shows: top, bottom a cell
static unsigned char *tf_want;              // this frame's
static int tf_whole;                        // the next frame draws every cell
static char *tf_buf;                        // a frame's bytes
static int tf_cap, tf_n;
static char *tf_ext;                        // termfb_out's buffer
static int tf_extcap;
static int tf_fg, tf_bg, tf_cr, tf_cc;      // the terminal's colours and cursor (-1: not known)
static int tf_pal[256];                     // the palette the tables are for
static int tf_havepal;
static int tf_pr[256], tf_pg[256], tf_pb[256];
static unsigned char tf_pq[256];            // each palette colour's nearest
static int *tf_sizes;
static int tf_nframes;
static char tf_hud[256], tf_hudsent[256];   // the HUD row's text, and what the terminal shows
static int tf_kb, tf_rem;                   // total bytes: tf_kb KB and tf_rem (no long long in every compiler)
static int tf_black, tf_hudfg, tf_hudbg;    // black, and the HUD row's colours, in the grid's numbers

// ---- colours ----

// weighted distance: green counts most, then blue, then red (a cheap
// approximation of how far apart colours look)
enum { WR = 2, WG = 4, WB = 3 };
static int cube_level[6] = { 0, 95, 135, 175, 215, 255 };

static int cube_step(int v) {
    if (v < 48) return 0;
    if (v < 115) return 1;
    return (v - 35) / 40;
}

static int dist(int r, int g, int b, int r2, int g2, int b2) {
    return WR * (r - r2) * (r - r2) + WG * (g - g2) * (g - g2) + WB * (b - b2) * (b - b2);
}

// The cube is a grid, so its nearest point is each channel's nearest level;
// a grey's best level is near the weighted mean, the two either side of it.
int termfb_nearest(int r, int g, int b) {
    int ri, gi, bi, best, bd, d, v, k, j, grey;
    ri = cube_step(r); gi = cube_step(g); bi = cube_step(b);
    best = 16 + 36 * ri + 6 * gi + bi;
    bd = dist(r, g, b, cube_level[ri], cube_level[gi], cube_level[bi]);
    v = (WR * r + WG * g + WB * b) / (WR + WG + WB);
    k = (v - 8) / 10;
    if (v < 8) k = 0;
    j = 0;
    while (j < 2) {
        if (k + j >= 0 && k + j <= 23) {
            grey = 8 + 10 * (k + j);
            d = dist(r, g, b, grey, grey, grey);
            if (d < bd) { bd = d; best = 232 + k + j; }
        }
        ++j;
    }
    return best;
}

// the 16 ANSI colours as a VGA shows them (src/c4pc/pc/screen.c's VGA16, in
// ANSI's order): black, red, green, brown, blue, magenta, cyan, grey, then
// the bright eight
static int ansi16[16] = {
    0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xaaaaaa,
    0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff };

int termfb_nearest16(int r, int g, int b) {
    int i, best, bd, d, c;
    best = 0; bd = 0;
    i = 0;
    while (i < 16) {
        c = ansi16[i];
        d = dist(r, g, b, (c >> 16) & 255, (c >> 8) & 255, c & 255);
        if (!i || d < bd) { bd = d; best = i; }
        ++i;
    }
    return best;
}

static int nearest(int r, int g, int b) {
    return (tf_flags & TF_16) ? termfb_nearest16(r, g, b) : termfb_nearest(r, g, b);
}

static void build_q(void) {
    int i, r, g, b;
    i = 0;
    while (i < NQ) {
        r = (i >> 10) & 31; g = (i >> 5) & 31; b = i & 31;
        tf_q[i] = (unsigned char)nearest(r * 255 / 31, g * 255 / 31, b * 255 / 31);
        ++i;
    }
}

static void set_pal(int *pal) {
    int i, c;
    i = 0;
    while (i < 256) {
        c = pal[i];
        tf_pal[i] = c;
        tf_pr[i] = (c >> 16) & 255; tf_pg[i] = (c >> 8) & 255; tf_pb[i] = c & 255;
        tf_pq[i] = (unsigned char)nearest(tf_pr[i], tf_pg[i], tf_pb[i]);
        ++i;
    }
    tf_havepal = 1;
}

static int same_pal(int *pal) {
    int i;
    if (!tf_havepal) return 0;
    i = 0;
    while (i < 256) { if (pal[i] != tf_pal[i]) return 0; ++i; }
    return 1;
}

// ---- the view ----

// each view pixel's source box, and two samples in it (the same one twice
// for a box one wide, and the centre with TF_POINT)
static void map_axis(int *m, int n, int src) {
    int i, a, z, w;
    i = 0;
    while (i < n) {
        a = i * src / n;
        z = (i + 1) * src / n;
        if (z <= a) z = a + 1;
        w = z - a;
        if (tf_flags & TF_POINT) { m[2 * i] = a + w / 2; m[2 * i + 1] = a + w / 2; }
        else { m[2 * i] = a + w / 4; m[2 * i + 1] = a + (3 * w) / 4; }
        if (m[2 * i + 1] >= src) m[2 * i + 1] = src - 1;
        ++i;
    }
}

static int layout(int sw, int sh) {
    int maxw, maxh, num, den;
    maxw = tf_cols;
    maxh = 2 * tf_grows;
    // the shape it is shown at: 4:3, or the frame's own
    if (tf_flags & TF_NOASPECT) { num = sw; den = sh; } else { num = 4; den = 3; }
    tf_vw = maxw;
    tf_vh = tf_vw * den / num;
    if (tf_vh > maxh) { tf_vh = maxh; tf_vw = tf_vh * num / den; }
    if (tf_vw < 1) tf_vw = 1;
    if (tf_vh < 1) tf_vh = 1;
    tf_ox = (tf_cols - tf_vw) / 2;
    tf_oy = (tf_grows - (tf_vh + 1) / 2) / 2;
    if (tf_sx) free(tf_sx);
    if (tf_sy) free(tf_sy);
    tf_sx = (int *)malloc(2 * tf_vw * sizeof(int));
    tf_sy = (int *)malloc(2 * tf_vh * sizeof(int));
    if (!tf_sx || !tf_sy) return 0;
    map_axis(tf_sx, tf_vw, sw);
    map_axis(tf_sy, tf_vh, sh);
    tf_sw = sw; tf_sh = sh;
    return 1;
}

// this frame's cells into tf_want: black outside the view
static void render(unsigned char *px, int w) {
    int x, y, r, g, b, p0, p1, p2, p3, row0, row1, cell, top;
    unsigned char *o;
    memset(tf_want, tf_black, 2 * tf_cols * tf_grows);
    y = 0;
    while (y < tf_vh) {
        top = !(y & 1);
        o = tf_want + 2 * ((tf_oy + y / 2) * tf_cols + tf_ox) + (top ? 0 : 1);
        row0 = tf_sy[2 * y] * w;
        row1 = tf_sy[2 * y + 1] * w;
        x = 0;
        if (tf_flags & TF_POINT) {
            while (x < tf_vw) { o[2 * x] = tf_pq[px[row0 + tf_sx[2 * x]]]; ++x; }
        } else {
            while (x < tf_vw) {
                p0 = px[row0 + tf_sx[2 * x]]; p1 = px[row0 + tf_sx[2 * x + 1]];
                p2 = px[row1 + tf_sx[2 * x]]; p3 = px[row1 + tf_sx[2 * x + 1]];
                if (p0 == p1 && p0 == p2 && p0 == p3) cell = tf_pq[p0];
                else {
                    r = (tf_pr[p0] + tf_pr[p1] + tf_pr[p2] + tf_pr[p3]) >> 5;
                    g = (tf_pg[p0] + tf_pg[p1] + tf_pg[p2] + tf_pg[p3]) >> 5;
                    b = (tf_pb[p0] + tf_pb[p1] + tf_pb[p2] + tf_pb[p3]) >> 5;
                    cell = tf_q[(r << 10) | (g << 5) | b];
                }
                o[2 * x] = (unsigned char)cell;
                ++x;
            }
        }
        ++y;
    }
}

// ---- the bytes ----

static void put(char *s, int n) {
    if (tf_n + n > tf_cap) return;          // never: tf_cap is the worst case
    memcpy(tf_buf + tf_n, s, n);
    tf_n += n;
}

static void putnum(int v) {
    char d[12];
    int n;
    n = 0;
    if (!v) d[n++] = '0';
    while (v) { d[n++] = (char)('0' + v % 10); v = v / 10; }
    while (n) { --n; tf_buf[tf_n++] = d[n]; }
}

static void csi(void) { tf_buf[tf_n++] = 27; tf_buf[tf_n++] = '['; }

// a colour's SGR parameters: 38;5;N / 48;5;N, or with TF_16 30-37 or
// 90-97 for the foreground and 40-47 for the background
static void fgnum(int c) {
    if (!(tf_flags & TF_16)) { put("38;5;", 5); putnum(c); return; }
    // a VGA console has one intensity bit for bold and the bright colours both
    // (vterm.h: 90-97 set it, 30-37 keep it), so a dark colour after a bright
    // one, or after one not known, says normal intensity first (22)
    if (c < 8 && (tf_fg < 0 || tf_fg >= 8)) put("22;", 3);
    putnum(c < 8 ? 30 + c : 90 + c - 8);
}
static void bgnum(int c) {
    if (!(tf_flags & TF_16)) { put("48;5;", 5); putnum(c); }
    else putnum(40 + (c & 7));
}
static void sgr_fg(int c) { csi(); fgnum(c); tf_buf[tf_n++] = 'm'; tf_fg = c; }
static void sgr_bg(int c) { csi(); bgnum(c); tf_buf[tf_n++] = 'm'; tf_bg = c; }
static void sgr_both(int f, int b) {
    csi(); fgnum(f); tf_buf[tf_n++] = ';'; bgnum(b); tf_buf[tf_n++] = 'm';
    tf_fg = f; tf_bg = b;
}

static void move_to(int r, int c) {
    if (tf_cr == r && tf_cc == c) return;
    if (tf_cr == r && tf_cc >= 0 && c > tf_cc) { csi(); putnum(c - tf_cc); tf_buf[tf_n++] = 'C'; }
    else { csi(); putnum(r + 1); tf_buf[tf_n++] = ';'; putnum(c + 1); tf_buf[tf_n++] = 'H'; }
    tf_cr = r; tf_cc = c;
}

static void block(int u8, int cp) {
    if (tf_flags & TF_CP437) { tf_buf[tf_n++] = (char)cp; return; }
    tf_buf[tf_n++] = (char)0xe2; tf_buf[tf_n++] = (char)0x96; tf_buf[tf_n++] = (char)u8;
}
static void upper(void) { block(0x80, 0xdf); }
static void lower(void) { block(0x84, 0xdc); }
static void full(void)  { block(0x88, 0xdb); }

// TF_16's cell, its background one of the eight dark colours: an upper half
// block over a dark bottom, a lower one under a dark top, a full block or a
// space for one colour (render's fix16 has made sure one of them is dark)
static void cell16(int t, int b) {
    if (t == b) {
        if (tf_bg == t) tf_buf[tf_n++] = ' ';
        else if (tf_fg == t) full();
        else if (t < 8) { sgr_bg(t); tf_buf[tf_n++] = ' '; }
        else { sgr_fg(t); full(); }
    }
    else if (b < 8 && tf_fg == t && tf_bg == b) upper();
    else if (t < 8 && tf_fg == b && tf_bg == t) lower();
    else if (b < 8 && tf_fg == t) { sgr_bg(b); upper(); }
    else if (b < 8 && tf_bg == b) { sgr_fg(t); upper(); }
    else if (t < 8 && tf_fg == b) { sgr_bg(t); lower(); }
    else if (t < 8 && tf_bg == t) { sgr_fg(b); lower(); }
    else if (b < 8) { sgr_both(t, b); upper(); }
    else { sgr_both(b, t); lower(); }
}

// a TF_16 cell as the console can show it: two bright halves, the bottom
// one as its dark twin
static void fix16(void) {
    int i, n;
    n = 2 * tf_cols * tf_grows;
    i = 0;
    while (i < n) {
        if (tf_want[i] != tf_want[i + 1] && tf_want[i] >= 8 && tf_want[i + 1] >= 8) tf_want[i + 1] = (unsigned char)(tf_want[i + 1] - 8);
        i += 2;
    }
}

// one cell, top colour T and bottom B, with as few colour changes as can be
static void cell(int t, int b) {
    if (tf_flags & TF_16) { cell16(t, b); return; }
    if (t == b) {
        if (tf_bg == t) tf_buf[tf_n++] = ' ';
        else if (tf_fg == t) full();
        else { sgr_bg(t); tf_buf[tf_n++] = ' '; }
    }
    else if (tf_fg == t && tf_bg == b) upper();
    else if (tf_fg == b && tf_bg == t) lower();
    else if (tf_fg == t) { sgr_bg(b); upper(); }
    else if (tf_bg == b) { sgr_fg(t); upper(); }
    else if (tf_fg == b) { sgr_bg(t); lower(); }
    else if (tf_bg == t) { sgr_fg(b); lower(); }
    else { sgr_both(t, b); upper(); }
}

static void encode(void) {
    int r, c, i;
    unsigned char *w, *g;
    tf_n = 0;
    if (!(tf_flags & TF_NOSYNC)) { csi(); put("?2026h", 6); }
    if (tf_whole) {
        // the colours and cursor the terminal had are not known: from nothing
        csi(); put("?25l", 4); csi(); put("0m", 2); csi(); put("2J", 2);
        tf_fg = 0 - 1; tf_bg = 0 - 1; tf_cr = 0 - 1; tf_cc = 0 - 1;
    }
    r = 0;
    while (r < tf_grows) {
        c = 0;
        while (c < tf_cols) {
            i = 2 * (r * tf_cols + c);
            w = tf_want + i; g = tf_grid + i;
            if (tf_whole || w[0] != g[0] || w[1] != g[1]) {
                move_to(r, c);
                cell(w[0], w[1]);
                g[0] = w[0]; g[1] = w[1];
                // past the last column the cursor waits to wrap: put it again
                if (++tf_cc >= tf_cols) { tf_cr = 0 - 1; tf_cc = 0 - 1; }
            }
            ++c;
        }
        ++r;
    }
    // the HUD row, when its text has changed: all but the last column (no wrap there)
    if (tf_whole || strcmp(tf_hud, tf_hudsent)) {
        move_to(tf_grows, 0);
        if (tf_fg != tf_hudfg && tf_bg != tf_hudbg) sgr_both(tf_hudfg, tf_hudbg);
        else if (tf_fg != tf_hudfg) sgr_fg(tf_hudfg);
        else if (tf_bg != tf_hudbg) sgr_bg(tf_hudbg);
        i = 0;
        while (i < tf_cols - 1 && tf_hud[i]) { tf_buf[tf_n++] = tf_hud[i]; ++i; }
        while (i < tf_cols - 1) { tf_buf[tf_n++] = ' '; ++i; }
        tf_cr = 0 - 1; tf_cc = 0 - 1;
        strcpy(tf_hudsent, tf_hud);
    }
    tf_whole = 0;
    if (!(tf_flags & TF_NOSYNC)) { csi(); put("?2026l", 6); }
}

// ---- the calls ----

static int alloc_grid(void) {
    int n;
    if (tf_grid) free(tf_grid);
    if (tf_want) free(tf_want);
    if (tf_buf) free(tf_buf);
    n = tf_cols * tf_grows;
    tf_grid = (unsigned char *)malloc(2 * n + 2);
    tf_want = (unsigned char *)malloc(2 * n + 2);
    // a cell's worst: ESC [ rrrr ; cccc H, both colours (20), a block (3)
    tf_cap = n * 36 + tf_cols + 96;
    tf_buf = (char *)malloc(tf_cap);
    if (!tf_grid || !tf_want || !tf_buf) return 0;
    memset(tf_grid, 0, 2 * n);
    tf_whole = 1;
    tf_sw = 0;
    return 1;
}

int termfb_init(int fd, int cols, int rows, int flags) {
    tf_fd = fd;
    tf_flags = flags;
    // black, and the HUD's light grey on black: xterm's 16 and 252, or ANSI's 0 and 7
    if (flags & TF_16) { tf_black = 0; tf_hudfg = 7; tf_hudbg = 0; }
    else { tf_black = 16; tf_hudfg = 252; tf_hudbg = 16; }
    tf_havepal = 0;
    if (!tf_q && !(tf_q = (unsigned char *)malloc(NQ))) return 0;
    build_q();
    if ((flags & TF_STATS) && !tf_sizes && !(tf_sizes = (int *)malloc(MAXFRAMES * sizeof(int)))) return 0;
    return termfb_resize(cols, rows);
}

int termfb_resize(int cols, int rows) {
    if (cols < 2) cols = 2;
    if (rows < TF_HUD + 1) rows = TF_HUD + 1;
    tf_cols = cols; tf_rows = rows; tf_grows = rows - TF_HUD;
    return alloc_grid();
}

void termfb_out(char *buf, int cap) { tf_ext = buf; tf_extcap = cap; }

void termfb_hud(char *text) {
    int i;
    i = 0;
    while (text[i] && i < 255) {
        tf_hud[i] = (text[i] >= 32 && text[i] < 127) ? text[i] : ' ';
        ++i;
    }
    tf_hud[i] = 0;
}

unsigned char *termfb_grid(void) { return tf_grid; }

static void count(int n) {
    if (tf_sizes && tf_nframes < MAXFRAMES) tf_sizes[tf_nframes] = n;
    ++tf_nframes;
    tf_rem += n;
    tf_kb += tf_rem / 1024;
    tf_rem = tf_rem % 1024;
}

int termfb_frame(unsigned char *px, int w, int h, int *pal) {
    int k, n;
    if (!tf_buf) return 0 - 1;
    if (w != tf_sw || h != tf_sh) { if (!layout(w, h)) return 0 - 1; }
    if (!same_pal(pal)) set_pal(pal);
    render(px, w);
    if (tf_flags & TF_16) fix16();
    encode();
    count(tf_n);
    if (tf_ext) {
        if (tf_n > tf_extcap) return 0 - 1;
        memcpy(tf_ext, tf_buf, tf_n);
        return tf_n;
    }
    n = 0;
    while (n < tf_n) {
        k = write(tf_fd, tf_buf + n, tf_n - n);
        if (k <= 0) return 0 - 1;
        n += k;
    }
    return tf_n;
}

static void sort(int *a, int n) {
    int gap, i, j, v;
    gap = n / 2;
    while (gap > 0) {
        i = gap;
        while (i < n) {
            v = a[i]; j = i;
            while (j >= gap && a[j - gap] > v) { a[j] = a[j - gap]; j -= gap; }
            a[j] = v;
            ++i;
        }
        gap = gap / 2;
    }
}

void termfb_report(char *name) {
    int n, mean;
    n = tf_nframes < MAXFRAMES ? tf_nframes : MAXFRAMES;
    if (!tf_sizes || !n) return;
    sort(tf_sizes, n);
    // the mean, from the total as tf_kb * 1024 + tf_rem, without overflowing
    mean = tf_kb / tf_nframes * 1024 + (tf_kb % tf_nframes * 1024 + tf_rem) / tf_nframes;
    printf("termfb: %s %dx%d: %d frames, mean %d, median %d, p99 %d, max %d bytes a frame\n",
           name, tf_cols, tf_rows, tf_nframes, mean, tf_sizes[n / 2], tf_sizes[n * 99 / 100], tf_sizes[n - 1]);
}

void termfb_close(void) {
    char s[32];
    int n;
    n = 0;
    s[n++] = 27; s[n++] = '['; s[n++] = '0'; s[n++] = 'm';
    s[n++] = 27; s[n++] = '['; s[n++] = '?'; s[n++] = '2'; s[n++] = '5'; s[n++] = 'h';
    if (!tf_ext && write(tf_fd, s, n) < 0) return;
}
