// files.c -- Files, the file manager. docs/c4ix-desktop.md.
//
// A folder tree beside a file list, over C4IX's VFS. Double-click opens:
// a folder shows its contents, a program (a .c4r, or anything C4R
// inside, which is how /bin's are named) runs in a new
// Terminal, a web page (.html, .htm) in NetSurf when it is there (its
// source is Open in IDE's), a source file opens in the Editor, anything else
// in the Text Editor.
// Object files and libraries (.c4o, .c4l, .c4s) are C4R inside too, but
// only c4rlink and the loader use them, so they open in the IDE's Code
// tab, which shows their code; File > Show Code does that for a program.
// New Folder, Delete (confirmed)
// and Rename go through the kernel's mkdir, unlink and rename.
//
// A right click on an item opens a menu of what can be done with it:
// Open, Open in IDE (a program, an object file or a library into the IDE's
// Code tab; a source into its editor), Rename, Delete and Download, and New
// Folder; on the empty part of the list, New Folder and Refresh; on a
// folder in the tree, which it shows, Expand or Collapse, New Folder in it
// and Refresh. The bar between the tree and the list is a splitter, which
// sizes the tree; the width it is left at is every Files window's, kept
// in /etc/desktop.cfg (theme_tree).
//
// Several items can be selected, as in Explorer: Ctrl-click adds or
// removes one, Shift-click (or Shift with the arrows) takes the range from
// the last one clicked, Ctrl+A takes them all. Delete takes what is
// selected, and a folder with all that is in it, files first and then the
// folders as they empty -- after saying so.
//
// The tree scrolls on its own: a scroll bar (arrows, page clicks, a thumb
// to drag, as every bar on the desktop has: ui_scroll_drag) and the wheel. It follows the selection only when that moves,
// not at every redraw, or the bar could never leave it. A folder with
// folders in it has a +/- box: click it, double-click the row, or use
// Left/Right or -/+ to collapse and expand. Each folder's folders are in
// name order, whatever order the list is in. The tree starts collapsed but
// for the root, so it shows the root's folders and nothing deeper; a
// folder opened stays open through a reload (by the hash of its path),
// one new to the tree comes in collapsed, and the folders above the one
// being shown always open.
//
// The list is sorted by name, type (the extension), size or date, either
// way round, folders first always: View > Sort, or a click on a column's
// header (again reverses it), which shows the order with an arrow. One
// order for every Files window, kept in /etc/desktop.cfg as Settings'
// choices are (theme_sort). Names sort without regard to case. The date
// is the VFS's modification order (vfs.c, vfs_touch): C4IX has no clock
// every host keeps, but a later change always sorts after an earlier one.

#include "desktop.h"

// The list's names and the tree's paths are kept in pools, each a string
// after the last, by where each starts: a name may be 255 bytes
// (UNAME_BUF, NAME_MAX) and a path 1023 (C4IX_PATH_MAX), but most are
// short. Sized for the root archive's tree (some 70 folders, 80 files in
// the largest) with room to spare; a folder past MAXE entries or NPOOL
// bytes of names lists what fits, as a tree past MAXT folders or TPOOL
// bytes shows what fits. PATHW is a path's buffer.
enum { MAXE = 400, NPOOL = 32768, MAXT = 256, TPOOL = 32768, PATHW = C4IX_PATH_MAX,
       MAXDEPTH = 10, TREE_W = 180, ROW_H = 17, TOOL_H = 30, STATUS_H = 20 };
// the splitter between the tree and the list: its width; the narrowest
// the tree and the list may be made
enum { SPW = 6, TREE_MIN = 100, LIST_MIN = 280 };
// a tree node's flags: it has folders under it, and it is collapsed
enum { T_KIDS = 1, T_COLL = 2, MAXOPEN = 64 };

struct files {
    char path[PATHW];
    int n, sel, top;                   // the list: entries, selection, first row shown
    char names[NPOOL]; int nused;      // the names, and how much of the pool they take
    int noff[MAXE];                    // where entry i's name starts in names
    int isdir[MAXE], size[MAXE], prog[MAXE];
    int mtime[MAXE];                   // ST_MTIME: the order things changed in
    char islink[MAXE];                 // 1 a symbolic link: an arrow on its icon, and deleted as itself; 2 a FIFO (F6)
    int nt, tsel, ttop;                // the tree: folders, their depth, the one shown
    char tpool[TPOOL]; int tused;      // the tree's paths, and how much of the pool they take
    int toff[MAXT];                    // where node i's path starts in tpool
    int tdepth[MAXT];
    char tflag[MAXT];                  // T_KIDS, T_COLL
    int tfollow;                       // scroll the tree to tsel at the next draw
    int pane;                          // 0 the list has the keyboard, 1 the tree
    int tleft;                         // the tree scrolled across: 6-pixel steps
    char mark[MAXE];                   // the selected items (sel is the one with the focus)
    int anchor;                        // where a Shift-click's range starts
    int tw, twx, tdrag;                // the tree's width: chosen, as drawn; its splitter being dragged
};

static struct files *F(struct win *w) { return (struct files *)w->st; }
static void mark_only(struct files *f, int i);
// a path, or a line of the window's text with one in it ("Files - " and the path)
static char tbuf[PATHW + 64];

static struct wk_menu menus[3];
static char *file_items[9];
static char *view_items[10];
static char *go_items[2];
// View's sort items, each with WK_CHECKED before it: the item is the
// string from its second byte on, or from its first when it is the one in use
enum { V_SORT = 2, V_ASC = 7, V_DESC = 8 };
enum { VCHK_W = 16 };
static char vchk[6 * VCHK_W];
static char *vlabel[6] = { "Sort by Name", "Sort by Type", "Sort by Size", "Sort by Date", "Ascending", "Descending" };

static char *ename(struct files *f, int i) { return f->names + f->noff[i]; }
static char *tpath(struct files *f, int i) { return f->tpool + f->toff[i]; }

// Name S into entry I's place, at the pool's end: 0 if the pool is full
static int e_name(struct files *f, int i, char *s) {
    int n;
    n = ui_len(s) + 1;
    if (f->nused + n > NPOOL) return 0;
    f->noff[i] = f->nused;
    memcpy(f->names + f->nused, s, n);
    f->nused = f->nused + n;
    return 1;
}

// DIR and NAME joined, into OUT (PATHW bytes): 0 if that is too long a
// path, and OUT is "" then, which names nothing
static int join(char *out, char *dir, char *name) {
    int a, b, s;
    a = ui_len(dir); b = ui_len(name);
    s = !(dir[0] == '/' && dir[1] == 0);
    if (a + s + b >= PATHW) { out[0] = 0; return 0; }
    if (out != dir) memcpy(out, dir, a);
    if (s) out[a] = '/';
    memcpy(out + a + s, name, b + 1);
    return 1;
}
// a name with a '/' in it is a path: Rename's is a name, in this folder
static int has_slash(char *s) { while (*s) { if (*s == '/') return 1; ++s; } return 0; }

// ---- the order ----

