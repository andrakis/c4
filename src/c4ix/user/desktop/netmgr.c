// netmgr.c -- Networks: the hypervisor's networks, as VirtualBox's network
// manager shows them (c4pc --hv: docs/c4pc-network.md, "Networks"). The
// control C4IX's desktop has it in the Go menu and on the desktop when the
// hypervisor is there.
//
// A list on the left: every network c4pc has -- nat (10.4.0.0/24, the
// machines' default), lan (bridged onto the PC's LAN), and those vm network
// made -- and "(unplugged)" when a machine is on none. On the right the one
// chosen:
//   its subnet and its way out (outside: NAT through the PC's address;
//   host-only: the machines and the gateway, nothing further), Apply;
//   the router's frames out and in, and what it dropped;
//   its machines, each in its colour, with its address, bytes a second
//   each way now, and Move to...: another network, at once if it runs and
//   in its vm.cfg for its next vm up (vm net NAME NETWORK);
//   two graphs of the last minute, received and sent, each machine's bytes
//   a second stacked in its colour, and a legend.
// New network and Delete above. What changes a network runs `vm network
// ...` (and `vm net ...`) in the background, which tells c4pc and keeps
// /vm/networks.cfg; what it says, when it fails, is shown.
//
// The counts are the hypervisor's (HV_BASE's C_NETINFO, a line a network
// and a line a port: net.c's net_info_all), read each second and
// differenced; they are 32 bits and wrap, which a difference survives.

#include "desktop.h"
#include "hvcall.h"

enum { R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578 };
enum { C_NETINFO = 28 };
enum { MAXN = 8, MAXP = 16, HIST = 60, NAMEW = 32, LIST_W = 190, TOOL_H = 34, ROW_H = 34, FROW = 30, FLX = 120,
       NIW = 4096, A_NDEL = 90, MROW = 24 };
// graphs are black whatever the scheme, as Machines' are
enum { C_BLACK = 0x000000, C_GRID = 0x1c3a1c, C_LBL = 0x9aa0a8 };

struct netmgr {
    int nn, np;                          // networks, ports (as c4pc said last)
    int selidx;                          // the network chosen: c4pc's index, -2 the unplugged ones
    int nidx[MAXN], nkind[MAXN], nout[MAXN];   // its index; 0 NAT, 1 bridged; its way out
    char nname[MAXN * 16], ncidr[MAXN * 24], ngw[MAXN * 20];
    long long nrout[MAXN], nrin[MAXN], nho[MAXN], noth[MAXN];
    int pvm[MAXP], pnet[MAXP], pup[MAXP];       // each port: its machine's id, network (-1 none), running
    char pname[MAXP * NAMEW], pip[MAXP * 20];
    // each machine's (by its id) bytes in and out at the last look, and
    // bytes a second each way, the last minute
    long long lrx[MAXP], ltx[MAXP];
    int lhave[MAXP], rrx[MAXP], rtx[MAXP];
    int hrx[MAXP * HIST], htx[MAXP * HIST], nh;
    int at_ms;
    // the form: the chosen network's subnet and way out; New network's name as well
    int create;                          // New network's form instead of the page
    char fname[16], fcidr[24];
    int fcaret[2], focus;                // the field with the keyboard: 0 the name, 1 the subnet, -1 none
    struct ui_drop dout;
    int form_for;                        // the network the form holds (its index; -9 none)
    // Move to...: each member row's list (one open at a time)
    struct ui_drop dmove[MAXP];
    // vm, running: its id, and what it does
    int job; char jobwhat[64], jobsel[16];
    char status[120];
};

static struct netmgr *S(struct win *w) { return (struct netmgr *)w->st; }
static char ni[NIW], nlog[1024], ntitle[64];
static char vmpath[96];
static char *out_items[2] = { "outside: NAT through the PC's address", "host-only: no way out" };
static char *move_items[MAXN + 1];
static int nmove;
// a colour for each machine, by its id
static int pal[8] = { 0x4e9be0, 0xe0904e, 0x5cc05c, 0xd05c8c, 0xb08ce0, 0xd0c04c, 0x4cc0c0, 0xc06040 };

