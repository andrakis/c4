// pkggui.c -- Packages: the package manager's window (plan-pkggui P3).
// docs/c4ix-desktop.md, docs/c4ix-packages.md.
//
// Synaptic's three panes in plain words: the categories on the left (All,
// Installed, Updates, then the INDEX's groups: Games and its kinds, Tools,
// Development ...), the packages of the one chosen on the right, and under
// them the chosen package's About, Dependencies and Files. A search field
// narrows the list by name and summary; the columns sort. The list comes
// from pkg (pkgq.c): the copies kept on this machine at once, then whatever
// pkg fetches, so the window opens offline too and says how old its list
// is, and why it could not have a newer one.
//
// Any user may open it and look. Changing packages is mark, then Apply
// (P4, Synaptic's way, which suits doas: one password for the lot):
// Space, a double click or the right-click menu marks a package to be
// installed, removed, upgraded or installed again; Apply asks pkg for the
// plan as the user (pkg -n), shows it -- what each mark brings and takes,
// the download, what pkg refuses and why -- and OK runs it as the
// administrator: root's desktop at once, anyone else's through doas, whose
// password the window asks for in its own box (pkgq.c). A user doas has no
// rule for sees the marks greyed and why (/etc/doas.conf).

#include "desktop.h"

enum { TOOL_H = 32, BAN_H = 22, STAT_H = 22, SPW = 6, CAT_MIN = 110, CAT_W = 170, LIST_MIN = 300,
       ROW_H = 16, HDR_H = 18, TAB_H = 22, SB = 16, FIND_X = 436, FIND_W = 180, MAXCAT = 48,
       APPLY_X = 92, UNDO_X = 188, UPALL_X = 284, BTN_W = 90, FIND_L = 386,
       DLINES = 8192, DBUF = 524288, CHW = 6 };
enum { FO_LIST = 0, FO_CATS = 1, FO_FIND = 2, FO_DETAILS = 3, FIND_MIN = 60, KEY_APPS = 93, KEY_F10 = 121 };
enum { T_ABOUT = 0, T_DEPS = 1, T_FILES = 2, NTABS = 3 };
enum { S_NAME = 0, S_INST = 1, S_NEW = 2, S_SIZE = 3, S_SUM = 4, NCOLS = 6 };
enum { CK_ALL = 0, CK_INST = 1, CK_UPD = 2, CK_SEP = 3, CK_GAMES = 4, CK_GROUP = 5, CK_OTHER = 6, CK_MARK = 7 };
// what the window shows: the packages, or a page over them (the plan of the
// marks, the changes running, how they ended)
enum { MD_LIST = 0, MD_CHANGES = 1, MD_RUN = 2 };
enum { C_MKI = 0x2a8a2a, C_MKR = 0xc03030, C_MKU = 0x2060d0 };
enum { C_BAN = 0xfff1b8, C_BANLINE = 0xd0a000, C_GREY = 0x808080, C_ERR = 0xc00000,
       C_INSTM = 0x2a8a2a, C_UPDM = 0x2060d0, C_HELDM = 0xd07000 };

struct pkgs {
    int catw, drag;               // the categories' width, and its splitter dragged
    int cat, ctop;                // the category chosen, the first shown
    int catkind;                  // ... which it is (CK_*, and its group), kept across a new list
    char catgroup[32];
    int polling;                  // timer 2 on: pkg is running
    int mode, ptop;               // MD_*, and the page's first line shown
    int may;                      // doas: 2 now, 1 with a password, 0 never (desk_admin_may)
    char pw[130];                 // the password box's text, wiped once used
    int sel, top;                 // the package chosen (in vis), the first row shown
    int nvis;
    int vis[PQ_MAX];              // the packages listed, in order: indexes into pq->pk
    int sort, desc;               // the column sorted by (S_*), backwards
    char find[64];
    int caret, focus;
    int tab, dtop;                // the details' tab, and its first line shown
    char dname[48];               // whose details are built
    int dtab, dwidth, dgen;       // ... for that tab, that width, those answers
    char selname[48];             // the chosen package's name, kept across a new list
    int gen;                      // the answers' generation this window last listed
    int cw, ch;                   // the client area last drawn (the keys' layout)
};
// the search field's width: less where the window is narrow (640x480)
static int find_w(int cw) {
    int w;
    w = cw - FIND_X - 8;
    if (w > FIND_W) w = FIND_W;
    return w < FIND_MIN ? FIND_MIN : w;
}

static struct pkgs *S(struct win *w) { return (struct pkgs *)w->st; }
static int win_id;                // the window, or 0 (one at a time, as System Monitor)
static int gen = 1;               // pkg's answers: a new one each time they change
static char buf[PQ_LINE * 2];

// ---- the categories ----

struct cat { char label[40]; char group[32]; int kind, n, ind; };
static struct cat cats[MAXCAT];
static int ncats;

// the INDEX's groups, in the order shown, and what they are called here
static char *gkey[12] = { "games-3d", "games-arcade", "games-cards-puzzles", "games-text",
                          "tools", "development", "desktop", "services", "system", "sources", "groups", 0 };
static char *glab[12] = { "3D", "Arcade", "Cards and puzzles", "Text",
                          "Tools", "Development", "Desktop", "Services", "System", "Source code", "Collections", 0 };

// a package is listed where it can be installed here, or is
static int listed(struct pq_pkg *k) { return !(k->flags & PF_NOFIT) || (k->flags & PF_INST); }
static int games(char *g) { return !memcmp(g, "games", 5) && (g[5] == 0 || g[5] == '-'); }

static int in_cat(struct pq_pkg *k, struct cat *c) {
    if (c->kind == CK_ALL) return 1;
    if (c->kind == CK_INST) return (k->flags & PF_INST) != 0;
    if (c->kind == CK_UPD) return (k->flags & PF_UPD) != 0;
    if (c->kind == CK_GAMES) return games(k->group);
    if (c->kind == CK_GROUP) return ui_eq(k->group, c->group);
    if (c->kind == CK_OTHER) return k->group[0] == 0;
    if (c->kind == CK_MARK) return pq_mark(k->name) != MK_NONE;
    return 0;
}

static struct cat *cat_add(char *label, int kind, char *group, int ind) {
    struct cat *c;
    int k;
    if (ncats >= MAXCAT) return 0;
    c = &cats[ncats];
    ui_ncpy(c->label, label, 40);
    ui_ncpy(c->group, group, 32);
    c->kind = kind; c->ind = ind; c->n = 0;
    k = 0;
    while (k < pq->n) { if (listed(&pq->pk[k]) && in_cat(&pq->pk[k], c)) ++c->n; ++k; }
    if (kind > CK_SEP && kind != CK_MARK && c->n == 0) return 0;     // a group with nothing in it is not shown
    ++ncats;
    return c;
}

// G's label: a known group's, a kind of games' after "games-", or itself
static char *glabel(char *g) {
    int k;
    k = 0;
    while (gkey[k]) { if (ui_eq(gkey[k], g)) return glab[k]; ++k; }
    if (games(g) && g[5]) return g + 6;
    return g;
}

// the groups the packages have that are not known here, games' kinds or not
static void cats_unknown(int gm) {
    int k, j, seen;
    char *g;
    k = 0;
    while (k < pq->n) {
        g = pq->pk[k].group;
        if (g[0] && listed(&pq->pk[k]) && (games(g) != 0) == gm && !(gm && !g[5])) {
            j = 0; while (gkey[j] && !ui_eq(gkey[j], g)) ++j;
            seen = gkey[j] != 0;
            j = 0; while (!seen && j < ncats) { if (cats[j].kind == CK_GROUP && ui_eq(cats[j].group, g)) seen = 1; ++j; }
            if (!seen) cat_add(glabel(g), CK_GROUP, g, gm);
        }
        ++k;
    }
}

static void cats_build() {
    int k;
    ncats = 0;
    cat_add("All packages", CK_ALL, "", 0);
    cat_add("Installed", CK_INST, "", 0);
    cat_add("Updates", CK_UPD, "", 0);
    cat_add("Marked", CK_MARK, "", 0);
    cat_add("-", CK_SEP, "", 0);
    if (cat_add("Games", CK_GAMES, "", 0)) {
        k = 0;
        while (k < 4) { cat_add(glab[k], CK_GROUP, gkey[k], 1); ++k; }
        cats_unknown(1);
    }
    k = 4;
    while (gkey[k]) { cat_add(glab[k], CK_GROUP, gkey[k], 0); ++k; }
    cats_unknown(0);
    cat_add("Other", CK_OTHER, "", 0);
}

// ---- the list ----

static int lower_has(char *s, char *w) {
    int n, k;
    n = ui_len(w);
    if (!n) return 1;
    while (*s) {
        k = 0;
        while (k < n && s[k] && utolower(s[k]) == utolower(w[k])) ++k;
        if (k == n) return 1;
        ++s;
    }
    return 0;
}

static int cmp(struct pkgs *s, int a, int b) {
    struct pq_pkg *x, *y;
    int r;
    x = &pq->pk[a]; y = &pq->pk[b];
    r = 0;
    if (s->sort == S_INST) r = ((y->flags & PF_INST) != 0) - ((x->flags & PF_INST) != 0);
    else if (s->sort == S_NEW) r = pq_vercmp(x->ver, y->ver);
    else if (s->sort == S_SIZE) r = x->size - y->size;
    else if (s->sort == S_SUM) r = ustrcmp(x->summary, y->summary);
    if (r == 0) r = ustrcmp(x->name, y->name);
    return s->desc ? 0 - r : r;
}