static int lower(int c) { c = c & 255; return c >= 'A' && c <= 'Z' ? c + 32 : c; }

// names without regard to case; the same but for case, in byte order
static int namecmp(char *a, char *b) {
    char *p, *q;
    p = a; q = b;
    while (*p && lower(*p) == lower(*q)) { ++p; ++q; }
    if (lower(*p) != lower(*q)) return lower(*p) - lower(*q);
    while (*a && *a == *b) { ++a; ++b; }
    return (*a & 255) - (*b & 255);
}

// what follows a name's last '.', or "" (a leading '.' is not one)
static char *ext_of(char *s) {
    char *e;
    e = 0;
    if (*s == '.') ++s;
    while (*s) { if (*s == '.') e = s + 1; ++s; }
    return e ? e : s;
}

// Entry I against entry J in the order in use: below 0 if I goes first.
// Folders first either way; what the order leaves equal goes by name.
static int cmp(struct files *f, int i, int j) {
    int key, r;
    if (f->isdir[i] != f->isdir[j]) return f->isdir[j] - f->isdir[i];
    key = theme_sort() / 2;
    r = 0;
    if (key == SORT_TYPE && !f->isdir[i]) r = namecmp(ext_of(ename(f, i)), ext_of(ename(f, j)));
    else if (key == SORT_SIZE) r = f->size[i] < f->size[j] ? 0 - 1 : f->size[i] > f->size[j];
    else if (key == SORT_DATE) r = f->mtime[i] < f->mtime[j] ? 0 - 1 : f->mtime[i] > f->mtime[j];
    if (!r) r = namecmp(ename(f, i), ename(f, j));
    return theme_sort() & 1 ? 0 - r : r;
}

// entry SRC's name and facts into slot DST: its name stays where it is
// in the pool, and DST points at it
static void e_move(struct files *f, int dst, int src) {
    f->noff[dst] = f->noff[src];
    f->isdir[dst] = f->isdir[src]; f->size[dst] = f->size[src];
    f->prog[dst] = f->prog[src]; f->mtime[dst] = f->mtime[src];
    f->islink[dst] = f->islink[src];
}

// Sort the list: an insertion sort of the entries' numbers, then each
// entry moved once into place, a cycle of the permutation at a time, so
// an entry is copied once rather than at every step. The spare slot is
// the one past the last, kept free for it.
static int ord[MAXE];
static void sort_list(struct files *f) {
    int i, j, k, t;
    i = 0;
    while (i < f->n) {
        t = i;
        j = i;
        while (j > 0 && cmp(f, t, ord[j - 1]) < 0) { ord[j] = ord[j - 1]; --j; }
        ord[j] = t;
        ++i;
    }
    // row R is to hold entry ord[R]
    i = 0;
    while (i < f->n) {
        if (ord[i] != i) {
            e_move(f, MAXE - 1, i);
            j = i;
            while (ord[j] != i) { k = ord[j]; e_move(f, j, k); ord[j] = j; j = k; }
            e_move(f, j, MAXE - 1);
            ord[j] = j;
        }
        ++i;
    }
}

// View's check marks, for the order in use
static void sort_marks() {
    int k, s, on;
    s = theme_sort();
    k = 0;
    while (k < 6) {
        vchk[k * VCHK_W] = WK_CHECKED;
        ui_cpy(vchk + k * VCHK_W + 1, vlabel[k]);
        if (k < 4) on = k == s / 2;
        else on = k - 4 == (s & 1);
        view_items[k < 4 ? V_SORT + k : V_ASC + k - 4] = vchk + k * VCHK_W + (on ? 0 : 1);
        ++k;
    }
}

// the list sorted again, the focus kept on the same item
static void resort(struct files *f) {
    char nm[UNAME_BUF];
    int i;
    nm[0] = 0;
    if (f->sel >= 0 && f->sel < f->n) ui_cpy(nm, ename(f, f->sel));
    sort_list(f);
    i = 0;
    while (i < f->n && !ui_eq(ename(f, i), nm)) ++i;
    f->sel = i < f->n ? i : 0;
    mark_only(f, f->sel);
}

// Another order, kept, and every Files window's list in it
static void set_sort(int sort) {
    int i;
    theme_set_sort(sort);
    sort_marks();
    i = wk_next(0);
    while (i) {
        if (wk_class_of(i) == kind_class(K_FILES)) resort(F(win_get(i)));
        i = wk_next(i);
    }
    mark_dirty();
}

// an object file or a library: linked into programs, never run itself
static int is_linkable(char *p) {
    return ui_ends(p, ".c4o") || ui_ends(p, ".c4l") || ui_ends(p, ".c4s");
}

// Read a directory, in the order in use. Slot MAXE - 1 is sort_list's.
// A name too long to be joined to the folder's path is left out, as it
// could be neither opened nor deleted from here.
static void load(struct files *f) {
    int i, r;
    long st[ST_MODE + 1];
    char nm[UNAME_BUF];
    f->n = 0;
    f->nused = 0;
    i = 0;
    while (f->n < MAXE - 1) {
        r = udirent(f->path, i | UREADDIR_KINDS, nm);
        if (r < 0) break;
        ++i;
        if (!join(tbuf, f->path, nm)) continue;
        if (!e_name(f, f->n, nm)) break;
        st[ST_TYPE] = 0; st[ST_SIZE] = 0; st[ST_PROG] = 0; st[ST_MTIME] = 0; st[ST_MODE] = 0;
        ustat2(tbuf, st, ST_MODE + 1);
        // a symbolic link: as what it names, a folder or a file (a file if
        // it names nothing), with an arrow on its icon
        f->islink[f->n] = r == 2 ? 1 : (r == 0 && (st[ST_MODE] & 61440) == 4096) ? 2 : 0;
        if (r == 2) r = st[ST_TYPE] == 1;
        f->isdir[f->n] = r;
        f->size[f->n] = r ? 0 : st[ST_SIZE];
        f->mtime[f->n] = st[ST_MTIME];
        f->prog[f->n] = !r && !is_linkable(nm) && (st[ST_PROG] || ui_ends(nm, ".c4r"));
        ++f->n;
    }
    sort_list(f);
    if (f->sel >= f->n) f->sel = f->n - 1;
    if (f->sel < 0) f->sel = 0;
    if (f->top > f->sel) f->top = f->sel;
    mark_only(f, f->sel);
}

// ---- the selection ----

// just item I
static void mark_only(struct files *f, int i) {
    int k;
    k = 0;
    while (k < MAXE) { f->mark[k] = 0; ++k; }
    if (i >= 0 && i < f->n) f->mark[i] = 1;
    f->anchor = i;
}

// the range from the anchor to I
static void mark_range(struct files *f, int i) {
    int k, a, b;
    a = f->anchor < i ? f->anchor : i;
    b = f->anchor < i ? i : f->anchor;
    k = 0;
    while (k < f->n) { f->mark[k] = k >= a && k <= b; ++k; }
}

static int nmarked(struct files *f) {
    int k, n;
    n = 0;
    k = 0;
    while (k < f->n) { if (f->mark[k]) ++n; ++k; }
    return n;
}