// in one store (hvcall.h: nothing comes between, plan-spflush)
static int hv(int c, long a0, long a1, long a2, long a3) { return machines_hv_may() ? hv_call(c, a0, a1, a2, a3) : 0 - 1; }
static int same(char *a, char *b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static char *nname(struct netmgr *t, int k) { return t->nname + k * 16; }
static char *pname(struct netmgr *t, int k) { return t->pname + k * NAMEW; }
static void say(struct netmgr *t, char *s) { ui_ncpy(t->status, s, 120); }

// word K (0 the first) of the line at P into OUT (W bytes): 1, or 0
static int word_at(char *p, int k, char *out, int w) {
    int n;
    while (*p == ' ') ++p;
    while (k > 0) {
        while (*p && *p != ' ' && *p != 10) ++p;
        while (*p == ' ') ++p;
        if (!*p || *p == 10) { out[0] = 0; return 0; }
        --k;
    }
    n = 0;
    while (*p && *p != ' ' && *p != 10 && n < w - 1) { out[n] = *p; ++n; ++p; }
    out[n] = 0;
    return n > 0;
}
static long long word_num(char *p, int k) {
    char w[24], *q;
    long long v;
    word_at(p, k, w, 24);
    v = 0; q = w;
    while (*q >= '0' && *q <= '9') { v = v * 10 + *q - '0'; ++q; }
    return v;
}
// does P start with S
static int prefix(char *p, char *s) {
    while (*s && *p == *s) { ++p; ++s; }
    return !*s;
}
static char *next_line(char *p) {
    while (*p && *p != 10) ++p;
    if (*p) ++p;
    return p;
}

// the row of the network of c4pc's index IDX: -1 none
static int row_of(struct netmgr *t, int idx) {
    int k;
    k = 0;
    while (k < t->nn) { if (t->nidx[k] == idx) return k; ++k; }
    return 0 - 1;
}
// is port J on the network chosen
static int member(struct netmgr *t, int j) {
    return t->selidx == 0 - 2 ? t->pnet[j] < 0 : t->pnet[j] == t->selidx;
}
// bytes a second, from a 32-bit count then and now, DT ms apart (a wrap survived)
static int rate(long long now, long long then, int dt) {
    long long d;
    if (dt <= 0) return 0;
    d = now - then;
    if (d < 0) d = d + (long long)65536 * 65536;
    return (int)(d * 1000 / dt);
}
// a value onto history H, which holds N (the caller counts)
static void hpush(int *h, int n, int v) {
    int i;
    if (n < HIST) { h[n] = v; return; }
    i = 0; while (i < HIST - 1) { h[i] = h[i + 1]; ++i; }
    h[HIST - 1] = v;
}

// c4pc's networks and ports, read again; each machine's rates and the minute's
static void refresh(struct netmgr *t) {
    char *p, w[24];
    int k, now, dt, id, seen[MAXP], sample;
    t->nn = 0; t->np = 0;
    if (hv(C_NETINFO, (long)ni, NIW, 0, 0) < 0) { ni[0] = 0; return; }
    now = now_ms();
    dt = t->at_ms ? now - t->at_ms : 0;
    // the rates from looks half a second apart at least
    sample = !t->at_ms || dt >= 500;
    if (sample) t->at_ms = now;
    k = 0; while (k < MAXP) { seen[k] = 0; ++k; }
    p = ni;
    while (*p) {
        if (prefix(p, "network ") && t->nn < MAXN) {
            k = t->nn;
            t->nidx[k] = (int)word_num(p, 1);
            word_at(p, 2, nname(t, k), 16);
            word_at(p, 3, w, 24);
            t->nkind[k] = same(w, "nat") ? 0 : 1;
            if (!t->nkind[k]) {
                word_at(p, 4, t->ncidr + k * 24, 24);
                word_at(p, 6, t->ngw + k * 20, 20);
                word_at(p, 7, w, 24); t->nout[k] = same(w, "outside");
                t->nrout[k] = word_num(p, 13); t->nrin[k] = word_num(p, 15);
                t->nho[k] = word_num(p, 17); t->noth[k] = word_num(p, 19);
            } else {
                word_at(p, 5, w, 24); t->nout[k] = same(w, "yes");
                t->ncidr[k * 24] = 0; t->ngw[k * 20] = 0;
            }
            ++t->nn;
        } else if (prefix(p, "port ") && t->np < MAXP) {
            k = t->np;
            id = (int)word_num(p, 1);
            if (id < 0 || id >= MAXP) { p = next_line(p); continue; }
            t->pvm[k] = id;
            word_at(p, 2, pname(t, k), NAMEW);
            word_at(p, 4, w, 24); t->pnet[k] = same(w, "none") ? 0 - 1 : (int)word_num(p, 4);
            word_at(p, 6, t->pip + k * 20, 20);
            word_at(p, 7, w, 24); t->pup[k] = same(w, "up");
            // its bytes, and a second's worth since the last look
            if (sample) {
                t->rrx[id] = t->lhave[id] && dt > 0 ? rate(word_num(p, 13), t->lrx[id], dt) : 0;
                t->rtx[id] = t->lhave[id] && dt > 0 ? rate(word_num(p, 15), t->ltx[id], dt) : 0;
                t->lrx[id] = word_num(p, 13); t->ltx[id] = word_num(p, 15); t->lhave[id] = 1;
            }
            seen[id] = 1;
            ++t->np;
        }
        p = next_line(p);
    }
    // the chosen one gone (deleted): nat
    if (t->selidx != 0 - 2 && row_of(t, t->selidx) < 0) t->selidx = 0;
    // Move to...'s choices: every network's name, and none
    nmove = 0;
    k = 0;
    while (k < t->nn) { move_items[nmove] = nname(t, k); ++nmove; ++k; }
    move_items[nmove] = "none (unplugged)"; ++nmove;
    // the minute: every machine id's, 0 for one with no port -- a sample a
    // second, not one for each look (a change made reads again at once)
    if (!sample || dt <= 0) return;
    k = 0;
    while (k < MAXP) {
        if (!seen[k]) { t->rrx[k] = 0; t->rtx[k] = 0; t->lhave[k] = 0; }
        hpush(t->hrx + k * HIST, t->nh, t->rrx[k]);
        hpush(t->htx + k * HIST, t->nh, t->rtx[k]);
        ++k;
    }
    if (t->nh < HIST) ++t->nh;
}

// ---- vm, in the background ----

// `vm A1 A2 A3 A4 A5` (as many as are not 0), its words into /tmp/netmgr.log: 1 if it runs
static int run_vm(struct netmgr *t, char *a1, char *a2, char *a3, char *a4, char *a5, char *what) {
    char *av[7];
    int n, fd, o1, o2;
    if (t->job) { say(t, "Wait: vm is still at the last change."); return 0; }
    if (!vmpath[0] && !desk_which("vm", vmpath)) ui_cpy(vmpath, "/bin/vm");
    av[0] = "vm"; av[1] = a1; av[2] = a2; av[3] = a3; av[4] = a4; av[5] = a5; av[6] = 0;
    n = 1; while (n < 6 && av[n]) ++n;
    av[n] = 0;
    fd = uopen("/tmp/netmgr.log", O_WR + O_CREATE + O_TRUNCATE);
    if (fd >= 0) { o1 = udup(1); o2 = udup(2); udup2(fd, 1); udup2(fd, 2); }
    t->job = spawn(vmpath, n, av);
    if (fd >= 0) { udup2(o1, 1); udup2(o2, 2); uclose(o1); uclose(o2); uclose(fd); }
    if (t->job < 0) { t->job = 0; say(t, "vm did not run (is /bin/vm there?)"); return 0; }
    ui_ncpy(t->jobwhat, what, 64);
    ui_cpy(t->status, what); ui_cat(t->status, "...");
    return 1;
}
// vm's last line (/tmp/netmgr.log) into nlog: what it said
static void job_said() {
    int n, k;
    nlog[0] = 0;
    if ((n = uslurp("/tmp/netmgr.log", nlog, sizeof nlog - 1)) <= 0) { nlog[0] = 0; return; }
    nlog[n] = 0;
    while (n > 0 && (nlog[n - 1] == 10 || nlog[n - 1] == 13 || nlog[n - 1] == ' ')) nlog[--n] = 0;
    k = 0; while (k < n) { if (nlog[k] == 10) nlog[k] = ' '; ++k; }
}

// ---- the form ----

static int drop_set(struct ui_drop *d, char **items, int n, int sel) {
    d->items = items; d->n = n; d->open = 0; d->hover = 0; d->sel = sel;
    return sel;
}
// the chosen network's subnet and way out into the form
static void form_load(struct netmgr *t) {
    int r;
    t->form_for = t->selidx; t->focus = 0 - 1;
    r = row_of(t, t->selidx);
    t->fcidr[0] = 0;
    if (r >= 0 && !t->nkind[r]) ui_ncpy(t->fcidr, t->ncidr + r * 24, 24);
    t->fcaret[1] = ui_len(t->fcidr);
    drop_set(&t->dout, out_items, 2, r >= 0 && !t->nout[r] ? 1 : 0);
}
// A.B.C.D/N, roughly (vm network says the rest)
static int cidr_ok(char *s) {
    int dots, slash;
    dots = 0; slash = 0;
    while (*s) {
        if (*s == '.') { if (slash) return 0; ++dots; }
        else if (*s == '/') { if (slash || dots != 3) return 0; slash = 1; }
        else if (*s < '0' || *s > '9') return 0;
        ++s;
    }
    return dots == 3 && slash;
}
static int name_ok(char *s) {
    int n;
    n = 0;
    while (s[n]) { if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '-' || s[n] == '_')) return 0; ++n; }
    return n > 0 && n < 16 && !same(s, "none") && !same(s, "nat") && !same(s, "lan") && !same(s, "bridge") && !same(s, "control");
}
static void apply(struct netmgr *t) {
    int r;
    r = row_of(t, t->selidx);
    if (r < 0 || t->nkind[r]) return;
    if (!cidr_ok(t->fcidr)) { say(t, "The subnet is A.B.C.D/N: 10.3.0.0/24, say."); return; }
    ui_cpy(t->jobsel, nname(t, r));
    run_vm(t, "network", "set", nname(t, r), t->fcidr, t->dout.sel ? "hostonly" : "outside", "Changing the network");
}
// New network: a name and a subnet no network has yet
static void create_open(struct netmgr *t) {
    int n, k, used;
    char s[24];
    t->create = 1; t->focus = 0;
    // a name no network has: lab, else net2, net3 ...
    ui_cpy(t->fname, "lab");
    n = 2;
    while (n < 100) {
        used = 0; k = 0;
        while (k < t->nn) { if (same(nname(t, k), t->fname)) used = 1; ++k; }
        if (!used) break;
        ui_cpy(t->fname, "net"); ui_num(t->fname + 3, n);
        ++n;
    }
    n = 3;
    while (n < 250) {
        ui_cpy(s, "10."); ui_num(s + 3, n); ui_cat(s, ".");
        used = 0; k = 0;
        while (k < t->nn) { if (prefix(t->ncidr + k * 24, s)) used = 1; ++k; }
        if (!used) break;
        n = n == 3 ? 5 : n + 1;
    }
    ui_cpy(t->fcidr, s); ui_cat(t->fcidr, "0.0/24");
    t->fcaret[0] = ui_len(t->fname); t->fcaret[1] = ui_len(t->fcidr);
    drop_set(&t->dout, out_items, 2, 0);
    say(t, "A NAT network of its own: its machines at its first addresses, the router at its last.");
}
static void create_go(struct netmgr *t) {
    if (!name_ok(t->fname)) { say(t, "A name of a-z, 0-9, - and _ (15 at most), and not nat, lan or none."); return; }
    if (!cidr_ok(t->fcidr)) { say(t, "The subnet is A.B.C.D/N: 10.3.0.0/24, say."); return; }
    ui_cpy(t->jobsel, t->fname);
    if (run_vm(t, "network", "add", t->fname, t->fcidr, t->dout.sel ? "hostonly" : 0, "Making the network")) t->create = 0;
}
static void delete_ask(struct win *w, struct netmgr *t) {
    int r;
    r = row_of(t, t->selidx);
    if (r < 0 || t->selidx < 2) { say(t, "nat and lan are built in: they stay."); return; }
    ui_cpy(ntitle, "Delete "); ui_cat(ntitle, nname(t, r));
    ui_cpy(nlog, "Delete the network "); ui_cat(nlog, nname(t, r));
    ui_cat(nlog, "? It goes from /vm/networks.cfg too. Its machines must be moved to another first.");
    msgbox(w, ntitle, nlog, 1, A_NDEL);
}

