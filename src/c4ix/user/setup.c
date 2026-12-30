// C4IX userland: setup -- the text installer: C4IX onto one of this PC's
// disks, asking which, what to put there and how it boots, on c4tui's
// screens (plan-installer.md 2.2; docs/c4ix-install.md).
//
//   setup [-u] [-n] [-k KEYS] [-o ANSWERS] [-r URL] [-c CAFILE]
//     -u   upgrade: the disk with this system's C4IX on it chosen first,
//          Upgrade its choice (the CD's Upgrade entry runs setup -u)
//     -n   a dry run: c4si plans it all and writes nothing
//     -k   the keys as if typed, '^' ESC, '|' Enter, '~' Tab (c4tui's
//          tui_feed): the terminal is left as it is
//     -o   where the answers go (/tmp/setup.answers)
//     -r   the internet repository (https://pkgs.jaithe.dev/), -c the CA
//          its certificate leads to (a LAN repository's: the tests');
//          -r http://pkgs.jaithe.dev/ makes the disk's public line plain
//          http, faster (pkg repo --https puts it back)
//
// setup only asks: c4si, the engine, does it. setup reads what there is to install
// onto and from in c4si --probe's lines, the components' and versions'
// words in /usr/share/install, then writes an answers file and runs
// c4si -a FILE --progress, drawing what it says (c4si.c says the
// protocol). So the text installer, the desktop's and the tests all run
// the same engine, and nothing but c4si writes a disk.
//
// The screens: Welcome; 1 the disk (Upgrade or Reinstall where C4IX is
// there already); 2 what to install, and the servers on at boot, and
// (where the CD has packages) where they come from: this CD, the internet
// repository, or both, the newer of each -- the network checked first
// (c4si --probe-source), and the CD's again where it cannot be used; in a
// hypervisor's guest, which has no CD, this system copied or the internet
// repository; 3 the
// boot menu's entries, its default, the desktop's screen size and how long
// the menu waits; 4 a summary, checked by c4si --dry-run, where the
// disk's name is typed before an install erases it; the progress; the end,
// with the CD ejected, and Reboot now. Esc goes back a screen; on the first
// it quits, nothing written.
//
// Keys: arrows move, Space ticks, Enter goes on, Tab moves between a
// screen's parts, F1 says the keys. The bottom line says them too.

#define TUI_C4IX 1
#include "c4ix_user.h"
#include "../../c4tui/c4tui.c"

enum { MAXD = 8, MAXC = 48, MAXV = 24, MAXROW = 96, TXT = 32768, VTXT = 16384, LN = 512 };
enum { M_INSTALL = 0, M_UPGRADE = 1, M_REINSTALL = 2 };
enum { GO_NEXT = 1, GO_BACK = 2, GO_QUIT = 3 };
enum { SX = 1, SY = 1, SW = 78, SH = 22 };      // the screens' window, in 80 x 25

static int A_BG, A_WIN, A_SEL, A_DIM, A_WARN, A_STAT, A_BAR, A_HEAD, A_OK;
static int ox, oy;                    // where the 80 x 25 is, on a bigger terminal
static char line[LN], msg[LN], tmp[LN], perr[LN];
static int dry, start_up;             // -n; -u
static char *answers_path;
static char *repo_url, *repo_ca;      // -r, -c: 0 for c4si's own (the public repository)

// ---- the engine, run as a child, its lines through a pipe ----
static int cfd = 0 - 1, cpid = 0 - 1, ceof;
static char cbuf[4096];
static int clen;
static int child_start(char **av, int n) {
    long p[2];
    int s1, s2;
    if (upipe(p) < 0) return 0 - 1;
    ucloexec(p[0], 1);
    s1 = udup(1); s2 = udup(2);
    ucloexec(s1, 1); ucloexec(s2, 1);
    udup2(p[1], 1); udup2(p[1], 2); uclose(p[1]);
    cpid = spawn("/bin/c4si", n, av);
    udup2(s1, 1); udup2(s2, 2); uclose(s1); uclose(s2);
    if (cpid < 0) { uclose(p[0]); return 0 - 1; }
    cfd = p[0]; ceof = 0; clen = 0;
    return 0;
}
// the child's next whole line into OUT: 1; 0 none yet; -1 it has ended
static int child_line(char *out, int max) {
    int i, k, n, a;
    while (1) {
        i = 0; while (i < clen && cbuf[i] != 10) ++i;
        if (i < clen || ceof || clen >= 4095) {
            if (i == clen && clen == 0) return 0 - 1;
            k = 0; while (k < i && k < max - 1) { out[k] = cbuf[k]; ++k; }
            while (k > 0 && out[k - 1] == 13) --k;
            out[k] = 0;
            if (i < clen) ++i;
            k = 0; while (i + k < clen) { cbuf[k] = cbuf[i + k]; ++k; }
            clen = k;
            return 1;
        }
        a = uavail(cfd);
        if (a == 0) return 0;
        if (a < 0) { ceof = 1; continue; }
        n = uread(cfd, cbuf + clen, 4095 - clen);
        if (n <= 0) { ceof = 1; continue; }
        clen = clen + n;
    }
}
// the child's end: its exit status
static int child_end() {
    int st;
    if (cfd >= 0) uclose(cfd);
    cfd = 0 - 1;
    st = cpid >= 0 ? uwait(cpid) : 0 - 1;
    cpid = 0 - 1;
    return st;
}

// ---- small things ----
static char *cpy(char *to, char *s, int max) { int k; k = 0; while (s[k] && k < max - 1) { to[k] = s[k]; ++k; } to[k] = 0; return to; }
static char *num(char *o, int v) { char t[16]; return ustpcpy(o, uitoa(v, t)); }
// V MB as "512 MB" or "2.0 GB"
static char *mb(char *o, int v) {
    if (v >= 1024) { o = num(o, v / 1024); *o = '.'; ++o; o = num(o, (v % 1024) * 10 / 1024); return ustpcpy(o, " GB"); }
    o = num(o, v);
    return ustpcpy(o, " MB");
}
// KB as the size column says it
static char *kbs(char *o, int kb) {
    if (kb <= 0) return ustpcpy(o, "-");
    if (kb < 1024) { o = num(o, kb); return ustpcpy(o, " KB"); }
    return mb(o, (kb + 512) / 1024);
}
// the N-th word of S into OUT (from 0): its length, 0 if none
static int word_of(char *s, int nth, char *out, int max) {
    int k;
    while (1) {
        while (*s == ' ') ++s;
        if (!*s) { out[0] = 0; return 0; }
        k = 0; while (s[k] && s[k] != ' ') ++k;
        if (!nth) { cpy(out, s, k + 1 < max ? k + 1 : max); return k; }
        s = s + k; --nth;
    }
}
// past the first N words of S
static char *after(char *s, int n) {
    while (n > 0) { while (*s == ' ') ++s; while (*s && *s != ' ') ++s; --n; }
    while (*s == ' ') ++s;
    return s;
}
static int has_word(char *list, char *w) {
    char t[64];
    int i;
    i = 0;
    while (word_of(list, i, t, 64)) { if (!ustrcmp(t, w)) return 1; ++i; }
    return 0;
}
static int is_yes(char *s) { return s && s[0] == 'y'; }

// ---- what c4si --probe says ----
static int p_word, p_lm, p_hv, p_bridged, p_guest, p_cd, p_pkgs, probed;
static int nd;
static char d_name[MAXD * 8], d_sys[MAXD * 16], d_model[MAXD * 72], d_date[MAXD * 16];
static int d_sect[MAXD], d_ro[MAXD], d_busy[MAXD], d_store[MAXD], d_parts[MAXD], d_conf[MAXD];
static int d_people[MAXD];             // @people: the disk's people (-1: not a C4IX disk); decision 11
static char d_comps[MAXD * 1024], d_vers[MAXD * 256], d_def[MAXD * 32], d_screen[MAXD * 16];
static int d_timeout[MAXD], d_other[MAXD];
// two systems (I6): the other word's, where c4si can put it beside this
// one on partition 3 (@other WORD KB); 0 where it cannot
static int p_other, p_otherkb;
static char *dn(int d) { return d_name + d * 8; }
static char *dsys(int d) { return d_sys + d * 16; }
static char *dmodel(int d) { return d_model + d * 72; }
static int d_mine(int d) { return (!ustrcmp(dsys(d), "c4ix32") && p_word == 32) || (!ustrcmp(dsys(d), "c4ix64") && p_word == 64); }
static int d_c4ix(int d) { return !ustrncmp(dsys(d), "c4ix", 4); }
static int disk_of(char *name) { int d; d = 0; while (d < nd) { if (!ustrcmp(dn(d), name)) return d; ++d; } return 0 - 1; }

// ---- /usr/share/install: the components and versions ----
static char comptxt[TXT], vertxt[VTXT];
static int ncomp, nver;
static char *c_name[MAXC], *c_group[MAXC], *c_summary[MAXC], *c_desc[MAXC], *c_required[MAXC];
static char *c_default[MAXC], *c_depends[MAXC], *c_service[MAXC], *c_hidden[MAXC];
static int c_kb[MAXC], c_here[MAXC], c_row[MAXC], c_svcrow[MAXC], c_cdkb[MAXC];
static char c_size[MAXC * 12];
static char *v_id[MAXV], *v_title[MAXV], *v_word[MAXV], *v_longmode[MAXV], *v_screen[MAXV];
static char *v_offer[MAXV], *v_hv[MAXV], *v_bridged[MAXV], *v_summary[MAXV], *v_desc[MAXV];
static char *v_recovery[MAXV];
static int v_ok[MAXV], v_here[MAXV], v_row[MAXV];

static void assign(int kind, char *k, char *v) {
    int i;
    if (kind == 0) {
        i = ncomp - 1;
        if (!ustrcmp(k, "name")) c_name[i] = v;
        else if (!ustrcmp(k, "group")) c_group[i] = v;
        else if (!ustrcmp(k, "summary")) c_summary[i] = v;
        else if (!ustrcmp(k, "description")) c_desc[i] = v;
        else if (!ustrcmp(k, "required")) c_required[i] = v;
        else if (!ustrcmp(k, "default")) c_default[i] = v;
        else if (!ustrcmp(k, "depends")) c_depends[i] = v;
        else if (!ustrcmp(k, "service")) c_service[i] = v;
        else if (!ustrcmp(k, "hidden")) c_hidden[i] = v;
    } else {
        i = nver - 1;
        if (!ustrcmp(k, "id")) v_id[i] = v;
        else if (!ustrcmp(k, "title")) v_title[i] = v;
        else if (!ustrcmp(k, "word")) v_word[i] = v;
        else if (!ustrcmp(k, "longmode")) v_longmode[i] = v;
        else if (!ustrcmp(k, "screen")) v_screen[i] = v;
        else if (!ustrcmp(k, "offer")) v_offer[i] = v;
        else if (!ustrcmp(k, "hv")) v_hv[i] = v;
        else if (!ustrcmp(k, "bridged")) v_bridged[i] = v;
        else if (!ustrcmp(k, "recovery")) v_recovery[i] = v;
        else if (!ustrcmp(k, "summary")) v_summary[i] = v;
        else if (!ustrcmp(k, "description")) v_desc[i] = v;
    }
}
// T's stanzas, in place (c4si.c's reading of the same files)
static void stanzas(char *t, int kind) {
    char *p, *ln, *v, *e;
    int open;
    p = t;
    while (*p) { if (*p == 10 && p[1] == ' ') *p = ' '; ++p; }
    p = t; open = 0;
    while (*p) {
        ln = p;
        while (*p && *p != 10) ++p;
        if (*p) { *p = 0; ++p; }
        e = ln + ustrlen(ln);
        while (e > ln && (e[0 - 1] == 13 || e[0 - 1] == ' ')) { --e; *e = 0; }
        if (ln[0] == '#') continue;
        if (!ln[0]) { open = 0; continue; }
        v = ln; while (*v && *v != ':') ++v;
        if (!*v) continue;
        *v = 0; ++v; while (*v == ' ') ++v;
        if (!open) {
            if (kind == 0) {
                if (ncomp >= MAXC) return;
                c_name[ncomp] = ""; c_group[ncomp] = ""; c_summary[ncomp] = ""; c_desc[ncomp] = ""; c_required[ncomp] = "";
                c_default[ncomp] = ""; c_depends[ncomp] = ""; c_service[ncomp] = ""; c_hidden[ncomp] = "";
                c_kb[ncomp] = 0; c_here[ncomp] = 0;
                ++ncomp;
            } else {
                if (nver >= MAXV) return;
                v_id[nver] = ""; v_title[nver] = ""; v_word[nver] = ""; v_longmode[nver] = ""; v_screen[nver] = "";
                v_offer[nver] = ""; v_hv[nver] = ""; v_bridged[nver] = ""; v_summary[nver] = ""; v_desc[nver] = "";
                v_recovery[nver] = ""; v_ok[nver] = 0; v_here[nver] = 0;
                ++nver;
            }
            open = 1;
        }
        assign(kind, ln, v);
    }
}
static int comp_of(char *name) { int i; i = 0; while (i < ncomp) { if (!ustrcmp(c_name[i], name)) return i; ++i; } return 0 - 1; }
static int ver_of(char *id) { int i; i = 0; while (i < nver) { if (!ustrcmp(v_id[i], id)) return i; ++i; } return 0 - 1; }
static int load_lists() {
    int n;
    if ((n = uslurp("/usr/share/install/components.txt", comptxt, TXT - 1)) < 0) return 0;
    comptxt[n] = 0; stanzas(comptxt, 0);
    if ((n = uslurp("/usr/share/install/versions.txt", vertxt, VTXT - 1)) < 0) return 0;
    vertxt[n] = 0; stanzas(vertxt, 1);
    return ncomp > 0 && nver > 0;
}

