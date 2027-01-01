// term.c -- Terminal: a terminal running c4ix-sh over pipes.
// docs/c4ix-desktop.md.
//
// The shell is a real task whose stdin and stdout are pipes this desktop
// holds. Its output is drawn in the window kit's text grid (textgrid.c,
// a VT100 subset); typing is edited there a line at a time, as a tty in
// cooked mode does, and sent down the pipe on Enter. Ctrl-C interrupts
// the job running under this window's shell and nothing else, and drops
// whatever was typed that it had not read.
//
// A program may also make the window its canvas (include/window.h): it
// writes drawing commands as escape sequences, ESC _ G ... ESC \, and
// while it does the window shows the last frame it presented and sends
// the mouse and keys down its stdin instead of editing a line. The
// window becomes a terminal again when the program says so, when Ctrl-C
// stops it, or when the shell's prompt comes back (and not one that a
// program under it writes: mc's shell's).
//
// Or a program may take the keys and leave the text, as from a tty in
// raw mode: after ESC _ T r ESC \ each key goes down its stdin as it is
// typed, unechoed -- the arrows, PgUp, PgDn, Home, End and the function
// keys as a VT100 sends them, Enter as CR -- until ESC _ T c ESC \, Ctrl-C
// (which stays an interrupt) or the prompt coming back. top does this;
// on the console the kernel does the same (console.c). After ESC _ T k
// ESC \ Ctrl-C is such a key too: termios without ISIG, nano's and vi's.
//
// The shell itself does that at its prompt: its line editor (sh.c's ed_*,
// as at an ssh login and the console) asks with ESC _ T e ESC \ while it
// reads a line, and has Tab's completion, the arrows, history and Ctrl-C
// as keys, and ESC _ T c ESC \ gives the keys back before the line runs.
// PgUp and PgDn still scroll then, and the mouse, Copy and Paste are as
// ever. A shell with no editor leaves the line to be edited here.
//
// Or it may have lines typed unseen, as with a tty's ECHO off: after
// ESC _ T n ESC \ (libc's tcsetattr; Busybox's passwd asking for a
// password) the keys make a line here that is not shown -- Backspace
// takes a character back, Ctrl-U the line -- and Enter sends it, until
// ESC _ T c ESC \, Ctrl-C or the prompt coming back.
//
// Or the window is a program's own (term_run): no shell and no menu, the
// program itself on the pipes, and the window only its canvas. It closes
// when the program ends -- unless it is showing text the program wrote,
// an error most likely, which stays to be read. Ctrl-C ends the program,
// as closing the window does. Go > Games and Files start a game so when
// its /etc/desktop.apps line says `window` (tools.c, run_command). The
// program may give its window a menu bar (window.h: the M and I ops): the
// window grows by the bar's height, and a pick goes down the pipe as 'c'.
//
// A program run in the background from a Terminal (`quake --window &`)
// gets such a window too (term_adopt). The Terminal's canvas is its
// foreground job's, and its pipes are shared by every job it runs: two
// games drawing there would each read the other's frame acks and keys,
// and the shell at its prompt would read them too. So the shell gives a
// background job an input that has ended, as POSIX's does, and a program
// that asks for a canvas with no input asks for a window of its own
// instead (window.c, win_open: the O op, with its task id). The desktop
// makes the window and its pipes and gives them to that task as its stdin
// and stdout (SYS_FDGIVE). Its stderr stays the Terminal's.
//
// A canvas is GW by GH, whatever the window's size, unless the program
// asks for it to follow the window (the z op, window.h's win_resizable):
// then it is the window's whole inside, a window of the program's own may
// be dragged to any size, and the program hears each new size ('s') once
// the window has held still at it (follow).
//
// A canvas may show a framebuffer, the 'f' op: 8-bit pixels and a
// palette in the program's own memory, which GUI_BLIT8 has the host read
// and scale to the canvas. Once a frame with one has been drawn the
// program hears 'f' back, and may draw the next; and it hears keys let
// go ('K') as well as pressed, which a game needs. A program in raw mode
// may ask for the kitty keyboard protocol instead (CSI > 11 u: the grid
// keeps its flags), and hears its keys as CSI ... u with their repeats and
// releases (raw_key, term_keyup); the shell's prompt coming back clears it.
//
// A Terminal is any size: its window is resized, and once it has held
// still at a size its grid takes it in whole characters (regrid; textgrid.c
// tg_resize keeps the scrollback). The size is kept on its pipes, where
// programs ask for it (uwinsize, libc's ioctl TIOCGWINSZ, stty size), and
// the job it runs hears SIGWINCH (SYS_WINSZ). top asks again as it waits.
//
// Its Edit menu is the desktop's clipboard, as a console window's is: the
// mouse selects (a run of lines, or with Alt held a block), Copy takes
// the selection and Copy All the scrollback and the screen, and Paste
// types the clipboard in, a key a character. Ctrl+Shift+C and V, Ctrl+Ins
// and Shift+Ins do the same; Ctrl+C copies when there is a selection, and
// is ^C when there is none.

#include "desktop.h"
#include "textgrid.h"
#include "wkgui.h"

enum { IOBUF = 8192 };
// graphics mode: the canvas (the grid's own area), and the two display
// lists -- the one being built, and the one shown
enum { GW = 640, GH = 400, GLIST = 6000 };
// a program's own window's menu bar: menus, items in each, and their text
enum { MENUS = 4, MITEMS = 40, MTEXT = 2048 };

struct term {
    int win;                      // its window's number
    int pid, in_w, out_r, ended;
    char *q;                      // what the program's stdin had no room for yet (put)
    int qh, nq, qcap;             // ... from q[qh] to q[nq], in a buffer of qcap
    int bare;                     // the program's own window: no shell (term_run)
    int adopted;                  // ... and the program a Terminal's job (term_adopt): not ours to wait for
    struct tgrid *g;              // the text
    char pending[WK_PATH + 2];    // a command to type at the first prompt (and its newline)
    int gfx, buttons;             // a canvas now; mouse buttons held on it
    int raw;                      // keys go to the program as typed (ESC _ T r: 1), Ctrl-C too (k: 2), to the shell's editor (e: 3)
    int pend_at;                  // the prompt has come and pending waits for ESC _ T e (1), a tick more (2)
    int noecho, npw;              // a line typed unseen (ESC _ T n); its length so far
    char pw[TG_LINE + 2];         // ... and the line
    int fpend;                    // a frame with a framebuffer presented, not yet drawn
    char kdown[256];              // keys down, for the kitty protocol's repeats and releases (tg_kitty_key)
    int fit, gw, gh;              // the canvas follows the window (z); its size
    int lock, mx, my;             // the mouse is to be locked to the canvas (L 1); the pointer in it
    int nw, nh, nat;              // the size the window last had, and since when
    int gc, gr, gat, gbad;        // the grid size it last came to, since when (0: none waiting); one there was no memory for
    char title[48];               // the window's own title, while a program's shows
    int ho_pid, ho_in, ho_out;    // a program asked for a connection of its own (op A): done after the feed
    int ncur, nshow;
    long gcur[GLIST];             // [len, op, numbers..., text]: words, its numbers addresses too
    long gshow[GLIST];
    // the menu bar a program gave its own window (prog_menu)
    int nmenus, mlen, mcount[MENUS];
    struct wk_menu menus[MENUS];
    char *mitem[MENUS * (MITEMS + 1)];
    char mtext[MTEXT];
};

static char tmp[128];
static char iobuf[IOBUF];
static char *edit_items[7] = { "Copy   Ctrl+Shift+C", "Paste   Ctrl+Shift+V", "-", "Select All", "Copy All", 0 };
static struct wk_menu menus[1];
enum { T_COPY = 0, T_PASTE = 1, T_ALL = 3, T_COPYALL = 4 };

static struct term *T(struct win *w) { return (struct term *)w->st; }