// The focus moved to I, by a key: Shift takes the range, else just I
static void move_to(struct files *f, int i, int mods) {
    f->sel = i;
    if (mods & M_SHIFT) mark_range(f, i);
    else mark_only(f, i);
}

// A folder and all in it: files first, then the folders as they empty.
// How many could not be removed. The folder is del_path's first LEN
// bytes; each level adds its name there and takes it off again, so the
// walk keeps one path however deep it goes, not one at every level.
static char del_path[PATHW], del_name[UNAME_BUF];
static int del_walk(int len) {
    int i, r, bad, n, k;
    bad = 0;
    i = 0;
    while ((r = udirent(del_path, i, del_name)) >= 0) {
        k = ui_len(del_name);
        if (len + 1 + k >= PATHW) { ++bad; ++i; continue; }
        del_path[len] = '/';
        memcpy(del_path + len + 1, del_name, k + 1);
        n = r == 1 ? del_walk(len + 1 + k) : uunlink(del_path) < 0;
        del_path[len] = 0;
        if (n) { bad = bad + n; ++i; }      // what stayed keeps index i
    }
    if (uunlink(del_path) < 0) ++bad;
    return bad;
}
static int del_tree(char *dir) {
    int n;
    n = ui_len(dir);
    if (n >= PATHW || (n == 1 && dir[0] == '/')) return 1;
    memcpy(del_path, dir, n + 1);
    return del_walk(n);
}

// The folders open in the tree, by the hash of the path, while it is
// made again (tree_load)
static int t_open[MAXOPEN], t_nopen;

static int phash(char *s);

// Is DIR the folder shown, or one above it?
static int t_above(struct files *f, char *dir) {
    int n;
    n = ui_len(dir);
    if (n == 1 && dir[0] == '/') return 1;
    return !memcmp(f->path, dir, n) && (f->path[n] == 0 || f->path[n] == '/');
}

// Has DIR a folder in it? One a directory still on the host (stat's
// device 3: vfs.c, vfs_lazydir) is taken to have, as the games' do: to
// look would make its entries.
static int t_haskids(char *dir) {
    int i, r;
    long st[ST_WORDS];
    char nm[UNAME_BUF];
    if (ustat2(dir, st, ST_WORDS) >= 0 && st[ST_DEV] == 3) return 1;
    i = 0;
    while ((r = udirent(dir, i, nm)) >= 0) { if (r == 1) return 1; ++i; }
    return 0;
}

// The tree's folders, depth first, each folder's own by name (as namecmp
// orders them) -- but only in the open folders and those above the one
// shown: the rest are a row each, with a box if they have folders, and
// are read when opened (t_toggle). Every folder on the disk was walked at
// every click once, hundreds with the games' sources: a second each.
// DIR is copied in first thing, so a caller may pass a buffer the
// recursion will reuse. A folder's folders are taken smallest first, a
// pass over it for each -- the next name after the last one taken --
// rather than with a list of them at every level of the recursion. Only
// LAST is each level's own: the name read and the next one taken are
// done with before the level below begins, so they are shared. A folder
// whose path is too long to join a name to, or one past the pool's
// room, is not taken.
static char tw_nm[UNAME_BUF], tw_next[UNAME_BUF];
static void tree_walk(struct files *f, char *dir, int depth) {
    int i, r, me, took, found, h, n;
    char last[UNAME_BUF];
    if (f->nt >= MAXT || depth > MAXDEPTH) return;
    n = ui_len(dir) + 1;
    if (f->tused + n > TPOOL) return;
    me = f->nt;
    f->toff[me] = f->tused;
    memcpy(f->tpool + f->tused, dir, n);
    f->tused = f->tused + n;
    f->tdepth[me] = depth;
    f->tflag[me] = 0;
    ++f->nt;
    if (depth > 0 && !t_above(f, dir)) {
        h = phash(dir);
        i = 0;
        while (i < t_nopen && t_open[i] != h) ++i;
        if (i == t_nopen) {
            if (depth < MAXDEPTH && t_haskids(dir)) f->tflag[me] = T_KIDS;
            return;
        }
    }
    took = 0;
    while (f->nt < MAXT) {
        found = 0;
        i = 0;
        while ((r = udirent(tpath(f, me), i, tw_nm)) >= 0) {
            if (r == 1 && (!took || namecmp(tw_nm, last) > 0) && (!found || namecmp(tw_nm, tw_next) < 0)) { ui_cpy(tw_next, tw_nm); found = 1; }
            ++i;
        }
        if (!found) break;
        ui_cpy(last, tw_next);
        took = 1;
        if (join(tbuf, tpath(f, me), tw_next)) tree_walk(f, tbuf, depth + 1);
    }
    // a box only where a folder below was taken: not past MAXDEPTH or MAXT
    if (f->nt > me + 1) f->tflag[me] = T_KIDS;
}

static int phash(char *s) {
    int h;
    h = 5381;
    while (*s) { h = (h * 33 + (*s & 255)) & 0x7fffffff; ++s; }
    return h;
}

// The tree again, from the disk. A folder with folders in it is collapsed
// unless it was open before -- the first time, only the root is -- but
// every folder above the one shown opens, so the selection can be seen.
static void tree_load(struct files *f) {
    int first, i, j, h, d;
    first = f->nt == 0;
    t_nopen = 0;
    i = 0;
    while (i < f->nt) {
        if ((f->tflag[i] & T_KIDS) && !(f->tflag[i] & T_COLL) && t_nopen < MAXOPEN) { t_open[t_nopen] = phash(tpath(f, i)); ++t_nopen; }
        ++i;
    }
    f->nt = 0;
    f->tused = 0;
    tree_walk(f, "/", 0);
    i = 0;
    while (i < f->nt) {
        if ((f->tflag[i] & T_KIDS) && !(first && i == 0)) {
            h = phash(tpath(f, i));
            j = 0;
            while (j < t_nopen && t_open[j] != h) ++j;
            if (j == t_nopen) f->tflag[i] = f->tflag[i] | T_COLL;
        }
        ++i;
    }
    f->tsel = 0;
    while (f->tsel < f->nt && !ui_eq(tpath(f, f->tsel), f->path)) ++f->tsel;
    if (f->tsel >= f->nt) f->tsel = 0;
    d = f->tdepth[f->tsel];
    i = f->tsel - 1;
    while (i >= 0 && d > 0) {
        if (f->tdepth[i] < d) { f->tflag[i] = f->tflag[i] & T_KIDS; d = f->tdepth[i]; }
        --i;
    }
    f->tfollow = 1;
}

// The node shown after node I (itself shown): a collapsed one hides
// everything deeper that follows it.
static int t_next(struct files *f, int i) {
    int d;
    if (!(f->tflag[i] & T_COLL)) return i + 1;
    d = f->tdepth[i];
    ++i;
    while (i < f->nt && f->tdepth[i] > d) ++i;
    return i;
}