// ---- the choices ----
static int ch_disk = 0 - 1, ch_mode, ch_eject = 1, ch_swap = 0 - 1;
static int ch_size = 1, ch_wait = 2;
// the menu's entries: M_SHORT the one it starts and the recovery entry (the
// first choice), M_ALL every one in the list (not More's), M_TICKED as
// ticked (an upgrade's, the disk's own; and once a line is ticked by hand)
enum { M_SHORT = 0, M_ALL = 1, M_TICKED = 2 };
static int ch_menu;
static char *menus[3] = { "The default and recovery", "Every entry", "As ticked" };
// the hypervisor's network, where the one it starts is a hypervisor's: 0
// NAT only (behind its router), 1 bridged (the control on the LAN). Its
// first: as the control runs now (@bridged), or the disk's default's
static int ch_net;
static char *nets[2] = { "NAT only", "Bridged" };
static char ch_host[40];
// the person's account (plan-nonroot.md NR6): its name, its full name, its
// password's hash ($5$, by Busybox's cryptpw: the password is never kept),
// whether it logs in by itself, whether acting as root asks its password
static char ch_user[33], ch_full[64], ch_hash[160];
static int ch_auto, ch_ask = 1;
static int vdef = 0 - 1;               // the version the menu starts
static int src_touched;                // the sources follow the desktop until ticked by hand
static char *sizes[12];
static int nsizes = 12;
static int waits[5];
static int nwaits = 5;
static long cl_c, cl_v;                 // the components' and versions' check lists
static int row_comp[MAXROW], row_svc[MAXROW], row_ver[MAXROW];
static char *row_desc[MAXROW];
static int ncrow, nvrow;

static int on(int c) { return c_row[c] >= 0 && tui_cl_get(cl_c, TUI_CL_STATE, c_row[c]) != 0; }
static void set_on(int c, int v) { if (c_row[c] >= 0) tui_cl_put(cl_c, TUI_CL_STATE, c_row[c], v); }
static int svc_on(int c) { return c_svcrow[c] >= 0 && tui_cl_get(cl_c, TUI_CL_STATE, c_svcrow[c]) != 0; }
static int dimmed(long cl, int r) { return (tui_cl_get(cl, TUI_CL_FLAGS, r) & TUI_CL_DIM) != 0; }
static void dim(long cl, int r, int yes) {
    int f;
    f = tui_cl_get(cl, TUI_CL_FLAGS, r);
    tui_cl_put(cl, TUI_CL_FLAGS, r, yes ? (f | TUI_CL_DIM) : (f & ~TUI_CL_DIM));
}
static int kb_chosen() { int c, kb; kb = 0; c = 0; while (c < ncomp) { if (on(c)) kb = kb + c_kb[c]; ++c; } return kb; }

// ---- drawing ----
static void frame(char *title, char *keys) {
    tui_cls(A_BG);
    tui_fill(ox, oy, 80, 1, ' ', A_STAT);
    tui_text(ox + 1, oy, "C4IX setup", A_STAT);
    if (dry) tui_text(ox + 66, oy, "(a dry run)", A_STAT);
    tui_window(ox + SX, oy + SY, SW, SH, title, A_WIN);
    tui_shadow(ox + SX, oy + SY, SW, SH);
    tui_fill(ox, oy + 24, 80, 1, ' ', A_STAT);
    tui_text(ox + 1, oy + 24, keys, A_STAT);
}
// a line across the window at row Y (of the window), joined to its sides
static void rule(int y) {
    tui_fill(ox + SX + 1, oy + SY + y, SW - 2, 1, '-', A_WIN);
    tui_put(ox + SX, oy + SY + y, '+', A_WIN);
    tui_put(ox + SX + SW - 1, oy + SY + y, '+', A_WIN);
}
// text at column X, row Y of the window
static int at(int x, int y, char *s, int a) { return tui_text(ox + SX + x, oy + SY + y, s, a) - ox - SX; }
static void wrap(int x, int y, int w, int h, char *s, int a) { tui_wrap(ox + SX + x, oy + SY + y, w, h, s, a); }
static void help(char *s) {
    long blk;
    int x, y;
    x = ox + 8; y = oy + 6;
    blk = tui_save(x, y, 65, 12);
    tui_window(x, y, 64, 11, "Keys", A_WIN);
    tui_shadow(x, y, 64, 11);
    tui_wrap(x + 2, y + 2, 60, 7, s, A_WIN);
    tui_text(x + 2, y + 9, "Any key goes back.", A_DIM);
    tui_flush();
    tui_key();
    tui_restore(blk);
}
// a message box with one button: any key
static void notice(char *title, char *s) {
    long blk;
    int x, y, n;
    x = ox + 8; y = oy + 7;
    blk = tui_save(x, y, 65, 10);
    tui_window(x, y, 64, 9, title, A_WIN);
    tui_shadow(x, y, 64, 9);
    n = tui_wrap(x + 2, y + 2, 60, 5, s, A_WIN);
    tui_text(x + 27, y + 7, "[ OK ]", A_SEL);
    tui_flush();
    tui_key();
    tui_restore(blk);
}
// Buttons NAMES (N) centred at window row Y; SEL lit; those DISABLED's
// bits dimmed
static void buttons(int y, long *names, int n, int sel, int disabled) {
    int x, i, w;
    w = tui_buttons_w(names, n, 4);
    x = ox + SX + (SW - w) / 2;
    i = 0;
    while (i < n) {
        if (i > 0) x = x + 4;
        x = tui_text(x, oy + SY + y, "[ ", i == sel ? A_SEL : ((disabled >> i) & 1 ? A_DIM : A_WIN));
        x = tui_text(x, oy + SY + y, (char *)names[i], i == sel ? A_SEL : ((disabled >> i) & 1 ? A_DIM : A_WIN));
        x = tui_text(x, oy + SY + y, " ]", i == sel ? A_SEL : ((disabled >> i) & 1 ? A_DIM : A_WIN));
        ++i;
    }
}

// ---- running c4si --probe ----
static char plines[LN];
static int probe() {
    char *av[3], t[32], *v;
    int d, k, r;
    frame("Install C4IX", "");
    at(4, 3, "Looking at this PC: its disks, and what there is to install...", A_WIN);
    tui_flush();
    av[0] = "c4si"; av[1] = "--probe"; av[2] = 0;
    if (child_start(av, 2) < 0) { cpy(msg, "/bin/c4si could not be started", LN); return 0; }
    msg[0] = 0;
    nd = 0;
    while (1) {
        r = child_line(plines, LN);
        if (r < 0) break;
        if (r == 0) { tui_idle(); continue; }
        if (!ustrncmp(plines, "@word ", 6)) p_word = uatoi(plines + 6);
        else if (!ustrncmp(plines, "@lm ", 4)) p_lm = uatoi(plines + 4);
        else if (!ustrncmp(plines, "@hv ", 4)) p_hv = uatoi(plines + 4);
        else if (!ustrncmp(plines, "@bridged ", 9)) p_bridged = uatoi(plines + 9);
        else if (!ustrncmp(plines, "@guest ", 7)) p_guest = uatoi(plines + 7);
        else if (!ustrncmp(plines, "@cd ", 4)) p_cd = uatoi(plines + 4);
        else if (!ustrncmp(plines, "@pkgs ", 6)) p_pkgs = uatoi(plines + 6);
        else if (!ustrncmp(plines, "@other ", 7)) { word_of(plines, 1, t, 32); p_other = uatoi(t); word_of(plines, 2, t, 32); p_otherkb = uatoi(t); }
        // the boot still unpacking the system's files: probe waits for them
        else if (!ustrncmp(plines, "@step ", 6)) { at(4, 5, after(plines, 2), A_WIN); tui_flush(); }
        else if (!ustrncmp(plines, "@disk ", 6) && nd < MAXD) {
            // @disk NAME SECTORS FLAGS SYSTEM MODEL...
            d = nd;
            word_of(plines, 1, dn(d), 8);
            word_of(plines, 2, t, 32); d_sect[d] = uatoi(t);
            word_of(plines, 3, line, LN);
            d_ro[d] = !ustrncmp(line, "ro", 2);
            d_busy[d] = 0; d_store[d] = 0; d_parts[d] = 0;
            k = 0;
            while (line[k]) {
                if (line[k] == ',') {
                    if (!ustrncmp(line + k + 1, "busy", 4)) d_busy[d] = 1;
                    if (!ustrncmp(line + k + 1, "store", 5)) d_store[d] = 1;
                    if (!ustrncmp(line + k + 1, "parts=", 6)) d_parts[d] = uatoi(line + k + 7);
                }
                ++k;
            }
            word_of(plines, 4, dsys(d), 16);
            cpy(dmodel(d), after(plines, 5), 72);
            d_date[d * 16] = 0; d_conf[d] = 0; d_people[d] = 0 - 1;
            d_comps[d * 1024] = 0; d_vers[d * 256] = 0; d_def[d * 32] = 0; d_screen[d * 16] = 0; d_timeout[d] = 0 - 1; d_other[d] = 0;
            ++nd;
        }
        else if (!ustrncmp(plines, "@people ", 8)) {
            word_of(plines, 1, t, 32);
            if ((d = disk_of(t)) >= 0) d_people[d] = uatoi(after(plines, 2));
        }
        else if (!ustrncmp(plines, "@had ", 5)) {
            // @had NAME KEY=VALUE: its /etc/install.conf
            word_of(plines, 1, t, 32);
            if ((d = disk_of(t)) >= 0) {
                v = after(plines, 2);
                d_conf[d] = 1;
                if (!ustrncmp(v, "components=", 11)) cpy(d_comps + d * 1024, v + 11, 1024);
                else if (!ustrncmp(v, "versions=", 9)) cpy(d_vers + d * 256, v + 9, 256);
                else if (!ustrncmp(v, "default=", 8)) cpy(d_def + d * 32, v + 8, 32);
                else if (!ustrncmp(v, "screen=", 7)) cpy(d_screen + d * 16, v + 7, 16);
                else if (!ustrncmp(v, "timeout=", 8)) d_timeout[d] = uatoi(v + 8);
                else if (!ustrncmp(v, "other=", 6)) d_other[d] = uatoi(v + 6);
                else if (!ustrncmp(v, "installed=", 10)) cpy(d_date + d * 16, v + 10, 11);
            }
        }
        else if (!ustrncmp(plines, "@comp ", 6)) {
            word_of(plines, 1, line, LN);
            if ((k = comp_of(line)) >= 0) { word_of(plines, 2, t, 32); c_kb[k] = uatoi(t); c_cdkb[k] = c_kb[k]; c_here[k] = 1; }
        }
        else if (!ustrncmp(plines, "@version ", 9)) {
            word_of(plines, 1, line, LN);
            if ((k = ver_of(line)) >= 0) { word_of(plines, 2, t, 32); v_ok[k] = uatoi(t); v_here[k] = 1; }
        }
        else if (!ustrncmp(plines, "@error ", 7)) cpy(msg, plines + 7, LN);
        else if (!ustrncmp(plines, "c4si: ", 6) && !msg[0]) cpy(msg, plines + 6, LN);
    }
    k = child_end();
    if (k != 0 && !msg[0]) cpy(msg, "c4si --probe failed", LN);
    probed = k == 0;
    return probed;
}

// ---- the welcome ----
static int screen_welcome() {
    long names[2];
    int sel, k, n, ncpu;
    char *o, *p;
    names[0] = (long)"Next"; names[1] = (long)"Quit to the shell";
    sel = 0;
    // this CD's system, and this PC
    tmp[0] = 0;
    if ((n = uslurp("/proc/version", line, LN - 1)) > 0) {
        line[n] = 0; p = line;
        while (*p && ustrncmp(p, "release ", 8)) { while (*p && *p != 10) ++p; if (*p) ++p; }
        k = 0; while (p[k] && p[k] != 10) { tmp[k] = p[k]; ++k; }
        tmp[k] = 0;
    }
    ncpu = 1;
    if ((n = uslurp("/proc/cpuinfo", line, LN - 1)) > 0) {
        line[n] = 0; p = line;
        while (*p) { if (!ustrncmp(p, "processors", 10)) { while (*p && (*p < '0' || *p > '9')) ++p; ncpu = uatoi(p); break; } ++p; }
    }
    while (1) {
        frame("Install C4IX", "Enter: choose   Tab, Left/Right: the buttons   F1: keys   Esc: quit");
        if (start_up) {
            at(3, 2, "Welcome. This brings a C4IX installed on one of this PC's disks up to", A_WIN);
            at(3, 3, "this CD's: its system files are replaced, your own files are kept.", A_WIN);
        } else {
            at(3, 2, "Welcome. This installs C4IX from this CD onto one of this PC's disks,", A_WIN);
            at(3, 3, "so that it boots from the disk without the CD.", A_WIN);
        }
        at(3, 5, "You choose:   the disk  >  what to install  >  how it boots", A_WIN);
        at(3, 6, "then confirm. Nothing is written to any disk until you confirm.", A_WIN);
        at(3, 8, "This CD:", A_HEAD);
        o = msg; o = ustpcpy(o, "C4IX "); o = num(o, p_word); o = ustpcpy(o, "-bit");
        if (tmp[0]) { o = ustpcpy(o, ", "); cpy(o, tmp, 56); }
        at(17, 8, msg, A_WIN);
        at(3, 9, "This PC:", A_HEAD);
        o = msg; o = num(o, ncpu); o = ustpcpy(o, ncpu == 1 ? " processor, " : " processors, ");
        o = ustpcpy(o, p_lm ? "x86-64 (long mode)" : "32-bit only (no long mode)");
        if (p_hv) o = ustpcpy(o, "; the hypervisor's control");
        if (p_guest) o = ustpcpy(o, "; a guest of the hypervisor");
        at(17, 9, msg, A_WIN);
        at(3, 10, "Disks:", A_HEAD);
        o = msg; o = num(o, nd); o = ustpcpy(o, nd == 1 ? " found" : " found");
        at(17, 10, nd ? msg : "none found", nd ? A_WIN : A_WARN);
        if (!p_cd && !p_guest) wrap(3, 12, 72, 3, "c4pc's boot disc is not in a drive: c4si copies GRUB and the system from it. Boot from the CD to install.", A_WARN);
        if (!probed) wrap(3, 15, 72, 3, perr, A_WARN);
        buttons(18, names, 2, sel, 0);
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) return GO_QUIT;
        if (k == TUI_F1) { help("Enter takes the lit button. Tab or Left and Right move between the buttons. Esc quits setup here; nothing has been written to any disk."); continue; }
        if (k == TUI_TAB || k == TUI_RIGHT || k == TUI_LEFT) sel = 1 - sel;
        if (tui_isenter(k)) return sel == 0 ? GO_NEXT : GO_QUIT;
    }
}