int netmgr_open() {
    int i;
    struct win *w;
    w = win_first();
    while (w) { if (w->used && w->kind == K_NETS) { win_raise(w->id); return w->id; } w = w->next; }
    i = win_open(K_NETS, "Networks", 800, 600, sizeof(struct netmgr));
    if (i < 0) return i;
    w = win_get(i);
    S(w)->focus = 0 - 1; S(w)->form_for = 0 - 9;
    if (!(__c4_info() & C4I_HV_BIT)) say(S(w), "No hypervisor here: GRUB's \"C4PC hypervisor\" entries boot one.");
    else {
        if (!machines_hv_may()) say(S(w), "Networks drives the hypervisor, which only root may: as another user, vm through doas (doas vm network).");
        else {
            refresh(S(w));
            if (!S(w)->nn) say(S(w), "This c4pc has no networks of its own (an older c4pc).");
            else say(S(w), "Ready.");
        }
    }
    mark_dirty();
    return i;
}

void netmgr_tick(struct win *w) {
    struct netmgr *t;
    long st[2];
    int r, k;
    t = S(w);
    if (!(__c4_info() & C4I_HV_BIT)) return;
    if (t->job && (r = uwaitpid(t->job, st, UWNOHANG)) != 0) {
        t->job = 0;
        job_said();
        if (r > 0 && !st[0] && !st[1]) {
            say(t, nlog[0] ? nlog : "Done.");
            refresh(t);
            k = 0;
            while (k < t->nn) { if (same(nname(t, k), t->jobsel)) t->selidx = t->nidx[k]; ++k; }
            t->form_for = 0 - 9;
        } else {
            ui_cpy(t->status, t->jobwhat); ui_cat(t->status, ": no -- ");
            ui_ncpy(t->status + ui_len(t->status), nlog, 118 - ui_len(t->status));
            ui_cpy(ntitle, t->jobwhat);
            msgbox(w, ntitle, nlog[0] ? nlog : "vm said nothing (try it in a Terminal: vm network)", 0, A_NONE);
        }
    }
    refresh(t);
    mark_win_dirty(w);
}

