// wmcore.c -- the window kit's window manager. docs/grin-plan.md 3.5.
//
// The windows: a list in the order they opened, and through the same
// nodes a z-order, bottom first. Focus is the topmost window showing; a
// dialog on top keeps the input to itself. The mouse drags title bars and
// sizes windows, menu bars open drop-downs, and everything else is handed
// to the window's class, in its client area's coordinates. The shell
// draws what lies under and over the windows (struct wk_shell).

#include "wkwin.h"
#include "wkgui.h"

static struct wk_shell *shell;
static struct win *first;
static struct win *zbot, *ztop;
static int next_id;
static int drag, drag_dx, drag_dy;        // a window's number while its title bar is dragged
static int sizing, size_edges, size_w0, size_h0, size_x0, size_y0, size_wx, size_wy;
static int down_win, down_t, down_x, down_y;   // for double clicks
// a press on a scroll bar's arrow or track (ui_scroll_repeat), pressed
// again while the button is held: after REP_WAIT, every REP_MS
enum { REP_WAIT = 400, REP_MS = 50 };
static int rep_win, rep_x, rep_y, rep_b, rep_next;
static int menu_win, menu_idx, menu_hot;  // an open drop-down: its window, menu (-1 the
                                          // system menu, M_POPUP a pop-up's), hot item
static char **pop_items;                  // a pop-up menu's items (wk_popup), and where it is
static int pop_x, pop_y;
enum { M_POPUP = 0 - 2 };
static int ptr_shape;
static char *clip_text;
static int clip_n;

enum { MIN_W = 220, MIN_H = 140, DROP_W = 160 };

int wk_now() { return __time(); }

// ---- the list -------------------------------------------------------------------

struct win *win_get(int i) {
    struct win *w;
    if (i <= 0) return 0;
    w = first;
    while (w) { if (w->id == i && w->used) return w; w = w->next; }
    return 0;
}
int win_index(struct win *w) { return w ? w->id : 0 - 1; }
struct win *win_first() { return first; }

int wk_alive(int i) { return win_get(i) != 0; }
void *wk_state(int i) { struct win *w; w = win_get(i); return w ? w->st : 0; }
struct wk_class *wk_class_of(int i) { struct win *w; w = win_get(i); return w ? w->cls : 0; }
char *wk_get_title(int i) { struct win *w; w = win_get(i); return w ? w->title : ""; }

int wk_find(struct wk_class *c) {
    struct win *w;
    w = first;
    while (w) { if (w->used && w->cls == c) return w->id; w = w->next; }
    return 0;
}

int wk_next(int i) {
    struct win *w;
    w = first;
    if (i > 0) {
        while (w && w->id != i) w = w->next;
        if (w) w = w->next;
    }
    while (w && !w->used) w = w->next;
    return w ? w->id : 0;
}

int wk_client_x(struct win *w) { return w->full ? w->x : w->x + BORDER; }
static int menu_h(struct win *w) { return w->nmenus ? MENU_H : 0; }
int wk_client_y(struct win *w) { return w->full ? w->y : w->y + BORDER + TITLE_H + 1 + menu_h(w); }
int wk_client_w(struct win *w) { return w->full ? w->w : w->w - 2 * BORDER; }
int wk_client_h(struct win *w) { return w->full ? w->h : w->h - (wk_client_y(w) - w->y) - BORDER; }
// what a point on a window is: its look's answer, or all client on the whole screen
static int hit_at(struct win *w, int x, int y) { return w->full ? HT_CLIENT : wk_look()->hit(w, x, y); }

void wk_size(int i, int *cw, int *ch) {
    struct win *w;
    if (!(w = win_get(i))) { *cw = 0; *ch = 0; return; }
    *cw = wk_client_w(w); *ch = wk_client_h(w);
}

static void z_unlink(struct win *w) {
    if (w->below) w->below->above = w->above; else if (zbot == w) zbot = w->above;
    if (w->above) w->above->below = w->below; else if (ztop == w) ztop = w->below;
    w->above = 0; w->below = 0;
}

void wk_raise(int i) {
    struct win *w;
    if (!(w = win_get(i))) return;
    if (ztop != w) {
        z_unlink(w);
        w->below = ztop;
        if (ztop) ztop->above = w; else zbot = w;
        ztop = w;
    }
    w->min = 0;
    wk_full = 1;
}

// The topmost window that is showing, or 0.
static struct win *focus() {
    struct win *w;
    w = ztop;
    while (w && w->min) w = w->below;
    return w;
}
int wk_focus() { struct win *f; f = focus(); return f ? f->id : 0; }

int wk_modal() {
    struct win *f;
    f = focus();
    return f && f->dialog ? f->id : 0;
}

// The windows closed since the last pass, freed.
static void sweep() {
    struct win *w, *p, *n;
    p = 0; w = first;
    while (w) {
        n = w->next;
        if (!w->used) {
            if (p) p->next = n; else first = n;
            wk_free(w->st); wk_free((char *)w);
        } else p = w;
        w = n;
    }
}