// ---- 1: the disk ----
// what is on disk D now, for the list
static char *now_on(char *o, int d) {
    if (d_busy[d]) return ustpcpy(o, "in use: mounted");
    if (d_store[d]) return ustpcpy(o, "persist's store: saved files");
    if (d_c4ix(d)) {
        o = ustpcpy(o, !ustrcmp(dsys(d), "c4ix64") ? "C4IX 64-bit" : "C4IX 32-bit");
        if (d_date[d * 16]) { o = ustpcpy(o, ", installed "); o = ustpcpy(o, d_date + d * 16); }
        return o;
    }
    if (!ustrcmp(dsys(d), "other")) { o = num(o, d_parts[d]); return ustpcpy(o, d_parts[d] == 1 ? " partition, not C4IX's" : " partitions, not C4IX's"); }
    return ustpcpy(o, "empty: no partition table");
}
// the model alone, "primary master, QEMU HARDDISK" less its place
static char *model_only(int d) {
    char *m;
    int k;
    m = dmodel(d);
    k = 0;
    while (m[k]) { if (m[k] == ',' && m[k + 1] == ' ') return m + k + 2; ++k; }
    return m;
}
static int disk_usable(int d) { return !d_busy[d] && !d_ro[d]; }
static void disk_details(char *o, int d) {
    char *m;
    m = dmodel(d);
    o = ustpcpy(o, dn(d)); o = ustpcpy(o, " ("); o = ustpcpy(o, m); o = ustpcpy(o, "), "); o = mb(o, d_sect[d] / 2048); o = ustpcpy(o, ". ");
    if (d_busy[d]) { ustpcpy(o, "It is in use (/ is on it, or a partition of it is mounted): it cannot be installed onto."); return; }
    if (d_ro[d]) { ustpcpy(o, "It is read-only: it cannot be installed onto."); return; }
    if (d_store[d]) { ustpcpy(o, "It is persist's store (drive 1), where this session's saved files are kept. Installing onto it erases it; the saved files go onto it with the system."); return; }
    if (d_mine(d)) { ustpcpy(o, "It has C4IX on it: choose it to upgrade it (your files kept) or to reinstall (erased)."); return; }
    if (d_c4ix(d)) {
        if (p_word == 32) ustpcpy(o, "It has the 64-bit C4IX on it. From this 32-bit system it can only be reinstalled (erased); to upgrade it, boot the CD's 64-bit entry and run setup -u.");
        else ustpcpy(o, "It has the 32-bit C4IX on it. From this 64-bit system it can only be reinstalled (erased); to upgrade it, boot the CD's 32-bit Upgrade entry.");
        return;
    }
    if (!ustrcmp(dsys(d), "other")) { ustpcpy(o, "It has partitions that are not C4IX's: INSTALLING HERE ERASES THEM."); return; }
    ustpcpy(o, "It is empty. Installing here makes a partition table, GRUB, an ext2 partition for the system and a swap partition.");
}
static int screen_disk() {
    int sel, top, k, d, i, y, r;
    long items[3];
    char *o;
    sel = ch_disk;
    if (sel < 0) {
        sel = 0;
        if (start_up) { d = 0; while (d < nd && !d_mine(d)) ++d; if (d < nd) sel = d; }
        else { d = 0; while (d < nd && (!disk_usable(d) || d_c4ix(d) || !ustrcmp(dsys(d), "other"))) ++d; if (d < nd) sel = d; }
    }
    top = 0;
    while (1) {
        frame("1. Choose a disk", "Up/Down: disk   Enter: choose   F1: keys   Esc: back");
        if (!nd) {
            wrap(3, 2, 72, 6, "No IDE disk was found. SATA and AHCI disks are not supported yet: put the VM's disk on an IDE controller (or the PC's in IDE mode in its BIOS), then boot the CD again.", A_WARN);
            tui_flush();
            k = tui_key();
            if (k == TUI_ESC || tui_isenter(k)) return GO_BACK;
            continue;
        }
        at(2, 1, " Disk   Size       Model                     On it now", A_HEAD);
        if (sel < top) top = sel;
        if (sel >= top + 11) top = sel - 10;
        i = 0;
        while (i < 11 && top + i < nd) {
            d = top + i;
            y = 2 + i;
            r = d == sel ? A_SEL : (disk_usable(d) ? A_WIN : A_DIM);
            tui_fill(ox + SX + 1, oy + SY + y, SW - 2, 1, ' ', r);
            at(2, y, d == sel ? ">" : " ", r);
            at(3, y, dn(d), r);
            o = tmp; o = mb(o, d_sect[d] / 2048); *o = 0;
            at(10, y, tmp, r);
            cpy(tmp, model_only(d), 26);
            at(21, y, tmp, r);
            o = now_on(tmp, d); *o = 0;
            tmp[30] = 0;
            at(47, y, tmp, r);
            ++i;
        }
        rule(14);
        disk_details(msg, sel);
        wrap(3, 15, 72, 5, msg, disk_usable(sel) && (d_c4ix(sel) || !ustrcmp(dsys(sel), "other") || d_store[sel]) ? A_WARN : A_WIN);
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) return GO_BACK;
        if (k == TUI_F1) { help("Up and Down choose a disk; Enter takes it. A disk with C4IX on it offers Upgrade (your files kept, nothing erased) or Reinstall. A dimmed disk cannot be installed onto: its line below says why. Esc goes back to the welcome."); continue; }
        if (k == TUI_UP && sel > 0) --sel;
        if (k == TUI_DOWN && sel < nd - 1) ++sel;
        if (k == TUI_HOME) sel = 0;
        if (k == TUI_END) sel = nd - 1;
        if (tui_isenter(k)) {
            if (!disk_usable(sel)) continue;
            if (d_mine(sel)) {
                items[0] = (long)"Upgrade: keep my files, nothing erased";
                items[1] = (long)"Reinstall: erase the disk and install";
                items[2] = (long)"Back";
                r = tui_popup(ox + 18, oy + 9, items, 3, start_up ? 0 : 0, A_WIN, A_SEL);
                if (r < 0 || r == 2) continue;
                ch_mode = r == 0 ? M_UPGRADE : M_REINSTALL;
            } else if (d_c4ix(sel)) {
                items[0] = (long)"Reinstall: erase the disk and install";
                items[1] = (long)"Back";
                r = tui_popup(ox + 18, oy + 9, items, 2, 0, A_WIN, A_SEL);
                if (r != 0) continue;
                ch_mode = M_REINSTALL;
            } else ch_mode = M_INSTALL;
            if (ch_disk != sel) { ch_disk = sel; cl_c = 0; cl_v = 0; }
            return GO_NEXT;
        }
    }
}