// ---- drawing ----

// bytes a second as "850 B/s", "12 KB/s", "1.2 MB/s"
static void bfmt(int v, char *out) {
    if (v < 1024) { ui_num(out, v); ui_cat(out, " B/s"); return; }
    v = v / 1024;
    if (v < 1024) { ui_num(out, v); ui_cat(out, " KB/s"); return; }
    ui_num(out, v / 1024); ui_cat(out, "."); ui_num(out + ui_len(out), (v % 1024) * 10 / 1024); ui_cat(out, " MB/s");
}
static void cnt(long long v, char *out) {
    if (v < 10000) { ui_num(out, (int)v); return; }
    if (v < 10000000) { ui_num(out, (int)(v / 1000)); ui_cat(out, "k"); return; }
    ui_num(out, (int)(v / 1000000)); ui_cat(out, "M");
}
static int nice_top(int v) {
    int m;
    m = 1;
    while (m < 100000000) {
        if (v <= m) return m;
        if (v <= m * 2) return m * 2;
        if (v <= m * 5) return m * 5;
        m = m * 10;
    }
    return v;
}
// A graph of the minute: each member's bytes a second (H, by machine id)
// stacked in its colour, the scale in its top left and the total now in
// its top right
static void stack_graph(struct netmgr *t, int *h, int x, int y, int w, int ht, char *label) {
    int k, j, n, tot, max, cum, v, c0, c1, px, qx, id;
    char s[32];
    d_text(x, y - 15, C_DARK, F_BOLD, label);
    d_rect(x, y, w, ht, C_BLACK);
    k = 1; while (k < 4) { d_rect(x, y + (ht * k) / 4, w, 1, C_GRID); ++k; }
    n = t->nh; max = 1;
    k = 0;
    while (k < n) {
        tot = 0; j = 0;
        while (j < t->np) { if (member(t, j)) tot = tot + h[t->pvm[j] * HIST + k]; ++j; }
        if (tot > max) max = tot;
        ++k;
    }
    max = nice_top(max);
    k = 0;
    while (k < n) {
        px = x + 1 + (HIST - n + k) * (w - 2) / HIST;
        qx = x + 1 + (HIST - n + k + 1) * (w - 2) / HIST;
        cum = 0; j = 0;
        while (j < t->np) {
            id = t->pvm[j];
            v = h[id * HIST + k];
            if (member(t, j) && v > 0) {
                c0 = y + ht - 1 - (int)((long long)(cum > max ? max : cum) * (ht - 2) / max);
                cum = cum + v;
                c1 = y + ht - 1 - (int)((long long)(cum > max ? max : cum) * (ht - 2) / max);
                if (c0 > c1) d_rect(px, c1, qx - px > 0 ? qx - px : 1, c0 - c1, pal[id % 8]);
            }
            ++j;
        }
        ++k;
    }
    bfmt(max, s); d_text(x + 4, y + 2, C_LBL, F_SANS, s);
    tot = 0; j = 0;
    while (j < t->np) { if (member(t, j) && n) tot = tot + h[t->pvm[j] * HIST + n - 1]; ++j; }
    bfmt(tot, s); d_text(x + w - 6 - ui_len(s) * 6, y + 2, 0xffffff, F_BOLD, s);
}

