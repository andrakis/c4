// appwin.c -- app windows: windows of a program's own (include/wkapp.h;
// plan-native-windows; docs/c4ix-desktop.md, "Application windows").
//
// A program asks for a connection on the stdout the desktop gave it --
// a Terminal's pipe, or a window of its own (term.c's apc, op A) -- and
// gets two pipes of its own, handed to it (SYS_FDGIVE): its records come
// on one, the desktop's go back on the other. A connection may own any
// number of windows, each a window kit class here (K_APP).
//
// A window shows a surface of the program's: memory of its own, 8-bit
// with a palette or 32-bit, borrowed once when the program names it
// (app_lend) and drawn from where it lies, by the display (GUI_BLIT8,
// GUI_BLIT32). A present marks the rectangles that changed; the next
// redraw draws only those, and once that frame has been shown (the drawn
// hook) the program hears WE_READ and may draw there again. A window moved
// off it, a menu closed over it, is drawn from the same memory with no word
// to the program.
//
// Everything is checked as it comes: a record's length and numbers, a
// surface's size and alignment and that the program could lend it. A
// connection that sends nonsense loses that record; one whose pipe ends has
// its windows closed. The program is ended when its window's close box is
// pressed, unless it asked to hear of that (WM_CLOSE).

#include "desktop.h"
#include "wkapp.h"
#include "wkgui.h"

enum { CONNS = 16, AW_SURF = 4, AW_MENUS = 8, AW_ITEMS = 64, AW_MTEXT = 8192,
       AW_POP = 64, AW_POPTEXT = 2048, RBUF = 2 * WKAPP_REC_MAX, AQ_MAX = 262144,
       AW_FOLLOW_MS = 100 };
enum { T_FCNTL = 269, T_GETFL = 3, T_SETFL = 4, T_NONBLOCK = 2048 };
long __c4ix_sys(int num, long a, long b, long c);

struct aconn {
    int used, pid, ev_w, rec_r;   // its process; our ends: the events we write, the records we read
    int aux_in, aux_out;          // the pipes it had from a window of its own: kept, its output dropped
    int child;                    // the desktop started it: reaped here
    int mask, bits, pbits;        // the events it asked for; its word (32 or 64); its palettes' words
                                  // (its int: 32 in an LP64 program, plan-lp64 L8d)
    char *rb; int rlen;           // its records read, not yet whole
    char *q; int qh, nq, qcap;    // ours, with no room in its pipe yet
};
static struct aconn conns[CONNS];

struct asurf { long addr; int w, h, pitch, fmt; long pal; int ok; };
struct appw {
    int c, wid, win;              // its connection (1 up, 0 gone), the program's number for it, the kit's
    int byprog;                   // the program closed it
    struct asurf s[AW_SURF];
    int shown, how, readpend;     // the surface shown (-1 none), how, a present not yet read (-1 none)
    int resizable, cw, ch;        // the client size the program was told
    int nw, nh, nat;              // the size it last had, and since when
    int pointer, lock, full, focused;
    int buttons, mx, my;
    int nmenus, mlen, mcount[AW_MENUS];
    struct wk_menu menus[AW_MENUS];
    char *mitem[AW_MENUS * (AW_ITEMS + 1)];
    char *mlab[AW_MENUS * AW_ITEMS];   // each item's label, two bytes after its slot: room for its flags
    char mtext[AW_MTEXT];
    char *pop[AW_POP + 1];
    char ptext[AW_POPTEXT];
    char *dl;                     // window.h's drawing ops (WA_DRAW): the record's words, as they came
    int dlen;
    // widgets in rows above and below the pane (WA_WIDGET), and the pane's scroll bars (WA_SCROLL)
    struct awidget { int id, kind, row, flags, value, weight, caret; char text[256]; } wd[24];
    int nwd, kfocus, down_id, throbbing;
    int sb[2][3];                 // [which] total, visible, position
    // a dialog it asked for: the kit's (its kind, and the text the answer
    // is kept in), and its form dialog's window, which holds its input
    int dkind, form;
    char dbuf[WK_PATH], dtitle[48], dtext[512];
};
enum { AW_WIDGETS = 24, AW_WTEXT = 256, AW_TABS = 16, AW_SB = 16 };

static struct appw *A(struct win *w) { return (struct appw *)w->st; }
static struct aconn *conn(int c) { return c > 0 && c <= CONNS && conns[c - 1].used ? &conns[c - 1] : 0; }

static void nonblock(int fd) {
    int f;
    if ((f = __c4ix_sys(T_FCNTL, fd, T_GETFL, 0)) >= 0) __c4ix_sys(T_FCNTL, fd, T_SETFL, f | T_NONBLOCK);
}