// the packages of the category chosen that match what is searched for, in
// the order asked; the one chosen before still chosen, where it is listed
static void relist(struct pkgs *s) {
    struct cat *c;
    struct pq_pkg *k;
    int i, j, v;
    if (s->cat >= ncats) s->cat = 0;
    c = &cats[s->cat];
    s->nvis = 0;
    i = 0;
    while (i < pq->n) {
        k = &pq->pk[i];
        if (listed(k) && in_cat(k, c) && (lower_has(k->name, s->find) || lower_has(k->summary, s->find))) s->vis[s->nvis++] = i;
        ++i;
    }
    // insertion: a list of a few hundred
    i = 1;
    while (i < s->nvis) {
        v = s->vis[i];
        j = i - 1;
        while (j >= 0 && cmp(s, s->vis[j], v) > 0) { s->vis[j + 1] = s->vis[j]; --j; }
        s->vis[j + 1] = v;
        ++i;
    }
    s->sel = s->nvis ? 0 : 0 - 1;
    i = 0;
    while (i < s->nvis) { if (ui_eq(pq->pk[s->vis[i]].name, s->selname)) { s->sel = i; break; } ++i; }
    if (s->sel >= 0) ui_ncpy(s->selname, pq->pk[s->vis[s->sel]].name, 48);
    s->gen = gen;
}

static struct pq_pkg *chosen(struct pkgs *s) { return s->sel >= 0 && s->sel < s->nvis ? &pq->pk[s->vis[s->sel]] : 0; }

// the updates there are, not counting what is held (pkg upgrade passes those over)
static int updates() {
    int k, n;
    n = 0; k = 0;
    while (k < pq->n) { if ((pq->pk[k].flags & PF_UPD) && !(pq->pk[k].flags & PF_HELD) && listed(&pq->pk[k])) ++n; ++k; }
    return n;
}

// ---- sizes and ages, in words ----

// bytes: "512 B", "340 KB", "12.4 MB"
static char *bytes(char *out, int b) {
    int n, t;
    if (b < 1024) { ui_num(out, b); ui_cat(out, " B"); return out; }
    if (b < 1048576) { ui_num(out, (b + 512) / 1024); ui_cat(out, " KB"); return out; }
    t = (int)(((long long)b * 10 + 524288) / 1048576);
    ui_num_commas(out, t / 10);
    n = ui_len(out);
    out[n] = '.'; out[n + 1] = '0' + t % 10; out[n + 2] = 0;
    ui_cat(out, " MB");
    return out;
}
// KB, as the INDEX's kb: says it: "340 KB", "12.4 MB"
static char *kbytes(char *out, int kb) {
    int n, t;
    if (kb < 1024) { ui_num(out, kb); ui_cat(out, " KB"); return out; }
    t = (int)(((long long)kb * 10 + 512) / 1024);
    ui_num_commas(out, t / 10);
    n = ui_len(out);
    out[n] = '.'; out[n + 1] = '0' + t % 10; out[n + 2] = 0;
    ui_cat(out, " MB");
    return out;
}

// seconds ago: "a minute", "12 minutes", "5 hours", "3 days"
static char *ago(char *out, int secs) {
    char n[16];
    if (secs < 0) { ui_cpy(out, "an unknown time"); return out; }
    if (secs < 90) { ui_cpy(out, "a minute"); return out; }
    if (secs < 5400) { ui_num(n, (secs + 30) / 60); ui_cpy(out, n); ui_cat(out, " minutes"); return out; }
    if (secs < 129600) { ui_num(n, (secs + 1800) / 3600); ui_cpy(out, n); ui_cat(out, " hours"); return out; }
    ui_num(n, (secs + 43200) / 86400); ui_cpy(out, n); ui_cat(out, " days");
    return out;
}

// ---- the details: lines built once, drawn from the first shown ----
//
// Each line is a style -- b bold, n plain, i indented, g grey, e an error --
// its text, and after a tab what goes at the right (a file's size).

static char *dbuf;
static int dlen, dn;
static int *dat;

static void dl_reset() {
    if (!dbuf) { dbuf = wk_alloc(DBUF); dat = (int *)wk_alloc(DLINES * sizeof(int)); }
    dlen = 0; dn = 0;
}
static void dl_add(int style, char *s, int n, char *right) {
    int r;
    if (!dbuf || !dat || dn >= DLINES) return;
    r = right ? ui_len(right) : 0;
    if (dlen + n + r + 4 > DBUF) return;
    dat[dn++] = dlen;
    dbuf[dlen++] = style;
    memcpy(dbuf + dlen, s, n); dlen = dlen + n;
    if (r) { dbuf[dlen++] = 9; memcpy(dbuf + dlen, right, r); dlen = dlen + r; }
    dbuf[dlen++] = 0;
}
static void dl_line(int style, char *s) { dl_add(style, s, ui_len(s), 0); }
static void dl_pair(int style, char *s, char *right) { dl_add(style, s, ui_len(s), right); }
// S wrapped at spaces into lines of WIDTH characters; a newline ends a paragraph
static void dl_wrap(int style, char *s, int width) {
    int n, cut, k;
    if (width < 20) width = 20;
    while (*s) {
        n = 0; cut = 0 - 1;
        while (s[n] && s[n] != 10 && n < width) { if (s[n] == ' ') cut = n; ++n; }
        if (s[n] && s[n] != 10 && cut > 0) n = cut;
        dl_add(style, s, n, 0);
        s = s + n;
        if (*s == 10) { ++s; dl_line('n', ""); }
        k = 0; while (s[k] == ' ') ++k;
        s = s + k;
    }
}

// a repository's name, as short as says it: the URL, or the folder
static char *repo_name(int r) { return r >= 0 && r < pq->nrepo ? pq->repo[r].url : "this machine"; }

enum { DESC = 2048 };
static void about(struct pq_pkg *k, int width) {
    char v[PQ_LINE], t[DESC], a[32];
    int b;
    ui_cpy(buf, k->name); ui_cat(buf, " "); ui_cat(buf, k->ver);
    ui_cat(buf, " ("); ui_cat(buf, k->arch); ui_cat(buf, ")");
    dl_line('b', buf);
    if (k->summary[0]) dl_wrap('n', k->summary, width);
    dl_line('n', "");
    if (pq_field(k->st, "description", t, DESC)) { dl_wrap('n', t, width); dl_line('n', ""); }
    if (k->flags & PF_DISK) dl_line('n', "Installed: part of the system this machine started from");
    else if (k->flags & PF_INST) {
        ui_cpy(buf, "Installed: "); ui_cat(buf, k->inst);
        if (k->flags & PF_UPD) { ui_cat(buf, "; "); ui_cat(buf, k->ver); ui_cat(buf, " is newer"); }
        dl_line('n', buf);
    } else dl_line('n', "Not installed");
    if (k->flags & PF_HELD) dl_line('n', "Held at its version by pkg revert (Lift the hold: pkg revert --undo)");
    if ((k->flags & PF_OFFLINE) && !(k->flags & PF_INST)) { ui_cpy(buf, "Needs the network: "); ui_cat(buf, repo_name(k->repo)); ui_cat(buf, " cannot be reached now"); dl_wrap('e', buf, width); }
    if (k->flags & PF_SYS) dl_line('g', "Part of the system: pkg will not remove it");
    ui_cpy(buf, "Size: ");
    if (k->kb) { kbytes(a, k->kb); ui_cat(buf, a); ui_cat(buf, " to download, "); }
    bytes(a, k->size); ui_cat(buf, a); ui_cat(buf, " installed");
    if (!(k->flags & PF_LOCAL)) dl_line('n', buf);
    if (pq_field(k->st, "licence", v, PQ_LINE)) { ui_cpy(buf, "Licence: "); ui_cat(buf, v); dl_line('n', buf); }
    if (pq_field(k->st, "provides", v, PQ_LINE) && v[0]) { ui_cpy(buf, "Provides: "); ui_cat(buf, v); dl_wrap('n', buf, width); }
    if (pq_field(k->st, "needs-base", v, PQ_LINE) && v[0]) {
        ui_cpy(buf, "Needs the base system "); ui_cat(buf, v); ui_cat(buf, " or newer");
        b = pq_find("base");
        if (b >= 0 && (pq->pk[b].flags & PF_INST) && pq->pk[b].inst[0]) { ui_cat(buf, "; this system has "); ui_cat(buf, pq->pk[b].inst); }
        dl_wrap('n', buf, width);
    }
    if (k->flags & PF_COMPAT) dl_line('n', "Runs here as a 32-bit program");
    if (k->flags & PF_NOFIT) { ui_cpy(buf, "Not for this system ("); ui_cat(buf, pq->arch); ui_cat(buf, ")"); dl_line('g', buf); }
    if (k->flags & PF_LOCAL) dl_line('g', "In no repository: installed here only");
    else {
        ui_cpy(buf, "From "); ui_cat(buf, repo_name(k->repo));
        if (k->repo >= 0 && pq->repo[k->repo].serial[0] && !ui_eq(pq->repo[k->repo].serial, "-")) {
            ui_cat(buf, ", set "); ui_cat(buf, pq->repo[k->repo].serial);
        }
        dl_wrap('g', buf, width);
    }
}

// a dependency's line: the name asked for, and what has it here
static void dep_line(char *name) {
    int j;
    struct pq_pkg *d;
    char a[PQ_LINE];
    j = pq_find(name);
    if (j < 0) { dl_pair('i', name, "in no repository"); return; }
    d = &pq->pk[j];
    a[0] = 0;
    if (!ui_eq(d->name, name)) { ui_cpy(a, d->name); ui_cat(a, ", "); }
    if (d->flags & PF_DISK) ui_cat(a, "installed (the system)");
    else if (d->flags & PF_INST) { ui_cat(a, "installed "); ui_cat(a, d->inst); }
    else ui_cat(a, "not installed");
    dl_pair('i', name, a);
}