// ---- 2: what to install ----
static char *gname[10], *gtitle[10];
static int ngroups = 9;
static void row_set(int r, char *label, int level, int state, int flags, char *right, char *desc) {
    tui_cl_set(cl_c, r, label, level, state, flags, right);
    row_comp[r] = 0 - 1; row_svc[r] = 0 - 1; row_desc[r] = desc;
}
// the rows: headings, the components under them, a server's "on at boot"
// an upgrade: is component C on the disk, and to be taken off it
static int had_it(int c) { return ch_mode == M_UPGRADE && (!d_conf[ch_disk] || has_word(d_comps + ch_disk * 1024, c_name[c])); }
static int going(int c) { return c_row[c] >= 0 && had_it(c) && !on(c); }
static int ngoing() { int c, n; n = 0; c = 0; while (c < ncomp) { if (going(c)) ++n; ++c; } return n; }
static void build_comps() {
    int g, c, r, any, games, sub, st, up;
    char *had;
    up = ch_mode == M_UPGRADE;
    had = d_comps + ch_disk * 1024;
    // how many rows: a heading a group, Games' own, a row a component, one a server
    r = 2;
    g = 0; while (g < ngroups) { ++r; ++g; }
    c = 0; while (c < ncomp) { r = r + 2; c_row[c] = 0 - 1; c_svcrow[c] = 0 - 1; ++c; }
    if (r > MAXROW) r = MAXROW;
    cl_c = tui_cl_new(r);
    r = 0; games = 0;
    g = 0;
    while (g < ngroups) {
        any = 0;
        c = 0; while (c < ncomp) { if (c_here[c] && !is_yes(c_hidden[c]) && !ustrcmp(c_group[c], gname[g])) any = 1; ++c; }
        if (any) {
            sub = !ustrncmp(gname[g], "games-", 6);
            if (sub && !games) { row_set(r, "Games", 0, 0, TUI_CL_GROUP, 0, "The games, in groups: their shareware episodes, which play from the CD's data. Space on a group's box ticks (or unticks) all of it."); ++r; games = 1; }
            row_set(r, gtitle[g], sub ? 1 : 0, 0, TUI_CL_GROUP, 0, "Space on a group's box ticks or unticks every one of it; [-] says some are ticked. Left folds the group away, Right opens it.");
            ++r;
            c = 0;
            while (c < ncomp && r < MAXROW - 1) {
                if (c_here[c] && !is_yes(c_hidden[c]) && !ustrcmp(c_group[c], gname[g])) {
                    cpy(c_size + c * 12, "", 12);
                    kbs(c_size + c * 12, c_kb[c]);
                    st = is_yes(c_required[c]) || (up ? (!d_conf[ch_disk] || has_word(had, c_name[c])) : c_default[c][0] != 'n' || (p_hv && !ustrcmp(c_name[c], "hypervisor")));
                    row_set(r, c_summary[c], sub ? 2 : 1, st, 0, c_size + c * 12, c_desc[c]);
                    row_comp[r] = c; c_row[c] = r;
                    if (is_yes(c_required[c])) dim(cl_c, r, 1);
                    // on an upgrade what the disk has is updated; it can be
                    // unticked, and taken off, with the CD's packages
                    if (up && st) { if (!p_pkgs) dim(cl_c, r, 1); tui_cl_put(cl_c, TUI_CL_RIGHT, r, (long)"installed"); }
                    ++r;
                    if (c_service[c][0] && !up && r < MAXROW) {
                        row_set(r, "on at boot", sub ? 3 : 2, 0, 0, 0, "Started at every boot, by /etc/rc. Without it the server is there but off: its own command turns it on (sshd on, c4exporter on, ftpserver, httpd).");
                        row_svc[r] = c; c_svcrow[c] = r;
                        ++r;
                    }
                }
                ++c;
            }
        }
        ++g;
    }
    // what has no group of these: at the end, under Other
    any = 0;
    c = 0;
    while (c < ncomp && r < MAXROW) {
        if (c_here[c] && !is_yes(c_hidden[c]) && c_row[c] < 0) {
            if (!any) { row_set(r, "Other", 0, 0, TUI_CL_GROUP, 0, ""); ++r; any = 1; }
            kbs(c_size + c * 12, c_kb[c]);
            st = is_yes(c_required[c]) || c_default[c][0] != 'n';
            row_set(r, c_summary[c], 1, st, is_yes(c_required[c]) ? TUI_CL_DIM : 0, c_size + c * 12, c_desc[c]);
            row_comp[r] = c; c_row[c] = r;
            ++r;
        }
        ++c;
    }
    ((long *)cl_c)[TUI_CL_N] = r;
    ncrow = r;
    tui_cl_sync(cl_c);
}
// after Space: what the ticked need is ticked too; what needs one unticked
// is unticked; a server off is not on at boot. Says what it did into msg
static void deps(int *was) {
    int c, d, i, more, up;
    char t[64];
    up = 0;
    c = 0; while (c < ncomp) { if (on(c) && !was[c]) up = 1; ++c; }
    // "on at boot" ticked: its server too
    c = 0; while (c < ncomp) { if (svc_on(c) && !on(c)) { set_on(c, 1); up = 1; } ++c; }
    more = 1;
    while (more) {
        more = 0;
        c = 0;
        while (c < ncomp) {
            if (c_row[c] >= 0) {
                i = 0;
                while (word_of(c_depends[c], i, t, 64)) {
                    d = comp_of(t);
                    if (d >= 0 && c_row[d] >= 0 && on(c) && !on(d)) {
                        if (up) { set_on(d, 1); ustpcpy(ustpcpy(ustpcpy(msg, c_summary[d]), ": ticked too, needed by "), c_summary[c]); }
                        else { set_on(c, 0); ustpcpy(ustpcpy(ustpcpy(msg, c_summary[c]), ": unticked too, it needs "), c_summary[d]); }
                        more = 1;
                    }
                    ++i;
                }
            }
            ++c;
        }
    }
    c = 0; while (c < ncomp) { if (c_svcrow[c] >= 0 && !on(c)) tui_cl_put(cl_c, TUI_CL_STATE, c_svcrow[c], 0); ++c; }
    // the sources follow the desktop until ticked by hand
    c = comp_of("src"); d = comp_of("desktop");
    if (c >= 0 && d >= 0 && !src_touched && ch_mode != M_UPGRADE && on(d) != was[d] && c_row[c] >= 0) {
        set_on(c, on(d));
        if (on(c)) { i = comp_of("devel"); if (i >= 0) set_on(i, 1); }
    }
    tui_cl_sync(cl_c);
}
// ---- where the packages come from (2.9): the CD, the repository, both ----
// (Both before the repository alone: Right goes from the CD to Both, which
// needs only the repository's INDEX checked, then to the repository alone,
// which needs a package there for every component)
enum { S_CD = 0, S_BOTH = 1, S_NET = 2 };
static int ch_src;
static char *srcs[3] = { "This CD", "Both: the newer of each", "The internet repository" };
static char *srcw[3] = { "cd", "both", "net" };
// a hypervisor's guest has no CD: this system copied (S_CD: c4si copies
// where there are no packages), or the repository; Both is not offered
static char *src_label(int s) { return p_guest && s == S_CD ? "This system, copied" : srcs[s]; }
static int src_step(int s, int right) {
    s = right ? (s < S_NET ? s + 1 : s) : (s > S_CD ? s - 1 : s);
    if (p_guest && s == S_BOTH) s = right ? S_NET : S_CD;
    return s;
}
static int c_save[MAXC];
static char src_note[LN];             // what the check found
static int net_pkgs, net_newer;
// the components' sizes as they stand (C's KB) in the rows
static void sizes_sync() {
    int c;
    c = 0;
    while (c < ncomp) {
        if (c_row[c] >= 0 && ch_mode != M_UPGRADE) { cpy(c_size + c * 12, "", 12); kbs(c_size + c * 12, c_kb[c]); tui_cl_put(cl_c, TUI_CL_RIGHT, c_row[c], (long)(c_size + c * 12)); }
        ++c;
    }
}
// source S chosen: the network checked (c4si --probe-source), the sizes
// from there. 1, or 0 with why in msg (the sizes as they were then)
static int check_source(int s) {
    char *av[8], t[32], *e;
    int r, n, k, ok;
    long blk;
    int x, y;
    if (s == S_CD) { k = 0; while (k < ncomp) { c_kb[k] = c_cdkb[k]; ++k; } src_note[0] = 0; return 1; }
    k = 0; while (k < ncomp) { c_save[k] = c_kb[k]; ++k; }
    x = ox + 12; y = oy + 9;
    blk = tui_save(x, y, 57, 6);
    tui_window(x, y, 56, 5, "The internet repository", A_WIN);
    tui_shadow(x, y, 56, 5);
    tui_text(x + 2, y + 2, "Checking the network and the repository ...", A_WIN);
    tui_flush();
    n = 0;
    av[n++] = "c4si"; av[n++] = "--probe-source"; av[n++] = srcw[s];
    if (repo_url) { av[n++] = "--repo"; av[n++] = repo_url; }
    if (repo_ca) { av[n++] = "--ca"; av[n++] = repo_ca; }
    av[n] = 0;
    msg[0] = 0; ok = 0; net_pkgs = 0; net_newer = 0;
    if (child_start(av, n) < 0) { cpy(msg, "/bin/c4si could not be started", LN); tui_restore(blk); return 0; }
    while (1) {
        r = child_line(line, LN);
        if (r < 0) break;
        if (r == 0) { tui_idle(); continue; }
        if (!ustrncmp(line, "@net ok", 7)) ok = 1;
        else if (!ustrncmp(line, "@net error ", 11)) cpy(msg, line + 11, LN);
        else if (!ustrncmp(line, "@net index ", 11)) { word_of(line, 2, t, 32); net_pkgs = uatoi(t); }
        else if (!ustrncmp(line, "@net newer ", 11)) { word_of(line, 2, t, 32); net_newer = uatoi(t); }
        else if (!ustrncmp(line, "@comp ", 6)) {
            word_of(line, 1, tmp, LN);
            if ((k = comp_of(tmp)) >= 0) { word_of(line, 2, t, 32); c_kb[k] = uatoi(t); }
        }
    }
    r = child_end();
    tui_restore(blk);
    if (!ok || r != 0) {
        if (!msg[0]) cpy(msg, "c4si's check of the repository failed", LN);
        k = 0; while (k < ncomp) { c_kb[k] = c_save[k]; ++k; }
        return 0;
    }
    e = src_note;
    e = num(e, net_pkgs); e = ustpcpy(e, " packages there, its INDEX signed and checked");
    if (s == S_BOTH) { e = ustpcpy(e, "; "); e = num(e, net_newer); e = ustpcpy(e, net_newer == 1 ? " is newer than this CD's and comes from there, the rest from the CD" : " are newer than this CD's and come from there, the rest from the CD"); }
    *e = 0;
    return 1;
}
static int screen_comps() {
    int k, r, sel, c, kb, was[MAXC], sx, dk, foc, ly, lh, ns;
    char *o;
    if (!cl_c) { build_comps(); src_touched = 0; if (ch_src != S_CD) sizes_sync(); }
    msg[0] = 0;
    // the source's line: where the CD has packages, and in a guest (this
    // system copied, or the repository)
    ns = p_pkgs || p_guest;
    ly = ns ? 2 : 1; lh = ns ? 12 : 13;
    foc = 0;
    while (1) {
        frame("2. What to install", foc ? "Left/Right: where from   Tab: the list   Enter: next   F1: keys" : (ns ? "Space: tick  Left/Right: fold/open  +/-: all/none  a-z: jump  Tab: from  Enter: next" : "Space: tick  Left/Right: fold/open  +/-: all/none  a-z: jump  Enter: next"));
        if (ns) {
            at(2, 1, "Packages from:", A_HEAD);
            tui_choice(ox + SX + 17, oy + SY + 1, 28, src_label(ch_src), foc ? A_SEL : A_WIN);
            if (src_note[0] && ch_src != S_CD) { cpy(tmp, src_note, 30); at(47, 1, tmp, A_DIM); }
        }
        tui_cl_draw(cl_c, ox + SX + 1, oy + SY + ly, SW - 2, lh, !foc, A_WIN, A_SEL, A_DIM);
        rule(14);
        sel = ((long *)cl_c)[TUI_CL_SEL];
        if (msg[0]) wrap(3, 15, 72, 1, msg, A_WARN);
        if (foc && p_guest && ch_src == S_CD) wrap(3, msg[0] ? 16 : 15, 72, msg[0] ? 4 : 5, "This system, copied: its files onto the disk, nothing over the network (a guest of the hypervisor has no CD). The internet repository (https://pkgs.jaithe.dev/, its INDEX signed) has the packages, the newest of each. The network is checked first: a DHCP address, the repository answering, its signature good.", A_WIN);
        else if (foc) wrap(3, msg[0] ? 16 : 15, 72, msg[0] ? 4 : 5, ch_src == S_CD ? "From this CD: nothing comes over the network. The internet repository (https://pkgs.jaithe.dev/, its INDEX signed) may have newer packages; Both takes each from wherever it is newer. The network is checked first: a DHCP address, the repository answering, its signature good." : (src_note[0] ? src_note : ""), A_WIN);
        else wrap(3, msg[0] ? 16 : 15, 72, msg[0] ? 4 : 5, row_desc[sel] ? row_desc[sel] : "", A_WIN);
        // the total, against the disk
        kb = kb_chosen();
        o = tmp; o = ustpcpy(o, " Total "); o = kbs(o, kb); o = ustpcpy(o, " of "); o = mb(o, d_sect[ch_disk] / 2048); o = ustpcpy(o, " ");
        *o = 0;
        sx = SW - 3 - ustrlen(tmp);
        at(sx, SH - 1, tmp, A_HEAD);
        if (ch_mode == M_UPGRADE) at(2, SH - 1, p_pkgs ? " installed: updated; unticked: removed " : " installed: kept and updated ", A_HEAD);
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) return GO_BACK;
        if (k == TUI_F1) { help("Up and Down move; Space ticks or unticks (on a group's box: all of it). Left folds a group away, Right opens it. + ticks everything, - unticks all that can be; a letter goes to the next line starting with it. What a component needs is ticked with it. Tab moves to Packages from (this CD, the internet repository or both; in a guest of the hypervisor this system copied, or the repository), which Left and Right change. Enter goes on to the boot menu; Esc goes back to the disks."); continue; }
        if (tui_isenter(k)) {
            dk = 0; c = 0; while (c < ncomp) { if (on(c)) ++dk; ++c; }
            return GO_NEXT;
        }
        if (k == TUI_TAB && ns) { foc = !foc; continue; }
        if (foc) {
            // where from: checked before it is taken; the CD's again otherwise
            r = ch_src;
            if (k == TUI_LEFT || k == TUI_RIGHT) ch_src = src_step(ch_src, k == TUI_RIGHT);
            if (ch_src != r) {
                msg[0] = 0;
                if (!check_source(ch_src)) {
                    // the choice stays what it was, which passed its check
                    cpy(tmp, msg, LN);
                    cpy(msg, "The repository cannot be used for that: ", LN); ustrcat(msg, tmp);
                    notice(r == S_CD ? (p_guest ? "This system, copied" : "Packages from this CD") : "Packages as they were", msg);
                    ch_src = r;
                    cpy(msg, r == S_CD ? (p_guest ? "The internet repository could not be used: this system is copied." : "The internet repository could not be used: the packages come from this CD.") : "The internet repository alone could not be used: as before, the newer of each.", LN);
                }
                sizes_sync();
            }
            continue;
        }
        c = 0; while (c < ncomp) { was[c] = on(c); ++c; }
        if (k == '+' || k == '-') {
            r = 0;
            while (r < ncrow) {
                if (!dimmed(cl_c, r) && !(tui_cl_get(cl_c, TUI_CL_FLAGS, r) & (TUI_CL_GROUP | TUI_CL_NOBOX)) && row_svc[r] < 0)
                    tui_cl_put(cl_c, TUI_CL_STATE, r, k == '+');
                ++r;
            }
            msg[0] = 0;
            deps(was);
            continue;
        }
        // a letter: the next line shown that starts with it
        if ((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z')) {
            r = 1;
            while (r < ncrow) {
                c = (sel + r) % ncrow;
                if (tui_cl_shown(cl_c, c) && (*(char *)tui_cl_get(cl_c, TUI_CL_LABEL, c) | 32) == (k | 32)) { ((long *)cl_c)[TUI_CL_SEL] = c; break; }
                ++r;
            }
            msg[0] = 0;
            continue;
        }
        r = tui_cl_key(cl_c, k, lh);
        if (r == TUI_CL_TOGGLED) {
            msg[0] = 0;
            c = row_comp[sel];
            if (c >= 0 && !ustrcmp(c_name[c], "src")) src_touched = 1;
            deps(was);
        } else if (r == TUI_CL_MOVED) msg[0] = 0;
    }
}