// ---- the program's stdin ------------------------------------------------------------
//
// A pipe holds 64 KB (docs/c4ix-files.md, "Pipes"), and a write to a full one
// waits. This end does not (O_NONBLOCK, nonblock): a program that does not read
// its input -- a game busy with a frame, a shell running sleep while a paste
// comes -- would otherwise stop the whole desktop. What the pipe has no room
// for waits here, in order, and goes as the program reads (term_tick, which
// the desktop's sleep comes back for every 50 ms while any is waiting:
// term_queued); past TQ_MAX it is let go, as keys typed at a terminal nobody
// reads are.
enum { TQ_MAX = 1048576, T_FCNTL = 269, T_GETFL = 3, T_SETFL = 4, T_NONBLOCK = 2048 };
long __c4ix_sys(int num, long a, long b, long c);
int term_queued;                  // bytes waiting in every Terminal's queue

static void nonblock(int fd) {
    int f;
    if ((f = __c4ix_sys(T_FCNTL, fd, T_GETFL, 0)) >= 0) __c4ix_sys(T_FCNTL, fd, T_SETFL, f | T_NONBLOCK);
}

static void q_drop(struct term *t) {
    term_queued = term_queued - (t->nq - t->qh);
    t->qh = 0;
    t->nq = 0;
}
static void q_free(struct term *t) {
    q_drop(t);
    if (t->q) { wk_free(t->q); t->q = 0; }
    t->qcap = 0;
}

// what is waiting, as much as there is room for
static void q_flush(struct term *t) {
    int r;
    if (t->nq == t->qh || t->ended) return;
    if ((r = write(t->in_w, t->q + t->qh, t->nq - t->qh)) <= 0) return;
    t->qh = t->qh + r;
    term_queued = term_queued - r;
    if (t->qh == t->nq) { t->qh = 0; t->nq = 0; }
}

static void put(struct term *t, char *s, int n) {
    char *nq;
    int r, live, k;
    if (t->ended || n <= 0) return;
    if (t->nq > t->qh) q_flush(t);
    r = 0;
    if (t->nq == t->qh && (r = write(t->in_w, s, n)) < 0) r = 0;
    if (r >= n) return;
    s = s + r;
    n = n - r;
    live = t->nq - t->qh;
    if (live + n > TQ_MAX) return;
    if (t->nq + n > t->qcap) {
        k = t->qcap ? t->qcap : 4096;
        while (k < live + n) k = k * 2;
        if (!(nq = wk_alloc(k))) return;
        if (live) memcpy(nq, t->q + t->qh, live);
        if (t->q) wk_free(t->q);
        t->q = nq;
        t->qcap = k;
        t->qh = 0;
        t->nq = live;
    }
    memcpy(t->q + t->nq, s, n);
    t->nq = t->nq + n;
    term_queued = term_queued + n;
}

// what was sent and not read, dropped: in the pipe, and here
static void discard(struct term *t) {
    udiscard(t->in_w);
    q_drop(t);
}

// ---- graphics mode ------------------------------------------------------------------

static void send(struct term *t, char *s) { put(t, s, ui_len(s)); }

// An event down the program's stdin: ESC E kind a,b,c newline.
static void event(struct term *t, int kind, int a, int b, int c) {
    int k;
    tmp[0] = 27; tmp[1] = 'E'; tmp[2] = kind; tmp[3] = 0;
    ui_num(tmp + 3, a); k = ui_len(tmp); tmp[k] = ','; tmp[k + 1] = 0;
    ui_num(tmp + k + 1, b); k = ui_len(tmp); tmp[k] = ','; tmp[k + 1] = 0;
    ui_num(tmp + k + 1, c); k = ui_len(tmp); tmp[k] = 10; tmp[k + 1] = 0;
    send(t, tmp);
}

static void lk_drop(struct term *t);

static void gfx_mode(struct term *t, int on) {
    lk_drop(t);
    t->lock = 0;
    if (on && !t->gfx) ui_ncpy(t->title, wk_get_title(t->win), 48);
    if (!on && t->gfx && t->title[0]) wk_title(t->win, t->title);
    if (on && t->g) tg_unselect(t->g);
    if (on != t->gfx) { t->fit = 0; t->gw = GW; t->gh = GH; }
    t->gfx = on;
    t->ncur = 0; t->nshow = 0; t->buttons = 0; t->fpend = 0;
    mark_dirty();
}

// A program's own window's menu bar (window.h): M starts menu m (m 0 the
// whole bar again), I adds an item to menu m. They come in order; one
// that does not fit is dropped. The first menu grows the window by the
// bar's height, so the canvas keeps its size and its place in the client
// area, where the mouse is measured from.
static void prog_menu(struct term *t, int op, int m, char *s) {
    struct win *w;
    int k, had;
    if (!s) s = "";
    k = ui_len(s);
    if (m < 0 || m >= MENUS) return;
    had = t->nmenus;
    if (op == 'M') {
        if (m == 0) { t->nmenus = 0; t->mlen = 0; }
        if (m != t->nmenus || t->mlen + k + 1 > MTEXT) return;
        t->menus[m].title = t->mtext + t->mlen;
        t->menus[m].items = t->mitem + m * (MITEMS + 1);
        t->menus[m].items[0] = 0;
        t->mcount[m] = 0;
        t->nmenus = m + 1;
    } else {
        if (m >= t->nmenus || t->mcount[m] >= MITEMS || t->mlen + k + 1 > MTEXT) return;
        t->menus[m].items[t->mcount[m]] = t->mtext + t->mlen;
        t->mcount[m] = t->mcount[m] + 1;
        t->menus[m].items[t->mcount[m]] = 0;
    }
    ui_cpy(t->mtext + t->mlen, s);
    if (op == 'I' && s[0] == '*') t->mtext[t->mlen] = WK_CHECKED;
    t->mlen = t->mlen + k + 1;
    wk_menu(t->win, t->menus, t->nmenus);
    if (!had && t->nmenus && (w = win_get(t->win))) wk_place(t->win, w->x, w->y, w->w, w->h + MENU_H);
    mark_dirty();
}

// The canvas follows the window's size, or (on 0) is GW by GH again.
static void fit(struct term *t, int on) {
    struct win *w;
    t->fit = on != 0;
    t->nw = 0 - 1;
    if (t->bare && (w = win_get(t->win))) w->resizable = t->fit;
    if (!t->fit && (t->gw != GW || t->gh != GH)) {
        t->gw = GW; t->gh = GH;
        event(t, 's', GW, GH, 0);
        mark_dirty();
    }
}

// A canvas that follows its window takes the window's size once it has
// held still at it for a moment: dragging an edge goes through many sizes,
// and each is the program laying itself out again. The program hears it.
static void follow(struct term *t, struct win *w) {
    int nw, nh, now;
    nw = wk_client_w(w) - 4 - (t->bare ? 0 : TG_SB_W);
    nh = wk_client_h(w) - 4;
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    now = __time();
    if (nw != t->nw || nh != t->nh) { t->nw = nw; t->nh = nh; t->nat = now; return; }
    if ((nw != t->gw || nh != t->gh) && now - t->nat >= 100) {
        t->gw = nw; t->gh = nh;
        event(t, 's', nw, nh, 0);
        mark_dirty();
    }
}