// how many nodes are shown, and the row node I is on (-1 if hidden)
static int t_shown(struct files *f) {
    int i, n;
    i = 0; n = 0;
    while (i < f->nt) { ++n; i = t_next(f, i); }
    return n;
}
static int t_row(struct files *f, int node) {
    int i, n;
    i = 0; n = 0;
    while (i < f->nt) { if (i == node) return n; ++n; i = t_next(f, i); }
    return 0 - 1;
}
// the node on shown row R, or -1
static int t_at(struct files *f, int r) {
    int i;
    i = 0;
    while (i < f->nt && r > 0) { i = t_next(f, i); --r; }
    return (r == 0 && i < f->nt) ? i : 0 - 1;
}

// the tree's rows, and its scroll bar's place, in client coordinates
// The tree's widest row, in 6-pixel steps (a character of the sans font);
// wider than the pane, it gets a bar across, which takes a row.
static int t_maxw(struct files *f) {
    int i, k, w, mx;
    mx = 0; i = 0;
    while (i < f->nt) {
        if (i == 0) k = 8;
        else {
            k = ui_len(tpath(f, i));
            w = k;
            while (w > 0 && tpath(f, i)[w - 1] != '/') --w;
            k = k - w;
        }
        w = (18 + f->tdepth[i] * 14 + 26) / 6 + k + 1;
        if (w > mx) mx = w;
        i = t_next(f, i);
    }
    return mx;
}
enum { THB_X = 4 };
#define THB_W (f->twx - 22)
static int t_hvis(struct files *f) { return THB_W / 6; }
static int t_hbar(struct files *f) { return t_maxw(f) > t_hvis(f); }
static int t_rows(struct files *f, int ch) { return (ch - TOOL_H - STATUS_H - 2 - 6 - (t_hbar(f) ? 16 : 0)) / ROW_H; }
static int t_hby(int ch) { return ch - STATUS_H - 2 - 18; }
static void t_hclamp(struct files *f) {
    int max;
    max = t_maxw(f) - t_hvis(f);
    if (max < 0) max = 0;
    if (f->tleft > max) f->tleft = max;
    if (f->tleft < 0) f->tleft = 0;
}
static int t_clamp(struct files *f, int rows) {
    int max;
    max = t_shown(f) - rows;
    if (max < 0) max = 0;
    if (f->ttop > max) f->ttop = max;
    if (f->ttop < 0) f->ttop = 0;
    return max;
}
#define TSB_X (2 + f->twx - 18)
// the tree's width in a window CW wide: the one chosen, as far as the list keeps its own
static int t_width(struct files *f, int cw) {
    int w;
    w = f->tw;
    if (w > cw - SPW - 4 - LIST_MIN) w = cw - SPW - 4 - LIST_MIN;
    if (w < TREE_MIN) w = TREE_MIN;
    return w;
}

static void go(struct win *w, char *path) {
    struct files *f;
    f = F(w);
    // a path too long to be one is the root's place
    if (path != f->path && !ui_ncpy(f->path, path, PATHW)) ui_cpy(f->path, "/");
    f->sel = 0; f->top = 0;
    load(f);
    tree_load(f);
    ui_cpy(tbuf, "Files - ");
    ui_cat(tbuf, f->path);
    win_title(w, tbuf);
}

static void up(struct win *w) {
    struct files *f;
    int k;
    f = F(w);
    k = ui_len(f->path);
    while (k > 0 && f->path[k] != '/') --k;
    if (k == 0) f->path[1] = 0; else f->path[k] = 0;
    go(w, f->path);
}

// show tree node I's folder, keeping the keyboard in the tree
static void t_select(struct win *w, int node) {
    struct files *f;
    f = F(w);
    if (node < 0 || node >= f->nt) return;
    ui_cpy(tbuf, tpath(f, node));
    go(w, tbuf);
    f->pane = 1;
}

// Collapse or expand node I. A selection it hides moves to it, as a
// collapsed folder is where the selection was going to be seen.
static void t_toggle(struct win *w, int i) {
    struct files *f;
    int d, j;
    f = F(w);
    if (i < 0 || i >= f->nt || !(f->tflag[i] & T_KIDS)) return;
    f->tflag[i] = f->tflag[i] ^ T_COLL;
    if (!(f->tflag[i] & T_COLL)) {
        // opened, and its folders not read yet: the tree again, with it open
        if (i + 1 >= f->nt || f->tdepth[i + 1] <= f->tdepth[i]) {
            d = f->ttop;
            tree_load(f);
            f->ttop = d;
            f->tfollow = 0;
        }
        return;
    }
    d = f->tdepth[i];
    j = i + 1;
    while (j < f->nt && f->tdepth[j] > d) { if (j == f->tsel) { t_select(w, i); return; } ++j; }
}

static char *type_of(char *name, int dir, int prog) {
    if (dir) return "Folder";
    if (prog) return "C4IX Program";
    if (ui_ends(name, ".c4o")) return "C4R Object";
    if (ui_ends(name, ".c4l")) return "C4R Library";
    if (ui_ends(name, ".c4s")) return "Shared Library";
    if (ui_ends(name, ".c")) return "C Source";
    if (ui_ends(name, ".h")) return "C Header";
    if (ui_ends(name, ".txt")) return "Text";
    if (ui_ends(name, ".html") || ui_ends(name, ".htm")) return "Web Page";
    if (ui_ends(name, ".sh")) return "Shell Script";
    if (ui_ends(name, ".lisp")) return "Lisp Source";
    if (ui_ends(name, ".f")) return "Forth Source";
    return "File";
}

// what opens in the Editor, the IDE, rather than the Text Editor: source of any
// kind, build files, scripts; plain text documents stay the Text Editor's
static int is_source(char *p) {
    return ui_ends(p, ".c") || ui_ends(p, ".h") || ui_ends(p, ".b4k") || ui_ends(p, ".B4K") ||
           ui_ends(p, ".lisp") || ui_ends(p, ".scm") || ui_ends(p, ".f") || ui_ends(p, ".fs") ||
           ui_ends(p, ".js") || ui_ends(p, ".mjs") || ui_ends(p, ".sh") || ui_ends(p, ".S") ||
           ui_ends(p, ".s") || ui_ends(p, ".asm") || ui_ends(p, ".py") || ui_ends(p, ".json") ||
           ui_ends(p, ".md") || ui_ends(p, ".html") || ui_ends(p, ".css") || ui_ends(p, ".mk") ||
           ui_ends(p, "Makefile") || ui_ends(p, ".lst");
}

// a web page, which NetSurf shows when it is there
static int is_page(char *p) {
    return ui_ends(p, ".html") || ui_ends(p, ".htm") || ui_ends(p, ".HTML") || ui_ends(p, ".HTM");
}
// NetSurf on file://PATH, its spaces and percents escaped: the command is
// split at its spaces (term_run)
static char page_cmd[WK_PATH * 3 + 32];
static int open_page(char *path) {
    char where[WK_PATH];
    char *d, *s;
    if (!desk_which("netsurf", where)) return 0;
    ui_cpy(page_cmd, "netsurf file://");
    d = page_cmd + ui_len(page_cmd);
    s = path;
    while (*s) {
        if (*s == ' ' || *s == '%') { *d = '%'; ++d; *d = '2'; ++d; *d = *s == ' ' ? '0' : '5'; ++d; }
        else { *d = *s; ++d; }
        ++s;
    }
    *d = 0;
    run_command(page_cmd);
    return 1;
}