// ---- words in either word size --------------------------------------------------------
static void put32(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static int get32(char *p) {
    int v;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    if (sizeof(int) == 8 && (v & 0x80000000L)) v = v - 0x80000000L - 0x80000000L;
    return v;
}
// an address from its two halves; 0 for one this desktop's word cannot hold
static long addr2(int lo, int hi) {
    if (sizeof(long) == 8) return (lo & 0xffffffffL) | (((long)hi << 16) << 16);
    return hi ? 0 : lo;
}

// ---- events to the program --------------------------------------------------------------
//
// As a Terminal's input (term.c, put): what its pipe has no room for waits
// here, in order, and goes as it reads; past AQ_MAX it is let go.
static void q_flush(struct aconn *k) {
    int r;
    if (k->nq == k->qh) return;
    if ((r = write(k->ev_w, k->q + k->qh, k->nq - k->qh)) <= 0) return;
    k->qh = k->qh + r;
    if (k->qh == k->nq) { k->qh = 0; k->nq = 0; }
}
static void cput(struct aconn *k, char *s, int n) {
    char *nq;
    int r, live, m;
    if (k->ev_w < 0 || n <= 0) return;
    if (k->nq > k->qh) q_flush(k);
    r = 0;
    if (k->nq == k->qh && (r = write(k->ev_w, s, n)) < 0) r = 0;
    if (r >= n) return;
    s = s + r; n = n - r;
    live = k->nq - k->qh;
    if (live + n > AQ_MAX) return;
    if (k->nq + n > k->qcap) {
        m = k->qcap ? k->qcap : 4096;
        while (m < live + n) m = m * 2;
        if (!(nq = wk_alloc(m))) return;
        if (live) memcpy(nq, k->q + k->qh, live);
        if (k->q) wk_free(k->q);
        k->q = nq; k->qcap = m; k->qh = 0; k->nq = live;
    }
    memcpy(k->q + k->nq, s, n);
    k->nq = k->nq + n;
}

static char ebuf[WKAPP_REC_MAX];
static char dlgval[8192];              // a form's values, as they go
// a record of the desktop's: KIND, N numbers, and TEXT (TN bytes) after them, if any
static void csend(struct aconn *k, int kind, int *v, int n, char *text, int tn) {
    int len, i;
    if (!k) return;
    len = 8 + 4 * n;
    if (text) {
        if (tn > WKAPP_REC_MAX - len - 4) tn = WKAPP_REC_MAX - len - 4;
        if (tn < 0) tn = 0;
        len = (len + tn + 1 + 3) & ~3;
    }
    i = 0;
    while (i < len) { ebuf[i] = 0; ++i; }
    put32(ebuf, len); put32(ebuf + 4, kind);
    i = 0;
    while (i < n) { put32(ebuf + 8 + 4 * i, v[i]); ++i; }
    if (text && tn) memcpy(ebuf + 8 + 4 * n, text, tn);
    cput(k, ebuf, len);
}
static int ev[8];
static void wsend(struct appw *a, int kind, int n) { ev[0] = a->wid; csend(conn(a->c), kind, ev, n, 0, 0); }
static int wants(struct appw *a, int m) { struct aconn *k; return (k = conn(a->c)) && (k->mask & m); }

// ---- the windows of a connection -----------------------------------------------------
static struct win *find(int c, int wid) {
    struct win *w;
    w = win_first();
    while (w) {
        if (w->used && w->kind == K_APP && A(w)->c == c && A(w)->wid == wid) return w;
        w = w->next;
    }
    return 0;
}

// ---- rows, widgets and the pane ------------------------------------------------------
//
// Rows 0 and 1 above the pane, 2 and 3 below it, each as tall as its
// tallest widget; the scroll bars down the pane's right and along its
// foot. The pane is the rest: the program's surface is drawn there, and
// its mouse, sizes and damage are in its coordinates. With no widgets and
// no bars the pane is the whole client area, as it was.
struct alay { int px, py, pw, ph, ry[4], rh[4], vb, hb; };
static int wkind_h(int k) {
    if (k == WW_BUTTON || k == WW_FIELD || k == WW_THROBBER) return 28;
    if (k == WW_TABS) return 24;
    return 20;
}
static void layout(struct appw *a, int cw, int ch, struct alay *L) {
    int r, k, h, y, bh;
    r = 0;
    while (r < 4) {
        h = 0; k = 0;
        while (k < a->nwd) { if (a->wd[k].row == r && wkind_h(a->wd[k].kind) > h) h = wkind_h(a->wd[k].kind); ++k; }
        L->rh[r] = h;
        ++r;
    }
    L->vb = a->sb[0][0] > 0; L->hb = a->sb[1][0] > 0;
    y = 0;
    L->ry[0] = 0; y = L->rh[0]; L->ry[1] = y; y = y + L->rh[1];
    bh = L->rh[2] + L->rh[3];
    L->px = 0; L->py = y;
    L->pw = cw - (L->vb ? AW_SB : 0);
    L->ph = ch - y - bh - (L->hb ? AW_SB : 0);
    if (L->pw < 1) L->pw = 1;
    if (L->ph < 1) L->ph = 1;
    L->ry[2] = L->py + L->ph + (L->hb ? AW_SB : 0); L->ry[3] = L->ry[2] + L->rh[2];
}
static void win_layout(struct win *w, struct alay *L) { int cw, ch; wk_size(w->id, &cw, &ch); layout(A(w), cw, ch, L); }

// the tabs' labels, a line each, into LABELS (their text is cut where each ends)
static char tabbuf[AW_WTEXT];
static char *tablabels[AW_TABS + 1];
static int tabs_of(struct awidget *d) {
    int n, k;
    ui_ncpy(tabbuf, d->text, AW_WTEXT);
    n = 0; k = 0;
    if (tabbuf[0]) { tablabels[0] = tabbuf; n = 1; }
    while (tabbuf[k] && n < AW_TABS) {
        if (tabbuf[k] == 10) { tabbuf[k] = 0; if (tabbuf[k + 1]) { tablabels[n] = tabbuf + k + 1; ++n; } }
        ++k;
    }
    tablabels[n] = 0;
    return n;
}
// widget I's place in its row: fixed widths first, the rest shared by weight
static int wfixed(struct awidget *d) {
    if (d->kind == WW_BUTTON) return d->value ? 26 : ui_len(d->text) * 6 + 16;
    if (d->kind == WW_THROBBER) return 24;
    if (d->kind == WW_PROGRESS) return 120;
    if (d->kind == WW_LABEL) return ui_len(d->text) * 6 + 8;
    return 0;
}
static int wweight(struct awidget *d) {
    if (d->kind == WW_FIELD || d->kind == WW_STATUS || d->kind == WW_TABS) return d->weight > 0 ? d->weight : 1;
    return 0;
}
static void wplace(struct appw *a, int cw, int i, int *x, int *wd) {
    int k, r, fixed, weights, left, at, share;
    r = a->wd[i].row;
    fixed = 4; weights = 0;
    k = 0;
    while (k < a->nwd) { if (a->wd[k].row == r) { fixed = fixed + wfixed(&a->wd[k]) + 4; weights = weights + wweight(&a->wd[k]); } ++k; }
    left = cw - fixed;
    if (left < 0) left = 0;
    at = 4;
    k = 0;
    while (k < a->nwd) {
        if (a->wd[k].row == r) {
            share = wfixed(&a->wd[k]);
            if (wweight(&a->wd[k])) share = weights ? left * wweight(&a->wd[k]) / weights : 0;
            if (k == i) { *x = at; *wd = share; return; }
            at = at + share + 4;
        }
        ++k;
    }
    *x = 0; *wd = 0;
}
// the widget at (X, Y) in the client area, or -1
static int widget_at(struct appw *a, int cw, struct alay *L, int x, int y) {
    int k, wx, ww, r;
    k = 0;
    while (k < a->nwd) {
        r = a->wd[k].row;
        if (y >= L->ry[r] && y < L->ry[r] + L->rh[r]) {
            wplace(a, cw, k, &wx, &ww);
            if (x >= wx && x < wx + ww) return k;
        }
        ++k;
    }
    return 0 - 1;
}

// the stock icons (WIC_*), 16x16, in RGB
static void wicon(int ic, int x, int y, int rgb) {
    if (ic == WIC_BACK || ic == WIC_FORWARD || ic == WIC_GO) {
        if (ic == WIC_BACK) { d_line(x + 3, y + 8, x + 8, y + 3, rgb); d_line(x + 3, y + 8, x + 8, y + 13, rgb); d_rect(x + 3, y + 7, 10, 2, rgb); }
        else { d_line(x + 12, y + 8, x + 7, y + 3, rgb); d_line(x + 12, y + 8, x + 7, y + 13, rgb); d_rect(x + 3, y + 7, 10, 2, rgb); }
    } else if (ic == WIC_RELOAD) {
        d_disc(x + 8, y + 8, 6, rgb); d_disc(x + 8, y + 8, 4, C_FACE);
        d_rect(x + 9, y + 1, 5, 5, C_FACE); d_line(x + 9, y + 1, x + 13, y + 3, rgb); d_line(x + 9, y + 5, x + 13, y + 3, rgb);
    } else if (ic == WIC_STOP) {
        d_line(x + 3, y + 3, x + 12, y + 12, rgb); d_line(x + 4, y + 3, x + 13, y + 12, rgb);
        d_line(x + 12, y + 3, x + 3, y + 12, rgb); d_line(x + 13, y + 3, x + 4, y + 12, rgb);
    } else if (ic == WIC_HOME) {
        d_line(x + 2, y + 8, x + 8, y + 2, rgb); d_line(x + 8, y + 2, x + 14, y + 8, rgb);
        d_recto(x + 4, y + 8, 8, 6, rgb); d_rect(x + 7, y + 10, 2, 4, rgb);
    } else if (ic == WIC_NEW) { d_rect(x + 7, y + 3, 2, 10, rgb); d_rect(x + 3, y + 7, 10, 2, rgb); }
    else if (ic == WIC_MENU) { d_rect(x + 3, y + 4, 10, 2, rgb); d_rect(x + 3, y + 7, 10, 2, rgb); d_rect(x + 3, y + 10, 10, 2, rgb); }
}

static void draw_widget(struct appw *a, int cw, struct alay *L, int i, int ox, int oy, int focused) {
    struct awidget *d;
    int x, y, wd, h, n, k, cx, cy, ph, grey;
    d = &a->wd[i];
    wplace(a, cw, i, &x, &wd);
    if (wd <= 0) return;
    x = ox + x;
    y = oy + L->ry[d->row];
    h = L->rh[d->row];
    grey = (d->flags & WWF_GREY) != 0;
    if (d->kind == WW_BUTTON) {
        ui_button(x, y + (h - 24) / 2, wd, 24, d->value ? "" : grey ? "" : d->text, a->down_id == d->id || (d->flags & WWF_PRESSED), 0);
        if (d->value) wicon(d->value, x + (wd - 16) / 2, y + (h - 16) / 2, grey ? C_SHADOW : C_DARK);
        else if (grey) d_text(x + (wd - ui_len(d->text) * 6) / 2, y + (h - 12) / 2, C_SHADOW, F_SANS, d->text);
    } else if (d->kind == WW_FIELD) ui_field(x, y + (h - 22) / 2, wd, d->text, d->caret, focused && a->kfocus == d->id);
    else if (d->kind == WW_THROBBER) {
        if (!d->value) return;
        ph = (wk_now() / 100) & 7;
        // eight dots round a ring, one of them bright, moving round
        k = 0;
        while (k < 8) {
            cx = x + 12 + (k == 1 || k == 3 ? 4 : k == 2 ? 6 : k == 5 || k == 7 ? 0 - 4 : k == 6 ? 0 - 6 : 0);
            cy = y + h / 2 + (k == 0 ? 0 - 6 : k == 1 || k == 7 ? 0 - 4 : k == 3 || k == 5 ? 4 : k == 4 ? 6 : 0);
            d_disc(cx, cy, k == ph ? 2 : 1, k == ph ? C_TITLE : C_SHADOW);
            ++k;
        }
    } else if (d->kind == WW_TABS) {
        n = tabs_of(d);
        d_clip(x - ox, y - oy, wd - 52, h);
        ui_tabs(x, y + 1, tablabels, n, d->value);
        d_clip_end();
        ui_button(x + wd - 50, y + 1, 22, 22, "+", 0, 0);
        ui_button(x + wd - 25, y + 1, 22, 22, "x", 0, 0);
    } else if (d->kind == WW_STATUS) {
        n = (wd - 8) / 6;
        d_textn(x + 4, y + (h - 12) / 2, grey ? C_SHADOW : C_DARK, 11, F_SANS, 0, d->text, ui_len(d->text) < n ? ui_len(d->text) : n);
    } else if (d->kind == WW_PROGRESS) ui_progress(x, y + (h - 14) / 2, wd, 14, d->value, 1000);
    else if (d->kind == WW_LABEL) d_text(x + 4, y + (h - 12) / 2, grey ? C_SHADOW : C_DARK, F_SANS, d->text);
}

static void draw_rows(struct appw *a, int cw, int ch, struct alay *L, int ox, int oy, int focused) {
    int r, k;
    r = 0;
    while (r < 4) {
        if (L->rh[r]) {
            d_rect(ox, oy + L->ry[r], cw, L->rh[r], C_FACE);
            if (r < 2) d_rect(ox, oy + L->ry[r] + L->rh[r] - 1, cw, 1, C_SHADOW);
            else d_rect(ox, oy + L->ry[r], cw, 1, C_SHADOW);
        }
        ++r;
    }
    k = 0;
    while (k < a->nwd) { draw_widget(a, cw, L, k, ox, oy, focused); ++k; }
    if (L->vb) ui_scrollbar(ox + L->px + L->pw, oy + L->py, L->ph, a->sb[0][0], a->sb[0][1], a->sb[0][2]);
    if (L->hb) ui_hscrollbar(ox + L->px, oy + L->py + L->ph, L->pw, a->sb[1][0], a->sb[1][1], a->sb[1][2]);
    if (L->vb && L->hb) d_rect(ox + L->px + L->pw, oy + L->py + L->ph, AW_SB, AW_SB, C_FACE);
}

// the client area's size, and the window's frame around it
static void chrome(struct win *w, int *fw, int *fh) {
    *fw = w->w - wk_client_w(w);
    *fh = w->h - wk_client_h(w);
}

static void tell_size(struct win *w) {
    struct appw *a;
    struct alay L;
    a = A(w);
    win_layout(w, &L);
    a->cw = L.pw; a->ch = L.ph;
    if (a->cw < 1) a->cw = 1;
    if (a->ch < 1) a->ch = 1;
    ev[1] = a->cw; ev[2] = a->ch;
    wsend(a, WE_SIZE, 3);
}

static void conn_end(int c);
void app_unlock(struct win *w);

// ---- lending ---------------------------------------------------------------------------
//
// The one place that knows what borrowing a program's memory is (SYS_MAPFROM):
// its pages readable in the desktop's space, at the address umapfrom answers
// (plan-procspace P4: not the program's own, since each space has addresses
// of its own), the window's program's by its pid: every program may have
// memory at ADDR. The desktop's address for them; 0: not lent.
static long app_lend(int pid, long addr, int n) {
    long v;
    if (!addr || n <= 0) return 0;
    v = umapfrom_pid(pid, addr, n);
    return v == 0 - 1 ? 0 : v;
}

// ---- records -------------------------------------------------------------------------
static void menu_item_flags(struct appw *a, int m, int i, int fl) {
    char *s;
    int k;
    if (m < 0 || m >= a->nmenus || i < 0 || i >= a->mcount[m]) return;
    s = a->mlab[m * AW_ITEMS + i];
    k = 0;
    if (fl & WI_GREY) { --s; *s = WK_GREY; ++k; }
    if (fl & WI_CHECKED) { --s; *s = WK_CHECKED; ++k; }
    a->menus[m].items[i] = s;
}

// The menu bar, as term.c's prog_menu has it: M starts menu m (0 the whole
// bar again), I adds an item to the last one. The first menu grows the
// window by the bar, so the client area keeps its size.
static void rec_menu(struct win *w, int op, int m, int fl, char *s) {
    struct appw *a;
    int k, had, fw, fh;
    a = A(w);
    if (m < 0 || m >= AW_MENUS) return;
    k = ui_len(s);
    had = a->nmenus;
    if (op == WA_MENU) {
        if (m == 0) { a->nmenus = 0; a->mlen = 0; }
        if (m != a->nmenus || a->mlen + k + 1 > AW_MTEXT) return;
        a->menus[m].title = a->mtext + a->mlen;
        a->menus[m].items = a->mitem + m * (AW_ITEMS + 1);
        a->menus[m].items[0] = 0;
        a->mcount[m] = 0;
        a->nmenus = m + 1;
        ui_cpy(a->mtext + a->mlen, s);
        a->mlen = a->mlen + k + 1;
    } else {
        if (m >= a->nmenus || a->mcount[m] >= AW_ITEMS || a->mlen + k + 3 > AW_MTEXT) return;
        a->mtext[a->mlen] = ' '; a->mtext[a->mlen + 1] = ' ';
        ui_cpy(a->mtext + a->mlen + 2, s);
        a->mlab[m * AW_ITEMS + a->mcount[m]] = a->mtext + a->mlen + 2;
        a->menus[m].items[a->mcount[m]] = a->mtext + a->mlen + 2;
        a->mcount[m] = a->mcount[m] + 1;
        a->menus[m].items[a->mcount[m]] = 0;
        a->mlen = a->mlen + k + 3;
        if (s[0] != '-') menu_item_flags(a, m, a->mcount[m] - 1, fl);
    }
    wk_menu(a->win, a->menus, a->nmenus);
    if (!had && a->nmenus && !a->full) wk_place(a->win, w->x, w->y, w->w, w->h + MENU_H);
    if (had && !a->nmenus && !a->full) wk_place(a->win, w->x, w->y, w->w, w->h - MENU_H);
    mark_dirty();
}

static void rec_popup(struct win *w, int x, int y, char *s) {
    struct appw *a;
    int n, k;
    a = A(w);
    ui_ncpy(a->ptext, s, AW_POPTEXT);
    n = 0; k = 0;
    if (a->ptext[0]) { a->pop[0] = a->ptext; n = 1; }
    while (a->ptext[k] && n < AW_POP) {
        if (a->ptext[k] == 10) { a->ptext[k] = 0; if (a->ptext[k + 1]) { a->pop[n] = a->ptext + k + 1; ++n; } }
        ++k;
    }
    a->pop[n] = 0;
    if (n) wk_popup(a->win, x, y, a->pop);
}

static void rec_surface(struct aconn *k, struct win *w, int *v) {
    struct appw *a;
    struct asurf *s;
    int sid;
    long addr, pal;
    int bpp, n;
    a = A(w);
    sid = v[1];
    if (sid < 0 || sid >= AW_SURF) return;
    s = &a->s[sid];
    s->ok = 0;
    addr = addr2(v[2], v[3]);
    s->w = v[4]; s->h = v[5]; s->pitch = v[6]; s->fmt = v[7];
    pal = addr2(v[8], v[9]);
    bpp = s->fmt == 32 ? 4 : 1;
    if ((s->fmt != 8 && s->fmt != 32) || s->w <= 0 || s->h <= 0 || s->w > 4096 || s->h > 4096 || s->pitch < s->w * bpp) return;
    if (s->fmt == 32 && ((addr & 3) || (s->pitch & 3))) return;
    if (s->fmt == 32 && !(*(long *)GUI_CAPS & GUI_CAP_BLIT32)) return;
    n = s->pitch * (s->h - 1) + s->w * bpp;
    if (!(s->addr = app_lend(k->pid, addr, n))) return;
    s->pal = 0;
    if (s->fmt == 8) {
        // its palette's words are its own: 4 bytes a 32-bit program's, and
        // an LP64 one's (its int's, WA_HELLO)
        if (!(s->pal = app_lend(k->pid, pal, 256 * (k->pbits / 8)))) return;
        if (k->pbits == 32 && sizeof(long) == 8) s->pal = s->pal | 1;   // BLIT8's flag (plan-compat32)
        if ((s->pal & ~1) & (k->pbits / 8 - 1)) return;
    }
    s->ok = 1;
    if (a->shown == sid) wk_invalidate(a->win, 0, 0, 0, 0);
}

// ---- a present at once (N3b) ----------------------------------------------------------
//
// A window that nothing covers -- no window above it there, no menu, none
// of the shell's (the Go menu, Alt+Tab, the taskbar), nothing else waiting
// to be drawn -- has its present drawn now, straight onto the display, and
// read: the kit's redraw, which walks the scene and every window's damage,
// is not needed for one rectangle of one window's pixels. Anything else
// takes the kit's way, as before.
int app_fast_frames;
static int fast_ok(struct win *w, struct appw *a, struct alay *L) {
    struct win *u;
    int x, y;
    if (w->min || a->dlen || wk_dirty() || wk_menu_open() || ui_scroll_active() || wk_modal()) return 0;
    x = wk_client_x(w) + L->px; y = wk_client_y(w) + L->py;
    if (x < 0 || y < 0 || x + L->pw > wk.sw || y + L->ph > wk.sh) return 0;
    if (desk_covered(x, y, L->pw, L->ph)) return 0;
    u = w->above;
    while (u) {
        if (u->used && !u->min && u->x < x + L->pw && u->x + u->w > x && u->y < y + L->ph && u->y + u->h > y) return 0;
        u = u->above;
    }
    return 1;
}
static void fast_present(struct win *w, struct appw *a, struct asurf *s, struct alay *L, char *r, int n) {
    int sx, sy, i, x, y, rw, rh;
    sx = wk_client_x(w) + L->px; sy = wk_client_y(w) + L->py;
    gui_clip(sx, sy, L->pw, L->ph);
    if (a->how == WP_SCALED) {
        if (s->fmt == 32) gui_blit32(sx, sy, s->w, s->h, (char *)s->addr, s->pitch, L->pw, L->ph);
        else gui_blit8(sx, sy, s->w, s->h, (char *)s->addr, s->pitch, (long *)s->pal, L->pw, L->ph);
    } else {
        i = 0;
        while (i < (n ? n : 1)) {
            if (n) { x = get32(r + 24 + 16 * i); y = get32(r + 28 + 16 * i); rw = get32(r + 32 + 16 * i); rh = get32(r + 36 + 16 * i); }
            else { x = 0; y = 0; rw = s->w; rh = s->h; }
            if (x < 0) { rw = rw + x; x = 0; }
            if (y < 0) { rh = rh + y; y = 0; }
            if (x + rw > s->w) rw = s->w - x;
            if (y + rh > s->h) rh = s->h - y;
            if (x + rw > L->pw) rw = L->pw - x;
            if (y + rh > L->ph) rh = L->ph - y;
            if (rw > 0 && rh > 0) {
                if (s->fmt == 32) gui_blit32(sx + x, sy + y, rw, rh, (char *)(s->addr + y * s->pitch + x * 4), s->pitch, 0, 0);
                else gui_blit8(sx + x, sy + y, rw, rh, (char *)(s->addr + y * s->pitch + x), s->pitch, (long *)s->pal, rw, rh);
            }
            ++i;
        }
    }
    gui_noclip();
    gui_show();
    ++app_fast_frames;
}

// R: the record, LEN its bytes: win, sid, how, n, then n rectangles
static void rec_present(struct win *w, char *r, int len) {
    struct appw *a;
    struct asurf *s;
    int sid, n, i, x, y, rw, rh, first, nv, v[4];
    struct alay PL;
    a = A(w);
    win_layout(w, &PL);
    nv = (len - 8) / 4;
    i = 0;
    while (i < 4) { v[i] = i < nv ? get32(r + 8 + 4 * i) : 0; ++i; }
    sid = v[1];
    if (sid < 0 || sid >= AW_SURF) return;
    // a surface it could not lend: shown black, and read at once
    if (!a->s[sid].ok) {
        a->shown = sid;
        wk_invalidate(a->win, 0, 0, 0, 0);
        ev[1] = sid; wsend(a, WE_READ, 2);
        return;
    }
    s = &a->s[sid];
    // drawn whole the first time, or when it is shown another way or at
    // another size; a game's two buffers taking turns are only its frames
    first = a->shown < 0 || a->how != (v[2] == WP_SCALED ? WP_SCALED : WP_ASIS) ||
            !a->s[a->shown].ok || a->s[a->shown].w != s->w || a->s[a->shown].h != s->h;
    a->shown = sid;
    a->how = v[2] == WP_SCALED ? WP_SCALED : WP_ASIS;
    n = v[3];
    if (n < 0 || 4 + 4 * n > nv) n = 0;
    // shown nowhere (minimised, or the desktop aside): read at once
    if (w->min || desk_aside) { ev[1] = sid; wsend(a, WE_READ, 2); return; }
    // nothing over it, nothing else to draw: drawn now, past the kit's redraw (N3b)
    if (!first && fast_ok(w, a, &PL)) {
        fast_present(w, a, s, &PL, r, n);
        ev[1] = sid; wsend(a, WE_READ, 2);
        return;
    }
    if (first || a->how == WP_SCALED || n == 0) {
        if (first) wk_invalidate(a->win, 0, 0, 0, 0);
        else if (a->how == WP_SCALED) wk_invalidate_covered(a->win, PL.px, PL.py, PL.pw, PL.ph);
        else wk_invalidate_covered(a->win, PL.px, PL.py, s->w < PL.pw ? s->w : PL.pw, s->h < PL.ph ? s->h : PL.ph);
    } else {
        i = 0;
        while (i < n) {
            x = get32(r + 24 + 16 * i); y = get32(r + 28 + 16 * i); rw = get32(r + 32 + 16 * i); rh = get32(r + 36 + 16 * i);
            if (x < 0) { rw = rw + x; x = 0; }
            if (y < 0) { rh = rh + y; y = 0; }
            if (x + rw > s->w) rw = s->w - x;
            if (y + rh > s->h) rh = s->h - y;
            if (rw > 0 && rh > 0) {
                if (n == 1) wk_invalidate_covered(a->win, PL.px + x, PL.py + y, rw, rh);
                else wk_invalidate(a->win, PL.px + x, PL.py + y, rw, rh);
            }
            ++i;
        }
    }
    // a window with nothing to show it in reads it at once
    if (w->min) { ev[1] = sid; wsend(a, WE_READ, 2); return; }
    a->readpend = sid;
    mark_frame();
}

static int wins_open;              // app windows open now (the kit's K_APP)

static void rec_open(int c, int *v, char *title) {
    struct aconn *k;
    struct win *w;
    struct appw *a;
    int i, cw, ch, s;
    k = conn(c);
    if (find(c, v[0]) || v[0] <= 0) return;
    cw = v[1]; ch = v[2];
    if (cw < 16) cw = 16;
    if (ch < 16) ch = 16;
    if (cw > wk.sw) cw = wk.sw;
    if (ch > wk.sh) ch = wk.sh;
    i = win_open(K_APP, title && *title ? title : "Program", cw + 2 * BORDER, ch + 2 * BORDER + TITLE_H + 1, sizeof(struct appw));
    if (i < 0) { ev[0] = v[0]; csend(k, WE_GONE, ev, 1, 0, 0); return; }
    w = win_get(i);
    a = A(w);
    a->c = c; a->wid = v[0]; a->win = i;
    a->shown = 0 - 1; a->readpend = 0 - 1;
    a->resizable = (v[3] & WF_RESIZABLE) != 0;
    w->resizable = a->resizable;
    a->pointer = PTR_ARROW;
    if (v[3] & WF_CENTER) wk_place(i, (wk.sw - w->w) / 2, (wk.sh - w->h) / 2, w->w, w->h);
    s = 0; while (s < AW_SURF) { a->s[s].ok = 0; ++s; }
    ++wins_open;
    tell_size(w);
    a->nw = a->cw; a->nh = a->ch;
}

// WA_DRAW: window.h's ops, the window's list from now on (window.c's
// canvas); drawn over its surface, or over black, at the next redraw
enum { AW_DLMAX = 24000 };
static void rec_draw(struct win *w, char *r, int len) {
    struct appw *a;
    int n;
    a = A(w);
    n = len - 12;
    if (n > AW_DLMAX) n = AW_DLMAX;
    if (n < 0) n = 0;
    if (n && !a->dl && !(a->dl = wk_alloc(AW_DLMAX))) return;
    if (n) memcpy(a->dl, r + 12, n);
    a->dlen = n;
    wk_invalidate(a->win, 0, 0, 0, 0);
    mark_frame();
}

// ... and drawing them, a 4-byte word each number, as term.c's gfx_draw
static char dltext[208];
static void draw_list(struct appw *a, int ox, int oy, int cw, int ch) {
    int at, len, op, k, n, v[6];
    char *p;
    at = 0;
    while (at + 8 <= a->dlen) {
        p = a->dl + at;
        len = get32(p);
        if (len < 2 || at + 4 * len > a->dlen) return;
        op = get32(p + 4);
        k = 0;
        while (k < 6) { v[k] = k + 2 < len ? get32(p + 8 + 4 * k) : 0; ++k; }
        if (op == 'c' && len >= 3) d_rect(ox, oy, cw, ch, v[0]);
        else if (op == 'r' && len >= 7) d_rect(ox + v[0], oy + v[1], v[2], v[3], v[4]);
        else if (op == 'R' && len >= 7) d_recto(ox + v[0], oy + v[1], v[2], v[3], v[4]);
        else if (op == 'l' && len >= 7) d_line(ox + v[0], oy + v[1], ox + v[2], oy + v[3], v[4]);
        else if (op == 'd' && len >= 6) d_disc(ox + v[0], oy + v[1], v[2], v[3]);
        else if (op == 't' && len >= 7) {
            n = v[4];
            if (n < 0) n = 0;
            if (n > 200) n = 200;
            if (7 + (n + 3) / 4 > len) n = 4 * (len - 7);
            k = 0;
            while (k < n) { dltext[k] = p[28 + k]; ++k; }
            dltext[n] = 0;
            d_textn(ox + v[0], oy + v[1], v[2], v[3], F_SANS, 0, dltext, n);
        }
        at = at + 4 * len;
    }
}

// WA_WIDGET: widget ID added, changed, or (kind 0) taken away
static void rec_widget(struct win *w, char *r, int len) {
    struct appw *a;
    struct awidget *d;
    int v[7], i, k, nv;
    char *text;
    a = A(w);
    nv = (len - 8) / 4;
    i = 0;
    while (i < 7) { v[i] = i < nv ? get32(r + 8 + 4 * i) : 0; ++i; }
    text = len > 36 ? r + 36 : "";
    k = 0;
    while (k < a->nwd && a->wd[k].id != v[1]) ++k;
    if (v[2] == 0) {
        if (k >= a->nwd) return;
        if (a->kfocus == v[1]) a->kfocus = 0;
        while (k + 1 < a->nwd) { a->wd[k] = a->wd[k + 1]; ++k; }
        --a->nwd;
    } else {
        if (v[1] <= 0 || v[2] < WW_BUTTON || v[2] > WW_LABEL || v[3] < 0 || v[3] > 3) return;
        if (k >= a->nwd) {
            if (a->nwd >= AW_WIDGETS) return;
            k = a->nwd; ++a->nwd;
            a->wd[k].text[0] = 0; a->wd[k].caret = 0;
        }
        d = &a->wd[k];
        d->id = v[1]; d->kind = v[2]; d->row = v[3]; d->flags = v[4]; d->value = v[5]; d->weight = v[6];
        // a field being typed in keeps what is typed, unless it is given the keys anew
        if (!(d->kind == WW_FIELD && a->kfocus == d->id && !(d->flags & WWF_KEYS))) {
            ui_ncpy(d->text, text, AW_WTEXT);
            d->caret = ui_len(d->text);
        }
        if (d->kind == WW_FIELD && (d->flags & WWF_KEYS)) { a->kfocus = d->id; d->caret = ui_len(d->text); d->flags = d->flags & ~WWF_KEYS; }
    }
    // a throbber turning: the window's timer, ten times a second
    k = 0; i = 0;
    while (k < a->nwd) { if (a->wd[k].kind == WW_THROBBER && a->wd[k].value) i = 1; ++k; }
    if (i != a->throbbing) { a->throbbing = i; wk_timer(a->win, 2, i ? 100 : 0); }
    wk_invalidate(a->win, 0, 0, 0, 0);
}
static void rec_scroll(struct win *w, int *v) {
    struct appw *a;
    a = A(w);
    if (v[1] != 0 && v[1] != 1) return;
    a->sb[v[1]][0] = v[2] > 0 ? v[2] : 0; a->sb[v[1]][1] = v[3] > 0 ? v[3] : 0; a->sb[v[1]][2] = v[4] > 0 ? v[4] : 0;
    wk_invalidate(a->win, 0, 0, 0, 0);
}

// ---- dialogs (WA_DIALOG) ---------------------------------------------------------------
//
// The kit's message, input and file boxes, as the desktop's own tools ask
// for them (modal to the whole desktop, as theirs are), their answers to
// the window (app_answer); and a form dialog of the desktop's own, a window
// of its own modal to its program's window alone: pages of labelled
// fields, number fields, check boxes, drops and radios, and OK, Cancel and
// (WDF_APPLY) Apply. Its values go back as ID=VALUE, a line each.
enum { FM_CTL = 32, FM_ITEMS = 12, FM_TABS = 8, FM_W = 440, FM_ROW = 30, FM_X = 180 };
enum { FK_TAB = 1, FK_FIELD = 2, FK_NUMBER = 3, FK_CHECK = 4, FK_DROP = 5, FK_RADIO = 6, FK_LABEL = 7 };
struct fctl {
    int kind, id, tab, lo, hi, caret, on, row;
    char label[64], val[128], itext[200];
    char *items[FM_ITEMS + 1];
    struct ui_drop drop;
};
struct form {
    int c, owner, wid, id, apply, nctl, ntab, cur, focus, answered, pressed, rows;
    char *tabs[FM_TABS + 1];
    char tabtext[FM_TABS * 32];
    struct fctl k[FM_CTL];
};
static struct form *F(int w) { return (struct form *)wk_state(w); }
static struct wk_class form_class;

// one field of a control's line, up to '|' or its end, into OUT (N bytes)
static char *fpart(char *s, char *out, int n) {
    int k;
    k = 0;
    while (*s && *s != '|' && *s != 10) { if (k < n - 1) { out[k] = *s; ++k; } ++s; }
    out[k] = 0;
    if (*s == '|') ++s;
    return s;
}
static int fnum(char *s) {
    int v, neg;
    v = 0; neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; }
    return neg ? 0 - v : v;
}
// the choices of a drop or radio, ';' between them
static int fitems(struct fctl *k) {
    int n, i;
    n = 0; i = 0;
    if (k->itext[0]) { k->items[0] = k->itext; n = 1; }
    while (k->itext[i] && n < FM_ITEMS) {
        if (k->itext[i] == ';') { k->itext[i] = 0; if (k->itext[i + 1]) { k->items[n] = k->itext + i + 1; ++n; } }
        ++i;
    }
    k->items[n] = 0;
    return n;
}