// A Terminal's grid follows its window (the comment at the top): the
// columns and rows inside it, taken once they have held still for 100 ms,
// a timer waking the desktop meanwhile. A size there is no memory for is
// not tried again until the window changes.
enum { RG_TIMER = 2, RG_MS = 100 };
static void regrid(struct term *t, struct win *w) {
    int c, r, now;
    c = (wk_client_w(w) - 4 - TG_SB_W) / TG_CW;
    r = (wk_client_h(w) - 4) / TG_CH;
    if (c < TG_MINC) c = TG_MINC;
    if (c > TG_MAXC) c = TG_MAXC;
    if (r < TG_MINR) r = TG_MINR;
    if (r > TG_MAXR) r = TG_MAXR;
    if ((c == t->g->cols && r == t->g->rows) || ((c << 16) | r) == t->gbad) {
        if (t->gat) { t->gat = 0; wk_timer(t->win, RG_TIMER, 0); }
        return;
    }
    t->gbad = 0;
    now = __time();
    if (!t->gat || c != t->gc || r != t->gr) {
        t->gc = c; t->gr = r; t->gat = now ? now : 1;
        wk_timer(t->win, RG_TIMER, RG_MS / 2);
        return;
    }
    if (now - t->gat < RG_MS) return;
    t->gat = 0;
    wk_timer(t->win, RG_TIMER, 0);
    if (!tg_resize(t->g, c, r)) { t->gbad = (c << 16) | r; return; }
    if (!t->ended) {
        uwinsize_set(t->in_w, r, c);
        uwinsize_set(t->out_r, r, c);
        uwinch(t->pid);
    }
    mark_dirty();
}

static void term_adopt(int pid, char *title);

// PID is task UP or a task under it (its parent's parent's ...): a window
// gives its pipes only to its own processes -- its program, or what its
// shell runs -- and not to any task a writer on its pipe names
static int in_tree(int pid, int up) {
    long ti[TASKINFO_WORDS];
    int i, steps, cur, found;
    cur = pid;
    steps = 0;
    while (cur > 0 && up > 0 && steps < 32) {
        if (cur == up) return 1;
        found = 0;
        i = 0;
        while (utaskinfo(i, ti)) { if (ti[0] == cur) { cur = ti[1]; found = 1; break; } ++i; }
        if (!found) return 0;
        ++steps;
    }
    return 0;
}

// The command waiting for the shell's first prompt, typed down its stdin:
// shown here, unless the shell's own line editor reads it (SILENT), which
// echoes what it reads
static void type_pending(struct term *t, int silent) {
    int k;
    k = ui_len(t->pending);
    if (!silent) tg_say(t->g, t->pending);
    t->pending[k] = 10;
    put(t, t->pending, k + 1);
    if (!silent) tg_echo(t->g, 10);
    t->pending[0] = 0;
    t->pend_at = 0;
}

// The shell's editor takes the keys (ESC _ T e): what was typed here and
// not yet sent -- typed ahead while the shell was between lines, so edited
// here -- goes to it, which shows it after its prompt, as a tty's line
// does when ICANON goes off. Kept here, the line would be split: its start
// stuck in the grid, the rest typed raw to the editor, a line of its own.
static void editor_takes(struct term *t) {
    if (!t->g || !t->g->llen) return;
    put(t, t->g->line, t->g->llen);
    t->g->llen = 0; t->g->lpos = 0; t->g->hpos = t->g->hn;
}

// What the grid says back (ESC [ 6 n: where the cursor is), down the
// program's stdin as if typed, as a terminal answers
static void term_answer(char *ctx, char *s, int n) {
    struct term *t;
    t = (struct term *)ctx;
    if (!t->ended) put(t, s, n);
}

// One command, ESC _ and ESC \ already stripped: G, the op, numbers
// separated by commas, and for text a ';' and the string.
static void apc(char *ctx, char *abuf, int alen) {
    struct term *t;
    int i, n;
    long v;
    int neg, op, len;
    long *g;
    int k;
    long nums[8];
    char *s;
    t = (struct term *)ctx;
    // T: raw keys (r; k, Ctrl-C with them; e, the shell's editor), lines (c),
    // or lines typed unseen (n)
    if (alen == 2 && abuf[0] == 'T') {
        if (abuf[1] == 'r' || abuf[1] == 'k' || abuf[1] == 'e' || abuf[1] == 'c' || abuf[1] == 'n') {
            t->raw = abuf[1] == 'r' ? 1 : abuf[1] == 'k' ? 2 : abuf[1] == 'e' ? 3 : 0;
            t->noecho = abuf[1] == 'n';
            t->npw = 0;
            // the command waiting for the prompt: the editor shows it as it reads it
            if (t->raw == 3 && t->pend_at && t->pending[0]) type_pending(t, 1);
            if (t->raw == 3) editor_takes(t);
        }
        return;
    }
    if (alen < 2 || abuf[0] != 'G') return;
    op = abuf[1];
    i = 2; n = 0;
    while (i < alen && abuf[i] != ';' && n < 8) {
        v = 0; neg = 0;
        if (abuf[i] == '-') { neg = 1; ++i; }
        while (i < alen && abuf[i] >= '0' && abuf[i] <= '9') { v = v * 10 + (abuf[i] - '0'); ++i; }
        nums[n] = neg ? 0 - v : v; ++n;
        if (i < alen && abuf[i] == ',') ++i;
        else break;
    }
    s = 0;
    if (i < alen && abuf[i] == ';') s = abuf + i + 1;
    if (op == 'o') {
        term_pwpid = 0;                          // a new canvas: its palette's words asked again
        gfx_mode(t, 1);
        if (s && *s) { if (ui_len(s) > 44) s[44] = 0; wk_title(t->win, s); }
        event(t, 's', t->gw, t->gh, 0);
        return;
    }
    if (op == 'q') { gfx_mode(t, 0); return; }
    // a program in the background wants a window of its own (window.c)
    // (only for a task of this window's own: its program, or under its shell)
    if (op == 'O') { if (n && nums[0] > 0 && !t->ended && in_tree(nums[0], t->pid)) term_adopt(nums[0], s); return; }
    // ... or a connection, for app windows (wkapp.c): made once the feed is done
    if (op == 'A') { if (n >= 3 && nums[0] > 0 && !t->ho_pid) { t->ho_pid = nums[0]; t->ho_in = nums[1]; t->ho_out = nums[2]; } return; }
    // ... or one of the desktop's own windows: `packages` asks for Packages (pkggui.c)
    if (op == 'W') { if (s && ui_eq(s, "packages")) pkgs_open(); return; }
    if (!t->gfx) return;
    // a menu bar: a program's own window's only (a Terminal has its own)
    if (op == 'M' || op == 'I') { if (t->bare) prog_menu(t, op, n ? nums[0] : 0, s); return; }
    if (op == 'z') { fit(t, n ? nums[0] : 1); return; }
    // the mouse locked to the canvas at a click, or not: the pointer says which
    if (op == 'L') { t->lock = n ? nums[0] != 0 : 1; if (!t->lock) lk_drop(t); wk_repoint(); return; }
    if (op == 'p') {
        memcpy(t->gshow, t->gcur, t->ncur * sizeof(long));
        t->nshow = t->ncur;
        t->ncur = 0;
        // a framebuffer in it: tell the program once it has been drawn
        k = 0;
        while (k < t->nshow && t->gshow[k] >= 2) {
            if (t->gshow[k + 1] == 'f') t->fpend = 1;
            k = k + t->gshow[k];
        }
        // A framebuffer fills the canvas, so only the canvas changed, and
        // its frame covers all of it (gfx_draw): nothing under it or
        // around it is drawn again. Lines and text may reach outside it,
        // and the whole window is drawn for those.
        if (t->fpend) { wk_invalidate_covered(t->win, 2, 2, t->gw, t->gh); mark_frame(); }
        else wk_invalidate(t->win, 0, 0, 0, 0);
        return;
    }
    // everything else is drawn later: into the list being built
    len = 2 + n + (s ? 1 + (ui_len(s) + 4) / 4 : 0);
    if (t->ncur + len > GLIST) return;           // a frame too big: the rest is dropped
    g = t->gcur + t->ncur;
    g[0] = len; g[1] = op;
    k = 0;
    while (k < n) { g[2 + k] = nums[k]; ++k; }
    if (s) { g[2 + n] = ui_len(s); ui_cpy((char *)(g + 3 + n), s); }
    t->ncur = t->ncur + len;
}