// ---- 3: how it boots ----
static int ver_needs(int v) {
    // 1 the CPU has no long mode; 2 no desktop; 3 no hypervisor tools
    int c;
    if (!v_ok[v]) return 1;
    if (is_yes(v_hv[v])) { c = comp_of("hypervisor"); if (c >= 0 && c_row[c] >= 0 && !on(c)) return 3; }
    if (is_yes(v_screen[v])) { c = comp_of("desktop"); if (c >= 0 && c_row[c] >= 0 && !on(c)) return 2; }
    return 0;
}
// is V the other word's (two systems: put beside this one, partition 3)
static int ver_other(int v) { return p_other && uatoi(v_word[v]) == p_other; }
// the other system offered here: c4si can put it there, and on an upgrade
// the disk has it already (only an install puts it beside)
static int other_shown() { return p_other && (ch_mode != M_UPGRADE || d_other[ch_disk] == p_other); }
// the one the menu starts where nothing says: the hypervisor's (NAT or
// bridged, as ch_net), the desktop (where it is ticked), else the text console
static int def_pick() {
    int v, c;
    if (p_hv) { v = 0; while (v < nver && !(v_here[v] && !ver_other(v) && is_yes(v_hv[v]) && is_yes(v_bridged[v]) == ch_net && (p_word == 64 || !is_yes(v_longmode[v])))) ++v; if (v < nver && !ver_needs(v)) return v; }
    c = comp_of("desktop"); v = ver_of(p_word == 64 ? "desktop64" : "desktop");
    if (v >= 0 && v_here[v] && c >= 0 && on(c) && !ver_needs(v)) return v;
    v = ver_of(p_word == 64 ? "text64" : "text");
    return v >= 0 && v_here[v] ? v : 0 - 1;
}
// hypervisor version V's twin, bridged B: the same system and machine, its
// control NAT or on the LAN (versions.py checks each has one), or -1
static int twin(int v, int b) {
    int t;
    t = 0;
    while (t < nver && !(v_here[t] && is_yes(v_hv[t]) && is_yes(v_bridged[t]) == b && !ustrcmp(v_word[t], v_word[v]) && is_yes(v_longmode[t]) == is_yes(v_longmode[v]))) ++t;
    return t < nver ? t : 0 - 1;
}
// Network: B. The default, a hypervisor's, becomes its twin; as ticked, the
// twin takes its place in the menu (Every entry has both)
static void set_net(int b) {
    int t;
    ch_net = b;
    if (vdef < 0 || !is_yes(v_hv[vdef]) || (t = twin(vdef, b)) < 0 || t == vdef || ver_needs(t)) return;
    if (ch_menu == M_TICKED) { tui_cl_put(cl_v, TUI_CL_STATE, v_row[vdef], 0); tui_cl_put(cl_v, TUI_CL_STATE, v_row[t], 1); }
    vdef = t;
}
// this system's recovery entry (versions.txt's recovery: yes), or -1
static int rec_ver() { int v; v = 0; while (v < nver && !(v_here[v] && !ver_other(v) && is_yes(v_recovery[v]))) ++v; return v < nver ? v : 0 - 1; }
static void build_vers() {
    int v, r, n, adv, up, st;
    char *had, *s, *q;
    up = ch_mode == M_UPGRADE;
    had = d_vers + ch_disk * 256;
    n = 3;
    v = 0; while (v < nver) { if (v_here[v]) ++n; ++v; }
    cl_v = tui_cl_new(n);
    r = 0;
    tui_cl_set(cl_v, r, "In the menu, and (*) the one it starts:", 0, 0, TUI_CL_NOBOX, 0); row_ver[r] = 0 - 1; ++r;
    adv = 0;
    while (adv < 2) {
        if (adv == 1) {
            v = 0; n = 0; while (v < nver) { if (v_here[v] && !ver_other(v) && ustrcmp(v_offer[v], "install") && ustrcmp(v_offer[v], "no")) n = 1; ++v; }
            if (n) { tui_cl_set(cl_v, r, "More:", 0, 0, TUI_CL_NOBOX, 0); row_ver[r] = 0 - 1; ++r; }
        }
        v = 0;
        while (v < nver) {
            if (v_here[v] && !ver_other(v) && (adv ? (ustrcmp(v_offer[v], "install") && ustrcmp(v_offer[v], "no")) : !ustrcmp(v_offer[v], "install"))) {
                st = up && had[0] && has_word(had, v_id[v]);
                tui_cl_set(cl_v, r, v_summary[v], 1, st, 0, 0);
                row_ver[r] = v; v_row[v] = r;
                ++r;
            }
            ++v;
        }
        ++adv;
    }
    // the other word's system beside it (I6): its versions, none ticked
    // but by hand (an upgrade's, as the disk's menu had them)
    if (other_shown()) {
        tui_cl_set(cl_v, r, p_other == 64 ? "Beside it, the 64-bit system (partition 3):" : "Beside it, the 32-bit system (partition 3):", 0, 0, TUI_CL_NOBOX, 0); row_ver[r] = 0 - 2; ++r;
        v = 0;
        while (v < nver) {
            if (v_here[v] && ver_other(v) && ustrcmp(v_offer[v], "no")) {
                st = up && had[0] && has_word(had, v_id[v]);
                tui_cl_set(cl_v, r, v_summary[v], 1, st, 0, 0);
                row_ver[r] = v; v_row[v] = r;
                ++r;
            }
            ++v;
        }
    }
    ((long *)cl_v)[TUI_CL_N] = r;
    nvrow = r;
    // the default: the disk's, else def_pick's; the menu: the disk's own on
    // an upgrade, else the short one
    vdef = 0 - 1;
    ch_net = p_bridged != 0;
    if (up && d_def[ch_disk * 32]) vdef = ver_of(d_def + ch_disk * 32);
    if (vdef < 0) vdef = def_pick();
    if (vdef >= 0 && is_yes(v_hv[vdef])) ch_net = is_yes(v_bridged[vdef]);
    ch_menu = up && had[0] ? M_TICKED : M_SHORT;
    // the disk's screen size and wait
    if (up && d_screen[ch_disk * 16]) {
        v = 0;
        while (v < nsizes) {
            s = sizes[v]; q = d_screen + ch_disk * 16;
            // "1024 x 768" against "1024x768"
            while (*s && *q) { if (*s == ' ') { ++s; continue; } if (*s != *q) break; ++s; ++q; }
            if (!*s && !*q) ch_size = v;
            ++v;
        }
    }
    if (up && d_timeout[ch_disk] >= 0) { v = 0; while (v < nwaits) { if (waits[v] == d_timeout[ch_disk]) ch_wait = v; ++v; } }
}
// what can be ticked here now (the components chosen say), and the default among them
static void vers_sync() {
    int r, v, why;
    char *rt;
    r = 0;
    while (r < nvrow) {
        v = row_ver[r];
        if (v >= 0) {
            why = ver_needs(v);
            dim(cl_v, r, why != 0);
            rt = 0;
            if (why == 1) rt = "needs x86-64 ";
            if (why == 2) rt = "needs Desktop ";
            if (why == 3) rt = "needs Hypervisor tools ";
            tui_cl_put(cl_v, TUI_CL_RIGHT, r, (long)rt);
            if (why) tui_cl_put(cl_v, TUI_CL_STATE, r, 0);
        }
        ++r;
    }
    // a preset ticks its lines: the one it starts and the recovery entry,
    // or every one in the list (and the one it starts, where that is More's)
    if (ch_menu != M_TICKED) {
        if (vdef >= 0 && ver_needs(vdef)) vdef = 0 - 1;
        if (vdef < 0) vdef = def_pick();
        if (vdef >= 0 && ver_needs(vdef)) vdef = 0 - 1;
        r = 0;
        while (r < nvrow) {
            v = row_ver[r];
            if (v >= 0 && !ver_other(v)) tui_cl_put(cl_v, TUI_CL_STATE, r, !ver_needs(v) && (v == vdef || (ch_menu == M_SHORT ? v == rec_ver() : !ustrcmp(v_offer[v], "install"))));
            ++r;
        }
    }
    if (vdef >= 0 && (ver_needs(vdef) || !tui_cl_get(cl_v, TUI_CL_STATE, v_row[vdef]))) vdef = 0 - 1;
    if (vdef < 0) { r = 0; while (r < nvrow && !(row_ver[r] >= 0 && tui_cl_get(cl_v, TUI_CL_STATE, r))) ++r; if (r < nvrow) vdef = row_ver[r]; }
    tui_cl_marks(cl_v, vdef >= 0 ? v_row[vdef] : 0 - 1);
}
static int screen_vers() {
    int k, r, sel, focus, v, n, hvd;
    char *o;
    if (p_guest) return GO_NEXT;               // a guest has no GRUB: the hypervisor starts it
    if (!cl_v) build_vers();
    focus = 0; msg[0] = 0;
    while (1) {
        vers_sync();
        hvd = vdef >= 0 && is_yes(v_hv[vdef]);   // Network: only where it starts the hypervisor
        if (!hvd && focus == 4) focus = 0;
        frame("3. How it boots (GRUB's menu)", "Space: in the menu   D: the default   Tab: settings   Left/Right: change   Enter: next");
        tui_cl_draw(cl_v, ox + SX + 1, oy + SY + 1, SW - 2, 10, focus == 0, A_WIN, A_SEL, A_DIM);
        at(3, 13, "Screen size for the desktop:", A_WIN);
        tui_choice(ox + SX + 32, oy + SY + 13, 16, sizes[ch_size], focus == 1 ? A_SEL : A_WIN);
        at(51, 13, "Menu waits:", A_WIN);
        o = tmp; o = num(o, waits[ch_wait]); o = ustpcpy(o, " s"); *o = 0;
        tui_choice(ox + SX + 63, oy + SY + 13, 10, tmp, focus == 2 ? A_SEL : A_WIN);
        at(3, 12, "Menu:", A_WIN);
        tui_choice(ox + SX + 32, oy + SY + 12, 28, menus[ch_menu], focus == 3 ? A_SEL : A_WIN);
        if (hvd) {
            at(3, 11, "Network for the machines:", A_WIN);
            tui_choice(ox + SX + 32, oy + SY + 11, 28, nets[ch_net], focus == 4 ? A_SEL : A_WIN);
        }
        rule(14);
        sel = ((long *)cl_v)[TUI_CL_SEL];
        if (msg[0]) wrap(3, 15, 72, 1, msg, A_WARN);
        v = row_ver[sel];
        if (focus == 1) wrap(3, msg[0] ? 16 : 15, 72, 4, "The desktop's screen size, for the menu's desktop entries; the menu's own Screen size entry changes it at a boot.", A_WIN);
        else if (focus == 2) wrap(3, msg[0] ? 16 : 15, 72, 4, "How long the menu waits before it starts its default. 0: at once (Shift or Esc at the start still shows it).", A_WIN);
        else if (focus == 4) wrap(3, msg[0] ? 16 : 15, 72, 4, "NAT only: the machines behind the hypervisor's router, reaching your LAN through it. Bridged: the control on your LAN with its own address, machines joining it by vm net NAME bridge. Bridged needs a wired adapter that passes other MACs (VirtualBox: Promiscuous Allow All); not Wi-Fi.", A_WIN);
        else if (focus == 3) wrap(3, msg[0] ? 16 : 15, 72, 4, "Which entries the menu has: the one it starts and the recovery entry (a root shell, /etc/rc not run: for when the system does not come up), every entry in the list, or as ticked. Ticking a line by hand makes it As ticked.", A_WIN);
        else if (row_ver[sel] == 0 - 2) wrap(3, msg[0] ? 16 : 15, 72, msg[0] ? 4 : 5, "Two systems on one disk: a version of the other word ticked puts that system beside this one, on a partition of its own (3), with the same components, users and servers. The menu then has the entries of both; an upgrade upgrades both.", A_WIN);
        else wrap(3, msg[0] ? 16 : 15, 72, msg[0] ? 4 : 5, v >= 0 ? v_desc[v] : "Each ticked version is an entry in the disk's GRUB menu. (*) is the one it starts by itself.", A_WIN);
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) return GO_BACK;
        if (k == TUI_F1) { help("Up and Down move; Space puts a version in the menu or takes it out; D makes it the one the menu starts (and puts it in). Tab moves to the screen size, the wait, the menu's entries (the default and recovery, every entry, or as ticked) and, where it starts the hypervisor, its network (NAT only or bridged), which Left and Right change. A dimmed version cannot start on this PC, or needs a component not ticked. Enter goes on; Esc goes back."); continue; }
        if (k == TUI_TAB) { focus = (focus + 1) % (hvd ? 5 : 4); continue; }
        if (tui_isenter(k)) {
            n = 0; r = 0; while (r < nvrow) { if (row_ver[r] >= 0 && tui_cl_get(cl_v, TUI_CL_STATE, r)) ++n; ++r; }
            if (!n) { cpy(msg, "Tick at least one version: the menu needs an entry.", LN); continue; }
            return GO_NEXT;
        }
        if (focus == 1) { if (k == TUI_LEFT && ch_size > 0) --ch_size; if (k == TUI_RIGHT && ch_size < nsizes - 1) ++ch_size; continue; }
        if (focus == 2) { if (k == TUI_LEFT && ch_wait > 0) --ch_wait; if (k == TUI_RIGHT && ch_wait < nwaits - 1) ++ch_wait; continue; }
        if (focus == 3) { if (k == TUI_LEFT && ch_menu > 0) --ch_menu; if (k == TUI_RIGHT && ch_menu < M_TICKED) ++ch_menu; msg[0] = 0; continue; }
        if (focus == 4) { if (k == TUI_LEFT || k == TUI_RIGHT) set_net(k == TUI_RIGHT); msg[0] = 0; continue; }
        if (k == 'd' || k == 'D') {
            v = row_ver[sel];
            if (v >= 0 && !ver_needs(v)) { vdef = v; if (is_yes(v_hv[v])) ch_net = is_yes(v_bridged[v]); tui_cl_put(cl_v, TUI_CL_STATE, sel, 1); msg[0] = 0; }
            else if (v >= 0) cpy(msg, "That version cannot be the default: it cannot start here (its line says why).", LN);
            continue;
        }
        if (k == ' ' && row_ver[sel] >= 0 && !ver_other(row_ver[sel])) ch_menu = M_TICKED;     // by hand now (the other system's are always so)
        r = tui_cl_key(cl_v, k, 10);
        if (r != TUI_CL_NOTMINE) msg[0] = 0;
    }
}

// ---- the answers ----
static char ans[4096];
static int write_answers(int fsize) {
    char *o, t[32];
    int c, r, fd, n, first;
    o = ans;
    o = ustpcpy(o, "# setup's answers (src/c4ix/user/setup.c): c4si -a runs them\n");
    o = ustpcpy(o, "mode="); o = ustpcpy(o, ch_mode == M_UPGRADE ? "upgrade" : (ch_mode == M_REINSTALL ? "reinstall" : "install"));
    o = ustpcpy(o, "\ndisk="); o = ustpcpy(o, dn(ch_disk));
    if (!d_store[ch_disk]) {
        o = ustpcpy(o, "\ndisk_sectors="); o = num(o, d_sect[ch_disk]);
        o = ustpcpy(o, "\ndisk_model="); o = ustpcpy(o, dmodel(ch_disk));
    }
    if (ch_mode != M_UPGRADE && ch_swap >= 0) { o = ustpcpy(o, "\nswap="); o = num(o, ch_swap); }
    o = ustpcpy(o, "\ncomponents=");
    first = 1;
    c = 0; while (c < ncomp) { if (on(c)) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_name[c]); first = 0; } ++c; }
    if (ch_mode == M_UPGRADE) {
        o = ustpcpy(o, "\nremove=");
        first = 1;
        c = 0; while (c < ncomp) { if (going(c)) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_name[c]); first = 0; } ++c; }
    }
    o = ustpcpy(o, "\nservices=");
    first = 1;
    c = 0; while (c < ncomp) { if (svc_on(c) && on(c)) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_service[c]); first = 0; } ++c; }
    if (!p_guest && cl_v) {
        o = ustpcpy(o, "\nversions=");
        first = 1;
        r = 0; while (r < nvrow) { if (row_ver[r] >= 0 && tui_cl_get(cl_v, TUI_CL_STATE, r)) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, v_id[row_ver[r]]); first = 0; } ++r; }
        if (vdef >= 0) { o = ustpcpy(o, "\ndefault="); o = ustpcpy(o, v_id[vdef]); }
        o = ustpcpy(o, "\nscreen=");
        c = 0; while (sizes[ch_size][c]) { if (sizes[ch_size][c] != ' ') { *o = sizes[ch_size][c]; ++o; } ++c; }
        o = ustpcpy(o, "\ntimeout="); o = num(o, waits[ch_wait]);
    }
    if (ch_host[0] && ch_mode != M_UPGRADE) { o = ustpcpy(o, "\nhostname="); o = ustpcpy(o, ch_host); }
    // the person (NR6): no password, its hash
    if (ch_user[0] && ch_hash[0] && (ch_mode != M_UPGRADE || d_people[ch_disk] == 0)) {
        o = ustpcpy(o, "\nuser="); o = ustpcpy(o, ch_user);
        if (ch_full[0]) { o = ustpcpy(o, "\nfullname="); o = ustpcpy(o, ch_full); }
        o = ustpcpy(o, "\npwhash="); o = ustpcpy(o, ch_hash);
        o = ustpcpy(o, ch_auto ? "\nautologin=yes" : "\nautologin=no");
        o = ustpcpy(o, ch_ask ? "\nadmin=password" : "\nadmin=nopass");
    }
    if (ch_src != S_CD) {
        o = ustpcpy(o, "\nsource="); o = ustpcpy(o, srcw[ch_src]);
        if (repo_url) { o = ustpcpy(o, "\nrepo="); o = ustpcpy(o, repo_url); }
        if (repo_ca) { o = ustpcpy(o, "\nca="); o = ustpcpy(o, repo_ca); }
    }
    o = ustpcpy(o, "\neject="); o = num(o, ch_eject && !p_guest && !dry);
    *o = 10; ++o; *o = 0;
    uunlink(answers_path);
    // 0600: it may hold the account's hash (NR6)
    if ((fd = uopen3(answers_path, O_WR + O_CREATE + O_TRUNCATE, 384 | UMODE_GIVEN)) < 0) return 0 - 1;
    n = write(fd, ans, o - ans);
    uclose(fd);
    return n == o - ans ? 0 : 0 - 1;
}