static void dep_list(char *title, char *list) {
    char w[PQ_LINE], *p;
    int n, k;
    dl_line('b', title);
    n = 0;
    p = list;
    while (*p) {
        while (*p == ' ' || *p == ',') ++p;
        k = 0;
        while (*p && *p != ' ' && *p != ',') { if (k < PQ_LINE - 1) w[k++] = *p; ++p; }
        w[k] = 0;
        if (k) { dep_line(w); ++n; }
    }
    if (!n) dl_line('g', "  (none)");
    dl_line('n', "");
}

static void deps(struct pq_pkg *k) {
    char v[PQ_LINE], pr[PQ_LINE], w[PQ_LINE], *p;
    struct pq_pkg *o;
    int j, n, pass, by, q;
    pq_field(k->st, "depends", v, PQ_LINE); dep_list("Needs", v);
    pq_field(k->st, "recommends", v, PQ_LINE); dep_list("Recommends (installed with it unless told not to)", v);
    // required by: what names it, or a name it provides; installed first, which
    // are what would stop it being removed
    dl_line('b', "Required by");
    pq_field(k->st, "provides", pr, PQ_LINE);
    n = 0;
    pass = 0;
    while (pass < 2) {
        j = 0;
        while (j < pq->n) {
            o = &pq->pk[j];
            if (o != k && ((o->flags & PF_INST) != 0) == (pass == 0) && pq_field(o->st, "depends", v, PQ_LINE)) {
                by = pq_inlist(v, k->name);
                p = pr;
                while (!by && *p) {
                    while (*p == ' ') ++p;
                    q = 0; while (*p && *p != ' ') { if (q < PQ_LINE - 1) w[q++] = *p; ++p; }
                    w[q] = 0;
                    if (q && pq_inlist(v, w)) by = 1;
                }
                if (by) { dl_pair('i', o->name, pass == 0 ? "installed" : "not installed"); ++n; }
            }
            ++j;
        }
        ++pass;
    }
    if (!n) dl_line('g', "  (nothing)");
}

// a path as +FILES writes it, \ooo for an awkward byte (\040 a space)
static void unesc(char *out, char *s, int max) {
    int k;
    k = 0;
    while (*s && k < max - 1) {
        if (s[0] == '\\' && s[1] >= '0' && s[1] <= '7' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
            out[k++] = (s[1] - '0') * 64 + (s[2] - '0') * 8 + (s[3] - '0');
            s = s + 4;
        } else if (s[0] == '\\' && s[1] == '\\') { out[k++] = '\\'; s = s + 2; }
        else out[k++] = *s++;
    }
    out[k] = 0;
}

static int nextw(char **pp, char *out, int max) {
    char *p;
    int k;
    p = *pp;
    while (*p == ' ') ++p;
    k = 0;
    while (*p && *p != ' ' && *p != 10) { if (k < max - 1) out[k++] = *p; ++p; }
    out[k] = 0;
    *pp = p;
    return k > 0;
}