// the list: each network, its subnet and way out; (unplugged) last when a machine is
static void draw_list(struct netmgr *t, int x, int y, int h) {
    int k, r, any;
    char s[64];
    d_rect(x, y, LIST_W, h, C_WHITE);
    d_bevel(x, y, LIST_W, h, B_SUNKEN);
    r = 0; k = 0;
    while (k <= t->nn) {
        if (k == t->nn) {
            any = 0; r = 0; while (r < t->np) { if (t->pnet[r] < 0) any = 1; ++r; }
            if (!any) break;
            r = k;
        } else r = k;
        if ((k < t->nn && t->nidx[k] == t->selidx) || (k == t->nn && t->selidx == 0 - 2)) d_rect(x + 2, y + 3 + r * ROW_H, LIST_W - 4, ROW_H - 2, C_SEL);
        d_icon(ICON_NETS, x + 6, y + 6 + r * ROW_H);
        if (k == t->nn) {
            d_text(x + 28, y + 6 + r * ROW_H, t->selidx == 0 - 2 ? C_WHITE : C_DARK, F_BOLD, "(unplugged)");
            d_text(x + 28, y + 20 + r * ROW_H, t->selidx == 0 - 2 ? C_WHITE : C_LBL, F_SANS, "on no network");
        } else {
            d_text(x + 28, y + 6 + r * ROW_H, t->nidx[k] == t->selidx ? C_WHITE : C_DARK, F_BOLD, nname(t, k));
            if (t->nkind[k]) ui_cpy(s, "bridged: the PC's LAN");
            else { ui_cpy(s, t->ncidr + k * 24); ui_cat(s, t->nout[k] ? ", NAT" : ", host-only"); }
            d_text(x + 28, y + 20 + r * ROW_H, t->nidx[k] == t->selidx ? C_WHITE : C_LBL, F_SANS, s);
        }
        ++k;
    }
}
// the chosen network's machines, a row each, from Y: their Move to... lists' places too
static int draw_members(struct netmgr *t, int x, int y, int w) {
    int j, n, ry, mv;
    char s[64];
    d_text(x, y, C_DARK, F_BOLD, "Machines on it");
    n = 0; j = 0;
    while (j < t->np) {
        if (member(t, j)) {
            ry = y + 18 + n * MROW;
            d_rect(x, ry + 4, 12, 12, pal[t->pvm[j] % 8]);
            ui_cpy(s, pname(t, j)); if (!t->pup[j]) ui_cat(s, " (off)");
            d_text(x + 18, ry + 4, C_DARK, F_BOLD, s);
            d_text(x + 130, ry + 4, C_DARK, F_SANS, t->pnet[j] < 0 ? "-" : t->pip + j * 20);
            ui_cpy(s, "in "); bfmt(t->rrx[t->pvm[j]], s + 3); ui_cat(s, ", out "); bfmt(t->rtx[t->pvm[j]], s + ui_len(s));
            d_text(x + 240, ry + 4, C_LBL, F_SANS, s);
            mv = t->pnet[j] < 0 ? nmove - 1 : row_of(t, t->pnet[j]);
            if (!t->dmove[j].open) drop_set(&t->dmove[j], move_items, nmove, mv < 0 ? 0 : mv);
            ui_drop(x + w - 170, ry, 170, &t->dmove[j]);
            ++n;
        }
        ++j;
    }
    if (!n) { d_text(x + 18, y + 22, C_LBL, F_SANS, "none: Move to... on another network's machine, or Machines' Hardware, puts one here"); n = 1; }
    return y + 18 + n * MROW;
}
// the legend: each member's colour and name
static void draw_legend(struct netmgr *t, int x, int y, int w) {
    int j, lx;
    lx = x; j = 0;
    while (j < t->np) {
        if (member(t, j)) {
            d_rect(lx, y + 3, 10, 10, pal[t->pvm[j] % 8]);
            d_text(lx + 14, y + 2, C_DARK, F_SANS, pname(t, j));
            lx = lx + 24 + ui_len(pname(t, j)) * 7;
            if (lx > x + w - 80) { lx = x; y = y + 16; }
        }
        ++j;
    }
}
static void draw_page(struct netmgr *t, int x, int y, int w, int h, int focused) {
    int r, yy, gh, gw;
    char s[160], n2[24];
    r = row_of(t, t->selidx);
    if (t->selidx == 0 - 2) {
        d_text(x, y, C_DARK, F_BOLD, "(unplugged)");
        d_text(x, y + 16, C_DARK, F_SANS, "Machines on no network: their cards have no link (vm net NAME none).");
        yy = y + 44;
    } else if (r < 0) { d_text(x, y, C_LBL, F_SANS, "No networks (an older c4pc)."); return; }
    else {
        d_text(x, y, C_DARK, F_BOLD, nname(t, r));
        if (t->nkind[r]) {
            d_text(x, y + 16, C_DARK, F_SANS, "Bridged onto the PC's LAN: each machine its own MAC, and its address from the LAN's");
            d_text(x, y + 30, C_DARK, F_SANS, t->nout[r] ? "DHCP server (c4pc leases it), or given: vm net NAME lan A.B.C.D/N,GW,DNS."
                                                         : "DHCP server -- but the PC has no network card of its own here.");
            yy = y + 56;
        } else {
            d_text(x, y + 16, C_DARK, F_SANS, t->nout[r] ? "NAT: its machines reach outside through the PC's address, the router their gateway."
                                                        : "Host-only: its machines reach each other and the gateway, nothing further.");
            if (t->form_for != t->selidx) form_load(t);
            d_text(x, y + 45, C_DARK, F_SANS, "Subnet");
            ui_field(x + FLX, y + 40, 150, t->fcidr, t->fcaret[1], focused && t->focus == 1);
            if (!cidr_ok(t->fcidr)) ui_field_bad(x + FLX, y + 40, 150);
            d_text(x + FLX + 162, y + 45, C_LBL, F_SANS, "the router at");
            d_text(x + FLX + 240, y + 45, C_DARK, F_SANS, t->ngw + r * 20);
            d_text(x, y + 45 + FROW, C_DARK, F_SANS, "Way out");
            ui_drop(x + FLX, y + 40 + FROW, 260, &t->dout);
            ui_button(x + FLX + 270, y + 40 + FROW, 80, 22, "Apply", 0, 1);
            ui_cpy(s, "The router: frames out "); cnt(t->nrout[r], n2); ui_cat(s, n2);
            ui_cat(s, ", in "); cnt(t->nrin[r], n2); ui_cat(s, n2);
            ui_cat(s, "; dropped as host-only "); cnt(t->nho[r], n2); ui_cat(s, n2);
            ui_cat(s, ", for another network "); cnt(t->noth[r], n2); ui_cat(s, n2);
            d_text(x, y + 48 + 2 * FROW, C_LBL, F_SANS, s);
            yy = y + 76 + 2 * FROW;
        }
    }
    yy = draw_members(t, x, yy, w) + 24;
    gh = (y + h - yy - 40) / 2 - 18;
    if (gh > 150) gh = 150;
    if (gh < 40) gh = 40;
    gw = w;
    stack_graph(t, t->hrx, x, yy, gw, gh, "Received, bytes a second (the last minute)");
    stack_graph(t, t->htx, x, yy + gh + 22, gw, gh, "Sent");
    draw_legend(t, x, yy + 2 * gh + 28, w);
}
// the open lists, over the rest
static void draw_lists(struct netmgr *t, int x, int y, int w) {
    int j, n, yy, r;
    r = row_of(t, t->selidx);
    if (t->create) { ui_drop_list(x + 160, y + 40 + 2 * FROW, 260, &t->dout); return; }
    if (r >= 0 && !t->nkind[r]) ui_drop_list(x + FLX, y + 40 + FROW, 260, &t->dout);
    yy = t->selidx == 0 - 2 ? y + 44 : r >= 0 && t->nkind[r] ? y + 56 : y + 76 + 2 * FROW;
    n = 0; j = 0;
    while (j < t->np) {
        if (member(t, j)) { if (t->dmove[j].open) ui_drop_list(x + w - 170, yy + 18 + n * MROW, 170, &t->dmove[j]); ++n; }
        ++j;
    }
}
static void draw_create(struct netmgr *t, int x, int y, int w, int focused) {
    d_text(x, y, C_DARK, F_BOLD, "New network");
    d_text(x, y + 16, C_DARK, F_SANS, "A NAT network of its own: a machine at its base + its id + 1, the router at its last address.");
    d_text(x, y + 45, C_DARK, F_SANS, "Name");
    ui_field(x + 160, y + 40, 160, t->fname, t->fcaret[0], focused && t->focus == 0);
    if (!name_ok(t->fname)) ui_field_bad(x + 160, y + 40, 160);
    d_text(x, y + 45 + FROW, C_DARK, F_SANS, "Subnet (/16 to /28)");
    ui_field(x + 160, y + 40 + FROW, 160, t->fcidr, t->fcaret[1], focused && t->focus == 1);
    if (!cidr_ok(t->fcidr)) ui_field_bad(x + 160, y + 40 + FROW, 160);
    d_text(x, y + 45 + 2 * FROW, C_DARK, F_SANS, "Way out");
    ui_drop(x + 160, y + 40 + 2 * FROW, 260, &t->dout);
    ui_button(x + 160, y + 48 + 3 * FROW, 90, 26, "Create", 0, 1);
    ui_button(x + 260, y + 48 + 3 * FROW, 90, 26, "Cancel", 0, 0);
}