// Opens a window, or answers -1 when there is no memory for one.
int wk_open(struct wk_class *c, char *title, int w, int h, int flags, char *arg) {
    int slot, size;
    struct win *p, *q;
    if (!next_id) next_id = 1;
    if (!(p = (struct win *)wk_alloc(sizeof(struct win)))) return 0 - 1;
    size = c->size > 0 ? c->size : 16;
    if (!(p->st = wk_alloc(size))) { wk_free((char *)p); return 0 - 1; }
    // it cascades from the first place no open window holds
    slot = 0; q = first;
    while (q) { if (q->used && q->slot == slot) { ++slot; q = first; } else q = q->next; }
    p->slot = slot;
    p->id = next_id; ++next_id;
    if (!first) first = p;
    else { q = first; while (q->next) q = q->next; q->next = p; }
    p->cls = c; p->kind = c->kind;
    p->used = 1; p->resizable = !(flags & WK_FIXED); p->dialog = (flags & WK_DIALOG) != 0;
    p->owner = 0; p->action = 0;
    p->w = w; p->h = h;
    if (flags & WK_CENTER) { p->x = (wk.sw - w) / 2; p->y = (wk.sh - h) / 2 - 40; }
    else {
        p->x = wk.ax + 100 + (slot % 10) * 24 + (slot / 10) * 12; p->y = wk.ay + 20 + (slot % 10) * 22;
        if (p->x + w > wk.sw) p->x = wk.sw - w;
        if (p->x < 0) p->x = 0;
        if (p->y + h > wk.ay + wk.ah) p->y = wk.ay + wk.ah - h;
        if (p->y < 0) p->y = 0;
    }
    ui_ncpy(p->title, title, 48);
    wk_raise(p->id);
    if (c->open) c->open(p->id, arg);
    return p->id;
}

void wk_title(int i, char *s) {
    struct win *w;
    if (!(w = win_get(i))) return;
    ui_ncpy(w->title, s, 48);
    wk_full = 1;
}

void wk_menu(int i, struct wk_menu *m, int n) {
    struct win *w;
    if (!(w = win_get(i))) return;
    w->menus = m; w->nmenus = n;
}

static int drop_h(char **items);
// an item with a shortcut after a tab
static int ui_has_tab(char *s) { while (*s) { if (*s == 9) return 1; ++s; } return 0; }
static int drop_w(char **items);

// A pop-up menu at (x, y) in window I's client area, kept on the screen:
// drawn and chosen from as a drop-down is, the item chosen reaching the
// window's command hook as WK_CMD(WK_POPUP, item).
void wk_popup(int i, int x, int y, char **items) {
    struct win *w;
    int h;
    if (!(w = win_get(i)) || !items || !items[0]) return;
    pop_items = items;
    pop_x = wk_client_x(w) + x; pop_y = wk_client_y(w) + y;
    h = drop_h(items);
    if (pop_x + drop_w(items) > wk.sw) pop_x = wk.sw - drop_w(items);
    if (pop_y + h > wk.sh) pop_y = pop_y - h;
    if (pop_y < 0) pop_y = 0;
    if (pop_x < 0) pop_x = 0;
    menu_win = i; menu_idx = M_POPUP; menu_hot = 0 - 1;
    wk_full = 1;
}

void wk_place(int i, int x, int y, int ww, int hh) {
    struct win *w;
    if (!(w = win_get(i))) return;
    w->x = x; w->y = y; w->w = ww; w->h = hh;
    wk_full = 1;
}

// On the whole screen, over the taskbar, with no frame, title or menu bar
// (an app window's WA_FULL, a game's): back where it was on 0.
void wk_fullscreen(int i, int on) {
    struct win *w;
    if (!(w = win_get(i)) || w->dialog || (on != 0) == (w->full != 0)) return;
    if (on) {
        w->fx = w->x; w->fy = w->y; w->fw = w->w; w->fh = w->h;
        w->x = 0; w->y = 0; w->w = wk.sw; w->h = wk.sh; w->full = 1;
        wk_raise(i);
    } else { w->x = w->fx; w->y = w->fy; w->w = w->fw; w->h = w->fh; w->full = 0; }
    wk_full = 1;
}

void wk_close(int i) {
    struct win *w;
    if (!(w = win_get(i))) return;
    if (w->cls->destroy) w->cls->destroy(i);
    w->used = 0;
    z_unlink(w);
    if (drag == i) drag = 0;
    if (sizing == i) sizing = 0;
    if (menu_win == i) menu_win = 0;
    wk_full = 1;
}

void wk_ask_close(int i) {
    struct win *w;
    if (!(w = win_get(i))) return;
    if (w->dialog) { wk_dialog_answer(w, 0); return; }
    if (w->cls->close && !w->cls->close(i)) return;
    wk_close(i);
}

void wk_close_all() {
    struct win *w;
    w = first;
    while (w) { if (w->used) wk_close(w->id); w = w->next; }
    sweep();
}

// A window's own contents changed (or a part of them); nothing else did.
void wk_invalidate(int i, int x, int y, int ww, int hh) {
    struct win *w;
    if (!(w = win_get(i)) || w->min) return;
    if (ww <= 0) wk_dirty_rect(w->x, w->y, w->w, w->h);
    else wk_dirty_rect(wk_client_x(w) + x, wk_client_y(w) + y, ww, hh);
}

