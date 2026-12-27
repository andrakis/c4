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
int __c4ix_sys(int num, int a, int b, int c);

struct aconn {
    int used, pid, ev_w, rec_r;   // its process; our ends: the events we write, the records we read
    int aux_in, aux_out;          // the pipes it had from a window of its own: kept, its output dropped
    int child;                    // the desktop started it: reaped here
    int mask, bits;               // the events it asked for; its word (32 or 64)
    char *rb; int rlen;           // its records read, not yet whole
    char *q; int qh, nq, qcap;    // ours, with no room in its pipe yet
};
static struct aconn conns[CONNS];

struct asurf { int addr, w, h, pitch, fmt, pal, ok; };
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
};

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
    if (sizeof(int) == 8 && (v & 0x80000000)) v = v - 0x80000000 - 0x80000000;
    return v;
}
// an address from its two halves; 0 for one this desktop's word cannot hold
static int addr2(int lo, int hi) {
    if (sizeof(int) == 8) return (lo & 0xffffffff) | ((hi << 16) << 16);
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

// the client area's size, and the window's frame around it
static void chrome(struct win *w, int *fw, int *fh) {
    *fw = w->w - wk_client_w(w);
    *fh = w->h - wk_client_h(w);
}

static void tell_size(struct win *w) {
    struct appw *a;
    a = A(w);
    a->cw = wk_client_w(w); a->ch = wk_client_h(w);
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
// its pages readable in the desktop's space, at the same address, since user
// addresses are the machine's. plan-procspace changes that: the desktop's
// address for them will be what this answers. 0: not lent.
static int app_lend(int pid, int addr, int n) {
    if (!addr || n <= 0) return 0;
    return umapfrom(addr, n) == 0 ? addr : 0;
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
    int sid, addr, pal, bpp, n;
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
    if (s->fmt == 32 && !(*(int *)GUI_CAPS & GUI_CAP_BLIT32)) return;
    n = s->pitch * (s->h - 1) + s->w * bpp;
    if (!(s->addr = app_lend(k->pid, addr, n))) return;
    s->pal = 0;
    if (s->fmt == 8) {
        // its palette's words are its own: 4 bytes a 32-bit program's
        if (!(s->pal = app_lend(k->pid, pal, 256 * (k->bits / 8)))) return;
        if (k->bits == 32 && sizeof(int) == 8) s->pal = s->pal | 1;   // BLIT8's flag (plan-compat32)
        if ((s->pal & ~1) & (k->bits / 8 - 1)) return;
    }
    s->ok = 1;
    if (a->shown == sid) wk_invalidate(a->win, 0, 0, 0, 0);
}

// R: the record, LEN its bytes: win, sid, how, n, then n rectangles
static void rec_present(struct win *w, char *r, int len) {
    struct appw *a;
    struct asurf *s;
    int sid, n, i, x, y, rw, rh, first, nv, v[4];
    a = A(w);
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
    if (first || a->how == WP_SCALED || n == 0) {
        if (first) wk_invalidate(a->win, 0, 0, 0, 0);
        else if (a->how == WP_SCALED) wk_invalidate_covered(a->win, 0, 0, a->cw, a->ch);
        else wk_invalidate_covered(a->win, 0, 0, s->w < a->cw ? s->w : a->cw, s->h < a->ch ? s->h : a->ch);
    } else {
        i = 0;
        while (i < n) {
            x = get32(r + 24 + 16 * i); y = get32(r + 28 + 16 * i); rw = get32(r + 32 + 16 * i); rh = get32(r + 36 + 16 * i);
            if (x < 0) { rw = rw + x; x = 0; }
            if (y < 0) { rh = rh + y; y = 0; }
            if (x + rw > s->w) rw = s->w - x;
            if (y + rh > s->h) rh = s->h - y;
            if (rw > 0 && rh > 0) {
                if (n == 1) wk_invalidate_covered(a->win, x, y, rw, rh);
                else wk_invalidate(a->win, x, y, rw, rh);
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
    if (op == WA_HELLO) { k->bits = v[1] == 32 ? 32 : v[1] == 64 ? 64 : sizeof(int) * 8; return; }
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
    int c, e[2], r[2], ok, v[4];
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
    k->mask = WM_DEFAULT; k->bits = sizeof(int) * 8;
    k->rlen = 0; k->q = 0; k->qh = 0; k->nq = 0; k->qcap = 0;
    nonblock(k->ev_w);
    v[0] = WKAPP_VERSION;
    v[1] = *(int *)GUI_CAPS & GUI_CAP_BLIT32 ? WC_BLIT32 : 0;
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
            nw = wk_client_w(w); nh = wk_client_h(w);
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
void app_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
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
        cx = wk_client_x(w); cy = wk_client_y(w);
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

void app_mouse(struct win *w, int ev_, int x, int y, int cw, int ch) {
    struct appw *a;
    int b;
    a = A(w);
    if (!a->c) return;
    b = wm_button & 7;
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
    a = A(w);
    if (!a->c || !wants(a, WM_KEYS)) return;
    ev[1] = 1; ev[2] = code; ev[3] = ch; ev[4] = mods;
    wsend(a, WE_KEY, 5);
}
void app_keyup(struct win *w, int code, int ch, int mods) {
    struct appw *a;
    a = A(w);
    if (!a->c || !wants(a, WM_KEYUP)) return;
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
    if (a->dl) { wk_free(a->dl); a->dl = 0; a->dlen = 0; }
    if (wins_open > 0) --wins_open;
    if (a->c && !a->byprog) wsend(a, WE_GONE, 1);
    a->c = 0;
}
int app_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct appw *a;
    a = A(w);
    if (a->lock && a->c) return PTR_LOCK;
    return a->pointer;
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
        wk_size(w->id, &cw, &ch);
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