static void form_answer(int w, int result) {
    struct form *f;
    struct fctl *k;
    struct aconn *cn;
    char *t;
    int i, n, j;
    f = F(w);
    if (!f || !(cn = conn(f->c))) return;
    t = dlgval;
    n = 0;
    i = 0;
    while (i < f->nctl && n < 8000) {
        k = &f->k[i];
        if (k->kind != FK_TAB && k->kind != FK_LABEL) {
            ui_num(t + n, k->id); n = n + ui_len(t + n);
            t[n] = '='; ++n;
            if (k->kind == FK_CHECK || k->kind == FK_RADIO) { ui_num(t + n, k->on); n = n + ui_len(t + n); }
            else if (k->kind == FK_DROP) { ui_num(t + n, k->drop.sel); n = n + ui_len(t + n); }
            else { j = 0; while (k->val[j] && n < 8100) { t[n] = k->val[j]; ++n; ++j; } }
            t[n] = 10; ++n;
        }
        ++i;
    }
    t[n] = 0;
    ev[0] = f->wid; ev[1] = f->id; ev[2] = result;
    csend(cn, WE_DIALOG, ev, 3, dlgval, n);
}

static void form_close_with(int w, int result) {
    struct form *f;
    f = F(w);
    if (!f) return;
    if (!f->answered) { f->answered = 1; form_answer(w, result); }
    wk_close(w);
}