static void open_sel(struct win *w) {
    struct files *f;
    f = F(w);
    if (f->sel < 0 || f->sel >= f->n) return;
    if (!join(tbuf, f->path, ename(f, f->sel))) return;
    if (f->islink[f->sel] == 2) return;            // a FIFO: opening it would wait for a writer
    if (f->isdir[f->sel]) go(w, tbuf);
    else if (f->prog[f->sel]) run_command(tbuf);
    else if (is_linkable(tbuf)) edit_open(tbuf);
    else if (is_page(tbuf) && open_page(tbuf)) return;
    else if (is_source(tbuf)) edit_open(tbuf);
    else note_open(tbuf);
}

int files_open(char *path) {
    int i;
    struct win *w;
    i = win_open(K_FILES, "Files", 600, 420, sizeof(struct files));
    if (i < 0) return i;
    w = win_get(i);
    F(w)->tw = theme_tree();
    menus[0].title = "File"; menus[1].title = "View"; menus[2].title = "Go";
    file_items[0] = "Open"; file_items[1] = "New Folder"; file_items[2] = "Delete";
    file_items[3] = "Rename"; file_items[4] = "Show Code"; file_items[5] = "Download";
    file_items[6] = "-"; file_items[7] = "Close"; file_items[8] = 0;
    view_items[0] = "Refresh"; view_items[1] = "-"; view_items[6] = "-"; view_items[9] = 0;
    sort_marks();
    go_items[0] = "Up"; go_items[1] = 0;
    menus[0].items = file_items; menus[1].items = view_items; menus[2].items = go_items;
    wk_menu(i, menus, 3);
    go(w, path);
    return i;
}

// ---- drawing --------------------------------------------------------------------

static void small_icon(int dir, int prog, int x, int y) {
    if (dir) {
        d_rect(x, y + 2, 6, 2, 0xc8a000); d_rect(x, y + 4, 14, 9, 0xffd84a); d_recto(x, y + 4, 14, 9, 0x806000);
    } else if (prog) {
        d_rect(x, y + 1, 14, 12, 0xffffff); d_recto(x, y + 1, 14, 12, 0x000000); d_rect(x + 1, y + 2, 12, 3, C_TITLE);
    } else {
        d_rect(x + 2, y, 10, 14, 0xffffff); d_recto(x + 2, y, 10, 14, C_SHADOW);
        d_rect(x + 4, y + 4, 6, 1, C_SHADOW); d_rect(x + 4, y + 7, 6, 1, C_SHADOW);
    }
}

// the arrow on a symbolic link's icon, at its bottom left
static void link_badge(int x, int y) {
    d_rect(x, y + 7, 7, 7, C_WHITE);
    d_recto(x, y + 7, 7, 7, C_DARK);
    d_rect(x + 2, y + 11, 1, 1, C_DARK);
    d_rect(x + 3, y + 10, 1, 1, C_DARK);
    d_rect(x + 3, y + 9, 2, 1, C_DARK);
    d_rect(x + 4, y + 10, 1, 1, C_DARK);
}

static int widths[3];
static char *labels[3];
// the columns, left to right, and the order a click on each sorts by
static int col_sort[3] = { SORT_NAME, SORT_SIZE, SORT_TYPE };

// the arrow on the header of the column the list is sorted by: up for
// ascending, down for descending (by date has no column)
static void sort_arrow(int x, int y) {
    int k, r, down;
    down = theme_sort() & 1;
    k = 0;
    while (k < 3 && col_sort[k] != theme_sort() / 2) { x = x + widths[k]; ++k; }
    if (k == 3) return;
    x = x + widths[k] - 14;
    r = 0;
    while (r < 4) {
        if (down) d_rect(x + r, y + r, 7 - 2 * r, 1, C_SHADOW);
        else d_rect(x + 3 - r, y + r, 1 + 2 * r, 1, C_SHADOW);
        ++r;
    }
}

// the +/- box on a folder with folders in it, centred where its lines meet
static void t_box(int x, int y, int coll) {
    d_rect(x, y, 9, 9, C_WHITE);
    d_recto(x, y, 9, 9, C_SHADOW);
    d_rect(x + 2, y + 4, 5, 1, C_DARK);
    if (coll) d_rect(x + 4, y + 2, 1, 5, C_DARK);
}