// The words of PID's palette: 4 for a 32-bit program on the 64-bit kernel
// (plan-compat32: TASKINFO's TI_BITS), else the desktop's own. PID is a
// window's own program, or a Terminal's shell, whose canvas is its
// foreground job's: then a 32-bit task under it says 4. Asked again for
// each new canvas (term_pwpid, dropped by op o), else the last kept.
enum { PW_MAX = 256 };
static int term_pwpid, term_pwval;
static int pw_id[PW_MAX], pw_up[PW_MAX], pw_bits[PW_MAX];
static int term_pw(int pid) {
    long info[TASKINFO_WORDS];
    int i, n, k, up, steps;
    if (pid <= 0 || sizeof(long) == 4) return sizeof(long);
    if (pid == term_pwpid) return term_pwval;
    term_pwpid = pid;
    term_pwval = sizeof(long);
    n = 0;
    while (n < PW_MAX && utaskinfo(n, info)) { pw_id[n] = info[0]; pw_up[n] = info[1]; pw_bits[n] = info[TI_BITS]; ++n; }
    i = 0;
    while (i < n) {
        // a 32-bit task that is PID, or under it
        if (pw_bits[i] == 32) {
            up = pw_id[i];
            steps = 0;
            while (up > 0 && up != pid && steps < 16) {
                k = 0;
                while (k < n && pw_id[k] != up) ++k;
                up = k < n ? pw_up[k] : 0;
                ++steps;
            }
            if (up == pid) { term_pwval = 4; break; }
        }
        ++i;
    }
    return term_pwval;
}

static void gfx_draw(struct term *t, int ox, int oy) {
    int i;
    long *g;
    int n, op, fb, clip, pw;
    long fv, pv;
    // The last framebuffer covers the whole canvas, and what came before
    // it: drawn from there, with no black under it, and what follows it
    // kept to the canvas (only the canvas is drawn again after a frame)
    fb = 0 - 1;
    i = 0;
    while (i < t->nshow && t->gshow[i] >= 2) {
        if (t->gshow[i + 1] == 'f' && t->gshow[i] >= 7) fb = i;
        i = i + t->gshow[i];
    }
    clip = 0;
    if (fb < 0) { d_rect(ox, oy, t->gw, t->gh, 0); i = 0; }
    else {
        i = fb;
        if (i + t->gshow[i] < t->nshow) { d_clip(ox, oy, t->gw, t->gh); clip = 1; }
    }
    while (i < t->nshow) {
        g = t->gshow + i;
        op = g[1];
        n = g[0] - 2;
        if (op == 'c' && n >= 1) d_rect(ox, oy, t->gw, t->gh, g[2]);
        else if (op == 'r' && n >= 5) d_rect(ox + g[2], oy + g[3], g[4], g[5], g[6]);
        else if (op == 'R' && n >= 5) d_recto(ox + g[2], oy + g[3], g[4], g[5], g[6]);
        else if (op == 'l' && n >= 5) d_line(ox + g[2], oy + g[3], ox + g[4], oy + g[5], g[6]);
        else if (op == 'd' && n >= 4) d_disc(ox + g[2], oy + g[3], g[4], g[5]);
        else if (op == 't' && n >= 6) d_textn(ox + g[2], oy + g[3], g[4], g[5], F_SANS, 0, (char *)(g + 7), g[6]);
        else if (op == 'f' && n >= 5) {
            // the program's memory, which the display reads at the
            // desktop's word: lent to the desktop first (under the MMU
            // each task's is its own); a frame it will not lend is not drawn.
            // Its palette's words are its own: as it says (a sixth field), or
            // a window's own program's, by its pid (plan-compat32)
            pw = n >= 6 && (g[7] == 4 || g[7] == 8) ? g[7] : term_pw(t->pid);
            // (each read where umapfrom says it is in the desktop's space:
            // not the program's own address, plan-procspace P4; a program of
            // this window's shell's, by its pid, since every program may
            // have memory at that address)
            if ((fv = umapfrom_pid(t->pid, g[2], g[5] * g[4])) != 0 - 1 && (pv = umapfrom_pid(t->pid, g[6], 256 * pw)) != 0 - 1)
                d_blit8(ox, oy, g[3], g[4], (char *)fv, g[5], (int *)(pv | (pw == 4 && sizeof(long) == 8 ? 1 : 0)), t->gw, t->gh);
            else d_rect(ox, oy, t->gw, t->gh, 0);
        }
        if (g[0] < 2) break;
        i = i + g[0];
    }
    if (clip) d_clip_end();
}

// ---- the shell --------------------------------------------------------------------

// What a Terminal runs is told its terminal type, TERM=c4ix-256color
// (docs/c4ix-terminal.md): the c4ix entry with the 256 colours textgrid.c
// draws. Whatever the desktop was given (an ssh login's TERM, say) goes,
// and so does a COLORTERM: the Terminal draws 24-bit colours as the nearest
// of its 256, so it claims none. The desktop's own environment, the
// kernel's copy that spawn hands on, is set so once, before the first
// program a Terminal starts.
static int named(char *e, char *name) {
    while (*name && *e == *name) { ++e; ++name; }
    return !*name && *e == '=';
}
static int term_typed;
static void term_type() {
    char **e, **v;
    int n, k, j;
    if (term_typed) return;
    term_typed = 1;
    e = uenviron();
    n = 0;
    while (e && e[n]) ++n;
    if (!(v = (char **)wk_alloc((n + 2) * sizeof(char *)))) return;
    k = 0; j = 0;
    while (k < n) {
        if (!named(e[k], "TERM") && !named(e[k], "COLORTERM")) { v[j] = e[k]; ++j; }
        ++k;
    }
    v[j] = "TERM=c4ix-256color"; v[j + 1] = 0;
    uenviron_set(v);
    wk_free((char *)v);
}

// Our ends of the pipes are close-on-spawn, so no shell -- this one or a
// later window's -- inherits them: that is what lets a shell see end of
// file, and keeps each window's pipes its own.
//
// spawn gives the shell this task's 0, 1 and 2, so they point at the
// pipes for the spawn and are put back after it. That takes seven
// descriptors at once, and every step is checked: when the table is
// full, a desktop that went on would keep a Terminal's pipe as its
// stdout, and its own messages, and Power Off's, would go into that
// window and never reach the console. Instead what was opened is closed,
// 0, 1 and 2 are as they were, and term_open says no shell started.
//
// The pipes have the window's size before the spawn: a pipe with one is a
// terminal to what runs there (libc's isatty, sh's test -t), and one
// without is not, so from its first instruction it sees a terminal.
static char *sh_argv[3] = { "c4ix-sh.c4r", "-p", 0 };   // -p: the prompt on the input line
static int start(struct term *t, char *path, int argc, char **argv) {
    long pin[2], pout[2];
    int s0, s1, s2;
    t->pid = 0 - 1;
    term_type();
    if (upipe(pin) < 0) return 0;
    if (upipe(pout) < 0) { uclose(pin[0]); uclose(pin[1]); return 0; }
    uwinsize_set(pin[0], t->g->rows, t->g->cols);
    uwinsize_set(pout[0], t->g->rows, t->g->cols);
    s0 = udup(STDIN); s1 = udup(STDOUT); s2 = udup(STDERR);
    if (s0 >= 0 && s1 >= 0 && s2 >= 0) {
        ucloexec(pin[1], 1); ucloexec(pout[0], 1);
        ucloexec(s0, 1); ucloexec(s1, 1); ucloexec(s2, 1);
        if (udup2(pin[0], STDIN) >= 0 && udup2(pout[1], STDOUT) >= 0 && udup2(pout[1], STDERR) >= 0)
            t->pid = spawn(path, argc, argv);
        // s0, s1 and s2 are open, so these cannot fail
        udup2(s0, STDIN); udup2(s1, STDOUT); udup2(s2, STDERR);
    }
    uclose(s0); uclose(s1); uclose(s2);   // one that is -1 closes nothing
    uclose(pin[0]); uclose(pout[1]);
    if (t->pid < 0) { uclose(pin[1]); uclose(pout[0]); return 0; }
    t->in_w = pin[1];
    t->out_r = pout[0];
    nonblock(t->in_w);
    return 1;
}