static void form_draw(int w, int cw, int ch, int focused) {
    struct form *f;
    struct fctl *k;
    int i, j, y0, y, fw;
    f = F(w);
    d_rect(0, 0, cw, ch, C_FACE);
    y0 = 12;
    if (f->ntab) { ui_tabs(8, 8, f->tabs, f->ntab, f->cur); d_rect(8, 30, cw - 16, 1, C_SHADOW); y0 = 42; }
    fw = cw - FM_X - 16;
    i = 0;
    while (i < f->nctl) {
        k = &f->k[i];
        if (k->kind != FK_TAB && k->tab == f->cur) {
            y = y0 + k->row * FM_ROW;
            if (k->kind == FK_LABEL) d_text(12, y + 6, C_DARK, F_BOLD, k->label);
            else if (k->kind == FK_CHECK) ui_check(12, y + 6, k->label, k->on);
            else {
                d_text(12, y + 6, C_DARK, F_SANS, k->label);
                if (k->kind == FK_FIELD || k->kind == FK_NUMBER) {
                    ui_field(FM_X, y, fw, k->val, k->caret, focused && f->focus == i);
                    if (k->kind == FK_NUMBER && !ui_num_ok(k->val, k->lo, k->hi)) ui_field_bad(FM_X, y, fw);
                } else if (k->kind == FK_DROP) ui_drop(FM_X, y, fw, &k->drop);
                else if (k->kind == FK_RADIO) { j = 0; while (k->items[j]) { ui_radio(FM_X + j * 84, y + 6, k->items[j], k->on == j); ++j; } }
            }
        }
        ++i;
    }
    ui_button(cw - 182, ch - 36, 80, 26, "OK", f->pressed == 1, 1);
    ui_button(cw - 92, ch - 36, 80, 26, "Cancel", f->pressed == 2, 0);
    if (f->apply) ui_button(cw - 272, ch - 36, 80, 26, "Apply", f->pressed == 3, 0);
    // an open drop's list, over everything else
    i = 0;
    while (i < f->nctl) {
        k = &f->k[i];
        if (k->kind == FK_DROP && k->tab == f->cur && k->drop.open) ui_drop_list(FM_X, y0 + k->row * FM_ROW, fw, &k->drop);
        ++i;
    }
}