// ---- 4: the summary ----
static char plan[LN], plan_err[LN];
static int plan_ok;
// c4si -a ANSWERS --dry-run: whether it fits, and how it is laid out
static void check_plan() {
    char *av[5];
    int r;
    plan[0] = 0; plan_err[0] = 0; plan_ok = 0;
    if (write_answers(0) < 0) { cpy(plan_err, "the answers could not be written to ", LN); ustrcat(plan_err, answers_path); return; }
    av[0] = "c4si"; av[1] = "-a"; av[2] = answers_path; av[3] = "--dry-run"; av[4] = 0;
    if (child_start(av, 4) < 0) { cpy(plan_err, "/bin/c4si could not be started", LN); return; }
    while (1) {
        r = child_line(line, LN);
        if (r < 0) break;
        if (r == 0) { tui_idle(); continue; }
        if (!ustrncmp(line, "@plan ", 6)) cpy(plan, line + 6, LN);
        else if (!ustrncmp(line, "@error ", 7)) cpy(plan_err, line + 7, LN);
        else if (!ustrncmp(line, "c4si: ", 6) && !plan_err[0] && !plan[0]) cpy(plan_err, line + 6, LN);
    }
    r = child_end();
    plan_ok = r == 0 && plan[0] && !plan_err[0];
    if (!plan_ok && !plan_err[0]) cpy(plan_err, "c4si's dry run did not say it fits", LN);
}
// "a, b and c" of the components ticked (or the servers on, SVC), into O
static char *list_of(char *o, int svc, int max) {
    int c, n, k, i;
    char *s;
    n = 0; c = 0; while (c < ncomp) { if (svc ? (on(c) && svc_on(c)) : (on(c) && c_row[c] >= 0)) ++n; ++c; }
    if (!n) return ustpcpy(o, "none");
    k = 0; s = o;
    c = 0;
    while (c < ncomp) {
        if (svc ? (on(c) && svc_on(c)) : (on(c) && c_row[c] >= 0)) {
            if (k) o = ustpcpy(o, k == n - 1 ? " and " : ", ");
            i = 0;
            // the summary to its first " (": "SSH server", not its program's name
            while (c_summary[c][i] && !(c_summary[c][i] == ' ' && c_summary[c][i + 1] == '(') && o - s < max - 40) { *o = c_summary[c][i]; ++o; ++i; }
            ++k;
        }
        ++c;
    }
    *o = 0;
    return o;
}
// PW's crypt hash into OUT (160): Busybox's cryptpw -m sha256, a salt of its
// own, the password on its standard input (never an argument). 1, or 0
static int make_hash(char *pw, char *out) {
    char *av[4], got[200];
    long in[2], o2[2];
    int s0, s1, pid, n, k;
    out[0] = 0;
    if (upipe(in) < 0) return 0;
    if (upipe(o2) < 0) { uclose(in[0]); uclose(in[1]); return 0; }
    av[0] = "cryptpw"; av[1] = "-m"; av[2] = "sha256"; av[3] = 0;
    s0 = udup(0); s1 = udup(1);
    udup2(in[0], 0); udup2(o2[1], 1);
    pid = spawn("/bin/busybox", 3, av);
    udup2(s0, 0); udup2(s1, 1);
    uclose(s0); uclose(s1); uclose(in[0]); uclose(o2[1]);
    if (pid < 0) { uclose(in[1]); uclose(o2[0]); return 0; }
    write(in[1], pw, ustrlen(pw));
    write(in[1], "\n", 1);
    uclose(in[1]);
    n = 0;
    while (n < 199 && (k = uread(o2[0], got + n, 199 - n)) > 0) n = n + k;
    uclose(o2[0]);
    uwait(pid);
    got[n] = 0;
    while (n > 0 && (got[n - 1] == 10 || got[n - 1] == 13)) got[--n] = 0;
    if (n < 10 || got[0] != '$' || got[1] != '5' || n >= 159) return 0;
    cpy(out, got, 160);
    return 1;
}
// a name as adduser takes it, and not root's nor one of the system's users
static char *bad_name(char *u) {
    char buf[8192], *p;
    int k, n, len;
    if (!u[0]) return 0;
    if (u[0] == '-' || (u[0] >= '0' && u[0] <= '9')) return "A login name starts with a letter.";
    k = 0;
    while (u[k]) { if (!((u[k] >= 'a' && u[k] <= 'z') || (u[k] >= '0' && u[k] <= '9') || u[k] == '_' || u[k] == '-')) return "A login name is a-z, 0-9, _ and - (lower case)."; ++k; }
    if ((n = uslurp("/etc/passwd", buf, 8191)) > 0) {
        buf[n] = 0; len = ustrlen(u); p = buf;
        while (*p) {
            if (!ustrncmp(p, u, len) && p[len] == ':') {
                // one of the system's (uid below 1000): taken
                k = 0; while (*p && *p != 10 && k < 2) { if (*p == ':') ++k; ++p; }
                if (uatoi(p) < 1000 || uatoi(p) >= 65534) return "That name is one of the system's own users.";
            }
            while (*p && *p != 10) ++p;
            if (*p) ++p;
        }
    }
    return 0;
}
// ---- 4. Your account ----
static int screen_account() {
    char pw1[130], pw2[130], err2[80], stars[130], *why, *fld;
    int focus, k, n, y;
    long names[2];
    int bsel, maxn;
    pw1[0] = 0; pw2[0] = 0; err2[0] = 0;
    focus = 0; bsel = 0;
    names[0] = (long)"Next >"; names[1] = (long)"Back";
    while (1) {
        frame("4. Your account", "Tab: next field   Space: tick   Enter: go on   Esc: back");
        y = 1;
        if (ch_mode == M_UPGRADE) wrap(3, y, 72, 3, "This disk has root alone. Add the person who uses it: they log in with this name and password, and act as the administrator through doas; root's password stays as it is. Leave the name empty to upgrade with root alone.", A_WIN);
        else wrap(3, y, 72, 3, "The person who uses this machine. They log in with this name and password, and act as the administrator (root) through doas: root itself has no password. Leave the name empty for a disk with root alone, as before.", A_WIN);
        y = y + 4;
        at(3, y, "Login name:", A_HEAD);
        tui_textf(ox + SX + 22, oy + SY + y, ch_user, focus == 0 ? A_SEL : A_STAT, 20);
        ++y; ++y;
        at(3, y, "Full name:", A_HEAD);
        tui_textf(ox + SX + 22, oy + SY + y, ch_full, focus == 1 ? A_SEL : A_STAT, 30);
        ++y; ++y;
        at(3, y, "Password:", A_HEAD);
        k = 0; while (pw1[k] && k < 40) { stars[k] = '*'; ++k; } stars[k] = 0;
        tui_textf(ox + SX + 22, oy + SY + y, stars, focus == 2 ? A_SEL : A_STAT, 20);
        ++y; ++y;
        at(3, y, "Again:", A_HEAD);
        k = 0; while (pw2[k] && k < 40) { stars[k] = '*'; ++k; } stars[k] = 0;
        tui_textf(ox + SX + 22, oy + SY + y, stars, focus == 3 ? A_SEL : A_STAT, 20);
        ++y; ++y;
        tui_check(ox + SX + 22, oy + SY + y, ch_auto, "log in by itself at boot", focus == 4 ? A_SEL : A_WIN); ++y;
        tui_check(ox + SX + 22, oy + SY + y, ch_ask, "ask for my password for administrator tasks", focus == 5 ? A_SEL : A_WIN); ++y;
        ++y;
        if (err2[0]) at(3, y, err2, A_WARN);
        buttons(SH - 3, names, 2, focus == 6 ? bsel : 0 - 1, 0);
        if (focus <= 3) {
            fld = focus == 0 ? ch_user : focus == 1 ? ch_full : focus == 2 ? pw1 : pw2;
            n = ustrlen(fld); if (n > 20 && focus != 1) n = 20; if (n > 30) n = 30;
            tui_cursor(ox + SX + 22 + n, oy + SY + 5 + focus * 2);
        } else tui_nocursor();
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) { tui_nocursor(); memset(pw1, 0, 130); memset(pw2, 0, 130); return GO_BACK; }
        if (k == TUI_F1) { help("Tab moves from field to field. The login name is a-z, 0-9, _ and -; the password is typed twice and shown as stars. Space ticks a box. With no name the disk has root alone."); continue; }
        if (k == TUI_TAB || (k == TUI_DOWN && focus != 6)) { focus = focus >= 6 ? 0 : focus + 1; continue; }
        if (k == TUI_UP && focus > 0) { --focus; continue; }
        if (focus == 6) {
            if (k == TUI_LEFT || k == TUI_RIGHT) { bsel = 1 - bsel; continue; }
            if (!tui_isenter(k)) continue;
            if (bsel == 1) { memset(pw1, 0, 130); memset(pw2, 0, 130); return GO_BACK; }
        } else if (focus == 4 || focus == 5) {
            if (k == ' ') { if (focus == 4) ch_auto = !ch_auto; else ch_ask = !ch_ask; }
            else if (tui_isenter(k)) ++focus;
            continue;
        } else {
            fld = focus == 0 ? ch_user : focus == 1 ? ch_full : focus == 2 ? pw1 : pw2;
            maxn = focus == 0 ? 32 : focus == 1 ? 60 : 128;
            n = ustrlen(fld);
            if ((k == 8 || k == TUI_BS) && n > 0) { fld[n - 1] = 0; err2[0] = 0; continue; }
            if (tui_isenter(k)) { ++focus; continue; }
            if (k >= 32 && k < 127 && n < maxn && !(focus == 1 && k == ':')) { fld[n] = k; fld[n + 1] = 0; err2[0] = 0; }
            continue;
        }
        // Next: the account's fields held to their rules
        if ((why = bad_name(ch_user))) { cpy(err2, why, 80); focus = 0; continue; }
        if (ch_user[0]) {
            if (!pw1[0]) { cpy(err2, "Type a password (twice).", 80); focus = 2; continue; }
            if (ustrcmp(pw1, pw2)) { cpy(err2, "The two passwords differ: type them again.", 80); pw1[0] = 0; pw2[0] = 0; focus = 2; continue; }
            if (!make_hash(pw1, ch_hash)) { cpy(err2, "The password could not be hashed (Busybox's cryptpw).", 80); continue; }
        } else ch_hash[0] = 0;
        memset(pw1, 0, 130); memset(pw2, 0, 130);
        tui_nocursor();
        return GO_NEXT;
    }
}