// A new Terminal; with cmd, that command is typed at its first
// prompt (Run, and Files running a program).
int term_open(char *cmd) {
    int i, k;
    struct win *w;
    struct term *t;
    char host[68];
    i = win_open(K_TERM, "Terminal",TG_W + 2 * BORDER + TG_SB_W, TG_H + 2 * BORDER + TITLE_H + 1 + MENU_H, sizeof(struct term));
    if (i < 0) return 0 - 1;
    w = win_get(i);
    w->resizable = 1;
    menus[0].title = "Edit"; menus[0].items = edit_items;
    wk_menu(i, menus, 1);
    t = T(w);
    t->win = i;
    if (!(t->g = tg_new(i))) { t->ended = 1; win_close(i); return 0 - 1; }   // no memory left for it
    t->g->apc = apc; t->g->ctx = (char *)t; t->g->reply = term_answer;
    if (cmd) ui_ncpy(t->pending, cmd, WK_PATH);
    // its size on its pipes (start), for what runs in it to ask (regrid)
    if (!start(t, "c4ix-sh.c4r", 2, sh_argv)) { tg_say(t->g, "desktop: could not start a shell\n"); t->ended = 1; t->pid = 0 - 1; return i; }
    // "Terminal - task N": the id ps shows for this window's shell; then the
    // machine's name (hostname), unless it is plain c4ix
    ui_cpy(tmp, "Terminal - task ");
    k = ui_len(tmp);
    ui_num(tmp + k, t->pid);
    if (ugethostname(host, 68) > 0 && ustrcmp(host, "c4ix")) {
        ui_cat(tmp, " - ");
        host[20] = 0;
        ui_cat(tmp, host);
    }
    win_title(w, tmp);
    return i;
}

// A program in a window of its own, with no shell: the command's words are
// its arguments, the first found as the shell finds it (desk_which). The
// window is the canvas's size, with no menu and no scroll bar, and has the
// program's name for a title until the program gives one.
enum { RUN_ARGS = 16 };
int term_run(char *cmd) {
    int i, n;
    struct win *w;
    struct term *t;
    char path[WK_PATH], line[WK_PATH], *argv[RUN_ARGS + 1], *s;
    if (!desk_which(cmd, path)) return 0 - 1;
    ui_ncpy(line, cmd, WK_PATH);
    n = 0; s = line;
    while (*s && n < RUN_ARGS) {
        while (*s == ' ') { *s = 0; ++s; }
        if (!*s) break;
        argv[n] = s; ++n;
        while (*s && *s != ' ') ++s;
    }
    if (n == 0) return 0 - 1;
    argv[n] = 0;
    s = argv[0];
    while (*s) ++s;
    while (s > argv[0] && s[-1] != '/') --s;
    i = win_open(K_TERM, s, TG_W + 2 * BORDER, TG_H + 2 * BORDER + TITLE_H + 1, sizeof(struct term));
    if (i < 0) return 0 - 1;
    w = win_get(i);
    w->resizable = 0;
    t = T(w);
    t->win = i;
    t->bare = 1;
    if (!(t->g = tg_new(i))) { t->ended = 1; win_close(i); return 0 - 1; }   // no memory left for it
    t->g->apc = apc; t->g->ctx = (char *)t; t->g->reply = term_answer;
    if (!start(t, path, n, argv)) {
        tg_say(t->g, "desktop: could not start "); tg_say(t->g, path); tg_say(t->g, "\n");
        t->ended = 1; t->pid = 0 - 1;
    }
    return i;
}

// A program a Terminal ran in the background asks for a window of its
// own (the O op: its task id, and its title, taken only for a task under
// the window's own program or shell: in_tree): one as term_run's, whose
// pipes are given to that task as its stdin and stdout (SYS_FDGIVE, which
// gives only to a task the desktop's own tasks started). Its stdout goes
// first: once its stdin is live (win_open waits for that) it is drawing
// here. It is the shell's job, not the desktop's child, so the window
// knows it has ended by the pipe, and closing the window ends it.
static void term_adopt(int pid, char *title) {
    int i, ok;
    long pin[2], pout[2];
    struct win *w;
    struct term *t;
    char name[48];
    ui_ncpy(name, title && *title ? title : "Program", 45);
    i = win_open(K_TERM, name, TG_W + 2 * BORDER, TG_H + 2 * BORDER + TITLE_H + 1, sizeof(struct term));
    if (i < 0) return;
    w = win_get(i);
    w->resizable = 0;
    t = T(w);
    t->win = i;
    t->bare = 1;
    t->adopted = 1;
    t->pid = pid;
    t->ended = 1;                 // until it has its pipes
    if (!(t->g = tg_new(i))) { win_close(i); return; }
    t->g->apc = apc; t->g->ctx = (char *)t; t->g->reply = term_answer;
    ok = 0;
    if (upipe(pin) == 0) {
        if (upipe(pout) == 0) {
            ucloexec(pin[1], 1); ucloexec(pout[0], 1);
            // a terminal to the program, as start's are
            uwinsize_set(pin[0], t->g->rows, t->g->cols);
            uwinsize_set(pout[0], t->g->rows, t->g->cols);
            ok = ufdgive(pid, pout[1], STDOUT) >= 0 && ufdgive(pid, pin[0], STDIN) >= 0;
            uclose(pout[1]);
            if (ok) t->out_r = pout[0];
            else uclose(pout[0]);
        }
        uclose(pin[0]);
        if (ok) { t->in_w = pin[1]; nonblock(t->in_w); }
        else uclose(pin[1]);
    }
    // no pipes, or not a task of ours: its win_open gives up waiting
    if (!ok) { win_close(i); return; }
    t->ended = 0;
}

// The window is going: stop the job running in it, then the shell.
void term_close(struct win *w) {
    struct term *t;
    t = T(w);
    lk_drop(t);
    q_free(t);
    if (t->g) { tg_free(t->g); t->g = 0; }
    if (t->ended) return;
    uintr(t->pid);
    ukill(t->pid, SIGTERM);
    uclose(t->in_w);
    uclose(t->out_r);
    if (!t->adopted) uwait(t->pid);
    t->ended = 1;
}

// Is the shell waiting for a program it ran? Then a prompt is that program's:
// the shell mc keeps under its panels, or one at the far end of an ssh
static int shell_waits(int pid) {
    long ti[TASKINFO_WORDS];
    int i;
    i = 0;
    while (utaskinfo(i, ti)) {
        if (ti[0] == pid) return ti[2] == TS_WAITING;
        ++i;
    }
    return 0;
}

// A program asked on this window's pipe for a connection of its own (op
// A): if it is this window's program or a task under it -- a program at
// the far end of an ssh asks with a number that is not one of ours -- it
// gets one (appwin.c). A window of a program's own that shows nothing yet
// is done with: its pipes go to the connection, kept open and drained, and
// the window closes, the program's app windows in its place.
static void handoff(struct term *t) {
    int pid, ok;
    pid = t->ho_pid;
    t->ho_pid = 0;
    if (t->ended || !in_tree(pid, t->pid)) return;
    if (t->bare && !t->gfx) {
        if (!app_adopt(pid, t->ho_in, t->ho_out, t->in_w, t->out_r, !t->adopted && pid == t->pid)) return;
        q_free(t);
        t->ended = 1;
        win_close(t->win);
        return;
    }
    ok = app_adopt(pid, t->ho_in, t->ho_out, 0 - 1, 0 - 1, 0);
    (void)ok;
}