static int form_y0(struct form *f) { return f->ntab ? 42 : 12; }

static void form_mouse(int w, int ev_, int x, int y, int b) {
    struct form *f;
    struct fctl *k;
    int i, cw, ch, fw, y0, ky, r, j;
    f = F(w);
    wk_size(w, &cw, &ch);
    fw = cw - FM_X - 16;
    y0 = form_y0(f);
    // an open drop has the mouse first
    i = 0;
    while (i < f->nctl) {
        k = &f->k[i];
        if (k->kind == FK_DROP && k->tab == f->cur && k->drop.open) {
            if (ui_drop_mouse(ev_, x, y, FM_X, y0 + k->row * FM_ROW, fw, &k->drop)) { wk_invalidate(w, 0, 0, 0, 0); return; }
        }
        ++i;
    }
    if (ev_ == E_UP && f->pressed) {
        r = f->pressed; f->pressed = 0;
        wk_invalidate(w, 0, 0, 0, 0);
        if (r == 1 && ui_hit(x, y, cw - 182, ch - 36, 80, 26)) form_close_with(w, WK_YES);
        else if (r == 2 && ui_hit(x, y, cw - 92, ch - 36, 80, 26)) form_close_with(w, WK_NO);
        else if (r == 3 && ui_hit(x, y, cw - 272, ch - 36, 80, 26)) form_answer(w, 2);
        return;
    }
    if (ev_ != E_DOWN) return;
    if (ui_hit(x, y, cw - 182, ch - 36, 80, 26)) { f->pressed = 1; wk_invalidate(w, 0, 0, 0, 0); return; }
    if (ui_hit(x, y, cw - 92, ch - 36, 80, 26)) { f->pressed = 2; wk_invalidate(w, 0, 0, 0, 0); return; }
    if (f->apply && ui_hit(x, y, cw - 272, ch - 36, 80, 26)) { f->pressed = 3; wk_invalidate(w, 0, 0, 0, 0); return; }
    if (f->ntab && (j = ui_tab_hit(x, y, 8, 8, f->tabs, f->ntab)) >= 0) { f->cur = j; f->focus = 0 - 1; wk_invalidate(w, 0, 0, 0, 0); return; }
    if (y < y0) return;
    r = (y - y0) / FM_ROW;
    i = 0;
    while (i < f->nctl) {
        k = &f->k[i];
        if (k->kind != FK_TAB && k->tab == f->cur && k->row == r) {
            ky = y0 + r * FM_ROW;
            if (k->kind == FK_CHECK && x < FM_X + fw) k->on = !k->on;
            else if ((k->kind == FK_FIELD || k->kind == FK_NUMBER) && x >= FM_X) { f->focus = i; k->caret = ui_field_hit(x, FM_X, fw, k->val, k->caret); }
            else if (k->kind == FK_DROP) ui_drop_mouse(ev_, x, y, FM_X, ky, fw, &k->drop);
            else if (k->kind == FK_RADIO && x >= FM_X) { j = (x - FM_X) / 84; if (j >= 0 && j < k->drop.n) k->on = j; }
            wk_invalidate(w, 0, 0, 0, 0);
            return;
        }
        ++i;
    }
}

static void form_key(int w, int down, int code, int ch, int mods) {
    struct form *f;
    struct fctl *k;
    int i;
    f = F(w);
    if (!down) return;
    i = 0;
    while (i < f->nctl) {
        k = &f->k[i];
        if (k->kind == FK_DROP && k->drop.open) { ui_drop_key(&k->drop, code); wk_invalidate(w, 0, 0, 0, 0); return; }
        ++i;
    }
    if (code == KEY_ESC) { form_close_with(w, WK_NO); return; }
    if (code == KEY_ENTER || ch == 13 || ch == 10) { form_close_with(w, WK_YES); return; }
    if (code == KEY_TAB) {
        // the next field of this page
        i = f->focus;
        while (1) {
            i = i + 1;
            if (i >= f->nctl) i = 0;
            if (i == f->focus || (f->focus < 0 && i == f->nctl - 1)) break;
            if ((f->k[i].kind == FK_FIELD || f->k[i].kind == FK_NUMBER) && f->k[i].tab == f->cur) { f->focus = i; break; }
        }
        wk_invalidate(w, 0, 0, 0, 0);
        return;
    }
    if (f->focus >= 0 && f->focus < f->nctl) {
        k = &f->k[f->focus];
        if (k->kind == FK_NUMBER) ui_numfield_key(k->val, 120, &k->caret, code, ch, mods);
        else if (k->kind == FK_FIELD) ui_field_key(k->val, 120, &k->caret, code, ch, mods);
        wk_invalidate(w, 0, 0, 0, 0);
    }
}

static int form_close(int w) { struct form *f; f = F(w); if (f && !f->answered) { f->answered = 1; form_answer(w, WK_NO); } return 1; }
static void form_destroy(int w) {
    struct form *f;
    struct win *o;
    f = F(w);
    if (!f) return;
    if (!f->answered) { f->answered = 1; form_answer(w, WK_NO); }
    if ((o = win_get(f->owner)) && o->kind == K_APP && A(o)->form == w) A(o)->form = 0;
}