// ... and a part of them that its draw paints whole: a program's frame,
// which in a game is every frame. When that is all the damage at the
// next redraw (redraw_part), the window's own draw and the windows above
// it make the picture there: the desktop, the windows under it and its
// own frame are covered, and are not drawn. One part, the latest: two
// windows' frames make damage that is in neither, and all is drawn.
static int cover_win, cover_x, cover_y, cover_w, cover_h;
void wk_invalidate_covered(int i, int x, int y, int ww, int hh) {
    if (ww <= 0 || hh <= 0) { wk_invalidate(i, 0, 0, 0, 0); return; }
    cover_win = i; cover_x = x; cover_y = y; cover_w = ww; cover_h = hh;
    wk_invalidate(i, x, y, ww, hh);
}

// A dialog's answer: to the window that asked, raised first, or to the
// shell when no window did. An owner closed meanwhile hears nothing.
void wk_answer_owner(int owner, int dialog, int result) {
    struct win *o;
    if (owner <= 0) { if (shell && shell->answer) shell->answer(dialog, result); return; }
    if (!(o = win_get(owner))) return;
    wk_raise(owner);
    if (o->cls->answer) o->cls->answer(owner, dialog, result);
}

// ---- timers ---------------------------------------------------------------------

int wk_timer(int i, int id, int ms) {
    struct win *w;
    int k, f;
    if (!(w = win_get(i))) return 0;
    f = 0 - 1;
    k = 0;
    while (k < WK_TIMERS) {
        if (w->tms[k] && w->tid[k] == id) break;
        if (!w->tms[k] && f < 0) f = k;
        ++k;
    }
    if (k == WK_TIMERS) { if (!ms) return 1; if (f < 0) return 0; k = f; }
    w->tid[k] = id; w->tms[k] = ms > 0 ? ms : 0;
    w->tnext[k] = wk_now() + ms;
    return 1;
}

static void timers() {
    struct win *w;
    int k, now;
    now = wk_now();
    w = first;
    while (w) {
        k = 0;
        while (w->used && k < WK_TIMERS) {
            if (w->tms[k] && now - w->tnext[k] >= 0) {
                w->tnext[k] = w->tnext[k] + w->tms[k];
                if (now - w->tnext[k] >= 0) w->tnext[k] = now + w->tms[k];   // fallen behind
                if (w->cls->timer) w->cls->timer(w->id, w->tid[k]);
            }
            ++k;
        }
        w = w->next;
    }
}

int wk_next_timer() {
    struct win *w;
    int k, d, best, now;
    now = wk_now();
    best = 0 - 1;
    w = first;
    while (w) {
        k = 0;
        while (w->used && k < WK_TIMERS) {
            if (w->tms[k]) {
                d = w->tnext[k] - now;
                if (d < 0) d = 0;
                if (best < 0 || d < best) best = d;
            }
            ++k;
        }
        w = w->next;
    }
    if (rep_win) {
        d = rep_next - now;
        if (d < 0) d = 0;
        if (best < 0 || d < best) best = d;
    }
    return best;
}

// ---- the clipboard ----------------------------------------------------------------

struct wk_clip_host wk_clip_host;
static int clip_keep(char *s, int n) {
    char *t;
    if (n < 0) n = 0;
    if (!(t = wk_alloc(n + 1))) return 0;
    memcpy(t, s, n);
    t[n] = 0;
    if (clip_text) wk_free(clip_text);
    clip_text = t; clip_n = n;
    return 1;
}
int wk_clip_set(char *s, int n) {
    if (!clip_keep(s, n)) return 0;
    if (wk_clip_host.push) wk_clip_host.push(clip_text, clip_n);
    return 1;
}
char *wk_clip_get(int *n) {
    char *h;
    int hn;
    if (wk_clip_host.pull && wk_clip_host.pull(&h, &hn)) clip_keep(h, hn);
    *n = clip_text ? clip_n : 0;
    return clip_text ? clip_text : "";
}

// ---- menus ------------------------------------------------------------------------

static char *sys_items[6] = { "Restore", "Minimize", "Maximize", "-", "Close", 0 };
static char *sys_dlg_items[2] = { "Close", 0 };
enum { SYS_RESTORE = 0, SYS_MIN = 1, SYS_MAX = 2, SYS_CLOSE = 4 };

int wk_menu_w(struct win *w, int k) { return ui_len(w->menus[k].title) * 7 + 12; }
int wk_menu_x(struct win *w, int k) {
    int x, j;
    x = wk_client_x(w) + 4;
    j = 0;
    while (j < k) { x = x + wk_menu_w(w, j); ++j; }
    return x;
}

static int count_items(char **items) { int n; n = 0; while (items[n]) ++n; return n; }

