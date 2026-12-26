// textgrid.h -- a VT100 text grid for a window (textgrid.c): what the C4IX
// desktop's Terminal draws, and grin's DOS Prompt will. No pipes: the
// window's code feeds it output and sends on the lines it edits.

// A grid starts TG_COLS by TG_ROWS; tg_resize makes it any size from
// TG_MINC by TG_MINR to TG_MAXC by TG_MAXR (the desktop's Terminal follows
// its window).
enum { TG_COLS = 80, TG_ROWS = 25, TG_CW = 8, TG_CH = 16, TG_FONT = 14, TG_LINE = 250,
       TG_RUNMAX = 24, TG_HIST = 16, TG_HIST_W = 256, TG_SB_ROWS = 300, TG_SB_W = 16,
       TG_APC = 300, TG_MINC = 20, TG_MINR = 4, TG_MAXC = 250, TG_MAXR = 100 };
// a TG_COLS by TG_ROWS grid's size on the screen, inside its sunken edge,
// and with its scroll bar
enum { TG_W = TG_COLS * TG_CW + 4, TG_H = TG_ROWS * TG_CH + 4 };

struct tgrid {
    int win;                          // the window it is drawn in
    int cols, rows;                   // its size now
    int cx, cy, wrap, fg, bg, bold, rev, ul, cursor;
    int esc, np, param[8], priv;
    int alen;
    char abuf[TG_APC + 4];            // an ESC _ ... ESC \ command being read
    void (*apc)(char *ctx, char *s, int n);   // what one is for (0: dropped)
    char *ctx;
    int *cell;                        // rows * cols: ch | fg << 8 | bg << 16, xterm-256 indices
    // The row cache (row_build): each row's background rectangles and
    // runs of text, as [first column, columns, kind << 8 | colour] with
    // kind 0 a rectangle, 1 text, 2 line drawing and 3 an underline. rowok[r] is 0 until it is built, and
    // again whenever a cell of the row changes; rowk[r] is its run count,
    // or -1 for a row with more than TG_RUNMAX, drawn from the cells.
    // All four are one block, cell's (grid_alloc).
    int *rowok, *rowk;
    int *runs;                        // rows * TG_RUNMAX * 3
    // Line editing (tg_key): the line being typed, the cursor's place in
    // it, and where on the grid it starts (erow may go above the top as
    // the line scrolls). The history: hn lines, oldest first; hpos is the
    // one shown, hn for the line being typed, kept in saved meanwhile.
    int llen, lpos, erow, ecol;
    char line[TG_HIST_W];
    int hn, hpos, slen;
    char hist[TG_HIST * TG_HIST_W];
    char saved[TG_HIST_W];
    // The scrollback: a ring of rows that scrolled off the top, sbn of
    // them, the next going in at sbhead, each cols wide (a resize cuts or
    // pads them); view is how many rows back the window shows (0, the
    // live grid).
    int *sb;
    int sbn, sbhead, view;
    // A selection (tg_select): from a line and column to a line and column,
    // the lines numbered from the grid's first (nscr: the rows scrolled off
    // so far), so it stays on its text as more arrives. sel is 0 for none,
    // 1 a run of lines, 2 a block.
    int nscr, sel, sl0, sc0, sl1, sc1, selecting;
    // What a full-screen program sets (docs/c4ix-terminal.md, the c4ix
    // terminfo entry): the scroll region, rows top to bot; autowrap off
    // (ESC [ ? 7 l); the cursor keys as ESC O A (ESC [ ? 1 h: the window's
    // code reads it); line drawing (ESC ( 0); the cursor saved (ESC 7);
    // and the alternate screen (ESC [ ? 1049 h), with the other screen's
    // cells kept in other (0 until it is first wanted)
    int top, bot, nowrap, appcur, g0;
    int sx[2], sy[2], sfg[2], sbg[2], sbold[2], srev[2], sul[2], sg0[2];    // the cursor saved (ESC 7), each screen's own
    int alt, *other;
    // what the grid says back (ESC [ 6 n: where the cursor is), for the
    // window's code to send the program as if typed (0: nowhere)
    void (*reply)(char *ctx, char *s, int n);
    // a UTF-8 character being read: its bytes so far (u8got of u8n) and
    // its code so far; 0 u8n between characters
    int u8n, u8got, u8cp, u8b[4];
    // the mouse a program asked for (tg_mouse_report): 1000, 1002 or 1003,
    // 0 none; reported as ESC [ < ... (1006); the button held (-1 none);
    // the cell it was last over, for the wheel's report
    int mmode, msgr, mbtn, mcol, mrow;
    // the kitty keyboard protocol (plan-termgame T5): its flags (1 keys told
    // apart, 2 repeats and releases too, 8 every key as an escape), set by
    // CSI > F u (pushed), CSI < N u (popped), CSI = F ; M u and asked by
    // CSI ? u; the window's code sends keys so (tg_kitty_key)
    int kflags, kstack[8], kdepth;
    // ESC [ ? 1016 h: mouse reports in pixels (with 1006); ESC [ ? 2026 h:
    // synchronized output, the window drawn again only at l (or 200 ms on)
    int mpix, sync, syncat, syncend;
};
// A cell's bits for what is drawn rather than written in the font. TG_ACS
// alone: DEC's line drawing, its character the DEC one (q a line across,
// x one down, l a corner ...), drawn as lines. TG_ACS with TG_BRL: a
// braille cell, the low byte its eight dots as U+2800's bits. TG_ACS with
// TG_SYM: one of the grid's symbols, the low byte which (TG_S_*).
enum { TG_ACS = 16777216, TG_BRL = 33554432, TG_SYM = 67108864 };
// ... and TG_UL: underlined, in its own colour, a blank too (ESC [ 4 m)
enum { TG_UL = 134217728 };
// the symbols: 0 to 31 U+2580 to U+259F (blocks, shades, quadrants), then
// a square, triangles up and down, arrows left, up, right and down, a
// return arrow, the rounded corners (as U+256D to U+2570) and superscript
// digits (TG_S_SUP + the digit)
enum { TG_S_SQUARE = 32, TG_S_UP = 33, TG_S_DOWN = 34, TG_S_LEFTA = 35, TG_S_UPA = 36,
       TG_S_RIGHTA = 37, TG_S_DOWNA = 38, TG_S_RETURN = 39, TG_S_ARC = 40, TG_S_SUP = 44 };