static void files(struct pq_pkg *k, int width) {
    char *p, *e, w[WK_PATH], z[WK_PATH], u[WK_PATH], from[16], a[32];
    int nf, nl, tot, head, errs, n;
    if (!pq->fdone || !ui_eq(pq->fname, k->name)) {
        ui_cpy(buf, "Reading "); ui_cat(buf, k->name); ui_cat(buf, "'s file list...");
        dl_line('g', buf);
        return;
    }
    // the count and the total first, from a look through
    nf = 0; nl = 0; tot = 0; from[0] = 0; errs = 0;
    p = pq->ftext ? pq->ftext : "";
    while (*p) {
        e = p;
        if (nextw(&e, w, WK_PATH)) {
            if (ui_eq(w, "@file")) { nextw(&e, z, WK_PATH); nextw(&e, z, WK_PATH); tot = tot + uatoi(z); ++nf; }
            else if (ui_eq(w, "@link")) ++nl;
            else if (ui_eq(w, "@files")) { nextw(&e, z, WK_PATH); nextw(&e, z, WK_PATH); nextw(&e, from, 16); }
            else ++errs;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    head = 0;
    if (from[0]) {
        ui_num(buf, nf); ui_cat(buf, nf == 1 ? " file, " : " files, "); bytes(a, tot); ui_cat(buf, a);
        if (nl) { ui_cat(buf, "; "); ui_num(a, nl); ui_cat(buf, a); ui_cat(buf, nl == 1 ? " link" : " links"); }
        dl_line('b', buf);
        if (ui_eq(from, "installed")) dl_line('g', "As installed on this machine");
        else if (ui_eq(from, "list")) dl_line('g', "From the repository's file list for the package");
        else dl_line('g', "Read from the package itself");
        head = 1;
    }
    p = pq->ftext ? pq->ftext : "";
    while (*p) {
        e = p;
        if (nextw(&e, w, WK_PATH)) {
            if (ui_eq(w, "@file")) {
                nextw(&e, z, WK_PATH); unesc(u, z, WK_PATH);
                nextw(&e, z, WK_PATH); bytes(a, uatoi(z));
                dl_pair('n', u, a);
            } else if (ui_eq(w, "@link")) {
                nextw(&e, z, WK_PATH); unesc(u, z, WK_PATH); ui_ncat(u, " -> ", WK_PATH);
                nextw(&e, z, WK_PATH); unesc(w, z, WK_PATH); ui_ncat(u, w, WK_PATH);
                dl_line('n', u);
            } else if (ui_eq(w, "@error")) {
                // what pkg said instead (-P's @error NAME WHY), as "NAME: WHY"
                nextw(&e, z, WK_PATH);
                while (*e == ' ') ++e;
                ui_ncpy(u, z, WK_PATH); ui_ncat(u, ": ", WK_PATH);
                n = ui_len(u);
                while (*e && *e != 10 && n < WK_PATH - 1) u[n++] = *e++;
                u[n] = 0;
                dl_wrap('e', u, width);
            } else if (!ui_eq(w, "@files")) {
                // ... or not as -P has it (pkg: ...)
                e = p; while (*e && *e != 10) ++e;
                dl_add('e', p, e - p, 0);
            }
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    if (!head && !errs) dl_line('g', "pkg listed no files.");
}

// the details of the package chosen, built again when it, the tab, the
// width or pkg's answers change
static void details(struct pkgs *s, int width) {
    struct pq_pkg *k;
    k = chosen(s);
    if (k && s->tab == T_FILES) pq_files(k->name);
    if (k && ui_eq(s->dname, k->name) && s->dtab == s->tab && s->dwidth == width && s->dgen == gen) return;
    if (!k && !s->dname[0] && s->dgen == gen) return;
    if (!k || !ui_eq(s->dname, k->name) || s->dtab != s->tab) s->dtop = 0;
    dl_reset();
    if (k) ui_ncpy(s->dname, k->name, 48); else s->dname[0] = 0;
    s->dtab = s->tab; s->dwidth = width; s->dgen = gen;
    if (!k) { dl_line('g', pq->have ? "No package is chosen." : "Reading the package list..."); return; }
    if (s->tab == T_ABOUT) about(k, width);
    else if (s->tab == T_DEPS) deps(k);
    else files(k, width);
}

// pkg started: what it says read every 50 ms until it ends (timer 2, pkgs_fast)
static void poll(struct win *w) {
    if (S(w)->polling) return;
    S(w)->polling = 1;
    wk_timer(w->id, 2, 50);
}

// ---- drawing ----

static char *tabs[NTABS] = { "About", "Dependencies", "Files" };
static int cw_[NCOLS];
static char *hd[NCOLS];
static char hdb[NCOLS * 24];

// the layout, from the client area: the categories' pane, the list, the details
struct lay { int by, bh, lx, lw, listh, dy, dh; };
static void layout(struct pkgs *s, int cw, int ch, int banner, struct lay *L) {
    if (s->catw < CAT_MIN) s->catw = CAT_W;
    if (s->catw > cw - SPW - LIST_MIN) s->catw = cw - SPW - LIST_MIN;
    if (s->catw < CAT_MIN) s->catw = CAT_MIN;
    L->by = TOOL_H + (banner ? BAN_H : 0);
    L->bh = ch - L->by - STAT_H;
    L->lx = 4 + s->catw + SPW;
    L->lw = cw - L->lx - 4;
    L->listh = (L->bh * 46) / 100;
    if (L->listh < HDR_H + 4 * ROW_H + 6) L->listh = HDR_H + 4 * ROW_H + 6;
    L->dy = L->by + L->listh + 4;
    L->dh = L->bh - L->listh - 4 - TAB_H;
}
static int list_rows(struct lay *L) { int r; r = (L->listh - HDR_H - 6) / ROW_H; return r < 1 ? 1 : r; }
static int detail_rows(struct lay *L) { int r; r = (L->dh - 8) / ROW_H; return r < 1 ? 1 : r; }
static int cat_rows(struct lay *L) { int r; r = (L->bh - 6) / ROW_H; return r < 1 ? 1 : r; }

// the columns' widths across the list (less its scroll bar)
static void columns(struct pkgs *s, int lw) {
    int a, k;
    a = lw - 4 - SB;
    cw_[0] = 20;
    cw_[1] = (a * 24) / 100;
    cw_[2] = (a * 15) / 100;
    cw_[3] = (a * 15) / 100;
    cw_[4] = 64;
    cw_[5] = a - cw_[0] - cw_[1] - cw_[2] - cw_[3] - cw_[4];
    hd[0] = "";
    k = 1;
    while (k < NCOLS) {
        hd[k] = hdb + k * 24;
        ui_cpy(hd[k], k == 1 ? "Name" : k == 2 ? "Installed" : k == 3 ? "Newest" : k == 4 ? "Size" : "Summary");
        if (s->sort == k - 1) ui_cat(hd[k], s->desc ? " v" : " ^");
        ++k;
    }
}

// TEXT in a box W wide at X, cut at its right
static void cell(int x, int y, int w, int rgb, int font, char *text) {
    d_clip(x, y, w - 4, ROW_H);
    d_text(x, y + 1, rgb, font, text);
    d_clip_end();
}

static void mark(int x, int y, struct pq_pkg *k) {
    int c, m;
    char *t;
    c = 0; t = 0;
    m = pq_mark(k->name);
    if (m) {
        // marked: what will be done, on white with its colour's edge
        c = m == MK_REMOVE ? C_MKR : m == MK_INSTALL ? C_MKI : C_MKU;
        t = m == MK_REMOVE ? "-" : m == MK_INSTALL ? "+" : m == MK_UPGRADE ? "^" : "r";
        d_rect(x + 3, y + 1, 13, 13, 0xffffff); d_recto(x + 3, y + 1, 13, 13, c);
        d_text(x + 6, y + 1, c, F_BOLD, t);
        return;
    }
    if (k->flags & PF_HELD) { c = C_HELDM; t = "h"; }
    else if (k->flags & PF_UPD) { c = C_UPDM; t = "u"; }
    else if (k->flags & PF_INST) { c = C_INSTM; t = "i"; }
    if (!c) { d_recto(x + 4, y + 2, 11, 11, C_GREY); return; }
    d_rect(x + 4, y + 2, 11, 11, c);
    d_text(x + 7, y + 1, 0xffffff, F_BOLD, t);
}

// the list's age, for the status line: the newest a network repository
// gave, else a folder's, else none
static void list_state(char *out) {
    int r, best, age, dir;
    char a[48];
    out[0] = 0;
    if (pq->busy == PB_READ) { ui_cpy(out, "Reading the package list..."); return; }
    if (pq->busy == PB_FETCH) { ui_cpy(out, "Looking for a newer package list..."); return; }
    if (pq->busy == PB_REFRESH) { ui_cpy(out, "Fetching the package list..."); return; }
    best = 0; age = 0 - 1; dir = 0;
    r = 0;
    while (r < pq->nrepo) {
        if (ui_eq(pq->repo[r].state, "fetched")) best = 3;
        else if ((ui_eq(pq->repo[r].state, "kept") || ui_eq(pq->repo[r].state, "old")) && best < 3) {
            if (best < 2 || (pq->repo[r].age >= 0 && pq->repo[r].age < age)) age = pq->repo[r].age;
            best = 2;
        } else if (ui_eq(pq->repo[r].state, "dir")) dir = 1;
        ++r;
    }
    if (best == 3) ui_cpy(out, "List fetched just now");
    else if (best == 2) { ui_cpy(out, "List from "); ui_cat(out, ago(a, age)); ui_cat(out, " ago"); }
    else if (dir) ui_cpy(out, "List from a folder");
    else ui_cpy(out, "No package list");
}

// the banner over the panes: why the list is old or missing, or Refresh's failure
static int banner(char *out) {
    int r;
    char a[48];
    out[0] = 0;
    if (!pq || !pq->have) return 0;
    if (pq->refresh_err[0]) { ui_cpy(out, "Refresh: "); ui_ncat(out, pq->refresh_err, PQ_LINE * 2); return 1; }
    r = 0;
    while (r < pq->nrepo) {
        if (ui_eq(pq->repo[r].state, "old")) {
            ui_cpy(out, "This list is from "); ui_cat(out, ago(a, pq->repo[r].age));
            ui_cat(out, " ago: "); ui_ncat(out, pq->repo[r].url, PQ_LINE * 2);
            ui_ncat(out, " cannot be reached", PQ_LINE * 2);
            if (pq->repo[r].why[0]) { ui_ncat(out, " (", PQ_LINE * 2); ui_ncat(out, pq->repo[r].why, PQ_LINE * 2); ui_ncat(out, ")", PQ_LINE * 2); }
            ui_ncat(out, ".", PQ_LINE * 2);
            return 1;
        }
        if (ui_eq(pq->repo[r].state, "none")) {
            ui_cpy(out, "No package list from "); ui_ncat(out, pq->repo[r].url, PQ_LINE * 2);
            if (pq->repo[r].why[0]) { ui_ncat(out, ": ", PQ_LINE * 2); ui_ncat(out, pq->repo[r].why, PQ_LINE * 2); }
            ui_ncat(out, ". Installed packages are shown as this machine records them.", PQ_LINE * 2);
            return 1;
        }
        ++r;
    }
    if (pq->n == 0 && pq->msg[0]) { ui_ncpy(out, pq->msg, PQ_LINE * 2); return 1; }
    return 0;
}
static char btext[PQ_LINE * 2];

static void draw_cats(struct pkgs *s, struct lay *L) {
    int k, y, rows, fg;
    struct cat *c;
    d_rect(4, L->by, s->catw, L->bh, C_WHITE);
    d_bevel(4, L->by, s->catw, L->bh, B_SUNKEN);
    rows = cat_rows(L);
    if (s->ctop > ncats - rows) s->ctop = ncats - rows;
    if (s->ctop < 0) s->ctop = 0;
    y = L->by + 3;
    k = s->ctop;
    while (k < ncats && k < s->ctop + rows) {
        c = &cats[k];
        if (c->kind == CK_SEP) d_rect(10, y + ROW_H / 2, s->catw - 12, 1, C_SHADOW);
        else {
            fg = C_DARK;
            if (k == s->cat) {
                d_rect(6, y, s->catw - 4, ROW_H, s->focus == FO_CATS ? C_SEL : ui_mix(C_WHITE, C_SEL, 1, 3));
                if (s->focus == FO_CATS) fg = C_WHITE;
            }
            ui_cpy(buf, c->label); ui_cat(buf, " ("); ui_num(buf + ui_len(buf), c->n); ui_cat(buf, ")");
            d_clip(8, y, s->catw - 8, ROW_H);
            d_text(10 + c->ind * 14, y + 1, fg, c->kind <= CK_UPD || c->kind == CK_GAMES || c->kind == CK_MARK ? F_BOLD : F_SANS, buf);
            d_clip_end();
        }
        y = y + ROW_H;
        ++k;
    }
}

static void draw_list(struct pkgs *s, struct lay *L) {
    int k, y, x, rows, fg, c;
    struct pq_pkg *p;
    char a[48];
    d_rect(L->lx, L->by, L->lw, L->listh, C_WHITE);
    d_bevel(L->lx, L->by, L->lw, L->listh, B_SUNKEN);
    columns(s, L->lw);
    ui_header(L->lx + 2, L->by + 2, cw_, hd, NCOLS);
    rows = list_rows(L);
    if (s->sel >= 0 && s->sel < s->top) s->top = s->sel;
    if (s->sel >= s->top + rows) s->top = s->sel - rows + 1;
    if (s->top > s->nvis - rows) s->top = s->nvis - rows;
    if (s->top < 0) s->top = 0;
    y = L->by + 2 + HDR_H + 1;
    if (!s->nvis) {
        if (!pq->have) ui_cpy(buf, "Reading the package list...");
        else if (s->find[0]) { ui_cpy(buf, "No package here has \""); ui_cat(buf, s->find); ui_cat(buf, "\" in its name or summary."); }
        else ui_cpy(buf, "No packages here.");
        cell(L->lx + 10, y + 4, L->lw - 20, C_GREY, F_SANS, buf);
    }
    k = s->top;
    while (k < s->nvis && k < s->top + rows) {
        p = &pq->pk[s->vis[k]];
        fg = (p->flags & PF_OFFLINE) && !(p->flags & PF_INST) ? C_GREY : C_DARK;
        if (k == s->sel) {
            d_rect(L->lx + 2, y, L->lw - 4 - SB, ROW_H, s->focus == FO_LIST ? C_SEL : ui_mix(C_WHITE, C_SEL, 1, 3));
            if (s->focus == FO_LIST) fg = C_WHITE;
        }
        x = L->lx + 2;
        c = 0;
        mark(x, y, p); x = x + cw_[c++];
        cell(x + 4, y, cw_[c], fg, (p->flags & PF_UPD) ? F_BOLD : F_SANS, p->name); x = x + cw_[c++];
        cell(x + 4, y, cw_[c], fg, F_SANS, (p->flags & PF_DISK) ? "(system)" : p->inst[0] ? p->inst : "-"); x = x + cw_[c++];
        cell(x + 4, y, cw_[c], fg, F_SANS, (p->flags & PF_LOCAL) ? "-" : p->ver); x = x + cw_[c++];
        if (p->size) bytes(a, p->size); else ui_cpy(a, "");
        cell(x + cw_[c] - 8 - ui_len(a) * CHW, y, ui_len(a) * CHW + 8, fg, F_SANS, a); x = x + cw_[c++];
        cell(x + 4, y, cw_[c], fg, F_SANS, p->summary);
        y = y + ROW_H;
        ++k;
    }
    ui_scrollbar(L->lx + L->lw - 2 - SB, L->by + 2 + HDR_H, L->listh - HDR_H - 4, s->nvis, rows, s->top);
}

// the details' rows shown: less the Lift the hold button's room under them
static int hold_btn(struct pkgs *s) { return s->tab == T_ABOUT && chosen(s) && (chosen(s)->flags & PF_HELD) && s->may; }
static int drows(struct pkgs *s, struct lay *L) {
    int r;
    r = detail_rows(L);
    if (hold_btn(s)) { r = r - 2; if (r < 1) r = 1; }
    return r;
}
static void draw_details(struct pkgs *s, struct lay *L) {
    int k, y, rows, st, x, rx, n, fg, font;
    char *t, *r;
    details(s, (L->lw - 40) / CHW);
    // the page, then the tabs over its top edge
    d_bevel(L->lx, L->dy + TAB_H - 1, L->lw, L->dh + 1, B_RAISED);
    ui_tabs(L->lx + 4, L->dy, tabs, NTABS, s->tab);
    d_rect(L->lx + 2, L->dy + TAB_H + 1, L->lw - 4, L->dh - 3, C_WHITE);
    rows = drows(s, L);
    if (s->dtop > dn - rows) s->dtop = dn - rows;
    if (s->dtop < 0) s->dtop = 0;
    y = L->dy + TAB_H + 4;
    k = s->dtop;
    rx = L->lx + L->lw - 10 - (dn > rows ? SB : 0);
    while (k < dn && k < s->dtop + rows) {
        t = dbuf + dat[k];
        st = *t; ++t;
        r = t; while (*r && *r != 9) ++r;
        n = r - t;
        x = L->lx + 10 + (st == 'i' ? 14 : 0);
        fg = st == 'g' ? C_GREY : st == 'e' ? C_ERR : C_DARK;
        font = st == 'b' ? F_BOLD : F_SANS;
        d_clip(L->lx + 4, y, rx - L->lx - 4 - (*r ? 70 : 0), ROW_H);
        d_textn(x, y + 1, fg, 11, font, 0, t, n);
        d_clip_end();
        if (*r) d_text(rx - ui_len(r + 1) * CHW, y + 1, st == 'i' ? C_GREY : fg, F_SANS, r + 1);
        y = y + ROW_H;
        ++k;
    }
    if (dn > rows) ui_scrollbar(L->lx + L->lw - 2 - SB, L->dy + TAB_H + 1, L->dh - 3, dn, rows, s->dtop);
    // the keys' pane (Tab): its edge in the selection's colour
    if (s->focus == FO_DETAILS) d_recto(L->lx + 2, L->dy + TAB_H + 1, L->lw - 4, L->dh - 3, C_SEL);
    if (hold_btn(s))
        ui_button(L->lx + L->lw - 130 - (dn > rows ? SB : 0), L->dy + TAB_H + L->dh - 32, 116, 24, "Lift the hold", 0, 0);
}

// ---- the page over the list: the plan, the changes running, their end ----

static char *op_word(int op) { return op == MK_REMOVE ? "remove" : op == MK_UPGRADE ? "upgrade" : op == MK_REINSTALL ? "install again" : op == MK_UNHOLD ? "lift the hold" : "install"; }

// the plan's changes of kind OP, under TITLE; the bytes they add or take into *DISK
static void page_chg(int op, char *title, long long *disk) {
    int k, n, j;
    struct pq_chg *c;
    char a[48];
    n = 0;
    k = 0;
    while (k < pq->nchg) {
        c = &pq->chg[k];
        if (c->op == op) {
            if (!n) dl_line('b', title);
            ++n;
            ui_cpy(buf, c->name); ui_cat(buf, " "); ui_cat(buf, c->ver); ui_cat(buf, " ("); ui_cat(buf, c->arch); ui_cat(buf, ")");
            // one not marked: pkg brings it (a dependency, a recommendation, the base first)
            if (op != MK_REMOVE && !pq_mark(c->name)) ui_cat(buf, ", needed");
            a[0] = 0;
            if (op != MK_REMOVE && c->kb) kbytes(a, c->kb);
            dl_pair('i', buf, a);
            // (an upgrade or a reinstall takes about the room the version there takes)
            j = pq_find(c->name);
            if (j >= 0 && (op == MK_REMOVE || op == MK_INSTALL)) *disk = *disk + (op == MK_REMOVE ? 0 - (long long)pq->pk[j].size : (long long)pq->pk[j].size);
        }
        ++k;
    }
    if (n) dl_line('n', "");
}

// the plan's installs whose repository is not answering: refused, as pkg would refuse them
// when it came to fetch them (once a plan, each said in the log)
static int off_said;
static void offline_check() {
    int k, j;
    struct pq_chg *c;
    char l[PQ_LINE];
    if (pq->ap != AP_PLANNED) { off_said = 0; return; }
    if (off_said) return;
    off_said = 1;
    k = 0;
    while (k < pq->nchg) {
        c = &pq->chg[k];
        j = 0;
        while (j < pq->n && !ui_eq(pq->pk[j].name, c->name)) ++j;
        if (c->op != MK_REMOVE && j < pq->n && (pq->pk[j].flags & PF_OFFLINE)) {
            ui_cpy(l, c->name); ui_cat(l, ": needs the network: "); ui_ncat(l, repo_name(pq->pk[j].repo), PQ_LINE); ui_ncat(l, " cannot be reached now", PQ_LINE);
            if (pq->aplog && pq->aplen + ui_len(l) + 2 < PQ_LOG) { ui_cpy(pq->aplog + pq->aplen, l); pq->aplen = pq->aplen + ui_len(l); pq->aplog[pq->aplen++] = 10; pq->aplog[pq->aplen] = 0; }
            ++pq->nerr;
        }
        ++k;
    }
}
// the kernel or the base system among the plan's
static int sys_first() {
    int k, j;
    k = 0;
    while (k < pq->nchg) {
        j = pq_find(pq->chg[k].name);
        if (pq->chg[k].op != MK_REMOVE && j >= 0 && (pq->pk[j].flags & PF_SYS)) return 1;
        ++k;
    }
    return 0;
}

static void page_log(int width) {
    char *p, *e;
    p = pq->aplog ? pq->aplog : "";
    while (*p) {
        e = p; while (*e && *e != 10) ++e;
        // what was done plain; anything else pkg or doas said in red
        dl_add(!memcmp(p, "Installed ", 10) || !memcmp(p, "Removed ", 8) ? 'n' : 'e', p, e - p, 0);
        p = *e ? e + 1 : e;
    }
}

static void page_build(struct pkgs *s, int width) {
    long long disk;
    char a[48];
    dl_reset();
    s->dname[0] = 0; s->dgen = 0;     // the details built again after
    if (s->mode == MD_CHANGES) {
        if (pq->ap == AP_PLANNING) { dl_line('g', "Asking pkg what the marks bring..."); return; }
        offline_check();
        dl_line('b', pq->nerr ? "These changes cannot be made as they are:" : "These changes will be made:");
        dl_line('n', "");
        if (pq->nerr) { page_log(width); dl_line('n', ""); dl_line('g', "Change the marks, then Apply again."); return; }
        if (pq->unhold) { dl_line('b', "The hold pkg revert put on the packages is lifted (pkg revert --undo)"); dl_line('n', ""); }
        disk = 0;
        page_chg(MK_REMOVE, "To remove", &disk);
        page_chg(MK_INSTALL, "To install", &disk);
        page_chg(MK_UPGRADE, "To upgrade", &disk);
        page_chg(MK_REINSTALL, "To install again", &disk);
        if (!pq->nchg) dl_line('g', pq->unhold ? "Nothing then needs upgrading." : "Nothing to do: pkg says each is as marked already.");
        else if (sys_first()) dl_line('g', "The kernel and the base system come first, as pkg orders them; a new kernel runs after a restart.");
        ui_cpy(buf, "Download: "); kbytes(a, pq->total_kb); ui_cat(buf, pq->total_kb ? a : "nothing");
        ui_cat(buf, "; on disk: ");
        if (disk < 0) { ui_cat(buf, "-"); disk = 0 - disk; } else ui_cat(buf, "+");
        bytes(a, disk > 2147483647 ? 2147483647 : (int)disk); ui_cat(buf, a);
        dl_line('n', buf);
        if (s->may == 1) dl_line('g', "Apply asks for your password: changing packages is the administrator's.");
        return;
    }
    // the run, and its end
    if (pq->ap == AP_RUNNING) {
        ui_cpy(buf, "Changing the packages: step "); ui_num(buf + ui_len(buf), pq->apstep + 1);
        ui_cat(buf, " of "); ui_num(buf + ui_len(buf), pq->napstep); ui_cat(buf, " ("); ui_cat(buf, op_word(pq->apop)); ui_cat(buf, ")");
        dl_line('b', buf);
        if (pq->pcur[0]) { ui_cpy(buf, "Now: "); ui_cat(buf, pq->pcur); if (pq->ppath[0]) { ui_cat(buf, "  "); ui_ncat(buf, pq->ppath, PQ_LINE * 2); } dl_line('n', buf); }
        else dl_line('n', "");
    } else if (pq->ap == AP_DONE) {
        ui_cpy(buf, "Done: "); ui_num(buf + ui_len(buf), pq->ndone); ui_cat(buf, pq->ndone == 1 ? " package changed." : " packages changed.");
        if (pq->unhold) ui_cat(buf, " The hold is lifted.");
        dl_line('b', buf);
        dl_line('n', pq->restart ? "A new kernel is installed: it runs once the machine restarts." : "");
    } else {
        dl_line('e', "The changes stopped:");
        dl_line('n', "");
    }
    dl_line('n', "");
    page_log(width);
}

static int page_btn_y(struct lay *L) { return L->by + L->bh - 34; }

static void draw_page(struct pkgs *s, struct lay *L) {
    int k, y, rows, st, x, n, fg, rx, by;
    char *t, *r;
    page_build(s, (L->lw - 40) / CHW);
    d_rect(L->lx, L->by, L->lw, L->bh, C_WHITE);
    d_bevel(L->lx, L->by, L->lw, L->bh, B_SUNKEN);
    by = page_btn_y(L);
    rows = (by - L->by - 10) / ROW_H;
    if (s->ptop > dn - rows) s->ptop = dn - rows;
    if (s->ptop < 0) s->ptop = 0;
    y = L->by + 6;
    rx = L->lx + L->lw - 14 - (dn > rows ? SB : 0);
    k = s->ptop;
    while (k < dn && k < s->ptop + rows) {
        t = dbuf + dat[k];
        st = *t; ++t;
        r = t; while (*r && *r != 9) ++r;
        n = r - t;
        x = L->lx + 12 + (st == 'i' ? 16 : 0);
        fg = st == 'g' ? C_GREY : st == 'e' ? C_ERR : C_DARK;
        d_clip(L->lx + 4, y, rx - L->lx - 4 - (*r ? 70 : 0), ROW_H);
        d_textn(x, y + 1, fg, 11, st == 'b' ? F_BOLD : F_SANS, 0, t, n);
        d_clip_end();
        if (*r) d_text(rx - ui_len(r + 1) * CHW, y + 1, C_GREY, F_SANS, r + 1);
        y = y + ROW_H;
        ++k;
    }
    if (dn > rows) ui_scrollbar(L->lx + L->lw - 2 - SB, L->by + 2, by - L->by - 6, dn, rows, s->ptop);
    // the progress of the package now
    if (s->mode == MD_RUN && pq->ap == AP_RUNNING && pq->pall > 0) ui_progress(L->lx + 12, by - 30, L->lw - 24, 16, pq->pdone, pq->pall);
    if (s->mode == MD_CHANGES) {
        if (pq->ap == AP_PLANNED && !pq->nerr && (pq->nchg || pq->unhold)) ui_button(L->lx + L->lw - 200, by, 90, 24, "Apply", 0, 1);
        ui_button(L->lx + L->lw - 100, by, 90, 24, "Back", 0, 0);
    } else if (pq->ap != AP_RUNNING) ui_button(L->lx + L->lw - 100, by, 90, 24, "Close", 0, 1);
}

void pkgs_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct pkgs *s;
    struct lay L;
    int b, k, inst, upd, n;
    char st[96];
    s = S(w);
    if (s->gen != gen) {
        // the category chosen found again in the new list's (its row may have moved)
        cats_build();
        k = 0;
        while (k < ncats && !(cats[k].kind == s->catkind && ui_eq(cats[k].group, s->catgroup))) ++k;
        s->cat = k < ncats ? k : 0;
        relist(s);
    }
    b = banner(btext);
    layout(s, cw, ch, b, &L);
    s->cw = cw; s->ch = ch;
    d_rect(0, 0, cw, ch, C_FACE);
    // the toolbar: Refresh, the search field
    ui_button(6, 5, 80, 22, "Refresh", pq->busy != PB_NONE, 0);
    ui_cpy(buf, "Apply ("); ui_num(buf + ui_len(buf), pq_nmarks()); ui_cat(buf, ")");
    ui_button(APPLY_X, 5, BTN_W, 22, buf, s->mode != MD_LIST, 0);
    ui_button(UNDO_X, 5, BTN_W, 22, "Undo marks", s->mode != MD_LIST, 0);
    ui_button(UPALL_X, 5, BTN_W, 22, "Upgrade all", s->mode != MD_LIST, 0);
    if (s->mode != MD_LIST || !s->may || !updates()) { d_rect(UPALL_X + 2, 7, BTN_W - 4, 18, ui_mix(C_LIGHT, C_FACE, 1, 2)); d_text(UPALL_X + (BTN_W - 66) / 2, 10, C_GREY, F_SANS, "Upgrade all"); }
    if (s->mode != MD_LIST || !pq_nmarks() || !s->may) { d_rect(APPLY_X + 2, 7, BTN_W - 4, 18, ui_mix(C_LIGHT, C_FACE, 1, 2)); d_text(APPLY_X + (BTN_W - ui_len(buf) * 6) / 2, 10, C_GREY, F_SANS, buf); }
    d_text(FIND_L, 10, C_DARK, F_SANS, "Search:");
    ui_field(FIND_X, 5, find_w(cw), s->find, s->caret, focused && s->focus == FO_FIND);
    if (b) {
        d_rect(4, TOOL_H, cw - 8, BAN_H - 2, C_BAN);
        d_recto(4, TOOL_H, cw - 8, BAN_H - 2, C_BANLINE);
        d_clip(6, TOOL_H, cw - 12, BAN_H - 2);
        d_text(10, TOOL_H + 3, 0x000000, F_SANS, btext);
        d_clip_end();
    }
    draw_cats(s, &L);
    ui_splitter(4 + s->catw, L.by, SPW, L.bh);
    if (s->mode != MD_LIST) draw_page(s, &L);
    else { draw_list(s, &L); draw_details(s, &L); }
    if (pq_running()) poll(w);     // a file list asked for as the details were built
    // the status line: counts, and the list's age
    inst = 0; upd = 0; n = 0;
    k = 0;
    while (k < pq->n) {
        if (listed(&pq->pk[k])) { ++n; if (pq->pk[k].flags & PF_INST) ++inst; if (pq->pk[k].flags & PF_UPD) ++upd; }
        ++k;
    }
    d_bevel(2, ch - STAT_H + 2, cw - 4, STAT_H - 4, B_SUNKEN);
    buf[0] = 0;
    // narrowed by the category or a search: how many of them are shown
    if (s->nvis != n) { ui_num(buf, s->nvis); ui_cat(buf, " shown of "); }
    ui_num(buf + ui_len(buf), n); ui_cat(buf, n == 1 ? " package, " : " packages, ");
    ui_num(buf + ui_len(buf), inst); ui_cat(buf, " installed, ");
    ui_num(buf + ui_len(buf), upd); ui_cat(buf, upd == 1 ? " update" : " updates");
    d_text(8, ch - STAT_H + 6, C_DARK, F_SANS, buf);
    list_state(st);
    if (!s->may) ui_cpy(st, "Only an administrator can change packages (/etc/doas.conf)");
    // a narrow window (640x480): the shorter words, then cut at the counts
    k = 8 + ui_len(buf) * CHW + 16;
    if (!s->may && cw - 10 - ui_len(st) * CHW < k) ui_cpy(st, "Only an administrator can change packages");
    n = cw - 10 - ui_len(st) * CHW;
    if (n < k) n = k;
    d_clip(n, ch - STAT_H + 4, cw - 8 - n, STAT_H - 8);
    d_text(n, ch - STAT_H + 6, C_DARK, F_SANS, st);
    d_clip_end();
}

// ---- input ----

static void choose(struct win *w, int k) {
    struct pkgs *s;
    s = S(w);
    if (k >= s->nvis) k = s->nvis - 1;
    if (k < 0) k = s->nvis ? 0 : 0 - 1;
    s->sel = k;
    if (k >= 0) ui_ncpy(s->selname, pq->pk[s->vis[k]].name, 48);
    if (s->tab == T_FILES && k >= 0) { pq_files(s->selname); poll(w); }
}

static void cat_choose(struct win *w, int k) {
    struct pkgs *s;
    s = S(w);
    if (k < 0 || k >= ncats || cats[k].kind == CK_SEP) return;
    s->cat = k;
    s->catkind = cats[k].kind;
    ui_ncpy(s->catgroup, cats[k].group, 32);
    relist(s);
    s->top = 0;
    choose(w, s->sel);
}

static void tab_choose(struct win *w, int k) {
    struct pkgs *s;
    struct pq_pkg *p;
    s = S(w);
    s->tab = k;
    p = chosen(s);
    if (k == T_FILES && p) { pq_files(p->name); poll(w); }
}

// the marks a package may have here: what it is now decides
static int may_mark(struct pq_pkg *k, int op) {
    if (op == MK_NONE) return 1;
    if (op == MK_INSTALL) return !(k->flags & PF_INST) && !(k->flags & PF_NOFIT);
    if (op == MK_REMOVE) return (k->flags & PF_INST) && !(k->flags & PF_DISK) && !(k->flags & PF_SYS);
    if (op == MK_UPGRADE) return (k->flags & PF_UPD) != 0;
    return (k->flags & PF_INST) && !(k->flags & PF_DISK) && !(k->flags & PF_LOCAL);    // reinstall
}
static void set_mark(struct win *w, struct pq_pkg *k, int op) {
    struct pkgs *s;
    s = S(w);
    if (!s->may || s->mode != MD_LIST || !may_mark(k, op)) return;
    pq_set_mark(k->name, op);
    ++gen;                         // the counts and the Marked category
}
// Space or a double click: the mark it most likely wants, or none again
static void toggle_mark(struct win *w) {
    struct pq_pkg *k;
    struct pkgs *s;
    s = S(w);
    if (!(k = chosen(s))) return;
    if (!s->may) { msgbox(w, "Packages", "Only an administrator can change packages: doas has no rule for you (/etc/doas.conf).", 0, A_PKGSAID); return; }
    if (pq_mark(k->name)) set_mark(w, k, MK_NONE);
    else if (k->flags & PF_UPD) set_mark(w, k, MK_UPGRADE);
    else if (!(k->flags & PF_INST)) set_mark(w, k, MK_INSTALL);
    else if (may_mark(k, MK_REMOVE)) set_mark(w, k, MK_REMOVE);
    else msgbox(w, "Packages", (k->flags & PF_SYS) || (k->flags & PF_DISK) ? "This package is part of the system: pkg will not remove it." : "Nothing to mark: it is installed and up to date.", 0, A_PKGSAID);
}

static char *pop[8];
static char popb[6 * 24];
static void popup(struct win *w, int x, int y) {
    struct pq_pkg *k;
    int j;
    char *lab;
    if (!(k = chosen(S(w)))) return;
    j = 0;
    while (j < 5) {
        lab = j == 0 ? "Install" : j == 1 ? "Remove" : j == 2 ? "Upgrade" : j == 3 ? "Reinstall" : "Unmark";
        pop[j] = popb + j * 24;
        pop[j][0] = 0;
        // greyed where it does not apply (or for one who may not change packages)
        if (!S(w)->may || !may_mark(k, j == 4 ? MK_NONE : j + 1) || (j == 4 && !pq_mark(k->name))) { pop[j][0] = WK_GREY; pop[j][1] = 0; }
        ui_cat(pop[j], lab);
        ++j;
    }
    pop[5] = 0;
    // a held package's: Lift the hold (pkg revert --undo), as in About
    if ((k->flags & PF_HELD) && S(w)->may) { pop[5] = "Lift the hold"; pop[6] = 0; }
    wk_popup(w->id, x, y, pop);
}

// Apply: the plan first, as the user
static void apply(struct win *w) {
    struct pkgs *s;
    s = S(w);
    if (s->mode != MD_LIST || !pq_nmarks() || !s->may || pq_running()) return;
    s->mode = MD_CHANGES; s->ptop = 0;
    off_said = 0;
    pq_plan();
    poll(w);
}
// Upgrade all: every update marked (held ones aside), then Apply's plan
static void upgrade_all(struct win *w) {
    struct pkgs *s;
    int k;
    s = S(w);
    if (s->mode != MD_LIST || !s->may || !updates()) return;
    k = 0;
    while (k < pq->n) {
        if ((pq->pk[k].flags & PF_UPD) && !(pq->pk[k].flags & PF_HELD) && listed(&pq->pk[k])) pq_set_mark(pq->pk[k].name, MK_UPGRADE);
        ++k;
    }
    ++gen;
    apply(w);
}
// Lift the hold: pkg revert --undo's plan
static void unhold(struct win *w) {
    struct pkgs *s;
    s = S(w);
    if (s->mode != MD_LIST || !s->may || pq_running()) return;
    s->mode = MD_CHANGES; s->ptop = 0;
    off_said = 0;
    pq_plan_unhold();
    poll(w);
}
// the pop-up menu's choice (popup)
void pkgs_command(struct win *w, int menu, int item) {
    struct pq_pkg *k;
    if (menu != WK_POPUP || !(k = chosen(S(w)))) return;
    if (item == 5) { unhold(w); mark_win_dirty(w); return; }
    set_mark(w, k, item == 4 ? MK_NONE : item + 1);
    mark_win_dirty(w);
}

// the plan's Apply: as the administrator
static void apply_now(struct win *w) {
    struct pkgs *s;
    s = S(w);
    if (pq->ap != AP_PLANNED || pq->nerr || (!pq->nchg && !pq->unhold)) return;
    // a password given in the last five minutes (doas.conf's persist) is asked for again only if it has run out
    if (s->may == 1) s->may = desk_admin_may();
    if (s->may == 1) {
        s->pw[0] = 0;
        wk_passbox(w->id, A_PKGPW, "Administrator", "Changing packages is the administrator's. Your password:", s->pw, 129);
        return;
    }
    s->mode = MD_RUN; s->ptop = 0;
    pq_apply("");
    poll(w);
}
static void page_close(struct win *w) {
    struct pkgs *s;
    s = S(w);
    s->mode = MD_LIST;
    if (pq->restart) msgbox(w, "Packages", "A new kernel is installed. Restart the machine now?", 1, A_PKGBOOT);
    pq_ap_reset();
    ++gen;
}

// what doas said, once the changes stopped for it
static void ap_check(struct win *w) {
    struct pkgs *s;
    s = S(w);
    if (s->mode != MD_RUN) return;
    if (pq->ap == AP_BADPW) {
        s->mode = MD_CHANGES; pq->ap = AP_PLANNED;
        msgbox(w, "Administrator", "Wrong password, or you may not act as the administrator (/etc/doas.conf: the wheel group).", 0, A_PKGSAID);
    } else if (pq->ap == AP_NEEDPW) {
        // persist's five minutes ran out: asked for now
        s->may = 1;
        s->pw[0] = 0;
        wk_passbox(w->id, A_PKGPW, "Administrator", "Changing packages is the administrator's. Your password:", s->pw, 129);
    } else if (pq->ap == AP_DENIED) {
        s->may = 0; s->mode = MD_LIST; pq_ap_reset();
        msgbox(w, "Packages", "Only an administrator can change packages: doas has no rule for you (/etc/doas.conf).", 0, A_PKGSAID);
    }
}

void pkgs_answer(struct win *w, int action, int yes) {
    struct pkgs *s;
    s = S(w);
    if (action == A_PKGBOOT) { if (yes) desk_power("reboot"); return; }
    if (action != A_PKGPW) return;
    if (!yes) { memset(s->pw, 0, 130); if (s->mode == MD_RUN) { s->mode = MD_CHANGES; pq->ap = AP_PLANNED; } return; }
    if (s->mode == MD_RUN && pq->ap == AP_NEEDPW) pq_apply_again(s->pw);
    else { s->mode = MD_RUN; s->ptop = 0; pq_apply(s->pw); }
    memset(s->pw, 0, 130);
    poll(w);
}

// not while packages are changing: pkg is never stopped half way
int pkgs_ask(struct win *w) {
    if (!pq || !pq_changing()) return 1;
    msgbox(w, "Packages", "Packages are being changed: the window closes once that is done.", 0, A_PKGSAID);
    return 0;
}

static void refresh(struct win *w) {
    if (pq->busy != PB_NONE) return;
    pq_refresh();
    poll(w);
}

int pkgs_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct pkgs *s;
    struct lay L;
    s = S(w);
    layout(s, cw, ch, banner(btext), &L);
    if (x >= 4 + s->catw && x < 4 + s->catw + SPW && y >= L.by && y < L.by + L.bh) return PTR_COLS;
    if (ui_hit(x, y, FIND_X, 5, find_w(cw), 22)) return PTR_TEXT;
    return PTR_ARROW;
}

void pkgs_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct pkgs *s;
    struct lay L;
    int k, r, rows, cx;
    s = S(w);
    layout(s, cw, ch, banner(btext), &L);
    rows = list_rows(&L);
    if (ev == E_UP) { s->drag = 0; return; }
    if (ev == E_MOVE) {
        if (s->drag && (r = ui_split_drag(x)) >= 0) { s->catw = r; return; }
        r = ui_scroll_drag(L.lx + L.lw - 2 - SB, L.by + 2 + HDR_H, y);
        if (r >= 0) { s->top = r; return; }
        r = ui_scroll_drag(L.lx + L.lw - 2 - SB, L.dy + TAB_H + 1, y);
        if (r >= 0) { s->dtop = r; return; }
        return;
    }
    if (ev == E_WHEEL && s->mode != MD_LIST && x >= L.lx) { s->ptop = s->ptop + y * 3; if (s->ptop < 0) s->ptop = 0; return; }
    if (ev == E_WHEEL) {
        if (x < L.lx) s->ctop = s->ctop + y;
        else if (y < L.dy) { s->top = s->top + y * 3; if (s->top < 0) s->top = 0; }
        else { s->dtop = s->dtop + y * 3; if (s->dtop < 0) s->dtop = 0; }
        return;
    }
    if (ev != E_DOWN && ev != E_DBL) return;
    if (ui_hit(x, y, 6, 5, 80, 22)) { if (ev == E_DOWN && s->mode == MD_LIST) refresh(w); return; }
    if (ui_hit(x, y, APPLY_X, 5, BTN_W, 22)) { if (ev == E_DOWN) apply(w); return; }
    if (ui_hit(x, y, UNDO_X, 5, BTN_W, 22)) { if (ev == E_DOWN && s->mode == MD_LIST) { pq_unmark_all(); ++gen; } return; }
    if (ui_hit(x, y, UPALL_X, 5, BTN_W, 22)) { if (ev == E_DOWN) upgrade_all(w); return; }
    if (s->mode != MD_LIST && x >= L.lx) {
        // the page: its buttons
        r = page_btn_y(&L);
        if (s->mode == MD_CHANGES && ui_hit(x, y, L.lx + L.lw - 200, r, 90, 24)) apply_now(w);
        else if (s->mode == MD_CHANGES && ui_hit(x, y, L.lx + L.lw - 100, r, 90, 24)) { s->mode = MD_LIST; pq_ap_reset(); ++gen; }
        else if (s->mode == MD_RUN && pq->ap != AP_RUNNING && ui_hit(x, y, L.lx + L.lw - 100, r, 90, 24)) page_close(w);
        return;
    }
    if (ui_hit(x, y, FIND_X, 5, find_w(cw), 22)) {
        s->focus = FO_FIND;
        s->caret = ui_field_hit(x, FIND_X, find_w(cw), s->find, s->caret);
        return;
    }
    if (ev == E_DOWN && wm_button == 0 && ui_split_click(x, y, 4 + s->catw, L.by, SPW, L.bh, s->catw)) { s->drag = 1; return; }
    if (ui_hit(x, y, 4, L.by, s->catw, L.bh)) {
        s->focus = FO_CATS;
        k = s->ctop + (y - L.by - 3) / ROW_H;
        cat_choose(w, k);
        return;
    }
    if (ui_hit(x, y, L.lx, L.by, L.lw, L.listh)) {
        s->focus = FO_LIST;
        r = ui_scroll_click(x, y, L.lx + L.lw - 2 - SB, L.by + 2 + HDR_H, L.listh - HDR_H - 4, s->nvis, rows, s->top);
        if (r >= 0) { s->top = r; return; }
        // a column's header: sorted by it, or the other way
        if (y < L.by + 2 + HDR_H) {
            columns(s, L.lw);
            cx = L.lx + 2;
            k = 0;
            while (k < NCOLS && x >= cx + cw_[k]) { cx = cx + cw_[k]; ++k; }
            if (k >= 1 && k < NCOLS) {
                if (s->sort == k - 1) s->desc = !s->desc; else { s->sort = k - 1; s->desc = 0; }
                relist(s);
            }
            return;
        }
        k = s->top + (y - L.by - 3 - HDR_H) / ROW_H;
        if (k < s->nvis) {
            choose(w, k);
            if (wm_button == 2 && ev == E_DOWN) popup(w, x, y);
            else if (ev == E_DBL) toggle_mark(w);
        }
        return;
    }
    k = ui_tab_hit(x, y, L.lx + 4, L.dy, tabs, NTABS);
    if (k >= 0) { tab_choose(w, k); return; }
    // a held package's Lift the hold (draw_details puts it there)
    if (s->tab == T_ABOUT && chosen(s) && (chosen(s)->flags & PF_HELD) && ev == E_DOWN &&
        ui_hit(x, y, L.lx + L.lw - 130 - (dn > drows(s, &L) ? SB : 0), L.dy + TAB_H + L.dh - 32, 116, 24)) { unhold(w); return; }
    if (ui_hit(x, y, L.lx, L.dy + TAB_H, L.lw, L.dh)) {
        s->focus = FO_DETAILS;
        r = ui_scroll_click(x, y, L.lx + L.lw - 2 - SB, L.dy + TAB_H + 1, L.dh - 3, dn, drows(s, &L), s->dtop);
        if (r >= 0) s->dtop = r;
    }
}

void pkgs_key(struct win *w, int code, int ch, int mods) {
    struct pkgs *s;
    struct lay L;
    int rows, k, n;
    s = S(w);
    rows = 10;
    // the toolbar's: F5 or Ctrl-R Refresh, Ctrl-G Upgrade all, Ctrl-Z Undo marks
    // (Synaptic's keys), Ctrl-F the search
    if (code == KEY_F5 || ((mods & M_CTRL) && (code == 'R' || code == 'r'))) { if (s->mode == MD_LIST) refresh(w); return; }
    if ((mods & M_CTRL) && (code == 'G' || code == 'g')) { upgrade_all(w); return; }
    if ((mods & M_CTRL) && (code == 'Z' || code == 'z')) { if (s->mode == MD_LIST) { pq_unmark_all(); ++gen; } return; }
    if ((mods & M_CTRL) && (code == 'F' || code == 'f')) { s->focus = FO_FIND; s->caret = ui_len(s->find); return; }
    if ((mods & M_CTRL) && code == KEY_TAB) { tab_choose(w, (s->tab + ((mods & M_SHIFT) ? NTABS - 1 : 1)) % NTABS); return; }
    // Tab: the panes in turn, categories, list, details, search (Shift back)
    if (code == KEY_TAB) {
        s->focus = (mods & M_SHIFT) ? (s->focus == FO_LIST ? FO_CATS : s->focus == FO_DETAILS ? FO_LIST : s->focus == FO_FIND ? FO_DETAILS : FO_FIND)
                                    : (s->focus == FO_CATS ? FO_LIST : s->focus == FO_LIST ? FO_DETAILS : s->focus == FO_DETAILS ? FO_FIND : FO_CATS);
        if (s->focus == FO_FIND) s->caret = ui_len(s->find);
        return;
    }
    // the page over the list (the plan, the run): its keys, wherever the focus was
    if (s->mode != MD_LIST) {
        if (code == KEY_ENTER && s->mode == MD_CHANGES) apply_now(w);
        else if (code == KEY_ESC && s->mode == MD_CHANGES) { s->mode = MD_LIST; pq_ap_reset(); ++gen; }
        else if ((code == KEY_ENTER || code == KEY_ESC) && s->mode == MD_RUN && pq->ap != AP_RUNNING) page_close(w);
        else if (code == KEY_UP && s->ptop > 0) --s->ptop;
        else if (code == KEY_DOWN) ++s->ptop;
        return;
    }
    if (s->focus == FO_FIND) {
        if (code == KEY_ESC) {
            if (s->find[0]) { s->find[0] = 0; s->caret = 0; relist(s); } else s->focus = FO_LIST;
            return;
        }
        if (code == KEY_ENTER || code == KEY_DOWN) { s->focus = FO_LIST; return; }
        n = ui_len(s->find);
        k = ui_field_key(s->find, 64, &s->caret, code, ch, mods);
        if (k || ui_len(s->find) != n) { s->top = 0; relist(s); choose(w, s->sel); }
        return;
    }
    if (s->focus == FO_CATS) {
        k = s->cat;
        if (code == KEY_UP) { --k; while (k > 0 && cats[k].kind == CK_SEP) --k; cat_choose(w, k); }
        else if (code == KEY_DOWN) { ++k; while (k < ncats - 1 && cats[k].kind == CK_SEP) ++k; cat_choose(w, k); }
        else if (code == KEY_HOME) cat_choose(w, 0);
        else if (code == KEY_END) cat_choose(w, ncats - 1);
        else if (code == KEY_RIGHT || code == KEY_ENTER) s->focus = FO_LIST;
        return;
    }
    if (s->focus == FO_DETAILS && s->mode == MD_LIST) {
        // the details: scrolled; Left and Right the tabs; Enter a held
        // package's Lift the hold (About's button)
        layout(s, s->cw, s->ch, banner(btext), &L);
        rows = drows(s, &L);
        if (code == KEY_UP) --s->dtop;
        else if (code == KEY_DOWN) ++s->dtop;
        else if (code == KEY_PGUP) s->dtop = s->dtop - rows;
        else if (code == KEY_PGDN) s->dtop = s->dtop + rows;
        else if (code == KEY_HOME) s->dtop = 0;
        else if (code == KEY_END) s->dtop = dn;
        else if (code == KEY_LEFT) tab_choose(w, (s->tab + NTABS - 1) % NTABS);
        else if (code == KEY_RIGHT) tab_choose(w, (s->tab + 1) % NTABS);
        else if (code == KEY_ESC) s->focus = FO_LIST;
        else if (code == KEY_ENTER && s->tab == T_ABOUT && chosen(s) && (chosen(s)->flags & PF_HELD)) unhold(w);
        if (s->dtop < 0) s->dtop = 0;      // (draw_details keeps it short of the end)
        return;
    }
    // the list
    if (code == ' ' && !(mods & (M_CTRL | M_ALT))) { toggle_mark(w); return; }
    // Shift-F10 or the menu key: the chosen row's pop-up menu, at the row
    if (((code == KEY_F10 && (mods & M_SHIFT)) || code == KEY_APPS) && chosen(s)) {
        layout(s, s->cw, s->ch, banner(btext), &L);
        k = s->sel - s->top; if (k < 0) k = 0;
        popup(w, L.lx + 60, L.by + 3 + HDR_H + (k + 1) * ROW_H);
        return;
    }
    if (code == KEY_DEL && chosen(s)) { if (may_mark(chosen(s), MK_REMOVE)) set_mark(w, chosen(s), pq_mark(chosen(s)->name) == MK_REMOVE ? MK_NONE : MK_REMOVE); return; }
    if (code == KEY_UP) choose(w, s->sel - 1);
    else if (code == KEY_DOWN) choose(w, s->sel + 1);
    else if (code == KEY_PGUP) choose(w, s->sel - rows);
    else if (code == KEY_PGDN) choose(w, s->sel + rows);
    else if (code == KEY_HOME) choose(w, 0);
    else if (code == KEY_END) choose(w, s->nvis - 1);
    else if (code == KEY_LEFT) s->focus = FO_CATS;
    else if (code == KEY_ENTER && pq_nmarks()) apply(w);
    else if (ch > 32 && ch < 127 && !(mods & (M_CTRL | M_ALT))) {
        // typing in the list searches, as GNOME Software's does
        s->focus = FO_FIND;
        s->find[0] = 0; s->caret = 0;
        ui_field_key(s->find, 64, &s->caret, code, ch, mods);
        s->top = 0;
        relist(s);
        choose(w, s->sel);
    }
}

// timer 2, while pkg is running: what it said read in
void pkgs_fast(struct win *w) {
    if (pq_tick()) { ++gen; mark_win_dirty(w); ap_check(w); }
    if (!pq_running()) { wk_timer(w->id, 2, 0); S(w)->polling = 0; }
}

void pkgs_close(struct win *w) {
    pq_close();
    win_id = 0;
}

int pkgs_open() {
    int i, ww, hh;
    struct win *w;
    // one at a time: another asks bring it forward
    if (win_id && (w = win_get(win_id)) && w->used) { win_raise(win_id); return win_id; }
    ww = wk.aw - 40; if (ww > 940) ww = 940; if (ww < 560) ww = 560;
    hh = wk.ah - 30; if (hh > 660) hh = 660; if (hh < 400) hh = 400;
    i = win_open(K_PKGS, "Packages", ww, hh, sizeof(struct pkgs));
    if (i < 0) return i;
    w = win_get(i);
    win_id = i;
    S(w)->catw = CAT_W;
    S(w)->sel = 0 - 1;
    S(w)->gen = 0;
    S(w)->may = desk_admin_may();
    pq_open();
    ++gen;
    poll(w);
    mark_dirty();
    return i;
}