static char **drop_items(struct win *w) {
    if (menu_idx == M_POPUP) return pop_items;
    if (menu_idx < 0) return w->dialog ? sys_dlg_items : sys_items;
    return w->menus[menu_idx].items;
}
static int drop_h(char **items) {
    int k, mh;
    mh = 6;
    k = 0; while (items[k]) { if (items[k][0] == '-') mh = mh + 8; else mh = mh + 20; ++k; }
    return mh;
}
// A column's width: DROP_W, or the widest item's (text widths are guesses,
// six pixels a letter, as elsewhere), the check mark's room and a margin
static int drop_w(char **items) {
    int k, n, w;
    w = DROP_W;
    k = 0;
    while (items[k]) {
        n = ui_len(items[k]);
        if (items[k][0] == WK_GREY) --n;
        if (items[k][0] == WK_CHECKED || (items[k][0] == WK_GREY && items[k][1] == WK_CHECKED)) --n;
        if (n * 6 + 34 + (ui_has_tab(items[k]) ? 24 : 0) > w) w = n * 6 + 34 + (ui_has_tab(items[k]) ? 24 : 0);
        ++k;
    }
    return w > wk.sw ? wk.sw : w;
}
// A drop-down taller than the screen below its top breaks into columns, as
// 3.1's long menus did: item k's column and its top, from the drop-down's
// top y; *cols, the columns, and *tall, the tallest one's height
static int drop_lay(char **items, int y, int k, int *iy, int *cols, int *tall) {
    int i, c, cy, h, limit, at;
    limit = wk.sh - y - 3;
    if (limit < 40) limit = 40;
    c = 0; cy = 3; *tall = 6; at = 0;
    i = 0;
    while (items[i]) {
        h = items[i][0] == '-' ? 8 : 20;
        if (cy + h > limit && cy > 3) { c = c + 1; cy = 3; }
        if (i == k) { at = c; *iy = y + cy; }
        cy = cy + h;
        if (cy + 3 > *tall) *tall = cy + 3;
        ++i;
    }
    *cols = c + 1;
    return at;
}
// A minimised window's control menu opens over its icon.
static int drop_y(struct win *w);
static int drop_x(struct win *w) {
    int x, y, k, cw;
    if (menu_idx == M_POPUP) return pop_x;
    if (menu_idx < 0 && w->min && wk_icons_on) {
        wk_icon_xy(w, &x, &y);
        return x + DROP_W > wk.sw ? wk.sw - DROP_W : x;
    }
    if (menu_idx < 0) return w->x + BORDER;
    // a menu bar's: kept on the screen, its columns and all
    x = wk_menu_x(w, menu_idx);
    drop_lay(drop_items(w), drop_y(w), 0 - 1, &y, &k, &cw);
    cw = drop_w(drop_items(w)) * k;
    if (x + cw > wk.sw) x = wk.sw - cw;
    return x < 0 ? 0 : x;
}
static int drop_y(struct win *w) {
    int x, y;
    if (menu_idx == M_POPUP) return pop_y;
    if (menu_idx < 0 && w->min && wk_icons_on) {
        wk_icon_xy(w, &x, &y);
        y = y - drop_h(drop_items(w));
        return y < 0 ? 0 : y;
    }
    return menu_idx < 0 ? w->y + BORDER + TITLE_H + 1 : w->y + BORDER + TITLE_H + 1 + MENU_H;
}

// the check mark left of a WK_CHECKED item
static void check_mark(int x, int y, int rgb) {
    int k;
    k = 0;
    while (k < 7) { gui_rect(x + k, y + (k < 2 ? 3 + k : 7 - k), 2, 2, rgb); ++k; }
}

static void draw_dropdown() {
    struct win *w;
    char **items;
    char *s;
    int n, x, y, k, iy, mh, dw, cols, cx, grey, ink, t;
    if (!(w = win_get(menu_win))) return;
    items = drop_items(w);
    n = count_items(items);
    x = drop_x(w); y = drop_y(w);
    dw = drop_w(items);
    drop_lay(items, y, 0 - 1, &iy, &cols, &mh);
    gui_rect(x, y, dw * cols, mh, C_FACE);
    d_bevel(x, y, dw * cols, mh, B_RAISED);
    k = 0;
    while (k < n) {
        cx = x + drop_lay(items, y, k, &iy, &cols, &mh) * dw;
        if (items[k][0] == '-') { gui_rect(cx + 3, iy + 3, dw - 6, 1, C_SHADOW); gui_rect(cx + 3, iy + 4, dw - 6, 1, C_LIGHT); }
        else {
            s = items[k];
            grey = s[0] == WK_GREY;
            if (grey) ++s;
            ink = grey ? C_SHADOW : k == menu_hot ? C_WHITE : C_DARK;
            if (k == menu_hot && !grey) gui_rect(cx + 3, iy, dw - 6, 20, C_SEL);
            if (s[0] == WK_CHECKED) { check_mark(cx + 7, iy + 5, ink); ++s; }
            // a shortcut after a tab: at the right
            t = 0;
            while (s[t] && s[t] != 9) ++t;
            d_textn(cx + 20, iy + 4, ink, 11, F_SANS, 0, s, t);
            if (s[t] == 9) d_text(cx + dw - 10 - ui_len(s + t + 1) * 6, iy + 4, ink, F_SANS, s + t + 1);
        }
        ++k;
    }
}

// Which item of the open drop-down is at (x, y), or -1.
static int dropdown_hit(int px, int py) {
    struct win *w;
    char **items;
    int n, x, y, k, iy, dw, cx, cols, mh;
    if (!(w = win_get(menu_win))) return 0 - 1;
    items = drop_items(w);
    n = count_items(items);
    x = drop_x(w); y = drop_y(w);
    dw = drop_w(items);
    k = 0;
    while (k < n) {
        cx = x + drop_lay(items, y, k, &iy, &cols, &mh) * dw;
        if (items[k][0] != '-' && items[k][0] != WK_GREY && px >= cx && px < cx + dw && py >= iy && py < iy + 20) return k;
        ++k;
    }
    return 0 - 1;
}