// Output waiting in the pipe; never blocks.
void term_tick(struct win *w) {
    struct term *t;
    int n, k, got, prompt, edit;
    t = T(w);
    if (!t->bare && t->g) regrid(t, w);
    if (t->ended) return;
    if (t->gfx && t->fit) follow(t, w);
    q_flush(t);
    n = uavail(t->out_r);
    got = 0;
    // Take everything the program has written before drawing: a full-screen
    // program writes a whole frame at once, and drawing half of one is flicker.
    while (n > 0 && got < 65536) {
        if (n > IOBUF) n = IOBUF;
        n = uread(t->out_r, iobuf, n);
        if (n <= 0) break;
        got = got + n;
        tg_feed(t->g, iobuf, n);
        // the shell's prompt ends "$ " (c4ix-sh -p) and is the last thing it
        // writes -- or its line editor's ESC _ T e ESC \ is, right after it
        // (sh.c's ed_raw; the grid has taken that already, apc)
        edit = n >= 8 && iobuf[n - 6] == 27 && iobuf[n - 5] == '_' && iobuf[n - 4] == 'T' &&
               iobuf[n - 3] == 'e' && iobuf[n - 2] == 27 && iobuf[n - 1] == 92;
        k = edit ? n - 6 : n;
        prompt = !t->bare && k >= 2 && iobuf[k - 2] == '$' && iobuf[k - 1] == ' ' && !shell_waits(t->pid);
        // The shell's prompt is back: whatever made this a canvas, or took
        // the keys, has ended. What was sent to it and not read -- a frame
        // ack, a key let go -- goes with it, as on a Ctrl-C: the shell
        // would read it next.
        if (t->gfx && prompt) { gfx_mode(t, 0); discard(t); }
        if (prompt) {
            t->raw = edit ? 3 : 0; t->noecho = 0; t->npw = 0;
            // the kitty protocol a program left on is not the shell's
            t->g->kflags = 0; t->g->kdepth = 0;
            k = 0; while (k < 256) { t->kdown[k] = 0; ++k; }
        }
        // ... and time to type a waiting command: to the shell's editor
        // now, or once a tick has passed with no ESC _ T e (below)
        if (t->pending[0] && prompt) {
            if (edit) type_pending(t, 1);
            else t->pend_at = 1;
        }
        n = uavail(t->out_r);
    }
    if (t->ho_pid) { handoff(t); if (t->ended) return; }
    // a prompt with no line editor after it: the command typed here
    if (t->pend_at == 2 && t->pending[0]) type_pending(t, 0);
    else if (t->pend_at == 1 && !got) t->pend_at = 2;
    if (n < 0) {
        // every writer is gone: the shell exited
        q_free(t);
        uclose(t->in_w);
        uclose(t->out_r);
        if (!t->adopted) uwait(t->pid);
        t->ended = 1;
        // a program's own window goes with it, unless it shows what the program wrote
        if (t->bare && (t->gfx || (!t->g->cx && !t->g->cy && !t->g->sbn))) { win_close(t->win); return; }
        if (t->bare) tg_say(t->g, "\n[the program has ended; close this window]\n");
        else tg_say(t->g, "\n[the shell has exited; close this window]\n");
    }
}

// A key let go: a canvas hears it, and a program that asked for the kitty
// protocol's releases (tg_kitty_key, flag 2).
void term_keyup(struct win *w, int code, int ch, int mods) {
    struct term *t;
    char b[24];
    int k;
    t = T(w);
    if (t->ended) return;
    if (!t->gfx) {
        if (t->raw && t->raw != 3 && code >= 0 && code < 256 && t->kdown[code]) {
            t->kdown[code] = 0;
            if ((t->g->kflags & 2) && (k = tg_kitty_key(t->g, code, ch, mods, 3, b)) > 0) put(t, b, k);
        }
        return;
    }
    event(t, 'K', code, ch, mods);
}

// The desktop has drawn: a framebuffer it showed has been read.
void term_drawn(struct win *w) {
    struct term *t;
    t = T(w);
    if (!t->fpend) return;
    t->fpend = 0;
    if (t->gfx && !t->ended) event(t, 'f', 0, 0, 0);
}

// A key of a line typed unseen (t->noecho): nothing is drawn, and Enter
// sends the line. Its newline is the program's to show (passwd's is).
static void pw_key(struct term *t, int code, int ch, int mods) {
    if (code == KEY_ENTER || ch == 10 || ch == 13) {
        t->pw[t->npw] = 10;
        put(t, t->pw, t->npw + 1);
        t->npw = 0;
        return;
    }
    if (code == KEY_BACK) { if (t->npw) --t->npw; return; }
    if (mods & M_CTRL) { if (ch == 'u' || ch == 'U' || code == 'U') t->npw = 0; return; }
    if (ch >= 32 && ch < 127 && t->npw < TG_LINE) { t->pw[t->npw] = ch; ++t->npw; }
}

// The clipboard typed in, as keys: a line at a time down the pipe, as
// typing it would send them; to a canvas, each as a key.
static void paste(struct win *w, struct term *t) {
    char *s;
    int n, k, c;
    s = wk_clip_get(&n);
    k = 0;
    while (k < n && !t->ended) {
        c = s[k] & 255;
        if (c == 9) c = ' ';
        if (t->gfx) { if (c == 10) event(t, 'k', KEY_ENTER, 13, 0); else if (c >= 32 && c < 127) event(t, 'k', 0, c, 0); }
        // (the shell's editor takes either for Enter; a line of it after the first
        // may be read by the command the first runs, which wants it as typed in lines)
        else if (t->raw) { tmp[0] = c == 10 && t->raw != 3 ? 13 : c; if (c == 10 || (c >= 32 && c < 127)) put(t, tmp, 1); }
        else if (t->noecho) pw_key(t, c == 10 ? KEY_ENTER : 0, c == 10 ? 0 : c, 0);
        else if (c == 10) { if ((c = tg_key(t->g, KEY_ENTER, 0, 0)) > 0) put(t, t->g->line, c); }
        else if (c >= 32 && c < 127) tg_key(t->g, 0, c, 0);
        ++k;
    }
    wk_invalidate(w->id, 0, 0, 0, 0);
}

void term_command(struct win *w, int menu, int item) {
    struct term *t;
    t = T(w);
    // a program's own window: its menus are the program's
    if (t->bare) { if (!t->ended && t->gfx) event(t, 'c', menu, item, 0); return; }
    if (!t->g) return;
    if (item == T_COPY) { if (tg_copy(t->g, 0)) tg_unselect(t->g); }
    else if (item == T_COPYALL) tg_copy(t->g, 1);
    else if (item == T_ALL) tg_select_all(t->g);
    else if (item == T_PASTE && !t->ended) { tg_unselect(t->g); paste(w, t); }
}

// Raw keys (t->raw): what an xterm sends for a key that is not a character,
// after its ESC, or 0 (the c4ix terminfo entry's k* capabilities): the
// cursor keys and Home and End as O A ... while the program has asked for
// that (ESC [ ? 1 h, the grid's appcur)
static char *raw_tail(int code, int app) {
    if (code == KEY_UP) return app ? "OA" : "[A";
    if (code == KEY_DOWN) return app ? "OB" : "[B";
    if (code == KEY_RIGHT) return app ? "OC" : "[C";
    if (code == KEY_LEFT) return app ? "OD" : "[D";
    if (code == KEY_HOME) return app ? "OH" : "[H";
    if (code == KEY_END) return app ? "OF" : "[F";
    if (code == KEY_PGUP) return "[5~";
    if (code == KEY_PGDN) return "[6~";
    if (code == KEY_INS) return "[2~";
    if (code == KEY_DEL) return "[3~";
    if (code == KEY_F2 - 1) return "OP";
    if (code == KEY_F2) return "OQ";
    if (code == KEY_F2 + 1) return "OR";
    if (code == KEY_F4) return "OS";
    if (code == KEY_F5) return "[15~";
    if (code == KEY_F5 + 1) return "[17~";
    if (code == KEY_F5 + 2) return "[18~";
    if (code == KEY_F5 + 3) return "[19~";
    if (code == KEY_F5 + 4) return "[20~";
    if (code == KEY_F5 + 5) return "[21~";
    if (code == KEY_F5 + 6) return "[23~";
    if (code == KEY_F5 + 7) return "[24~";
    return 0;
}