static int screen_summary() {
    int k, focus, y, r, n, erase, nf, sw, kb, ok, swaps[3];
    char typed[16], *o;
    long names[2];
    int bsel;
    erase = ch_mode != M_UPGRADE;
    typed[0] = 0;
    swaps[0] = 512; swaps[1] = 256; swaps[2] = 0;
    if (ch_swap < 0) ch_swap = d_sect[ch_disk] / 2048 >= 2048 ? 512 : 256;
    if (p_guest) ch_swap = 0;
    if (!ch_host[0]) { if ((n = uslurp("/etc/hostname", ch_host, 39)) > 0) { ch_host[n] = 0; k = 0; while (ch_host[k] && ch_host[k] != 10 && ch_host[k] != ' ') ++k; ch_host[k] = 0; } else cpy(ch_host, "c4ix", 40); }
    frame("5. Ready?", "");
    at(3, 3, "Checking it: c4si --dry-run ...", A_WIN);
    tui_flush();
    check_plan();
    // the fields: 0 hostname, 1 swap, 2 eject, 3 the disk's name typed, 4 the buttons
    focus = erase ? 0 : 4;
    names[0] = erase ? (long)(dry ? "Plan it" : "Install") : (long)(dry ? "Plan it" : "Upgrade");
    names[1] = (long)"Back";
    bsel = 0;
    while (1) {
        frame(erase ? "5. Ready to install" : "5. Ready to upgrade", "Tab: next field   Left/Right: change   Space: tick   Enter: go on   Esc: back");
        y = 1;
        at(3, y, "Disk:", A_HEAD); o = msg; o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, ", "); o = mb(o, d_sect[ch_disk] / 2048); o = ustpcpy(o, ", "); o = ustpcpy(o, model_only(ch_disk)); *o = 0;
        at(17, y, msg, A_WIN); ++y;
        at(3, y, "Action:", A_HEAD);
        o = msg;
        if (!erase) { o = ustpcpy(o, "upgrade the C4IX on "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, ngoing() ? ": your files kept" : ": nothing erased"); }
        else { o = ustpcpy(o, "ERASE "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, " and install (it now has: "); o = now_on(o, ch_disk); o = ustpcpy(o, ")"); }
        *o = 0; msg[60] = 0;
        at(17, y, msg, erase ? A_WARN : A_WIN); ++y;
        at(3, y, "Layout:", A_HEAD);
        o = msg;
        if (plan_ok && erase) {
            // @plan install hdN sectors S kb K files F swap W p1 P
            word_of(plan, 9, tmp, 16); sw = uatoi(tmp);
            word_of(plan, 11, tmp, 16);
            if (!p_guest) o = ustpcpy(o, "GRUB, ");
            o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, "p1 ext2 "); o = mb(o, uatoi(tmp));
            if (sw) { o = ustpcpy(o, ", "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, "p2 swap "); o = num(o, sw); o = ustpcpy(o, " MB"); }
            else o = ustpcpy(o, ", no swap");
            // ... p3 M kb3 K word3 W: the other system beside it
            word_of(plan, 12, tmp, 16);
            if (!ustrcmp(tmp, "p3")) {
                word_of(plan, 13, tmp, 16); o = ustpcpy(o, ", "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, "p3 ext2 "); o = mb(o, uatoi(tmp));
                word_of(plan, 17, tmp, 16); o = ustpcpy(o, " ("); o = ustpcpy(o, tmp); o = ustpcpy(o, "-bit)");
            }
        } else if (plan_ok) {
            // @plan upgrade hdN need N free F
            word_of(plan, 3, tmp, 16); kb = uatoi(tmp); word_of(plan, 5, tmp, 16);
            o = ustpcpy(o, "partitions as they are; "); o = kbs(o, kb); o = ustpcpy(o, " to write, "); o = kbs(o, uatoi(tmp)); o = ustpcpy(o, " free");
        } else o = ustpcpy(o, "-");
        *o = 0;
        if (ustrlen(msg) > 58) { wrap(17, y, 58, 2, msg, A_WIN); y = y + 2; }
        else { at(17, y, msg, A_WIN); ++y; }
        at(3, y, "Components:", A_HEAD); o = list_of(msg, 0, 300); o = ustpcpy(o, ": "); o = kbs(o, kb_chosen());
        if (ch_src == S_NET) o = ustpcpy(o, ", from the internet repository");
        if (ch_src == S_BOTH) o = ustpcpy(o, ", from this CD and the internet repository, the newer of each");
        *o = 0;
        wrap(17, y, 58, 3, msg, A_WIN); y = y + 3;
        o = msg; n = 0; r = 0;
        while (r < ncomp) { if (going(r)) { if (n) o = ustpcpy(o, ", "); if (n < 5) o = ustpcpy(o, c_summary[r]); else if (n == 5) o = ustpcpy(o, "and more"); ++n; } ++r; }
        *o = 0;
        if (n) { at(3, y, "Removed:", A_WARN); wrap(17, y, 58, 2, msg, A_WARN); y = y + 2; }
        at(3, y, "On at boot:", A_HEAD); list_of(msg, 1, 200); wrap(17, y, 58, 1, msg, A_WIN); ++y;
        if (!p_guest) {
            at(3, y, "GRUB menu:", A_HEAD);
            o = msg; n = 0; r = 0;
            while (r < nvrow) { if (row_ver[r] >= 0 && tui_cl_get(cl_v, TUI_CL_STATE, r)) { if (n) o = ustpcpy(o, ", "); o = ustpcpy(o, v_summary[row_ver[r]]); if (row_ver[r] == vdef) o = ustpcpy(o, " (default)"); ++n; } ++r; }
            o = ustpcpy(o, "; "); o = ustpcpy(o, sizes[ch_size]); o = ustpcpy(o, "; waits "); o = num(o, waits[ch_wait]); o = ustpcpy(o, " s"); *o = 0;
            wrap(17, y, 58, 2, msg, A_WIN); y = y + 2;
        } else { at(3, y, "Boots:", A_HEAD); at(17, y, "by the hypervisor (no GRUB): from its disk, once installed", A_WIN); ++y; }
        ++y;
        // the fields
        if (erase) {
            at(3, y, "Hostname:", A_HEAD);
            tui_textf(ox + SX + 17, oy + SY + y, ch_host, focus == 0 ? A_SEL : A_STAT, 20);
            if (focus == 0) tui_cursor(ox + SX + 17 + ustrlen(ch_host), oy + SY + y);
            if (!p_guest) {
                at(41, y, "Swap:", A_HEAD);
                o = tmp; o = num(o, ch_swap); o = ustpcpy(o, " MB"); *o = 0;
                tui_choice(ox + SX + 47, oy + SY + y, 10, tmp, focus == 1 ? A_SEL : A_WIN);
            }
        }
        ++y;
        if (!p_guest) {
            at(3, y, "Afterwards:", A_HEAD);
            tui_check(ox + SX + 17, oy + SY + y, ch_eject && !dry, dry ? "eject the CD (not in a dry run)" : "eject the CD", focus == 2 ? A_SEL : A_WIN);
        }
        ++y;
        rule(y); ++y;
        if (!plan_ok) { wrap(3, y, 72, 2, plan_err, A_WARN); y = y + 2; }
        else if (erase) {
            o = msg; o = ustpcpy(o, "EVERYTHING ON "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, " WILL BE ERASED. Type its name to confirm:"); *o = 0;
            at(3, y, msg, A_WARN);
            tui_textf(ox + SX + 62, oy + SY + y, typed, focus == 3 ? A_SEL : A_STAT, 6);
            if (focus == 3) tui_cursor(ox + SX + 62 + ustrlen(typed), oy + SY + y);
            y = y + 2;
        } else { at(3, y, ngoing() ? "Your own files are kept. Enter on Upgrade goes ahead." : "Nothing is erased: your files are kept. Enter on Upgrade goes ahead.", A_WIN); y = y + 2; }
        ok = plan_ok && (!erase || !ustrcmp(typed, dn(ch_disk)));
        buttons(SH - 3, names, 2, focus == 4 ? bsel : 0 - 1, ok ? 0 : 1);
        if (focus != 0 && focus != 3) tui_nocursor();
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) { tui_nocursor(); return GO_BACK; }
        if (k == TUI_F1) { help("Tab moves from field to field: the hostname, the swap partition (Left and Right), ejecting the CD (Space), the disk's name, the buttons. Install goes ahead only once the disk's name is typed: everything on it is erased. Esc goes back."); continue; }
        if (k == TUI_TAB || (k == TUI_DOWN && focus != 4)) {
            ++focus;
            if (focus == 1 && (p_guest || !erase)) focus = 2;
            if (focus == 2 && p_guest) focus = 3;
            if (focus == 3 && (!erase || !plan_ok)) focus = 4;
            if (focus > 4) focus = erase ? 0 : (p_guest ? 4 : 2);
            if (focus == 4) bsel = ok ? 0 : 1;
            continue;
        }
        if (k == TUI_UP && focus > 0) { --focus; if (focus == 3 && (!erase || !plan_ok)) --focus; if (focus == 2 && p_guest) --focus; if (focus == 1 && (p_guest || !erase)) --focus; if (focus == 0 && !erase) focus = 4; continue; }
        if (focus == 0) {
            n = ustrlen(ch_host);
            if ((k == 8 || k == TUI_BS) && n > 0) ch_host[n - 1] = 0;
            else if (n < 32 && ((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z') || (k >= '0' && k <= '9') || (k == '-' && n > 0))) { ch_host[n] = k; ch_host[n + 1] = 0; }
            else if (tui_isenter(k)) { focus = 1; if (p_guest) focus = 3; }
            continue;
        }
        if (focus == 1) {
            sw = ch_swap;
            if (k == TUI_LEFT) { n = 0; while (n < 3 && swaps[n] != ch_swap) ++n; if (n > 0) ch_swap = swaps[n - 1]; }
            if (k == TUI_RIGHT) { n = 0; while (n < 3 && swaps[n] != ch_swap) ++n; if (n < 2) ch_swap = swaps[n + 1]; }
            if (tui_isenter(k)) focus = 2;
            if (sw != ch_swap) { at(3, SH - 4, "Checking it again ...", A_WIN); tui_flush(); check_plan(); }
            continue;
        }
        if (focus == 2) { if (k == ' ' && !dry) ch_eject = !ch_eject; if (tui_isenter(k)) focus = plan_ok && erase ? 3 : 4; if (focus == 4) bsel = ok ? 0 : 1; continue; }
        if (focus == 3) {
            n = ustrlen(typed);
            if ((k == 8 || k == TUI_BS) && n > 0) typed[n - 1] = 0;
            else if (n < 6 && k > 32 && k < 127) { typed[n] = k; typed[n + 1] = 0; }
            else if (tui_isenter(k)) { focus = 4; bsel = !ustrcmp(typed, dn(ch_disk)) ? 0 : 1; }
            continue;
        }
        // the buttons
        if (k == TUI_LEFT || k == TUI_RIGHT) { bsel = 1 - bsel; continue; }
        if (tui_isenter(k)) {
            if (bsel == 1) { tui_nocursor(); return GO_BACK; }
            if (!ok) { if (!plan_ok) notice("It cannot go ahead", plan_err); else { cpy(msg, "Type the disk's name (", LN); ustrcat(msg, dn(ch_disk)); ustrcat(msg, ") in the field above Install first: everything on it is erased."); notice("Not yet", msg); } continue; }
            tui_nocursor();
            if (write_answers(0) < 0) { notice("setup", "The answers could not be written."); continue; }
            return GO_NEXT;
        }
    }
}

// ---- the install, and its end ----
static char *st_name[12], *st_label[12];
static int nst, cur_st, done_kb, all_kb, files, n_warn, ejected, t0, booted_disk, repo_pub;
// a guest's last words (c4si's @boots and @repo): how it boots from now
// on, and where pkg finds packages
static char gdone[480], repo_said[200];
static char *guest_done() {
    char *o;
    o = gdone;
    if (booted_disk == 1) o = ustpcpy(o, "It boots from its disk from its next start (c4si asked the hypervisor): restart it. / is the disk's, every change kept. If the hypervisor restarts before this machine does, set Boots from: disk in Machines.");
    else if (booted_disk == 2) o = ustpcpy(o, "That disk is not this machine's own: the hypervisor boots its hd0. Give it to a machine as its disk (Machines' Hardware) to boot it.");
    else o = ustpcpy(o, "Shut this machine down. In the control's Machines, its Options: Boots from, disk. It starts from the disk then.");
    if (repo_pub == 1) { o = ustpcpy(o, " Packages: pkg asks "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " first (/etc/pkg.conf)."); }
    if (repo_pub == 2) { o = ustpcpy(o, " Packages: this disk's and the CD's first, then "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " (/etc/pkg.conf)."); }
    *o = 0;
    return gdone;
}

static char cur_path[LN], cur_comp[64], warns[4 * 80], err[LN], done_disk[16];
static void steps_init() {
    nst = 0;
    if (ch_mode == M_UPGRADE) {
        st_name[nst] = "prepare"; st_label[nst] = "GRUB onto the disk (its partitions as they are)"; ++nst;
    } else {
        st_name[nst] = "prepare"; st_label[nst] = "Partition table and GRUB"; ++nst;
        st_name[nst] = "mkfs"; st_label[nst] = "ext2 filesystem on partition 1"; ++nst;
    }
    st_name[nst] = "copy"; st_label[nst] = ch_src == S_CD ? "Copying the components" : "Fetching and installing the components"; ++nst;
    st_name[nst] = "configure"; st_label[nst] = "GRUB's menu, the boot script, the records"; ++nst;
    st_name[nst] = "finish"; st_label[nst] = "Finishing: written out, unmounted"; ++nst;
    cur_st = 0 - 1;
}
static int secs() { long t[2]; if (uclock(1, t) < 0) return 0; return t[0]; }
static void draw_progress(int failed) {
    int i, y, pct, s, rate;
    char *o;
    frame(failed ? "Stopped" : (dry ? "Planning (a dry run)" : "Installing C4IX"), failed ? "Enter: on" : "Copying: this takes a while. Stopping part-way would leave the disk half-written.");
    y = 2;
    i = 0;
    while (i < nst) {
        at(4, y, i < cur_st ? "[x]" : (i == cur_st ? (failed ? "[!]" : "[>]") : "[ ]"), i == cur_st && failed ? A_WARN : A_WIN);
        o = msg; o = ustpcpy(o, st_label[i]);
        if (!ustrcmp(st_name[i], "copy") && cur_comp[0] && i == cur_st) { o = ustpcpy(o, ": "); o = ustpcpy(o, cur_comp); }
        *o = 0;
        at(8, y, msg, A_WIN);
        ++y; ++i;
    }
    y = y + 1;
    pct = tui_progress(ox + SX + 3, oy + SY + y, 52, done_kb, all_kb, A_WIN, A_BAR);
    o = msg; o = num(o, pct); o = ustpcpy(o, "%  "); o = kbs(o, done_kb); o = ustpcpy(o, " / "); o = kbs(o, all_kb); o = ustpcpy(o, "  "); *o = 0;
    at(57, y, msg, A_WIN);
    ++y;
    cpy(msg, cur_path, 72); tui_textf(ox + SX + 3, oy + SY + y, msg, A_WIN, 72);
    ++y;
    s = secs() - t0;
    o = msg; o = num(o, files); o = ustpcpy(o, " files");
    if (s > 0 && done_kb > 0) {
        rate = done_kb / s;
        o = ustpcpy(o, "    "); o = kbs(o, rate); o = ustpcpy(o, "/s");
        if (rate > 0 && all_kb > done_kb) { o = ustpcpy(o, "    about "); o = num(o, (all_kb - done_kb) / rate + 1); o = ustpcpy(o, " s left"); }
    }
    o = ustpcpy(o, "        "); *o = 0;
    at(3, y, msg, A_WIN);
    y = y + 2;
    if (n_warn) {
        o = msg; o = num(o, n_warn); o = ustpcpy(o, n_warn == 1 ? " warning (the install goes on):" : " warnings (the install goes on):"); *o = 0;
        at(3, y, msg, A_WARN); ++y;
        i = 0; while (i < 4 && y < SH - 1) { if (warns[i * 80]) { tui_textf(ox + SX + 5, oy + SY + y, warns + i * 80, A_WIN, 70); ++y; } ++i; }
    }
    if (failed) {
        rule(SH - 6);
        wrap(3, SH - 5, 72, 4, err, A_WARN);
    }
}
// what the disk is now, after an error: its state, and that installing again mends it
static void o_state() {
    char *o;
    o = err + ustrlen(err);
    if (o - err > LN - 200) return;
    if (dry) { ustpcpy(o, " Nothing was written: it was a dry run."); return; }
    if (cur_st < 0) ustpcpy(o, " Nothing was written to the disk.");
    else if (ch_mode == M_UPGRADE) ustpcpy(o, " The disk is partly upgraded: run setup again and Upgrade it (your files are as they were).");
    else ustpcpy(o, " The disk is not a system that boots: run setup again (Reinstall) to mend it.");
}
static int run_install() {
    char *av[6], *o;
    int r, i, k, last;
    steps_init();
    done_kb = 0; all_kb = kb_chosen(); files = 0; n_warn = 0; ejected = 0 - 1; booted_disk = 0; repo_pub = 0; err[0] = 0; done_disk[0] = 0;
    cur_path[0] = 0; cur_comp[0] = 0; warns[0] = 0; warns[80] = 0; warns[160] = 0; warns[240] = 0;
    t0 = secs();
    av[0] = "c4si"; av[1] = "-a"; av[2] = answers_path; av[3] = "--progress"; av[4] = 0;
    if (dry) { av[3] = "--dry-run"; }
    if (child_start(av, 4) < 0) { cpy(err, "/bin/c4si could not be started.", LN); draw_progress(1); tui_flush(); tui_key(); return 0; }
    last = 0 - 1;
    draw_progress(0); tui_flush();
    while (1) {
        r = child_line(line, LN);
        if (r < 0) break;
        if (r == 0) { tui_idle(); if (secs() != last) { last = secs(); draw_progress(0); tui_flush(); } continue; }
        if (!ustrncmp(line, "@step ", 6)) {
            word_of(line, 1, tmp, 32);
            i = 0; while (i < nst && ustrcmp(st_name[i], tmp)) ++i;
            if (i < nst) cur_st = i; else cpy(cur_path, after(line, 2), LN);
        }
        else if (!ustrncmp(line, "@comp ", 6)) { word_of(line, 1, tmp, 64); k = comp_of(tmp); cpy(cur_comp, k >= 0 ? c_summary[k] : tmp, 64); }
        else if (!ustrncmp(line, "@fetch ", 7)) {
            // @fetch NAME KB: a package coming from the repository
            word_of(line, 1, tmp, 64);
            o = cur_path; o = ustpcpy(o, "fetching "); o = ustpcpy(o, tmp); o = ustpcpy(o, " ("); word_of(line, 2, tmp, 32); o = kbs(o, uatoi(tmp)); o = ustpcpy(o, ")"); *o = 0;
        }
        else if (!ustrncmp(line, "@progress ", 10)) {
            word_of(line, 1, tmp, 32); done_kb = uatoi(tmp);
            word_of(line, 2, tmp, 32); all_kb = uatoi(tmp);
            word_of(line, 3, tmp, 32); files = uatoi(tmp);
            cpy(cur_path, after(line, 4), LN);
        }
        else if (!ustrncmp(line, "@warn ", 6)) {
            i = 0; while (i < 3) { cpy(warns + i * 80, warns + (i + 1) * 80, 80); ++i; }
            cpy(warns + 240, line + 6, 80);
            ++n_warn;
        }
        else if (!ustrncmp(line, "@eject ", 7)) ejected = !ustrcmp(line + 7, "ok");
        else if (!ustrncmp(line, "@boots ", 7)) booted_disk = !ustrcmp(line + 7, "disk") ? 1 : !ustrcmp(line + 7, "other") ? 2 : 0;
        else if (!ustrncmp(line, "@repo ", 6)) { repo_pub = 1; cpy(repo_said, line + 6, 200); }
        else if (!ustrncmp(line, "@repo-after ", 12)) { repo_pub = 2; cpy(repo_said, line + 12, 200); }
        else if (!ustrncmp(line, "@done ", 6)) {
            word_of(line, 1, tmp, 32); done_kb = uatoi(tmp);
            word_of(line, 2, tmp, 32); files = uatoi(tmp);
            word_of(line, 3, done_disk, 16);
            cur_st = nst;
        }
        else if (!ustrncmp(line, "@plan ", 6)) { cpy(plan, line + 6, LN); cur_st = nst; cpy(done_disk, dn(ch_disk), 16); }
        else if (!ustrncmp(line, "@error ", 7)) cpy(err, line + 7, LN);
        else continue;
        draw_progress(0); tui_flush();
    }
    r = child_end();
    if (r != 0 || err[0] || !done_disk[0]) {
        if (!err[0]) cpy(err, "c4si stopped without saying why.", LN);
        o_state();
        draw_progress(1); tui_flush();
        while (1) { k = tui_key(); if (tui_isenter(k) || k == TUI_ESC) break; }
        return 0;
    }
    return 1;
}
static int screen_done() {
    char *o;
    long names[2];
    int sel, k, s;
    names[0] = (long)(dry ? "Back to the shell" : "Reboot now"); names[1] = (long)"Back to the shell";
    sel = 0;
    s = secs() - t0;
    while (1) {
        frame("Done", "Enter: choose   Tab, Left/Right: the buttons   Esc: back to the shell");
        o = msg;
        if (dry) { o = ustpcpy(o, "A dry run: nothing was written. c4si planned: "); o = ustpcpy(o, plan); }
        else {
            o = ustpcpy(o, "C4IX is "); o = ustpcpy(o, ch_mode == M_UPGRADE ? "upgraded" : "installed"); o = ustpcpy(o, " on "); o = ustpcpy(o, done_disk);
            o = ustpcpy(o, ": "); o = num(o, files); o = ustpcpy(o, " files, "); o = kbs(o, done_kb); o = ustpcpy(o, ", in ");
            if (s >= 60) { o = num(o, s / 60); o = ustpcpy(o, " min "); }
            o = num(o, s % 60); o = ustpcpy(o, " s.");
            if (ch_mode == M_UPGRADE && !files) o = ustpcpy(o, " Its components were this CD's already: the kernel and the boot menu were written again.");
            if (n_warn) { o = ustpcpy(o, " "); o = num(o, n_warn); o = ustpcpy(o, n_warn == 1 ? " warning: the file left out is named in the shell after this." : " warnings: the files left out are named in the shell after this."); }
        }
        *o = 0;
        wrap(3, 2, 72, 3, msg, A_WIN);
        if (!dry && !p_guest) {
            if (ejected == 1) at(3, 6, "The CD has been ejected.", A_OK);
            else if (ejected == 0) at(3, 6, "The CD drive did not eject the disc: take the CD out.", A_WARN);
            else at(3, 6, "The CD is still in: take it out, or the PC may boot it again.", A_WIN);
            o = msg;
            o = ustpcpy(o, "When the PC restarts, the disk's GRUB menu starts \"");
            o = ustpcpy(o, vdef >= 0 ? v_summary[vdef] : "its first entry");
            o = ustpcpy(o, "\" after "); o = num(o, waits[ch_wait]); o = ustpcpy(o, " s. If it boots the CD again, take the CD out, or put ");
            o = ustpcpy(o, done_disk); o = ustpcpy(o, " first in the BIOS's (the VM's) boot order.");
            *o = 0;
            wrap(3, 8, 72, 4, msg, A_WIN);
            if (repo_pub) { o = msg; if (repo_pub == 2) { o = ustpcpy(o, "Packages: this disk's and the CD's first, then "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " for pkg upgrade (pkg repo --http: plain http, faster)."); } else { o = ustpcpy(o, "Packages: pkg asks "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " first (/etc/pkg.conf), so pkg upgrade brings what is newer there."); } *o = 0; wrap(3, 13, 72, 2, msg, A_WIN); }
        } else if (!dry) wrap(3, 6, 72, 6, guest_done(), A_WIN);
        buttons(SH - 4, names, dry || p_guest ? 1 : 2, sel, 0);
        tui_flush();
        k = tui_key();
        if (k == TUI_ESC) return 0;
        if (dry || p_guest) { if (tui_isenter(k)) return 0; continue; }
        if (k == TUI_TAB || k == TUI_LEFT || k == TUI_RIGHT) sel = 1 - sel;
        if (tui_isenter(k)) return sel == 0;
    }
}

int main(int argc, char **argv) {
    int k, s, r, reboot;
    char *keys, *av[2];
    keys = 0; answers_path = "/tmp/setup.answers";
    k = 1;
    while (k < argc) {
        if (!ustrcmp(argv[k], "-u")) start_up = 1;
        else if (!ustrcmp(argv[k], "-n")) dry = 1;
        else if (!ustrcmp(argv[k], "-k") && k + 1 < argc) { ++k; keys = argv[k]; }
        else if (!ustrcmp(argv[k], "-o") && k + 1 < argc) { ++k; answers_path = argv[k]; }
        else if (!ustrcmp(argv[k], "-r") && k + 1 < argc) { ++k; repo_url = argv[k]; }
        else if (!ustrcmp(argv[k], "-c") && k + 1 < argc) { ++k; repo_ca = argv[k]; }
        else { ufprintf(STDERR, "usage: setup [-u] [-n] [-k KEYS] [-o ANSWERS] [-r REPO-URL] [-c CA-FILE]   (the text installer: docs/c4ix-install.md)\n"); return 1; }
        ++k;
    }
    if (!uroot("setup", "install C4IX on a disk")) return 1;
    if (!load_lists()) { ufprintf(STDERR, "setup: /usr/share/install has not this system's lists (components.txt, versions.txt)\n"); return 1; }
    sizes[0] = "800 x 600"; sizes[1] = "1024 x 768"; sizes[2] = "1280 x 720"; sizes[3] = "1280 x 800";
    sizes[4] = "1280 x 1024"; sizes[5] = "1366 x 768"; sizes[6] = "1440 x 900"; sizes[7] = "1600 x 900";
    sizes[8] = "1600 x 1200"; sizes[9] = "1680 x 1050"; sizes[10] = "1920 x 1080"; sizes[11] = "1920 x 1200";
    waits[0] = 0; waits[1] = 3; waits[2] = 5; waits[3] = 10; waits[4] = 30;
    gname[0] = "system"; gtitle[0] = "System";
    gname[1] = "desktop"; gtitle[1] = "Desktop";
    gname[2] = "services"; gtitle[2] = "Services";
    gname[3] = "tools"; gtitle[3] = "Editors and tools";
    gname[4] = "development"; gtitle[4] = "Development";
    gname[5] = "games-3d"; gtitle[5] = "3D";
    gname[6] = "games-arcade"; gtitle[6] = "Arcade";
    gname[7] = "games-cards-puzzles"; gtitle[7] = "Cards and puzzles";
    gname[8] = "games-text"; gtitle[8] = "Text";
    if (keys) tui_noraw = 1;
    // a bigger terminal (a desktop Terminal, an ssh login): the screens in its middle
    // (one of 24 rows: the top line, "C4IX setup", off it; a smaller one clips)
    s = tui_termsize();
    if (s) {
        ox = (s & 65535) >= 80 ? ((s & 65535) - 80) / 2 : 0;
        oy = s / 65536 >= 25 ? (s / 65536 - 25) / 2 : (s / 65536 >= 24 ? 0 - 1 : 0);
        tui_init(s & 65535, s / 65536);
    } else tui_init(80, 25);
    if (keys) tui_feed(keys);
    A_BG = tui_attr(TUI_LGREY, TUI_BLUE);
    A_WIN = tui_attr(TUI_BLACK, TUI_LGREY);
    A_SEL = tui_attr(TUI_WHITE, TUI_BLUE);
    A_DIM = tui_attr(TUI_DGREY, TUI_LGREY);
    A_WARN = tui_attr(TUI_RED, TUI_LGREY);
    A_STAT = tui_attr(TUI_BLACK, TUI_CYAN);
    A_BAR = tui_attr(TUI_BLUE, TUI_LGREY);
    A_HEAD = tui_attr(TUI_BLUE, TUI_LGREY);
    A_OK = tui_attr(TUI_GREEN, TUI_LGREY);
    probe();
    if (!probed) cpy(perr, msg, LN);
    s = 0; r = 0; reboot = 0;
    while (1) {
        if (s == 0) r = screen_welcome();
        else if (s == 1) r = screen_disk();
        else if (s == 2) r = screen_comps();
        else if (s == 3) r = screen_vers();
        // an upgrade keeps the disk's people: no account to ask for (the way
        // it came, on through it)
        // (decision 11: an upgrade of a disk with root alone asks, skippably)
        else if (s == 4) r = ch_mode == M_UPGRADE && d_people[ch_disk] != 0 ? (r == GO_BACK ? GO_BACK : GO_NEXT) : screen_account();
        else if (s == 5) r = screen_summary();
        else if (s == 6) {
            if (run_install()) { reboot = screen_done(); r = GO_QUIT; s = 7; }
            else r = GO_BACK;
        }
        if (r == GO_QUIT) break;
        if (r == GO_NEXT) { if (s == 0 && (!probed || !nd)) { if (!nd && probed) s = 1; else continue; } else ++s; }
        if (r == GO_BACK) { if (s == 0) break; --s; if (s == 3 && p_guest) --s; }
    }
    tui_end();
    if (s < 6) uprintf("setup: nothing was written\n");
    else if (s == 7) {
        if (dry) uprintf("setup: a dry run: %s\n", plan);
        else uprintf("setup: C4IX %s on %s: %d files, %d KB (the answers: %s)\n", ch_mode == M_UPGRADE ? "upgraded" : "installed", done_disk, files, done_kb, answers_path);
        if (n_warn) uprintf("setup: %d warnings; the last: %s\n", n_warn, warns + 240);
    } else uprintf("setup: stopped: %s\n", err);
    if (reboot && !dry) { av[0] = "reboot"; av[1] = 0; k = spawn("/bin/reboot", 1, av); if (k >= 0) uwait(k); }
    return s == 7 ? 0 : 1;
}