static void toggle_max(struct win *w) {
    if (w->full) return;
    if (!w->max) {
        w->rx = w->x; w->ry = w->y; w->rw = w->w; w->rh = w->h;
        w->x = wk.ax; w->y = wk.ay; w->w = wk.aw; w->h = wk.ah; w->max = 1;
    } else {
        w->x = w->rx; w->y = w->ry; w->w = w->rw; w->h = w->rh; w->max = 0;
    }
    wk_full = 1;
}

static void minimise(struct win *w) {
    w->min = 1;
    if (wk_icons_on) { wk_icon_place(w); wk_icon_sel = w->id; }
    wk_full = 1;
}
void wk_minimize(int i) { struct win *w; if ((w = win_get(i)) && !w->dialog) minimise(w); }

// (a minimised window's menu is its icon's: Restore brings it back as it
// was, maximised or not, and Maximize brings it back maximised)
static void sys_command(struct win *w, int k) {
    if (w->dialog || k == SYS_CLOSE) { wk_ask_close(w->id); return; }
    if (w->min && k == SYS_RESTORE) { wk_raise(w->id); return; }
    if (w->min && k == SYS_MAX) wk_raise(w->id);
    if (k == SYS_RESTORE && w->max) toggle_max(w);
    else if (k == SYS_MAX && !w->max) toggle_max(w);
    else if (k == SYS_MIN && !w->min) minimise(w);
}

// ---- drawing the scene --------------------------------------------------------------

struct wk_look *wk_look() {
    if (wk.style == S_WIN31) return &look_win31;
    if (wk.style == S_CLASSIC) return &look_classic;
    return &look_flat;
}

static void draw_window(struct win *w, int focused) {
    struct wk_look *l;
    int cx, cy, cw, ch;
    l = wk_look();
    if (!w->full) l->frame(w, focused);
    if (w->nmenus && !w->full) l->menubar(w, focused, menu_win == w->id ? menu_idx : 0 - 1, menu_hot);
    cx = wk_client_x(w); cy = wk_client_y(w); cw = wk_client_w(w); ch = wk_client_h(w);
    wk_client_clip(cx, cy, cw, ch);
    wk_origin(cx, cy);
    if (w->cls->draw) w->cls->draw(w->id, cw, ch, focused);
    wk_origin(0, 0);
    wk_noclip();
    if (l->grip && !w->full) l->grip(w);
}

int wk_fullscreen_top() {
    struct win *f;
    f = focus();
    return f && f->full && !f->min ? f->id : 0;
}

// The windows that reach into the damage, back to front, from w up
static void draw_windows_from(struct win *w) {
    struct win *f;
    f = focus();
    while (w) {
        if (!w->min && wk_in_damage(w->x, w->y, w->w, w->h)) draw_window(w, w == f);
        w = w->above;
    }
}
static void draw_windows() { draw_windows_from(zbot); }

// The window whose covered part (wk_invalidate_covered) holds all the
// damage, inside its client area as it is now; or 0
static struct win *covering() {
    struct win *w;
    int x0, y0, x1, y1, cx, cy;
    if (!cover_win || !(w = win_get(cover_win)) || w->min || !w->cls->draw) return 0;
    cx = wk_client_x(w); cy = wk_client_y(w);
    x0 = cx + cover_x; y0 = cy + cover_y;
    x1 = x0 + cover_w; y1 = y0 + cover_h;
    if (x0 < cx) x0 = cx;
    if (y0 < cy) y0 = cy;
    if (x1 > cx + wk_client_w(w)) x1 = cx + wk_client_w(w);
    if (y1 > cy + wk_client_h(w)) y1 = cy + wk_client_h(w);
    if (wk_dmg_x0 < x0 || wk_dmg_y0 < y0 || wk_dmg_x1 > x1 || wk_dmg_y1 > y1) return 0;
    return w;
}

// Its client area alone (and the size grip over its corner)
static void draw_client(struct win *w, int focused) {
    struct wk_look *l;
    int cx, cy, cw, ch;
    l = wk_look();
    cx = wk_client_x(w); cy = wk_client_y(w); cw = wk_client_w(w); ch = wk_client_h(w);
    wk_client_clip(cx, cy, cw, ch);
    wk_origin(cx, cy);
    w->cls->draw(w->id, cw, ch, focused);
    wk_origin(0, 0);
    wk_noclip();
    if (l->grip) l->grip(w);
}

static void redraw() {
    wk_part = 0;
    wk_origin(0, 0);
    gui_clear(C_DESK);
    if (shell && shell->desktop) shell->desktop(0, 0, wk.sw, wk.sh);
    wk_icons_draw();
    draw_windows();
    if (menu_win) draw_dropdown();
    if (shell && shell->front) shell->front();
    gui_show();
    wk_full = 0;
    wk_dmg = 0;
    cover_win = 0;
}