// a cell as text, as a copy or the selection shows it: ASCII for drawn
// cells, nearest what they draw
int  tg_cell_text(int c);
// The mouse at X, Y inside the grid's edge (E_WHEEL: Y the steps, up
// below 0), button B (0 left, 1 middle, 2 right) and xterm's modifier bits
// MODS (8 Alt, 16 Ctrl): sent to the program as xterm reports it, when it
// asked for the mouse (ESC [ ? 1000 h, 1002 h or 1003 h; 1006 h for the
// ESC [ < form). 1 when the program has the mouse (sent or not), 0 when
// the grid keeps it (to select, to scroll).
int  tg_mouse_report(struct tgrid *g, int ev, int x, int y, int b, int mods);
// A key (CODE, its character CH, MODS) as the kitty protocol has the program
// asked for it, EV 1 pressed, 2 repeated, 3 let go: its bytes in OUT (24
// bytes at most) and their count; 0 when it goes as an xterm sends it, -1
// when it goes not at all (a release, or a modifier alone, not asked for)
int  tg_kitty_key(struct tgrid *g, int code, int ch, int mods, int ev, char *out);

extern int tg_pal[256];               // xterm's 256 colours

struct tgrid *tg_new(int win);        // a cleared grid with its scrollback, or 0 for no memory
void tg_free(struct tgrid *g);
// A new size, kept within TG_MINC..TG_MAXC and TG_MINR..TG_MAXR: rows that
// no longer fit above the cursor go to the scrollback, and when it grows
// with the text at its foot, rows come back from there; columns are cut or
// padded, not wrapped again. 0 (and the size kept) when there is no memory.
int  tg_resize(struct tgrid *g, int cols, int rows);
void tg_feed(struct tgrid *g, char *buf, int n);   // output: text and VT100 sequences
void tg_say(struct tgrid *g, char *s);
void tg_echo(struct tgrid *g, int c);
int  tg_key(struct tgrid *g, int code, int ch, int mods);
        // a key typed: the line editor, and PgUp/PgDn for the scrollback.
        // The length of a line Enter finished (with its newline, in
        // g->line), or 0
void tg_interrupt(struct tgrid *g);   // ^C: the line typed so far dropped
void tg_clear_screen(struct tgrid *g);   // Ctrl+L
void tg_scroll(struct tgrid *g, int rows);   // the scrollback: rows further back (negative: forward)
void tg_draw(struct tgrid *g, int x, int y, int focused);   // the grid at x, y and its scroll bar
void tg_mouse(struct tgrid *g, int ev, int x, int y);       // its scroll bar (E_WHEEL: y the steps)
// The selection, made with the mouse on the grid (x, y inside its sunken
// edge): a press starts one, a drag takes it on, and with block it is a
// rectangle rather than a run of lines. A click with no drag drops it.
void tg_select(struct tgrid *g, int ev, int x, int y, int block);
void tg_select_all(struct tgrid *g);  // the scrollback and the screen
void tg_unselect(struct tgrid *g);
int  tg_copy(struct tgrid *g, int all);   // the selection (or, all, everything) onto the
                                          // clipboard, a line a row; 0 if nothing was