// WD_FORM: the form's window, from its text
static void open_form(struct win *w, int id, int flags, char *text) {
    struct appw *a;
    struct form *f;
    struct fctl *k;
    char part[200], *s, title[48];
    int i, rows[FM_TABS + 1], tab, h, most, n, fwin;
    a = A(w);
    if (a->form && wk_alive(a->form)) return;
    form_class.size = sizeof(struct form);
    form_class.kind = 0;
    form_class.draw = form_draw; form_class.mouse = form_mouse; form_class.key = form_key;
    form_class.close = form_close; form_class.destroy = form_destroy;
    s = fpart(text, title, 48);
    while (*s && *s != 10) ++s;
    if (*s == 10) ++s;
    fwin = wk_open(&form_class, title[0] ? title : "Settings", FM_W, 200, WK_FIXED | WK_CENTER, 0);
    i = fwin;
    if (i < 0) { ev[0] = a->wid; ev[1] = id; ev[2] = WK_NO; csend(conn(a->c), WE_DIALOG, ev, 3, "", 0); return; }
    f = F(i);
    f->c = a->c; f->owner = a->win; f->wid = a->wid; f->id = id; f->apply = flags & WDF_APPLY;
    f->focus = 0 - 1;
    tab = 0;
    i = 0; while (i <= FM_TABS) { rows[i] = 0; ++i; }
    n = 0;
    while (*s && f->nctl < FM_CTL) {
        k = &f->k[f->nctl];
        s = fpart(s, part, 200);
        k->kind = ui_eq(part, "tab") ? FK_TAB : ui_eq(part, "field") ? FK_FIELD : ui_eq(part, "number") ? FK_NUMBER :
                  ui_eq(part, "check") ? FK_CHECK : ui_eq(part, "drop") ? FK_DROP : ui_eq(part, "radio") ? FK_RADIO :
                  ui_eq(part, "label") ? FK_LABEL : 0;
        s = fpart(s, part, 200); k->id = fnum(part);
        s = fpart(s, k->label, 64);
        s = fpart(s, part, 200);
        ui_ncpy(k->val, part, 128); k->on = fnum(part);
        s = fpart(s, k->itext, 200);
        while (*s && *s != 10) ++s;
        if (*s == 10) ++s;
        if (!k->kind) continue;
        if (k->kind == FK_TAB) {
            if (f->ntab < FM_TABS) {
                ui_ncpy(f->tabtext + 32 * f->ntab, k->label, 32);
                f->tabs[f->ntab] = f->tabtext + 32 * f->ntab;
                ++f->ntab;
                f->tabs[f->ntab] = 0;
                tab = f->ntab - 1;
            }
            ++f->nctl;
            continue;
        }
        k->tab = tab;
        k->row = rows[tab]; rows[tab] = rows[tab] + 1;
        k->caret = ui_len(k->val);
        if (k->kind == FK_NUMBER) {
            // MORE lo-hi
            k->lo = fnum(k->itext);
            i = 1; while (k->itext[0] && k->itext[i] && k->itext[i] != '-') ++i;
            k->hi = k->itext[0] && k->itext[i] ? fnum(k->itext + i + 1) : 1000000000;
        }
        if (k->kind == FK_DROP || k->kind == FK_RADIO) {
            k->drop.n = fitems(k); k->drop.items = k->items;
            k->drop.sel = k->on >= 0 && k->on < k->drop.n ? k->on : 0; k->drop.open = 0; k->drop.hover = 0 - 1; k->drop.up = 0;
        }
        if (f->focus < 0 && (k->kind == FK_FIELD || k->kind == FK_NUMBER) && k->tab == 0) f->focus = f->nctl;
        ++f->nctl;
    }
    most = 0; i = 0;
    while (i <= FM_TABS) { if (rows[i] > most) most = rows[i]; ++i; }
    // as tall as its tallest page, centred
    h = form_y0(f) + most * FM_ROW + 52 + 2 * BORDER + TITLE_H + 1;
    wk_place(fwin, (wk.sw - FM_W) / 2, (wk.sh - h) / 2 - 20, FM_W, h);
    a->form = fwin;
}

static void rec_dialog(struct win *w, char *r, int len) {
    struct appw *a;
    char *text, *p2, *p3;
    int v[4], i, nv;
    a = A(w);
    nv = (len - 8) / 4;
    i = 0;
    while (i < 4) { v[i] = i < nv ? get32(r + 8 + 4 * i) : 0; ++i; }
    text = len > 24 ? r + 24 : "";
    if (v[2] == WD_FORM) { open_form(w, v[1], v[3], text); return; }
    // the kit's: its parts a line each, kept here while it is open
    ui_ncpy(a->dtext, text, 512);
    p2 = a->dtext; while (*p2 && *p2 != 10) ++p2;
    if (*p2) { *p2 = 0; ++p2; }
    p3 = p2; while (*p3 && *p3 != 10) ++p3;
    if (*p3) { *p3 = 0; ++p3; }
    a->dkind = v[2];
    if (v[2] == WD_MSG) { ui_ncpy(a->dtitle, a->dtext, 48); wk_msgbox(a->win, v[1], a->dtitle, p2, v[3] >= 0 && v[3] <= 2 ? v[3] : WK_OK); }
    else if (v[2] == WD_INPUT) { ui_ncpy(a->dtitle, a->dtext, 48); ui_ncpy(a->dbuf, p3, 256); wk_inputbox(a->win, v[1], a->dtitle, p2, a->dbuf, 255); }
    else if (v[2] == WD_FILE) { ui_ncpy(a->dbuf, *p2 ? p2 : "/", WK_PATH); wk_filebox(a->win, v[1], v[3] & WDF_SAVE, a->dtext[0] ? a->dtext : "*", a->dbuf, WK_PATH - 1); }
    else { ev[0] = a->wid; ev[1] = v[1]; ev[2] = WK_NO; csend(conn(a->c), WE_DIALOG, ev, 3, "", 0); }
}

// one whole record of connection C's
static void record(int c, char *r, int len) {
    struct aconn *k;
    struct win *w;
    struct appw *a;
    char *text;
    int op, v[16], nv, i, fw, fh, n;
    k = conn(c);
    op = get32(r + 4);
    nv = (len - 8) / 4;
    if (nv > 16) i = 16; else i = nv;
    n = 0;
    while (n < 16) { v[n] = n < i ? get32(r + 8 + 4 * n) : 0; ++n; }
    // where a record's text starts: after its numbers
    text = 0;
    if (op == WA_OPEN) text = r + 8 + 20;
    else if (op == WA_TITLE) text = r + 8 + 4;
    else if (op == WA_MENU) text = r + 8 + 8;
    else if (op == WA_ITEM) text = r + 8 + 12;
    else if (op == WA_POPUP) text = r + 8 + 12;
    else if (op == WA_COPY) text = r + 8;
    if (text && text >= r + len) text = "";
    if (text) r[len - 1] = 0;                    // ended, whatever it sent
    if (op == WA_HELLO) {
        k->bits = v[1] == 32 ? 32 : v[1] == 64 ? 64 : sizeof(long) * 8;
        k->pbits = v[2] == 32 && k->bits == 64 ? 32 : k->bits;   // an int narrower than its word
        return;
    }
    if (op == WA_EVENTS) { k->mask = v[0]; return; }
    if (op == WA_OPEN) { rec_open(c, v, text); return; }
    if (op == WA_COPY) { wk_clip_set(text, len - 8 - 1 > 0 ? ui_len(text) : 0); return; }
    if (!(w = find(c, v[0]))) return;
    a = A(w);
    if (op == WA_CLOSE) { a->byprog = 1; win_close(a->win); }
    else if (op == WA_TITLE) { if (ui_len(text) > 44) text[44] = 0; win_title(w, text); }
    else if (op == WA_SURFACE) rec_surface(k, w, v);
    else if (op == WA_PRESENT) rec_present(w, r, len);
    else if (op == WA_DRAW) rec_draw(w, r, len);
    else if (op == WA_WIDGET) rec_widget(w, r, len);
    else if (op == WA_SCROLL) rec_scroll(w, v);
    else if (op == WA_DIALOG) rec_dialog(w, r, len);
    else if (op == WA_FLAGS) {
        a->resizable = (v[1] & WF_RESIZABLE) != 0;
        w->resizable = a->resizable;
    }
    else if (op == WA_MENU) rec_menu(w, op, v[1], 0, text);
    else if (op == WA_ITEM) rec_menu(w, op, v[1], v[2], text);
    else if (op == WA_ITEMSET) { menu_item_flags(a, v[1], v[2], v[3]); mark_dirty(); }
    else if (op == WA_POPUP) rec_popup(w, v[1], v[2], text);
    else if (op == WA_POINTER) { if (v[1] >= 0 && v[1] <= PTR_COLS) a->pointer = v[1]; wk_repoint(); }
    else if (op == WA_LOCK) { a->lock = v[1] != 0; if (!a->lock) app_unlock(w); wk_repoint(); }
    else if (op == WA_FULL) { a->full = v[1] != 0; wk_fullscreen(a->win, a->full); }
    else if (op == WA_SIZE) {
        if (v[1] > 0 && v[2] > 0 && !a->full) {
            chrome(w, &fw, &fh);
            wk_place(a->win, w->x, w->y, v[1] + fw > wk.sw ? wk.sw : v[1] + fw, v[2] + fh > wk.sh ? wk.sh : v[2] + fh);
            tell_size(w); a->nw = a->cw; a->nh = a->ch;
        }
    }
    else if (op == WA_RAISE) win_raise(a->win);
    else if (op == WA_PASTE) {
        text = wk_clip_get(&n);
        ev[0] = a->wid;
        csend(k, WE_PASTE, ev, 1, text, n);
    }
}

// connection C's records, as many as have come whole
static void records(int c) {
    struct aconn *k;
    int n, at, len;
    k = conn(c);
    at = 0;
    while (k->used && k->rlen - at >= 8) {
        len = get32(k->rb + at);
        if (len < 8 || len > WKAPP_REC_MAX || (len & 3)) { k->rlen = 0; return; }   // out of step: start again
        if (k->rlen - at < len) break;
        record(c, k->rb + at, len);
        if (!(k = conn(c))) return;
        at = at + len;
    }
    n = 0;
    while (at + n < k->rlen) { k->rb[n] = k->rb[at + n]; ++n; }
    k->rlen = n;
}