// Only the damage: the desktop under it, the windows that reach into it,
// back to front, and what the shell has over them. A menu open is drawn
// over everything, so that is still the whole scene.
static void redraw_part() {
    struct win *c;
    if (menu_win || (shell && shell->popup && shell->popup())) { redraw(); return; }
    wk_part = 1;
    wk_origin(0, 0);
    wk_noclip();
    // a program's frame, and nothing else: that window's picture, and
    // whatever is over it
    if ((c = covering())) {
        draw_client(c, c == focus());
        draw_windows_from(c->above);
    } else {
        if (shell && shell->desktop) shell->desktop(wk_dmg_x0, wk_dmg_y0, wk_dmg_x1 - wk_dmg_x0, wk_dmg_y1 - wk_dmg_y0);
        else gui_rect(wk_dmg_x0, wk_dmg_y0, wk_dmg_x1 - wk_dmg_x0, wk_dmg_y1 - wk_dmg_y0, C_DESK);
        wk_icons_draw();
        draw_windows();
    }
    if (shell && shell->front) shell->front();
    gui_noclip();
    gui_show();
    wk_part = 0;
    wk_dmg = 0;
    cover_win = 0;
}

int wk_dirty() { return wk_full || wk_dmg; }

int wk_redraw(int force) {
    if (force || wk_full) { redraw(); return 1; }
    if (wk_dmg) { redraw_part(); return 1; }
    return 0;
}

void wk_drawn() {
    struct win *w;
    w = first;
    while (w) { if (w->used && w->cls->drawn) w->cls->drawn(w->id); w = w->next; }
}

// ---- the screen's size -----------------------------------------------------------------
//
// The display's size is the kit's to ask for (gui_size) and the page's to
// give: the RESIZE that comes back, or one the page sends of its own, is
// when the windows are laid out again. Maximised windows fill the new
// area; the rest are pulled back inside it.

void wk_set_area(int x, int y, int w, int h) { wk.ax = x; wk.ay = y; wk.aw = w; wk.ah = h; }

static void relayout(int sw, int sh) {
    struct win *w;
    if (sw < 320) sw = 320;
    if (sh < 240) sh = 240;
    if (sw > WK_MAX_W) sw = WK_MAX_W;
    if (sh > WK_MAX_H) sh = WK_MAX_H;
    wk.sw = sw; wk.sh = sh;
    wk_set_area(0, 0, sw, sh);
    if (shell && shell->resized) shell->resized();
    w = first;
    while (w) {
        if (w->used && w->full) { w->x = 0; w->y = 0; w->w = wk.sw; w->h = wk.sh; }
        else if (w->used && w->max) { w->x = wk.ax; w->y = wk.ay; w->w = wk.aw; w->h = wk.ah; }
        else if (w->used) {
            if (w->x + w->w > wk.ax + wk.aw) w->x = wk.ax + wk.aw - w->w;
            if (w->y + w->h > wk.ay + wk.ah) w->y = wk.ay + wk.ah - w->h;
            if (w->x < wk.ax) w->x = wk.ax;
            if (w->y < wk.ay) w->y = wk.ay;
            // too big for it now: as big as fits, if it can be sized
            if (w->resizable && w->w > wk.aw) w->w = wk.aw > MIN_W ? wk.aw : MIN_W;
            if (w->resizable && w->h > wk.ah) w->h = wk.ah > MIN_H ? wk.ah : MIN_H;
        }
        w = w->next;
    }
    menu_win = 0; drag = 0; sizing = 0;
    wk_full = 1;
}

void wk_screen(int w, int h) {
    gui_size(w, h);
    relayout(w, h);
}

void wk_init(struct wk_shell *s) {
    shell = s;
    // black on white, for a shell that set no scheme (text and field are the scheme's)
    if (!wk.text && !wk.field) wk.field = 0xffffff;
    if (!next_id) next_id = 1;
    wk.sw = gui_width(); wk.sh = gui_height();
    if (wk.sw <= 0) wk.sw = 640;
    if (wk.sh <= 0) wk.sh = 480;
    wk_set_area(0, 0, wk.sw, wk.sh);
    if (shell && shell->resized) shell->resized();
    ptr_shape = PTR_ARROW;
    wk_full = 1;
}

// ---- input ------------------------------------------------------------------------------

static void client_mouse(struct win *w, int ev, int x, int y, int b) {
    if (w->cls->mouse) w->cls->mouse(w->id, ev, x - wk_client_x(w), y - wk_client_y(w), b);
}