void files_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct files *f;
    int i, y, lx, lw, lh, rows, tx, th, trows, sel_bg, nv, r, hb, dx;
    f = F(w);
    f->twx = t_width(f, cw);
    d_rect(ox, oy, cw, ch, C_FACE);
    // the toolbar: Up, and the address
    ui_button(ox + 4, oy + 4, 26, 22, "", 0, 0);
    d_rect(ox + 10, oy + 9, 6, 2, 0xc8a000); d_rect(ox + 10, oy + 11, 14, 10, 0xffd84a);
    d_line(ox + 17, oy + 13, ox + 17, oy + 19, C_DARK); d_line(ox + 14, oy + 16, ox + 17, oy + 13, C_DARK); d_line(ox + 20, oy + 16, ox + 17, oy + 13, C_DARK);
    d_text(ox + 38, oy + 9, C_DARK, F_SANS, "Address");
    ui_field(ox + 86, oy + 4, cw - 90, f->path, 0, 0);
    // the tree
    tx = ox + 2; th = ch - TOOL_H - STATUS_H - 2;
    d_rect(tx, oy + TOOL_H, f->twx, th, C_WHITE);
    d_bevel(tx, oy + TOOL_H, f->twx, th, B_SUNKEN);
    trows = t_rows(f, ch);
    nv = t_shown(f);
    hb = t_hbar(f);
    t_hclamp(f);
    dx = f->tleft * 6;
    // the names and lines stay inside the tree, under its bars
    d_clip(tx + 2, oy + TOOL_H + 2, f->twx - 4 - (nv > trows ? 16 : 0), th - 4 - (hb ? 16 : 0));
    if (f->tfollow) {
        r = t_row(f, f->tsel);
        if (r >= 0 && r < f->ttop) f->ttop = r;
        if (r >= f->ttop + trows) f->ttop = r - trows + 1;
        f->tfollow = 0;
    }
    t_clamp(f, trows);
    i = t_at(f, f->ttop);
    r = 0;
    y = oy + TOOL_H + 3;
    while (i >= 0 && i < f->nt && r < trows) {
        lx = tx + 18 + f->tdepth[i] * 14 - dx;
        if (f->tdepth[i] > 0) {
            d_rect(lx - 9, y + 8, 7, 1, C_SHADOW);
            d_rect(lx - 9, y - 2, 1, 10, C_SHADOW);
        }
        if (f->tflag[i] & T_KIDS) t_box(lx - 13, y + 4, f->tflag[i] & T_COLL);
        small_icon(1, 0, lx, y + 1);
        tbuf[0] = 0;
        if (i == 0) ui_cpy(tbuf, "C4IX (/)");
        else {
            lw = ui_len(tpath(f, i));
            while (lw > 0 && tpath(f, i)[lw - 1] != '/') --lw;
            ui_cpy(tbuf, tpath(f, i) + lw);
        }
        sel_bg = i == f->tsel;
        if (sel_bg) d_rect(lx + 17, y, ui_len(tbuf) * 6 + 6, ROW_H - 1, f->pane == 1 && focused ? C_SEL : C_FACE);
        d_text(lx + 20, y + 2, sel_bg && f->pane == 1 && focused ? C_WHITE : C_DARK, F_SANS, tbuf);
        y = y + ROW_H;
        ++r;
        i = t_next(f, i);
    }
    d_clip_end();
    if (nv > trows) ui_scrollbar(ox + TSB_X, oy + TOOL_H + 2, th - 4 - (hb ? 16 : 0), nv, trows, f->ttop);
    if (hb) ui_hscrollbar(ox + THB_X, oy + t_hby(ch), THB_W, t_maxw(f), t_hvis(f), f->tleft);
    // the splitter, and the list
    ui_splitter(tx + f->twx, oy + TOOL_H, SPW, th);
    lx = tx + f->twx + SPW; lw = cw - f->twx - SPW - 4;
    d_rect(lx, oy + TOOL_H, lw, th, C_WHITE);
    d_bevel(lx, oy + TOOL_H, lw, th, B_SUNKEN);
    widths[0] = lw - 4 - 16 - 170; widths[1] = 70; widths[2] = 100;
    labels[0] = "Name"; labels[1] = "Size"; labels[2] = "Type";
    ui_header(lx + 2, oy + TOOL_H + 2, widths, labels, 3);
    sort_arrow(lx + 2, oy + TOOL_H + 9);
    lh = th - 22;
    rows = (lh - 4) / ROW_H;
    if (f->sel < f->top) f->top = f->sel;
    if (f->sel >= f->top + rows) f->top = f->sel - rows + 1;
    i = f->top;
    y = oy + TOOL_H + 22;
    while (i < f->n && i < f->top + rows) {
        small_icon(f->isdir[i], f->prog[i], lx + 6, y + 1);
        if (f->islink[i] == 1) link_badge(lx + 6, y + 1);
        sel_bg = f->mark[i];
        if (sel_bg) d_rect(lx + 23, y, ui_len(ename(f, i)) * 6 + 6, ROW_H - 1, f->pane == 0 && focused ? C_SEL : C_FACE);
        d_text(lx + 26, y + 2, sel_bg && f->pane == 0 && focused ? C_WHITE : C_DARK, F_SANS, ename(f, i));
        if (!f->isdir[i]) {
            ui_num_commas(tbuf, (f->size[i] + 1023) / 1024);
            ui_cat(tbuf, " KB");
            d_text(lx + 2 + widths[0] + widths[1] - ui_len(tbuf) * 6 - 8, y + 2, C_DARK, F_SANS, tbuf);
        }
        d_text(lx + 2 + widths[0] + widths[1] + 6, y + 2, C_DARK, F_SANS,
               f->islink[i] == 2 ? "FIFO" : f->islink[i] ? (f->isdir[i] ? "Link to Folder" : "Link") : type_of(ename(f, i), f->isdir[i], f->prog[i]));
        y = y + ROW_H;
        ++i;
    }
    ui_scrollbar(lx + lw - 18, oy + TOOL_H + 20, lh - 2, f->n, rows, f->top);
    // the status bar
    d_rect(ox, oy + ch - STATUS_H, cw, STATUS_H, C_FACE);
    d_bevel(ox + 2, oy + ch - STATUS_H + 2, cw - 4, STATUS_H - 3, B_SUNKEN);
    ui_num(tbuf, f->n);
    ui_cat(tbuf, f->n == 1 ? " item" : " items");
    if ((i = nmarked(f)) > 1) { ui_cat(tbuf, ", "); ui_num(tbuf + ui_len(tbuf), i); ui_cat(tbuf, " selected"); }
    d_text(ox + 8, oy + ch - STATUS_H + 5, C_DARK, F_SANS, tbuf);
}

// ---- input ------------------------------------------------------------------------------

// The right click's menus: their items as drawn, and what each does
enum { P_OPEN = 1, P_IDE = 2, P_NEWDIR = 3, P_RENAME = 4, P_DELETE = 5, P_DOWNLOAD = 6,
       P_REFRESH = 7, P_TOGGLE = 8, P_MAX = 12 };
static char *pop_items[P_MAX];
static int pop_act[P_MAX], pop_n;
static void pop_add(char *label, int act) { pop_items[pop_n] = label; pop_act[pop_n] = act; ++pop_n; pop_items[pop_n] = 0; }

// what opens in the IDE: a compiled file (into its Code tab), or a source
static int ide_ok(struct files *f, int i) {
    if (f->isdir[i]) return 0;
    return f->prog[i] || is_linkable(ename(f, i)) || is_source(ename(f, i));
}

// A right click on the list: on an item (taking it, unless it is among
// those selected already), or on the list's empty part
static void pop_list(struct win *w, int row, int x, int y) {
    struct files *f;
    f = F(w);
    pop_n = 0;
    if (row >= 0 && row < f->n) {
        if (!f->mark[row]) mark_only(f, row);
        f->sel = row;
        pop_add("Open", P_OPEN);
        if (ide_ok(f, row)) pop_add("Open in IDE", P_IDE);
        pop_add("-", 0);
        pop_add("Rename", P_RENAME);
        pop_add("Delete", P_DELETE);
        pop_add("-", 0);
        pop_add("New Folder", P_NEWDIR);
        pop_add("Download", P_DOWNLOAD);
    } else {
        pop_add("New Folder", P_NEWDIR);
        pop_add("Refresh", P_REFRESH);
    }
    wk_popup(w->id, x, y, pop_items);
}

// ... and on a folder in the tree, the one now shown
static void pop_tree(struct win *w, int x, int y) {
    struct files *f;
    f = F(w);
    pop_n = 0;
    if (f->tflag[f->tsel] & T_KIDS) pop_add(f->tflag[f->tsel] & T_COLL ? "Expand" : "Collapse", P_TOGGLE);
    pop_add("New Folder", P_NEWDIR);
    pop_add("Refresh", P_REFRESH);
    wk_popup(w->id, x, y, pop_items);
}