// ---- a connection's life --------------------------------------------------------------
//
// From term.c, its apc, op A: task PID, which the Terminal's shell or the
// window's own program is or started, asks for its connection as its
// descriptors FIN (ours to it) and FOUT (its to us). The pipes are made and
// given (SYS_FDGIVE); our ends are close-on-spawn, as a Terminal's are.
// AUX_IN and AUX_OUT, a window of its own's pipes it had (or -1), are kept
// open and what comes on AUX_OUT dropped. CHILD: the desktop started it.
int app_adopt(int pid, int fin, int fout, int aux_in, int aux_out, int child) {
    struct aconn *k;
    int c;
    long e[2], r[2];
    int ok, v[4];
    c = 0;
    while (c < CONNS && conns[c].used) ++c;
    if (c >= CONNS || pid <= 0 || fin < 0 || fout < 0 || fin == fout) return 0;
    k = &conns[c];
    if (upipe(e) < 0) return 0;
    if (upipe(r) < 0) { uclose(e[0]); uclose(e[1]); return 0; }
    ucloexec(e[1], 1); ucloexec(r[0], 1);
    ok = ufdgive(pid, e[0], fin) >= 0 && ufdgive(pid, r[1], fout) >= 0;
    uclose(e[0]); uclose(r[1]);
    if (!ok || !(k->rb = wk_alloc(RBUF + 16))) { uclose(e[1]); uclose(r[0]); return 0; }
    k->used = 1; k->pid = pid; k->ev_w = e[1]; k->rec_r = r[0];
    k->aux_in = aux_in; k->aux_out = aux_out; k->child = child;
    k->mask = WM_DEFAULT; k->bits = sizeof(long) * 8; k->pbits = k->bits;
    k->rlen = 0; k->q = 0; k->qh = 0; k->nq = 0; k->qcap = 0;
    nonblock(k->ev_w);
    v[0] = WKAPP_VERSION;
    v[1] = *(long *)GUI_CAPS & GUI_CAP_BLIT32 ? WC_BLIT32 : 0;
    v[2] = wk.sw; v[3] = wk.sh;
    csend(k, WE_WELCOME, v, 4, 0, 0);
    return 1;
}

static void conn_end(int c) {
    struct aconn *k;
    struct win *w;
    if (!(k = conn(c))) return;
    // its windows go, with nothing more said to it
    w = win_first();
    while (w) {
        if (w->used && w->kind == K_APP && A(w)->c == c) { A(w)->c = 0; win_close(w->id); }
        w = w->next;
    }
    uclose(k->ev_w); uclose(k->rec_r);
    if (k->aux_in >= 0) uclose(k->aux_in);
    if (k->aux_out >= 0) uclose(k->aux_out);
    if (k->child) uwait(k->pid);
    if (k->rb) wk_free(k->rb);
    if (k->q) wk_free(k->q);
    k->rb = 0; k->q = 0;
    k->used = 0;
}

static char drain[4096];
// Each pass of the desktop's loop (shell.c): every connection's records
// read and done; its windows' sizes followed; focus told.
void app_tick() {
    struct aconn *k;
    struct win *w;
    struct appw *a;
    int c, n, got, f, now, nw, nh;
    struct alay L;
    c = 1;
    while (c <= CONNS) {
        if ((k = conn(c))) {
            q_flush(k);
            if (k->aux_out >= 0) {
                n = uavail(k->aux_out);
                if (n < 0) { uclose(k->aux_out); k->aux_out = 0 - 1; }
                else if (n > 0) uread(k->aux_out, drain, n > 4096 ? 4096 : n);
            }
            got = 0;
            n = uavail(k->rec_r);
            while (n > 0 && got < 4 * RBUF) {
                if (n > RBUF - k->rlen) n = RBUF - k->rlen;
                if (n <= 0) { k->rlen = 0; break; }
                n = uread(k->rec_r, k->rb + k->rlen, n);
                if (n <= 0) break;
                k->rlen = k->rlen + n;
                got = got + n;
                records(c);
                if (!(k = conn(c))) break;
                n = uavail(k->rec_r);
            }
            if (k && n < 0) conn_end(c);
        }
        ++c;
    }
    if (!wins_open) return;
    f = wk_focus();
    now = __time();
    w = win_first();
    while (w) {
        if (w->used && w->kind == K_APP && (a = A(w))->c) {
            if ((w->id == f) != a->focused) {
                a->focused = w->id == f;
                if (wants(a, WM_FOCUS)) { ev[1] = a->focused; wsend(a, WE_FOCUS, 2); }
                if (!a->focused) app_unlock(w);
            }
            // a full-screen window stays the screen's size
            if (a->full && (w->w != wk.sw || w->h != wk.sh)) wk_place(w->id, 0, 0, wk.sw, wk.sh);
            win_layout(w, &L);
            nw = L.pw; nh = L.ph;
            if (nw != a->nw || nh != a->nh) { a->nw = nw; a->nh = nh; a->nat = now; }
            else if ((nw != a->cw || nh != a->ch) && now - a->nat >= AW_FOLLOW_MS) tell_size(w);
        }
        w = w->next;
    }
}

// ---- the window's hooks (tools.c) ------------------------------------------------------

// Draw what is damaged of the surface shown: a pixel a pixel, only the part
// inside the damage (the display reads no more of it than it draws), or the
// whole surface scaled to the client area. Outside the surface, black.
static void pane_draw(struct win *w, int ox, int oy, int cw, int ch, int sx, int sy);
void app_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct alay L;
    struct appw *a;
    a = A(w);
    layout(a, cw, ch, &L);
    // a frame of the program's alone: only the pane (a game's every frame)
    if (!d_damage_within(ox + L.px, oy + L.py, L.pw, L.ph)) draw_rows(a, cw, ch, &L, ox, oy, focused);
    pane_draw(w, ox + L.px, oy + L.py, L.pw, L.ph, wk_client_x(w) + L.px, wk_client_y(w) + L.py);
}

// the surface in the pane at (OX, OY), CW x CH; (SX, SY) the pane's place on the screen
static void pane_draw(struct win *w, int ox, int oy, int cw, int ch, int sx, int sy) {
    struct appw *a;
    struct asurf *s;
    int x0, y0, x1, y1, cx, cy;
    a = A(w);
    if (a->shown < 0 || !a->s[a->shown].ok) { d_rect(ox, oy, cw, ch, 0x000000); if (a->dlen) draw_list(a, ox, oy, cw, ch); return; }
    s = &a->s[a->shown];
    if (a->how == WP_SCALED) {
        if (s->fmt == 32) d_blit32(ox, oy, s->w, s->h, (char *)s->addr, s->pitch, cw, ch);
        else d_blit8(ox, oy, s->w, s->h, (char *)s->addr, s->pitch, (int *)s->pal, cw, ch);
        if (a->dlen) draw_list(a, ox, oy, cw, ch);
        return;
    }
    x0 = 0; y0 = 0;
    x1 = s->w < cw ? s->w : cw; y1 = s->h < ch ? s->h : ch;
    // only the damage, where only the damage is drawn
    if (wk_part) {
        cx = sx; cy = sy;
        if (wk_dmg_x0 - cx > x0) x0 = wk_dmg_x0 - cx;
        if (wk_dmg_y0 - cy > y0) y0 = wk_dmg_y0 - cy;
        if (wk_dmg_x1 - cx < x1) x1 = wk_dmg_x1 - cx;
        if (wk_dmg_y1 - cy < y1) y1 = wk_dmg_y1 - cy;
    }
    if (x1 > x0 && y1 > y0) {
        if (s->fmt == 32) d_blit32(ox + x0, oy + y0, x1 - x0, y1 - y0, (char *)(s->addr + y0 * s->pitch + x0 * 4), s->pitch, 0, 0);
        else d_blit8(ox + x0, oy + y0, x1 - x0, y1 - y0, (char *)(s->addr + y0 * s->pitch + x0), s->pitch, (int *)s->pal, x1 - x0, y1 - y0);
    }
    if (s->w < cw) d_rect(ox + s->w, oy, cw - s->w, ch, 0x000000);
    if (s->h < ch) d_rect(ox, oy + s->h, s->w < cw ? s->w : cw, ch - s->h, 0x000000);
    if (a->dlen) draw_list(a, ox, oy, cw, ch);
}

void app_drawn(struct win *w) {
    struct appw *a;
    a = A(w);
    if (a->readpend < 0 || !a->c) return;
    ev[1] = a->readpend;
    a->readpend = 0 - 1;
    wsend(a, WE_READ, 2);
}

static void wsend_widget(struct appw *a, int id, int what, int value, char *text) {
    ev[0] = a->wid; ev[1] = id; ev[2] = what; ev[3] = value;
    csend(conn(a->c), WE_WIDGET, ev, 4, text ? text : "", text ? ui_len(text) : 0);
}
static void set_scroll(struct appw *a, int which, int pos) {
    if (pos < 0 || pos == a->sb[which][2]) return;
    a->sb[which][2] = pos;
    ev[1] = which; ev[2] = pos;
    wsend(a, WE_SCROLL, 3);
    wk_invalidate(a->win, 0, 0, 0, 0);
}
// a press on the rows or the bars: 1 if it was theirs
static int rows_mouse(struct appw *a, int ev_, int x, int y, int cw, int ch, struct alay *L, int b) {
    struct awidget *d;
    int k, wx, ww, n, vx, hy, had;
    vx = L->px + L->pw; hy = L->py + L->ph;
    // a press held in the pane goes on being the pane's, wherever the pointer goes
    if (a->buttons && !ui_scroll_active() && ev_ != E_DOWN) return 0;
    // a scroll bar's thumb dragged, its arrow or track pressed (held: the kit presses again)
    if (ev_ == E_MOVE && ui_scroll_active()) {
        if (L->vb && (k = ui_scroll_drag(vx, L->py, y)) >= 0) { set_scroll(a, 0, k); return 1; }
        if (L->hb && (k = ui_scroll_drag(L->px, hy, x)) >= 0) { set_scroll(a, 1, k); return 1; }
        return 1;
    }
    if (ev_ == E_DOWN && L->vb && (k = ui_scroll_click(x, y, vx, L->py, L->ph, a->sb[0][0], a->sb[0][1], a->sb[0][2])) >= 0) { set_scroll(a, 0, k); return 1; }
    if (ev_ == E_DOWN && L->hb && (k = ui_hscroll_click(x, y, L->px, hy, L->pw, a->sb[1][0], a->sb[1][1], a->sb[1][2])) >= 0) { set_scroll(a, 1, k); return 1; }
    if (ev_ == E_UP && a->down_id) {
        k = widget_at(a, cw, L, x, y);
        if (k >= 0 && a->wd[k].id == a->down_id && !(a->wd[k].flags & WWF_GREY)) wsend_widget(a, a->down_id, WV_PRESS, 0, 0);
        a->down_id = 0;
        wk_invalidate(a->win, 0, 0, 0, 0);
        return 1;
    }
    if (x >= L->px && x < L->px + L->pw && y >= L->py && y < L->py + L->ph) return 0;
    if (ev_ != E_DOWN) return ev_ != E_MOVE;
    if ((k = widget_at(a, cw, L, x, y)) < 0) return 1;
    d = &a->wd[k];
    had = a->kfocus;
    if (d->kind != WW_FIELD) a->kfocus = 0;
    wplace(a, cw, k, &wx, &ww);
    if (d->kind == WW_BUTTON && !(d->flags & WWF_GREY)) a->down_id = d->id;
    else if (d->kind == WW_FIELD) {
        a->kfocus = d->id;
        d->caret = ui_field_hit(x, wx, ww, d->text, d->caret);
        if (had != d->id) wsend_widget(a, d->id, WV_FOCUS, 0, 0);
    } else if (d->kind == WW_TABS) {
        if (x >= wx + ww - 50 && x < wx + ww - 28) wsend_widget(a, d->id, WV_TABNEW, 0, 0);
        else if (x >= wx + ww - 25) wsend_widget(a, d->id, WV_TABCLOSE, d->value, 0);
        else {
            n = tabs_of(d);
            k = ui_tab_hit(x, y, wx, L->ry[d->row] + 1, tablabels, n);
            if (k >= 0 && b == 1) wsend_widget(a, d->id, WV_TABCLOSE, k, 0);
            else if (k >= 0) { d->value = k; wsend_widget(a, d->id, WV_TAB, k, 0); }
        }
    }
    wk_invalidate(a->win, 0, 0, 0, 0);
    return 1;
}