void netmgr_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct netmgr *t;
    int rx, rw;
    t = S(w);
    d_rect(ox, oy, cw, ch, C_FACE);
    ui_button(ox + 6, oy + 5, 110, 24, "New network", 0, 0);
    ui_button(ox + cw - 6 - 82, oy + 5, 82, 24, "Delete", 0, 0);
    draw_list(t, ox + 4, oy + TOOL_H, ch - TOOL_H - 26);
    rx = ox + LIST_W + 10; rw = cw - LIST_W - 14;
    d_bevel(rx, oy + TOOL_H, rw, ch - TOOL_H - 26, B_RAISED);
    if (t->create) draw_create(t, rx + 10, oy + TOOL_H + 10, rw - 20, focused);
    else draw_page(t, rx + 10, oy + TOOL_H + 10, rw - 20, ch - TOOL_H - 26 - 20, focused);
    d_bevel(ox + 2, oy + ch - 22, cw - 4, 20, B_SUNKEN);
    d_text(ox + 8, oy + ch - 18, C_DARK, F_SANS, t->status);
    draw_lists(t, rx + 10, oy + TOOL_H + 10, rw - 20);
}

// ---- input ----

// row K of the list (the unplugged one after the networks): its index, -2, or -9 none
static int list_hit(struct netmgr *t, int k) {
    int j;
    if (k >= 0 && k < t->nn) return t->nidx[k];
    if (k == t->nn) { j = 0; while (j < t->np) { if (t->pnet[j] < 0) return 0 - 2; ++j; } }
    return 0 - 9;
}
// a member's Move to... chose list row K: vm net NAME NETWORK
static void move_to(struct netmgr *t, int j, int k) {
    char *to;
    to = k >= nmove - 1 ? "none" : move_items[k];
    if (k < nmove - 1 && row_of(t, t->pnet[j]) == k) return;
    if (k >= nmove - 1 && t->pnet[j] < 0) return;
    ui_cpy(t->jobsel, t->selidx == 0 - 2 ? "" : nname(t, row_of(t, t->selidx)));
    run_vm(t, "net", pname(t, j), to, 0, 0, "Moving the machine");
}
static int page_mouse(struct win *w, struct netmgr *t, int ev, int x, int y, int px, int py, int pw) {
    int j, n, k, r, yy;
    r = row_of(t, t->selidx);
    // an open list first: it is over the rest
    if (t->create) {
        if (t->dout.open || ev == E_DOWN || ev == E_DBL) { if (ui_drop_mouse(ev, x, y, px + 160, py + 40 + 2 * FROW, 260, &t->dout)) return 1; }
    } else if (r >= 0 && !t->nkind[r]) {
        if (t->dout.open || ev == E_DOWN || ev == E_DBL) { if (ui_drop_mouse(ev, x, y, px + FLX, py + 40 + FROW, 260, &t->dout)) return 1; }
    }
    yy = t->selidx == 0 - 2 ? py + 44 : r >= 0 && t->nkind[r] ? py + 56 : py + 76 + 2 * FROW;
    if (!t->create) {
        n = 0; j = 0;
        while (j < t->np) {
            if (member(t, j)) {
                if (t->dmove[j].open || ev == E_DOWN || ev == E_DBL) {
                    k = ui_drop_mouse(ev, x, y, px + pw - 170, yy + 18 + n * MROW, 170, &t->dmove[j]);
                    if (k == 2) move_to(t, j, t->dmove[j].sel);
                    if (k) return 1;
                }
                ++n;
            }
            ++j;
        }
    }
    if (ev != E_DOWN && ev != E_DBL) return 0;
    if (t->create) {
        if (ui_hit(x, y, px + 160, py + 40, 160, 22)) { t->focus = 0; t->fcaret[0] = ui_field_hit(x, px + 160, 160, t->fname, t->fcaret[0]); return 1; }
        if (ui_hit(x, y, px + 160, py + 40 + FROW, 160, 22)) { t->focus = 1; t->fcaret[1] = ui_field_hit(x, px + 160, 160, t->fcidr, t->fcaret[1]); return 1; }
        if (ui_hit(x, y, px + 160, py + 48 + 3 * FROW, 90, 26)) { create_go(t); return 1; }
        if (ui_hit(x, y, px + 260, py + 48 + 3 * FROW, 90, 26)) { t->create = 0; t->form_for = 0 - 9; say(t, "Not made."); return 1; }
        return 0;
    }
    if (r >= 0 && !t->nkind[r]) {
        if (ui_hit(x, y, px + FLX, py + 40, 150, 22)) { t->focus = 1; t->fcaret[1] = ui_field_hit(x, px + FLX, 150, t->fcidr, t->fcaret[1]); return 1; }
        if (ui_hit(x, y, px + FLX + 270, py + 40 + FROW, 80, 22)) { apply(t); return 1; }
    }
    return 0;
}