static void mouse_down(int x, int y, int button) {
    int k, i, t, m, ht;
    struct win *w;
    if (menu_win) {
        w = win_get(menu_win);
        k = dropdown_hit(x, y);
        i = menu_idx;
        menu_win = 0; wk_full = 1;
        if (!w) return;
        if (k >= 0) {
            if (i == M_POPUP) { if (w->cls->command) w->cls->command(w->id, WK_CMD(WK_POPUP, k)); }
            else if (i < 0) sys_command(w, k);
            else if (w->cls->command) w->cls->command(w->id, WK_CMD(i, k));
            return;
        }
        // the icon whose menu this is, clicked again soon after: a double click restores it
        if (i < 0 && w->min && wk_icon_hit(x, y) == w) {
            if (down_win == w->id && wk_now() - down_t < 500) { down_win = 0; wk_raise(w->id); }
            return;
        }
        // a click on another title of the same bar opens that one instead
        if (i >= 0 && y >= w->y + BORDER + TITLE_H + 1 && y < w->y + BORDER + TITLE_H + 1 + MENU_H) {
            m = 0;
            while (m < w->nmenus) {
                if (m != i && x >= wk_menu_x(w, m) && x < wk_menu_x(w, m) + wk_menu_w(w, m)) {
                    menu_win = w->id; menu_idx = m; menu_hot = 0 - 1; return;
                }
                ++m;
            }
        }
        return;
    }
    if (shell && shell->mouse_front && shell->mouse_front(E_DOWN, x, y, button)) return;
    // windows, topmost first; a dialog keeps the input to itself
    w = ztop;
    while (w) {
        i = w->id;
        if (!w->min && ui_hit(x, y, w->x, w->y, w->w, w->h)) {
            if (wk_modal() && wk_modal() != i) return;
            wk_raise(i);
            ht = hit_at(w, x, y);
            t = wk_now();
            if (ht == HT_CLOSE) { wk_ask_close(i); return; }
            if (ht == HT_MAX) { toggle_max(w); return; }
            if (ht == HT_MIN) { minimise(w); return; }
            if (ht == HT_SYSMENU) {
                // the control-menu box: a double click closes, a click opens its menu
                if (down_win == i && t - down_t < 500) { down_win = 0; wk_ask_close(i); return; }
                down_win = i; down_t = t;
                menu_win = i; menu_idx = 0 - 1; menu_hot = 0 - 1;
                return;
            }
            if (ht == HT_CAPTION) {
                if (!w->dialog && down_win == i && t - down_t < 500) { toggle_max(w); down_win = 0; return; }
                down_win = i; down_t = t;
                if (!w->max) { drag = i; drag_dx = x - w->x; drag_dy = y - w->y; }
                return;
            }
            if (ht >= HT_SIZE) {
                sizing = i; size_edges = ht - HT_SIZE;
                size_w0 = w->w; size_h0 = w->h; size_x0 = x; size_y0 = y; size_wx = w->x; size_wy = w->y;
                return;
            }
            if (ht == HT_MENUBAR) {
                m = 0;
                while (m < w->nmenus) {
                    if (x >= wk_menu_x(w, m) && x < wk_menu_x(w, m) + wk_menu_w(w, m)) {
                        menu_win = i; menu_idx = m; menu_hot = 0 - 1; wk_full = 1; return;
                    }
                    ++m;
                }
                return;
            }
            if (ht == HT_CLIENT) {
                ui_scroll_end();
                client_mouse(w, E_DOWN, x, y, button);
                // another button (a right click, which may open a pop-up):
                // never half of a double click
                if (button) { down_win = 0; wk_full = 1; return; }
                if (ui_scroll_repeat()) { rep_win = i; rep_x = x; rep_y = y; rep_b = button; rep_next = wk_now() + REP_WAIT; }
                if (w->used && down_win == i && t - down_t < 500 && x - down_x < 5 && down_x - x < 5 && y - down_y < 5 && down_y - y < 5) {
                    client_mouse(w, E_DBL, x, y, button);
                    down_win = 0;
                } else { down_win = i; down_t = t; down_x = x; down_y = y; }
                wk_full = 1;
            }
            return;
        }
        w = w->below;
    }
    if (wk_modal()) return;
    // an icon (wk_min_icons): a click opens its window's control menu over
    // it, a double click restores the window
    if ((w = wk_icon_hit(x, y))) {
        t = wk_now();
        wk_icon_sel = w->id;
        wk_full = 1;
        if (down_win == w->id && t - down_t < 500) { down_win = 0; wk_raise(w->id); return; }
        down_win = w->id; down_t = t;
        menu_win = w->id; menu_idx = 0 - 1; menu_hot = 0 - 1;
        return;
    }
    if (shell && shell->mouse_desk) shell->mouse_desk(E_DOWN, x, y, button);
}

// ---- the pointer: the host's own, its shape chosen by what is under it ----
static int shape_at(int x, int y) {
    struct win *w;
    int cx, cy, s, ht;
    if (sizing) return PTR_RESIZE;
    if (drag || menu_win) return PTR_ARROW;
    if (shell && shell->pointer && (s = shell->pointer(x, y)) >= 0) return s;
    w = ztop;
    while (w) {
        if (!w->min && ui_hit(x, y, w->x, w->y, w->w, w->h)) {
            ht = hit_at(w, x, y);
            if (ht >= HT_SIZE) return PTR_RESIZE;
            if (ht != HT_CLIENT) return PTR_ARROW;
            cx = x - wk_client_x(w); cy = y - wk_client_y(w);
            if (w->cls->pointer) return w->cls->pointer(w->id, cx, cy);
            return w->cls->pointer_shape;
        }
        w = w->below;
    }
    return PTR_ARROW;
}
void wk_repoint() { ptr_shape = PTR_ARROW; }
// a drop-down menu is open (keys are its, not a window's: grin's game window)
int wk_menu_open() { return menu_win != 0; }

static void pointer(int x, int y) {
    int s;
    s = shape_at(x, y);
    if (s != ptr_shape) { ptr_shape = s; gui_cursor(s); }
}