// an item of those menus chosen
static void pop_do(struct win *w, int k) {
    struct files *f;
    f = F(w);
    if (k < 0 || k >= pop_n) return;
    k = pop_act[k];
    if (k == P_OPEN) open_sel(w);
    else if (k == P_IDE && f->sel >= 0 && f->sel < f->n) {
        // a compiled file opens in the IDE's Code tab alone, as its own
        // File > Open does one (edit.c, e_open); a source in its editor
        join(tbuf, f->path, ename(f, f->sel));
        edit_open(tbuf);
    }
    else if (k == P_NEWDIR) files_command(w, 0, 1);
    else if (k == P_RENAME) files_command(w, 0, 3);
    else if (k == P_DELETE) files_command(w, 0, 2);
    else if (k == P_DOWNLOAD) files_command(w, 0, 5);
    else if (k == P_REFRESH) files_command(w, 1, 0);
    else if (k == P_TOGGLE) t_toggle(w, f->tsel);
}

// The pointer: arrows, but for the splitter's left and right
int files_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct files *f;
    f = F(w);
    f->twx = t_width(f, cw);
    if (x >= 2 + f->twx && x < 2 + f->twx + SPW && y >= TOOL_H && y < ch - STATUS_H) return PTR_COLS;
    return PTR_ARROW;
}

void files_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct files *f;
    int th, lx, lw, rows, row, t, lh, trows, nv, node, bx, k;
    f = F(w);
    f->twx = t_width(f, cw);
    th = ch - TOOL_H - STATUS_H - 2;
    lx = 2 + f->twx + SPW; lw = cw - f->twx - SPW - 4;
    lh = th - 22;
    rows = (lh - 4) / ROW_H;
    trows = t_rows(f, ch);
    nv = t_shown(f);
    // the splitter let go: its width kept, for Files windows opened after
    if (ev == E_UP) { if (f->tdrag) { f->tdrag = 0; theme_set_tree(f->tw); } return; }
    if (ev == E_MOVE && f->tdrag && (t = ui_split_drag(x)) >= 0) {
        f->tw = t;
        if (f->tw > cw - SPW - 4 - LIST_MIN) f->tw = cw - SPW - 4 - LIST_MIN;
        if (f->tw < TREE_MIN) f->tw = TREE_MIN;
        return;
    }
    if (ev == E_MOVE) {
        t = ui_scroll_drag(TSB_X, TOOL_H + 2, y);
        if (t >= 0) { f->ttop = t; t_clamp(f, trows); return; }
        t = ui_scroll_drag(THB_X, t_hby(ch), x);
        if (t >= 0) { f->tleft = t; t_hclamp(f); return; }
        t = ui_scroll_drag(lx + lw - 18, TOOL_H + 20, y);
        if (t >= 0) {
            f->top = t;
            if (f->sel < f->top) f->sel = f->top;
            if (f->sel >= f->top + rows) f->sel = f->top + rows - 1;
        }
        return;
    }
    if (ev == E_WHEEL && x < 2 + f->twx) {
        f->ttop = f->ttop + y * 3;
        t_clamp(f, trows);
        return;
    }
    if (ev == E_WHEEL) {
        // y is the wheel's direction here
        f->top = f->top + y * 3;
        if (f->top > f->n - rows) f->top = f->n - rows;
        if (f->top < 0) f->top = 0;
        if (f->sel < f->top) f->sel = f->top;
        if (f->sel >= f->top + rows) f->sel = f->top + rows - 1;
        return;
    }
    if (ev != E_DOWN && ev != E_DBL) return;
    if (ui_hit(x, y, 4, 4, 26, 22)) { if (ev == E_DOWN) up(w); return; }
    if (ev == E_DOWN && wm_button == 0 && ui_split_click(x, y, 2 + f->twx, TOOL_H, SPW, th, f->twx)) { f->tdrag = 1; return; }
    if (nv > trows && ui_hit(x, y, TSB_X, TOOL_H + 2, 16, th - 4 - (t_hbar(f) ? 16 : 0))) {
        if (ev != E_DOWN) return;
        t = ui_scroll_click(x, y, TSB_X, TOOL_H + 2, th - 4 - (t_hbar(f) ? 16 : 0), nv, trows, f->ttop);
        if (t >= 0) f->ttop = t;
        return;
    }
    if (t_hbar(f) && ui_hit(x, y, 2, t_hby(ch), f->twx, 16)) {
        if (ev != E_DOWN) return;
        t = ui_hscroll_click(x, y, THB_X, t_hby(ch), THB_W, t_maxw(f), t_hvis(f), f->tleft);
        if (t >= 0) f->tleft = t;
        return;
    }
    if (ui_hit(x, y, 2, TOOL_H, f->twx, th)) {
        f->pane = 1;
        node = t_at(f, f->ttop + (y - TOOL_H - 3) / ROW_H);
        if (node < 0) return;
        // a right click: that folder shown, and its menu
        if (wm_button == 2) { if (ev == E_DOWN) { t_select(w, node); pop_tree(w, x, y); } return; }
        bx = 2 + 18 + f->tdepth[node] * 14 - 13 - f->tleft * 6;
        if (x >= bx - 2 && x < bx + 11 && (f->tflag[node] & T_KIDS)) { if (ev == E_DOWN) t_toggle(w, node); return; }
        if (ev == E_DOWN) t_select(w, node);
        else t_toggle(w, node);
        return;
    }
    // A column's header: sort by it, or the other way round if it is
    // already. Each click, not the E_DBL that follows a second quick one.
    if (ui_hit(x, y, lx + 2, TOOL_H + 2, lw - 4 - 16, 18)) {
        if (ev != E_DOWN) return;
        t = x - lx - 2 - (lw - 4 - 16 - 170);
        k = col_sort[t < 0 ? 0 : t < 70 ? 1 : 2];
        set_sort(theme_sort() / 2 == k ? theme_sort() ^ 1 : k * 2);
        return;
    }
    t = ui_scroll_click(x, y, lx + lw - 18, TOOL_H + 20, lh - 2, f->n, rows, f->top);
    if (t >= 0) { f->top = t; if (f->sel < f->top) f->sel = f->top; if (f->sel >= f->top + rows) f->sel = f->top + rows - 1; return; }
    if (ui_hit(x, y, lx, TOOL_H + 22, lw, lh)) {
        f->pane = 0;
        row = f->top + (y - TOOL_H - 22) / ROW_H;
        if (wm_button == 2) { if (ev == E_DOWN) pop_list(w, row, x, y); return; }
        if (row >= 0 && row < f->n) {
            f->sel = row;
            if (ev == E_DBL) { mark_only(f, row); open_sel(w); }
            else if (wm_mods & M_CTRL) { f->mark[row] = !f->mark[row]; f->anchor = row; }
            else if (wm_mods & M_SHIFT) mark_range(f, row);
            else mark_only(f, row);
        }
    }
}