// ... and the key itself down the program's stdin: a character as it is,
// Enter as CR and Backspace as DEL, Ctrl with a letter as its control
// code, and with [ \ ] ^ _ as theirs (and as an xterm has them, / as _'s
// and 6 as ^'s), Alt with ESC in front
static void raw_key(struct term *t, int code, int ch, int mods) {
    char b[24];
    char *s;
    int n, c, k;
    n = 0;
    // the kitty protocol, when the program asked for it (not the shell's editor):
    // a press, or a repeat of a key still down
    if (t->raw != 3 && t->g->kflags) {
        k = tg_kitty_key(t->g, code, ch, mods, code >= 0 && code < 256 && t->kdown[code] ? 2 : 1, b);
        if (code >= 0 && code < 256) t->kdown[code] = 1;
        if (k > 0) { put(t, b, k); return; }
        if (k < 0) return;
    }
    if (!ch && (s = raw_tail(code, t->g->appcur))) {
        b[0] = 27; n = 1;
        while (*s && n < 7) { b[n] = *s; ++n; ++s; }
        put(t, b, n);
        return;
    }
    c = ch;
    if (!ch && (code == KEY_ENTER || code == KEY_BACK || code == KEY_TAB || code == KEY_ESC)) c = code;
    if (c == 10) c = 13;
    if (c == 8) c = 127;
    if ((mods & M_CTRL) && code >= 'A' && code <= 'Z') c = code - 64;
    else if ((mods & M_CTRL) && c >= '[' && c <= '_') c = c - 64;
    else if ((mods & M_CTRL) && c == '/') c = 31;
    else if ((mods & M_CTRL) && c == '6') c = 30;
    if (c <= 0 || c > 255) return;
    if (mods & M_ALT) { b[n] = 27; ++n; }
    b[n] = c; ++n;
    put(t, b, n);
}

// the letter key, with Ctrl and Shift held
static int ctrl_shift(int code, int ch, int mods, int c) {
    return (mods & M_CTRL) && (mods & M_SHIFT) && (code == c || ch == c || ch == c + 32);
}

// A key typed here.
void term_key(struct win *w, int code, int ch, int mods) {
    struct term *t;
    int n;
    t = T(w);
    if (t->g && (ctrl_shift(code, ch, mods, 'C') || ((mods & M_CTRL) && code == KEY_INS) ||
                 (t->g->sel && (mods & M_CTRL) && (ch == 'c' || ch == 'C' || code == 'C')))) { term_command(w, 0, T_COPY); return; }
    if (t->g && (ctrl_shift(code, ch, mods, 'V') || ((mods & M_SHIFT) && code == KEY_INS))) { term_command(w, 0, T_PASTE); return; }
    if (t->ended) return;
    // the modifiers alone are a canvas's business; anything else typed drops a selection
    if (code == 16 || code == 17 || code == 18) {
        if (t->gfx) event(t, 'k', code, ch, mods);
        else if (t->raw && t->raw != 3 && (t->g->kflags & 8)) raw_key(t, code, ch, mods);
        return;
    }
    tg_unselect(t->g);
    // a program's own window: Ctrl-C ends the program, and with it the window
    if (t->bare && (mods & M_CTRL) && (ch == 'c' || ch == 'C' || code == 'C')) { ukill(t->pid, SIGINT); return; }
    // At the shell's line editor Ctrl-C is a key, which drops the line; but
    // a job it has just started may have taken the keys back (ESC _ T c)
    // in what is not yet read.
    if ((mods & M_CTRL) && (ch == 'c' || ch == 'C' || code == 'C') && t->raw == 3 && !t->gfx) { term_tick(w); if (t->ended) return; }
    if ((mods & M_CTRL) && (ch == 'c' || ch == 'C' || code == 'C') && !(t->raw >= 2 && !t->gfx)) {
        // What the program wrote before the interrupt shows first, as a
        // tty's output queue would have it: drawn after the ^C, the last
        // frame of a full-screen program (top) would clear it away.
        term_tick(w);
        if (t->ended) return;
        if (t->gfx) gfx_mode(t, 0);
        t->raw = 0;
        t->noecho = 0; t->npw = 0;
        tg_interrupt(t->g);
        // Lines typed at the job and not read by it go with it, as a tty
        // flushes its input on an interrupt: left in the pipe, the shell
        // would read them next and run them as commands of its own.
        discard(t);
        // nothing running under the shell: an empty line brings a fresh prompt
        if (uintr(t->pid) <= 0) put(t, "\n", 1);
        return;
    }
    // raw keys: all of them the program's, Ctrl-L too; the screen, not the
    // scrollback -- but for the shell's editor, which has no use for PgUp
    // and PgDn: they still scroll
    if (t->raw && !t->gfx && !(t->raw == 3 && !ch && (code == KEY_PGUP || code == KEY_PGDN))) { if (t->g->view) { t->g->view = 0; wk_redraw_all(); } raw_key(t, code, ch, mods); return; }
    // a line typed unseen: PgUp and PgDn still scroll
    if (t->noecho && !t->gfx && !(!ch && (code == KEY_PGUP || code == KEY_PGDN))) { pw_key(t, code, ch, mods); return; }
    if ((mods & M_CTRL) && (ch == 'l' || ch == 'L' || code == 'L')) { tg_clear_screen(t->g); return; }
    if (t->gfx) { event(t, 'k', code, ch, mods); return; }
    if ((n = tg_key(t->g, code, ch, mods)) > 0) put(t, t->g->line, n);
}

void term_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct term *t;
    int b;
    t = T(w);
    if (!t->g) return;
    if (!t->gfx) {
        // a program that asked for the mouse (ESC [ ? 1000 h and on) has
        // it over the grid, the wheel too; with Shift held the grid
        // selects, as xterm's does
        if (!(wk.mods & M_SHIFT) && !ui_scroll_active() && (ev == E_WHEEL || x < t->g->cols * TG_CW + 4) &&
            tg_mouse_report(t->g, ev, x - 2, ev == E_WHEEL ? y : y - 2, wm_button & 7,
                            ((wk.mods & M_ALT) ? 8 : 0) | ((wk.mods & M_CTRL) ? 16 : 0))) return;
        // the grid selects, its scroll bar scrolls
        if (ev == E_WHEEL || ui_scroll_active() || (ev != E_UP && x >= t->g->cols * TG_CW + 4)) { tg_mouse(t->g, ev, x, y); return; }
        tg_select(t->g, ev, x - 2, y - 2, (wk.mods & M_ALT) != 0);
        return;
    }
    if (t->ended) return;
    x = x - 2; y = y - 2;                          // inside the sunken edge
    if (x < 0) x = 0; if (y < 0) y = 0;
    if (x >= t->gw) x = t->gw - 1; if (y >= t->gh) y = t->gh - 1;
    t->mx = x; t->my = y;
    // each button as it is (0 the left, 1 the middle, 2 the right), and a
    // move with those held, a bit each
    b = wm_button & 7;
    if (ev == E_DOWN) { t->buttons = t->buttons | (1 << b); event(t, 'd', x, y, b); }
    else if (ev == E_UP) { if (t->buttons & (1 << b)) event(t, 'u', x, y, b); t->buttons = t->buttons & ~(1 << b); }
    else if (ev == E_MOVE) event(t, 'm', x, y, t->buttons);
}