static void mouse_move(int x, int y, int b) {
    struct win *w;
    int k, dx, dy;
    pointer(x, y);
    if (drag && (w = win_get(drag))) {
        w->x = x - drag_dx; w->y = y - drag_dy;
        if (w->y < wk.ay) w->y = wk.ay;
        if (w->y > wk.ay + wk.ah - TITLE_H) w->y = wk.ay + wk.ah - TITLE_H;
        if (w->x < 60 - w->w) w->x = 60 - w->w;
        if (w->x > wk.sw - 60) w->x = wk.sw - 60;
        wk_full = 1;
        return;
    }
    if (sizing && (w = win_get(sizing))) {
        dx = x - size_x0; dy = y - size_y0;
        if (size_edges & SZ_R) w->w = size_w0 + dx;
        if (size_edges & SZ_B) w->h = size_h0 + dy;
        if (size_edges & SZ_L) w->w = size_w0 - dx;
        if (size_edges & SZ_T) w->h = size_h0 - dy;
        if (w->w < MIN_W) w->w = MIN_W;
        if (w->h < MIN_H) w->h = MIN_H;
        if (size_edges & SZ_L) w->x = size_wx + size_w0 - w->w;
        if (size_edges & SZ_T) w->y = size_wy + size_h0 - w->h;
        wk_full = 1;
        return;
    }
    if (shell && shell->mouse_front && shell->mouse_front(E_MOVE, x, y, b)) return;
    if (menu_win) { k = dropdown_hit(x, y); if (k != menu_hot) { menu_hot = k; wk_full = 1; } return; }
    if ((w = focus())) {
        // a thumb being dragged follows the pointer out of the window too
        if (ui_scroll_active() || ui_hit(x, y, wk_client_x(w), wk_client_y(w), wk_client_w(w), wk_client_h(w))) {
            client_mouse(w, E_MOVE, x, y, b);
            if (ui_scroll_active()) wk_full = 1;          // the thumb moved: draw it there
        }
    }
}

static void mouse_up(int x, int y, int b) {
    struct win *w;
    drag = 0; sizing = 0; rep_win = 0;
    ui_scroll_end();
    pointer(x, y);
    if ((w = focus())) client_mouse(w, E_UP, x, y, b);
}

static void wheel(int x, int y, int dy) {
    struct win *w;
    w = ztop;
    while (w) {
        if (!w->min && ui_hit(x, y, wk_client_x(w), wk_client_y(w), wk_client_w(w), wk_client_h(w))) {
            client_mouse(w, E_WHEEL, x, y, dy);
            wk_full = 1;
            return;
        }
        w = w->below;
    }
}

static void key_down(int code, int ch, int mods) {
    struct win *f;
    // typing between two clicks makes them two clicks, not a double click
    down_win = 0;
    if (shell && shell->key && shell->key(1, code, ch, mods)) return;
    if (menu_win && code == KEY_ESC) { menu_win = 0; wk_full = 1; return; }
    if (!(f = focus())) return;
    if (f->cls->key) f->cls->key(f->id, 1, code, ch, mods);
    else if (code == KEY_ENTER || code == KEY_ESC) wk_ask_close(f->id);   // About and the like
    wk_full = 1;
}

// A key let go matters only to a canvas: a game holds keys down.
static void key_up(int code, int ch, int mods) {
    struct win *f;
    if (shell && shell->keyup && shell->keyup(code, ch, mods)) return;
    if (!(f = focus())) return;
    if (f->cls->key) f->cls->key(f->id, 0, code, ch, mods);
}

void wk_event(int *ev) {
    int t;
    t = ev[0];
    if (t == GUI_EV_DOWN) mouse_down(ev[1], ev[2], ev[3]);
    else if (t == GUI_EV_UP) mouse_up(ev[1], ev[2], ev[3]);
    else if (t == GUI_EV_MOVE) mouse_move(ev[1], ev[2], ev[3]);
    else if (t == GUI_EV_KEYDOWN) { wk.mods = ev[3]; key_down(ev[1], ev[2], ev[3]); }
    else if (t == GUI_EV_KEYUP) { wk.mods = ev[3]; key_up(ev[1], ev[2], ev[3]); }
    else if (t == GUI_EV_WHEEL) wheel(ev[1], ev[2], ev[3]);
    else if (t == GUI_EV_RESIZE) {
        if (ev[1] > 0 && ev[2] > 0 && (ev[1] != wk.sw || ev[2] != wk.sh)) relayout(ev[1], ev[2]);
        wk_full = 1;
    } else if (t == GUI_EV_FOCUS) {
        if (!ev[1]) wk.mods = 0;            // let go of elsewhere
        wk_full = 1;
    }
}

// Every pass of the shell's loop: the windows closed since the last one
// freed, each window's idle hook, and the timers due.
void wk_tick() {
    struct win *w;
    sweep();
    w = first;
    while (w) { if (w->used && w->cls->idle) w->cls->idle(w->id); w = w->next; }
    timers();
    // a scroll bar's arrow or track held: pressed again, as long as it
    // still says it repeats (the thumb may have come under the pointer)
    if (rep_win && wk_now() - rep_next >= 0) {
        if ((w = win_get(rep_win)) && w->used && !w->min) {
            ui_scroll_end();
            client_mouse(w, E_DOWN, rep_x, rep_y, rep_b);
            if (!ui_scroll_repeat()) rep_win = 0;
            rep_next = wk_now() + REP_MS;
            wk_invalidate(w->id, 0, 0, 0, 0);
        } else rep_win = 0;
    }
}