void app_mouse(struct win *w, int ev_, int x, int y, int cw, int ch) {
    struct appw *a;
    struct alay L;
    int b;
    a = A(w);
    if (!a->c) return;
    // its form dialog is open: the input is the form's
    if (a->form && wk_alive(a->form)) { if (ev_ == E_DOWN) win_raise(a->form); return; }
    b = wm_button & 7;
    layout(a, cw, ch, &L);
    if (ev_ != E_WHEEL && rows_mouse(a, ev_, x, y, cw, ch, &L, b)) return;
    // the pane: a press there takes the keys back from a field
    if (ev_ == E_DOWN && a->kfocus) { a->kfocus = 0; wk_invalidate(a->win, 0, 0, 0, 0); }
    if (ev_ != E_WHEEL) { x = x - L.px; y = y - L.py; }
    cw = L.pw; ch = L.ph;
    if (ev_ == E_WHEEL) {
        if (wants(a, WM_WHEEL)) { ev[1] = a->mx; ev[2] = a->my; ev[3] = y; ev[4] = wk.mods; wsend(a, WE_WHEEL, 5); }
        return;
    }
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= cw) x = cw - 1;
    if (y >= ch) y = ch - 1;
    a->mx = x; a->my = y;
    ev[2] = x; ev[3] = y; ev[4] = b; ev[6] = wk.mods;
    if (ev_ == E_DOWN) { a->buttons = a->buttons | (1 << b); ev[1] = WK_MDOWN; }
    else if (ev_ == E_UP) { if (!(a->buttons & (1 << b))) return; a->buttons = a->buttons & ~(1 << b); ev[1] = WK_MUP; }
    else if (ev_ == E_MOVE) { if (!wants(a, WM_MOVE)) return; ev[1] = WK_MMOVE; ev[4] = 0; }
    else if (ev_ == E_DBL) { if (!wants(a, WM_DOUBLE)) return; ev[1] = WK_MDOUBLE; }
    else return;
    if (ev_ != E_MOVE && !wants(a, WM_BUTTONS)) return;
    ev[5] = a->buttons;
    wsend(a, WE_MOUSE, 7);
}

void app_key(struct win *w, int code, int ch, int mods) {
    struct appw *a;
    struct awidget *d;
    int k;
    a = A(w);
    if (!a->c) return;
    if (a->form && wk_alive(a->form)) { win_raise(a->form); return; }
    if (a->kfocus) {
        k = 0;
        while (k < a->nwd && a->wd[k].id != a->kfocus) ++k;
        if (k >= a->nwd) a->kfocus = 0;
        else {
            d = &a->wd[k];
            if (code == KEY_ENTER || ch == 13 || ch == 10) { a->kfocus = 0; wsend_widget(a, d->id, WV_ENTER, 0, d->text); }
            else if (code == KEY_ESC) { a->kfocus = 0; wsend_widget(a, d->id, WV_ESCAPE, 0, d->text); }
            else if (code == KEY_TAB) a->kfocus = 0;
            else ui_field_key(d->text, AW_WTEXT - 1, &d->caret, code, ch, mods);
            wk_invalidate(a->win, 0, 0, 0, 0);
            return;
        }
    }
    if (!wants(a, WM_KEYS)) return;
    ev[1] = 1; ev[2] = code; ev[3] = ch; ev[4] = mods;
    wsend(a, WE_KEY, 5);
}
void app_keyup(struct win *w, int code, int ch, int mods) {
    struct appw *a;
    a = A(w);
    if (!a->c || a->kfocus || !wants(a, WM_KEYUP)) return;
    ev[1] = 0; ev[2] = code; ev[3] = ch; ev[4] = mods;
    wsend(a, WE_KEY, 5);
}
void app_command(struct win *w, int menu, int item) {
    struct appw *a;
    a = A(w);
    if (!a->c) return;
    ev[1] = menu; ev[2] = item;
    wsend(a, WE_MENU, 3);
}

// its close box: the program's to answer if it asked (WM_CLOSE), else it is ended
int app_ask(struct win *w) {
    struct appw *a;
    struct aconn *k;
    a = A(w);
    if (!(k = conn(a->c))) return 1;
    if (k->mask & WM_CLOSE) { wsend(a, WE_CLOSE, 1); return 0; }
    ukill(k->pid, SIGTERM);
    return 1;
}
void app_close(struct win *w) {
    struct appw *a;
    a = A(w);
    app_unlock(w);
    if (a->form && wk_alive(a->form)) { wk_close(a->form); a->form = 0; }
    if (a->dl) { wk_free(a->dl); a->dl = 0; a->dlen = 0; }
    if (wins_open > 0) --wins_open;
    if (a->c && !a->byprog) wsend(a, WE_GONE, 1);
    a->c = 0;
}
// a kit dialog it asked for, answered: its text with it (an input box's, the file box's path)
void app_answer(struct win *w, int dialog, int result) {
    struct appw *a;
    char *t;
    a = A(w);
    if (!a->c) return;
    t = a->dkind == WD_INPUT || a->dkind == WD_FILE ? (result ? a->dbuf : "") : "";
    ev[0] = a->wid; ev[1] = dialog; ev[2] = result;
    csend(conn(a->c), WE_DIALOG, ev, 3, t, ui_len(t));
    a->dkind = 0;
}

// its timer (id 2): a throbber turns
void app_fast(struct win *w) {
    struct alay L;
    win_layout(w, &L);
    if (L.rh[0] + L.rh[1]) wk_invalidate(w->id, 0, 0, wk_client_w(w), L.rh[0] + L.rh[1]);
    if (L.rh[2] + L.rh[3]) wk_invalidate(w->id, 0, L.ry[2], wk_client_w(w), L.rh[2] + L.rh[3]);
}

int app_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct appw *a;
    struct alay L;
    int k;
    a = A(w);
    if (a->lock && a->c) return PTR_LOCK;
    layout(a, cw, ch, &L);
    if (x >= L.px && x < L.px + L.pw && y >= L.py && y < L.py + L.ph) return a->pointer;
    k = widget_at(a, cw, &L, x, y);
    if (k >= 0 && a->wd[k].kind == WW_FIELD) return PTR_TEXT;
    return PTR_ARROW;
}

// ---- the mouse locked to a window (term.c's lock: term_lock_event) -------------------
static int lk_app;                 // the window the mouse is locked to here, or 0
int app_lock_ok(struct win *w) { return w && w->kind == K_APP && A(w)->c && A(w)->lock && !wk_modal() && !wk_menu_open(); }
void app_lock_take(struct win *w) { lk_app = w->id; }
int app_locked() { return lk_app; }
void app_unlock(struct win *w) {
    struct appw *a;
    int b;
    if (!lk_app || !w || w->id != lk_app) return;
    a = A(w);
    b = 0;
    while (b < 3) {
        if (a->buttons & (1 << b)) { ev[1] = WK_MUP; ev[2] = a->mx; ev[3] = a->my; ev[4] = b; ev[5] = 0; ev[6] = 0; wsend(a, WE_MOUSE, 7); }
        ++b;
    }
    a->buttons = 0;
    lk_app = 0;
    desk_unlock();
}
// an event while it is locked: the motion, and the buttons at the place kept
void app_lock_ev(struct win *w, int type, int dx, int dy, int button) {
    struct appw *a;
    int cw, ch;
    a = A(w);
    if (type == GUI_EV_REL) {
        cw = a->cw; ch = a->ch;
        a->mx = a->mx + dx; a->my = a->my + dy;
        if (a->mx < 0) a->mx = 0;
        if (a->my < 0) a->my = 0;
        if (a->mx >= cw) a->mx = cw - 1;
        if (a->my >= ch) a->my = ch - 1;
        if (dx || dy) { ev[1] = dx; ev[2] = dy; ev[3] = a->buttons; wsend(a, WE_REL, 4); }
        return;
    }
    if (type == GUI_EV_DOWN || type == GUI_EV_UP) {
        if (type == GUI_EV_DOWN) a->buttons = a->buttons | (1 << button);
        else if (!(a->buttons & (1 << button))) return;
        else a->buttons = a->buttons & ~(1 << button);
        ev[1] = type == GUI_EV_DOWN ? WK_MDOWN : WK_MUP; ev[2] = a->mx; ev[3] = a->my; ev[4] = button; ev[5] = a->buttons; ev[6] = wk.mods;
        wsend(a, WE_MOUSE, 7);
    }
}