// Over a canvas that asked for the mouse locked (L 1), the pointer says
// "click to capture" (GUI_PTR_LOCK): the page locks the mouse to the
// display at the next click (libjs/display.js). Elsewhere a text beam.
int term_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct term *t;
    t = T(w);
    if (t->gfx && t->lock && !t->ended && x >= 2 && y >= 2 && x < t->gw + 2 && y < t->gh + 2) return PTR_LOCK;
    return PTR_TEXT;
}

// ---- the mouse locked to a canvas ---------------------------------------------------
//
// Locked, the page sends the mouse's motion as GUI_EV_REL (the desktop's
// event mask asks for it, shell.c), and the canvas whose window had the
// focus when it began has it, as `r dx,dy,buttons` (window.h); its buttons
// go there too, as d and u at the pointer's place, kept here by adding up
// the motion. A plain move again says the page let it go (Esc, which the
// browser keeps for itself); the window losing the focus, the canvas
// going, its program ending or L 0 let it go from this side, all buttons
// let go first. Then a click locks it again. grin's game windows do the
// same (src/grin/fwin.c).
static int lk_win;                 // the window the mouse is locked to, or 0

static struct term *lk_term() {
    struct win *w;
    if (!lk_win || !(w = win_get(lk_win)) || w->kind != K_TERM) return 0;
    return T(w);
}

// let the lock go, if it is T's: its buttons up, the display told
static void lk_drop(struct term *t) {
    int b;
    if (!lk_win || !t || t->win != lk_win) return;
    b = 0;
    while (b < 3) {
        if ((t->buttons & (1 << b)) && !t->ended && t->gfx) event(t, 'u', t->mx, t->my, b);
        ++b;
    }
    t->buttons = 0;
    lk_win = 0;
    desk_unlock();
}

int term_lock_event(int *ev) {
    struct term *t;
    struct win *w;
    int f, b;
    // Machines' view of a machine whose program has the pointer
    // (machines.c) has the lock as a canvas does: its motion and buttons
    // are the machine's until the page lets go, the view lets go of the
    // keys (Ctrl+Alt+Home), or Machines loses the focus
    if (ev[0] == GUI_EV_REL && !lk_win && (f = wk_focus()) && (w = win_get(f)) && w->kind == K_VMS && machines_lock_ok(w) && !wk_modal() && !wk_menu_open())
        lk_win = f;
    // an app window that asked for the lock (appwin.c): the same, the motion its program's
    if (ev[0] == GUI_EV_REL && !lk_win && !app_locked() && (f = wk_focus()) && (w = win_get(f)) && app_lock_ok(w))
        app_lock_take(w);
    if (app_locked() && (w = win_get(app_locked()))) {
        if (ev[0] == GUI_EV_MOVE) { app_unlock(w); wk_repoint(); return 0; }
        if (ev[0] == GUI_EV_FOCUS && !ev[1]) { app_unlock(w); return 0; }
        if (ev[0] == GUI_EV_REL) { app_lock_ev(w, GUI_EV_REL, ev[1], ev[2], 0); return 1; }
        if (ev[0] == GUI_EV_DOWN || ev[0] == GUI_EV_UP) { app_lock_ev(w, ev[0], 0, 0, ev[3] & 7); return 1; }
        if (ev[0] == GUI_EV_WHEEL) return 1;
        return 0;
    }
    if (lk_win && (w = win_get(lk_win)) && w->kind == K_VMS) {
        if (ev[0] == GUI_EV_MOVE) { machines_lock_ev(w, 0, 0, 0, 0); lk_win = 0; wk_repoint(); return 0; }
        if (ev[0] == GUI_EV_FOCUS && !ev[1]) { machines_lock_ev(w, 0, 0, 0, 0); lk_win = 0; desk_unlock(); return 0; }
        if (ev[0] == GUI_EV_REL) { machines_lock_ev(w, GUI_EV_REL, ev[1], ev[2], 0); return 1; }
        if (ev[0] == GUI_EV_DOWN || ev[0] == GUI_EV_UP) { machines_lock_ev(w, ev[0], 0, 0, ev[3] & 7); return 1; }
        if (ev[0] == GUI_EV_WHEEL) return 1;
        return 0;
    }
    if (ev[0] == GUI_EV_REL) {
        if (!lk_win) {
            // the page has just locked it: the focused canvas's, if it asked
            f = wk_focus();
            if (f && (w = win_get(f)) && w->kind == K_TERM && T(w)->gfx && T(w)->lock && !T(w)->ended && !wk_modal() && !wk_menu_open())
                lk_win = f;
            else { desk_unlock(); return 1; }       // nobody's: let it go
        }
        if (!(t = lk_term())) { lk_win = 0; desk_unlock(); return 1; }
        t->mx = t->mx + ev[1]; t->my = t->my + ev[2];
        if (t->mx < 0) t->mx = 0; if (t->my < 0) t->my = 0;
        if (t->mx >= t->gw) t->mx = t->gw - 1; if (t->my >= t->gh) t->my = t->gh - 1;
        if (ev[1] || ev[2]) event(t, 'r', ev[1], ev[2], t->buttons);
        return 1;
    }
    if (!lk_win) return 0;
    if (!(t = lk_term())) { lk_win = 0; desk_unlock(); return 0; }
    // a plain move: the page let it go (Esc); the kit has the mouse again
    if (ev[0] == GUI_EV_MOVE) { t->buttons = 0; lk_win = 0; wk_repoint(); return 0; }
    b = ev[3] & 7;
    if (ev[0] == GUI_EV_DOWN) { t->buttons = t->buttons | (1 << b); event(t, 'd', t->mx, t->my, b); return 1; }
    if (ev[0] == GUI_EV_UP) {
        if (t->buttons & (1 << b)) event(t, 'u', t->mx, t->my, b);
        t->buttons = t->buttons & ~(1 << b);
        return 1;
    }
    if (ev[0] == GUI_EV_WHEEL) return 1;
    // the page lost the keyboard, and with it the lock
    if (ev[0] == GUI_EV_FOCUS && !ev[1]) lk_drop(t);
    return 0;
}

// each pass: the lock let go once its canvas is no longer the one to have it
void term_lock_tick() {
    struct term *t;
    struct win *w;
    if (app_locked() && (!(w = win_get(app_locked())) || !app_lock_ok(w) || wk_focus() != app_locked())) {
        if (w) app_unlock(w); else desk_unlock();
    }
    if (!lk_win) return;
    if ((w = win_get(lk_win)) && w->kind == K_VMS) {
        if (!machines_lock_ok(w) || wk_focus() != lk_win || wk_modal() || wk_menu_open()) { machines_lock_ev(w, 0, 0, 0, 0); lk_win = 0; desk_unlock(); }
        return;
    }
    if (!(t = lk_term())) { lk_win = 0; desk_unlock(); return; }
    if (t->ended || !t->gfx || !t->lock || wk_focus() != lk_win || wk_modal() || wk_menu_open()) lk_drop(t);
}

void term_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct term *t;
    t = T(w);
    // only the canvas being drawn again (a frame): it covers all of that
    if (t->gfx && d_damage_within(ox + 2, oy + 2, t->gw, t->gh)) { gfx_draw(t, ox + 2, oy + 2); return; }
    d_rect(ox, oy, cw, ch, 0x000000);
    if (t->gfx) { d_bevel(ox, oy, t->gw + 4, t->gh + 4, B_SUNKEN); gfx_draw(t, ox + 2, oy + 2); return; }
    if (!t->g) { d_bevel(ox, oy, TG_W, TG_H, B_SUNKEN); return; }
    d_bevel(ox, oy, t->g->cols * TG_CW + 4, t->g->rows * TG_CH + 4, B_SUNKEN);
    tg_draw(t->g, ox + 2, oy + 2, focused && !t->ended);
}