void files_key(struct win *w, int code, int ch, int mods) {
    struct files *f;
    int r, i;
    f = F(w);
    if (code == KEY_TAB) { f->pane = !f->pane; return; }
    // these mean the same whichever pane has the keyboard
    if (code == KEY_F5) { files_command(w, 1, 0); return; }
    if (code == KEY_BACK) { up(w); return; }
    if (f->pane == 1) {
        r = t_row(f, f->tsel);
        if (code == KEY_UP && r > 0) t_select(w, t_at(f, r - 1));
        else if (code == KEY_DOWN && r >= 0 && r < t_shown(f) - 1) t_select(w, t_at(f, r + 1));
        else if (code == KEY_HOME) t_select(w, 0);
        else if (code == KEY_END) t_select(w, t_at(f, t_shown(f) - 1));
        else if (code == KEY_LEFT || ch == '-') {
            // collapse; on one already collapsed (or with none), its parent
            if ((f->tflag[f->tsel] & T_KIDS) && !(f->tflag[f->tsel] & T_COLL)) t_toggle(w, f->tsel);
            else if (code == KEY_LEFT && f->tsel > 0) {
                i = f->tsel - 1;
                while (i > 0 && f->tdepth[i] >= f->tdepth[f->tsel]) --i;
                t_select(w, i);
            }
        }
        else if (code == KEY_RIGHT || ch == '+') {
            // expand; on one already open, its first folder
            if (f->tflag[f->tsel] & T_COLL) t_toggle(w, f->tsel);
            else if (code == KEY_RIGHT && (f->tflag[f->tsel] & T_KIDS) && f->tsel + 1 < f->nt) t_select(w, f->tsel + 1);
        }
        return;
    }
    if (code == KEY_UP && f->sel > 0) move_to(f, f->sel - 1, mods);
    else if (code == KEY_DOWN && f->sel < f->n - 1) move_to(f, f->sel + 1, mods);
    else if (code == KEY_HOME) move_to(f, 0, mods);
    else if (code == KEY_END) move_to(f, f->n - 1, mods);
    else if (code == KEY_PGUP) move_to(f, f->sel - 10 < 0 ? 0 : f->sel - 10, mods);
    else if (code == KEY_PGDN) move_to(f, f->sel + 10 >= f->n ? f->n - 1 : f->sel + 10, mods);
    else if ((mods & M_CTRL) && (code == 'A' || ch == 1 || ch == 'a')) {
        i = 0;
        while (i < f->n) { f->mark[i] = 1; ++i; }
    }
    else if (code == KEY_ENTER) open_sel(w);
    else if (code == KEY_BACK) up(w);
    else if (code == KEY_DEL) files_command(w, 0, 2);
    else if (code == KEY_F2) files_command(w, 0, 3);
    else if (code == KEY_F5) files_command(w, 1, 0);
}

void files_command(struct win *w, int menu, int item) {
    struct files *f;
    char path[PATHW], name[UNAME_BUF];
    char *av[3];
    int n, i, dirs, pid;
    f = F(w);
    if (menu == WK_POPUP) { pop_do(w, item); return; }
    if (menu == 0) {
        if (item == 0) open_sel(w);
        else if (item == 1) inputbox(w, "New Folder", "Name of the new folder:", "New Folder", A_NEWDIR);
        else if (item == 2 && f->n) {
            if (!nmarked(f)) mark_only(f, f->sel);
            n = nmarked(f);
            dirs = 0;
            i = 0;
            while (i < f->n) { if (f->mark[i] && f->isdir[i] && !f->islink[i]) ++dirs; ++i; }
            if (n > 1) {
                ui_cpy(tbuf, "Delete these ");
                ui_num(tbuf + ui_len(tbuf), n);
                ui_cat(tbuf, dirs ? " items, and all in the folders among them?" : " items?");
                msgbox(w, "Delete Items", tbuf, 1, A_DELETE);
            } else {
                i = 0;
                while (!f->mark[i]) ++i;
                ui_cpy(tbuf, "Delete '");
                ui_cat(tbuf, ename(f, i));
                // a folder with something in it goes with all of it: say so
                join(path, f->path, ename(f, i));
                ui_cat(tbuf, f->isdir[i] && !f->islink[i] && udirent(path, 0, name) >= 0 ? "' and all in it?" : "'?");
                msgbox(w, f->islink[i] ? "Delete Link" : f->isdir[i] ? "Delete Folder" : "Delete File", tbuf, 1, A_DELETE);
            }
        }
        else if (item == 3 && f->n) inputbox(w, "Rename", "New name:", ename(f, f->sel), A_RENAME);
        else if (item == 4 && f->n && f->sel >= 0 && f->sel < f->n && !f->isdir[f->sel]) {
            // the IDE's Code tab, for a compiled file (edit.c knows one by its header)
            join(tbuf, f->path, ename(f, f->sel));
            edit_open(tbuf);
        }
        else if (item == 5 && f->n && f->sel >= 0 && f->sel < f->n) {
            // to the web page, which saves it where the browser keeps
            // downloads, a folder as a tar: persist's download (/bin/download).
            // The desktop waits for it, as it does for persist save
            join(path, f->path, ename(f, f->sel));
            av[0] = "download"; av[1] = path; av[2] = 0;
            if ((pid = spawn("/bin/download", 2, av)) < 0 || uwait(pid) != 0)
                msgbox(w, "Download", "It could not be downloaded: only the web page takes downloads.", 0, A_NONE);
        }
        else if (item == 7) win_close(win_index(w));
    } else if (menu == 1) {
        if (item == 0) { load(f); tree_load(f); }
        else if (item >= V_SORT && item < V_SORT + N_SORTS) set_sort((item - V_SORT) * 2 + (theme_sort() & 1));
        else if (item == V_ASC || item == V_DESC) set_sort(theme_sort() / 2 * 2 + (item == V_DESC));
    }
    else if (menu == 2) up(w);
}

void files_answer(struct win *w, int action, int yes) {
    struct files *f;
    char path[PATHW];
    int i, bad;
    long st[4];
    f = F(w);
    if (!yes) return;
    if (action == A_DELETE && f->n) {
        // every item selected, a folder with all in it
        bad = 0;
        i = 0;
        while (i < f->n) {
            if (f->mark[i]) {
                join(path, f->path, ename(f, i));
                // a link goes itself, never what it names
                if (f->isdir[i] && !f->islink[i]) bad = bad + del_tree(path);
                else if (uunlink(path) < 0) ++bad;
            }
            ++i;
        }
        if (bad) {
            ui_num(tbuf, bad);
            ui_cat(tbuf, bad == 1 ? " item could not be deleted: in use, or part of the disk." : " items could not be deleted: in use, or part of the disk.");
            msgbox(w, "Error Deleting", tbuf, 0, A_NONE);
        }
        load(f); tree_load(f);
    } else if (action == A_RENAME && f->n) {
        join(path, f->path, ename(f, f->sel));
        // a bare name: the same folder (urename); one taken is refused here,
        // as the kernel would replace it
        if (!dialog_text()[0] || has_slash(dialog_text()) || !join(tbuf, f->path, dialog_text()) || ustat(tbuf, st) == 0 || urename(path, dialog_text()) < 0)
            msgbox(w, "Error Renaming", "Cannot rename: that name is taken or not allowed.", 0, A_NONE);
        load(f); tree_load(f);
    } else if (action == A_NEWDIR) {
        if (!join(path, f->path, dialog_text()) || umkdir(path) < 0) msgbox(w, "Error", "Cannot create that folder.", 0, A_NONE);
        load(f); tree_load(f);
    }
}