void netmgr_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct netmgr *t;
    int k;
    t = S(w);
    if (page_mouse(w, t, ev, x, y, LIST_W + 20, TOOL_H + 10, cw - LIST_W - 34)) { mark_win_dirty(w); return; }
    if (ev != E_DOWN && ev != E_DBL) return;
    if (ui_hit(x, y, 6, 5, 110, 24)) { create_open(t); mark_win_dirty(w); return; }
    if (ui_hit(x, y, cw - 6 - 82, 5, 82, 24)) { delete_ask(w, t); mark_win_dirty(w); return; }
    if (ui_hit(x, y, 4, TOOL_H, LIST_W, ch - TOOL_H - 26)) {
        k = list_hit(t, (y - TOOL_H - 3) / ROW_H);
        if (k != 0 - 9) { t->selidx = k; t->create = 0; t->form_for = 0 - 9; }
        mark_win_dirty(w);
    }
}

void netmgr_key(struct win *w, int code, int ch, int mods) {
    struct netmgr *t;
    int r;
    t = S(w);
    if (t->dout.open) { ui_drop_key(&t->dout, code); mark_win_dirty(w); return; }
    if (t->create) {
        if (code == KEY_ESC) { t->create = 0; t->form_for = 0 - 9; say(t, "Not made."); }
        else if (code == KEY_ENTER) create_go(t);
        else if (code == KEY_TAB) t->focus = t->focus == 0 ? 1 : 0;
        else if (t->focus == 0) ui_field_key(t->fname, 16, t->fcaret, code, ch, mods);
        else if (t->focus == 1) ui_field_key(t->fcidr, 24, t->fcaret + 1, code, ch, mods);
        mark_win_dirty(w);
        return;
    }
    if (t->focus == 1) {
        if (code == KEY_ENTER) apply(t);
        else if (code == KEY_ESC) { t->focus = 0 - 1; t->form_for = 0 - 9; }
        else ui_field_key(t->fcidr, 24, t->fcaret + 1, code, ch, mods);
        mark_win_dirty(w);
        return;
    }
    r = row_of(t, t->selidx);
    if (code == KEY_UP && r > 0) { t->selidx = t->nidx[r - 1]; t->form_for = 0 - 9; }
    else if (code == KEY_DOWN && r >= 0 && r < t->nn - 1) { t->selidx = t->nidx[r + 1]; t->form_for = 0 - 9; }
    else return;
    mark_win_dirty(w);
}

void netmgr_answer(struct win *w, int action, int yes) {
    struct netmgr *t;
    int r;
    t = S(w);
    if (action == A_NDEL && yes) {
        r = row_of(t, t->selidx);
        if (r >= 0) { ui_cpy(t->jobsel, "nat"); run_vm(t, "network", "del", nname(t, r), 0, 0, "Deleting the network"); }
    }
    mark_win_dirty(w);
}
