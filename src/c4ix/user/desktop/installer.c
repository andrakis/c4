// installer.c -- Install C4IX: the desktop's graphical installer, a wizard
// in one window (plan-installer.md 2.3; docs/c4ix-install.md).
// The steps down its left: Welcome, Disk, Components, Boot menu, Confirm,
// Install, Done; Back, Next and Cancel along its foot.
//
// It asks what setup, the text installer, asks, and does nothing itself:
// c4si --probe says the disks and what there is to install (its lines,
// read through a pipe as they come, the desktop running on), the
// components' and versions' words are /usr/share/install's, c4si -a
// FILE --dry-run checks the choices, and c4si -a FILE --progress does
// it, a child of the desktop whose lines move the progress bar. So the
// copying never runs inside the desktop, and the engine is the one the
// text installer and the tests run.
//
// The desktop's Install C4IX icon and Go's Install C4IX... and Upgrade
// C4IX... open it; the CD's "Install C4IX (graphical)" entry starts the
// desktop with it open (desktop --install). desktop --install -k KEYS
// types KEYS into it as each page waits ('|' Enter, '~' Tab, '^' Esc,
// '<' '>' '{' '}' the arrows, '#' Backspace), prints what it did, and
// leaves the desktop when the window closes: test-c4pc-install's case 7.
// -r URL and -c CA (installer_repo) are setup's: the repository to check
// and install from, and the CA its certificate must lead to (test-c4si-net);
// http://pkgs.jaithe.dev/ makes the disk's public line plain http.
//
// Keys: Enter is Next, Esc is Back; Up and Down move in a list, Space
// ticks; Tab moves between a page's parts, Left and Right change a choice.
//
// Components has "Packages from" where the CD has packages: this CD, the
// internet repository, or both, the newer of each (plan-installer.md 2.9).
// Choosing the repository runs c4si --probe-source first, a job as the
// others are: the network card's address, the repository answering, its
// INDEX's signature good; the sizes are then the repository's. Where it
// cannot be used it says why, and the CD's stays chosen. In a guest of
// the hypervisor, which has no CD: this system copied, or the repository.

#include "desktop.h"

enum { MAXD = 8, MAXC = 48, MAXV = 24, MAXROW = 96, TXT = 32768, VTXT = 16384, LN = 512 };
enum { M_INSTALL = 0, M_UPGRADE = 1, M_REINSTALL = 2 };
enum { PG_PROBE = 0, PG_WELCOME = 1, PG_DISK = 2, PG_COMPS = 3, PG_BOOT = 4, PG_CONFIRM = 5, PG_INSTALL = 6, PG_DONE = 7 };
enum { J_NONE = 0, J_PROBE = 1, J_PLAN = 2, J_INSTALL = 3, J_NET = 4 };
enum { RK_HEAD = 0, RK_COMP = 1, RK_SVC = 2 };
enum { STEP_W = 150, RH = 18, BAR_H = 46, CHW = 6, LINE = 15, A_ICLOSE = 95 };
enum { C_RED = 0xc00000, C_OKG = 0x008000 };

static int iwin;                       // the window, or 0
static int page, job, dry, start_up, feeding, quit_after;
static char *feed;
static char line[LN], msg[LN], tmp[LN], perr[LN];
static char *answers_path = "/tmp/installer.answers";

// ---- the engine, a child, its lines through a pipe (never waited on) ----
static int cfd = 0 - 1, cpid = 0 - 1, ceof;
static char cbuf[4096];
static int clen;
// c4si is root's. As a user it runs through doas on a pty of the desktop's
// (shell.c, desk_admin_spawn: the same call as the Packages window's
// changes), doas's controlling terminal, where doas asks for the password
// and the window types it. The password: where doas asks for it each time
// (doas.conf without persist) the one the desktop's box took, kept while the
// window is open and wiped when it closes; with persist none (doas -n), and
// asked for again in a box of the window's when the five minutes are over.
enum { A_IPW = 96, CA_NONE = 0, CA_NEED = 1, CA_BAD = 2, CA_DENIED = 3 };
static char ipw[130], ipw_box[130];
static int cpty, cpw_sent, cauth, cdone, cst, cask;
static char cav_s[1200];
static char *cav[24];
static int cav_n;
static int child_spawn() {
    long p[2];
    int s1, s2, k, n;
    char *dv[28];
    cpw_sent = 0; cauth = CA_NONE; cdone = 0; cst = 0 - 1; ceof = 0; clen = 0; cask = 0;
    if (ugeteuid()) {
        n = 0;
        dv[n++] = "doas";
        if (!ipw[0]) dv[n++] = "-n";
        dv[n++] = "/bin/c4si";
        k = 1;
        while (k < cav_n) dv[n++] = cav[k++];
        dv[n] = 0;
        cpty = 1;
        if ((cpid = desk_admin_spawn(dv, &cfd)) <= 0) { cpid = 0 - 1; cfd = 0 - 1; return 0 - 1; }
        return 0;
    }
    cpty = 0;
    if (upipe(p) < 0) return 0 - 1;
    ucloexec(p[0], 1);
    s1 = udup(1); s2 = udup(2);
    ucloexec(s1, 1); ucloexec(s2, 1);
    udup2(p[1], 1); udup2(p[1], 2); uclose(p[1]);
    cpid = spawn("/bin/c4si", cav_n, cav);
    udup2(s1, 1); udup2(s2, 2); uclose(s1); uclose(s2);
    if (cpid < 0) { uclose(p[0]); return 0 - 1; }
    cfd = p[0];
    return 0;
}
// c4si with AV (N words, AV[0] "c4si"): its words kept, for a second start
// once doas has its password
static int child_start(char **av, int n) {
    int k, at, l;
    at = 0; cav_n = 0;
    k = 0;
    while (k < n && k < 21) {
        l = ustrlen(av[k]);
        if (at + l + 1 > 1200) break;
        memcpy(cav_s + at, av[k], l + 1);
        cav[cav_n++] = cav_s + at;
        at = at + l + 1;
        ++k;
    }
    cav[cav_n] = 0;
    return child_spawn();
}
// 1 if S has W in it, case aside
static int c_has(char *s, char *w) {
    int n, k;
    n = ustrlen(w);
    while (*s) {
        k = 0;
        while (k < n && s[k] && utolower(s[k]) == utolower(w[k])) ++k;
        if (k == n) return 1;
        ++s;
    }
    return 0;
}
// a line of doas's own on the pty: what it means kept, and 1 (not c4si's)
static int doas_line(char *l) {
    if (!cpty) return 0;
    // the end of the password's line, once it was typed
    if (!l[0] && cpw_sent == 1) { cpw_sent = 2; return 1; }
    if (c_has(l, "authentication required")) { cauth = CA_NEED; return 1; }
    if (c_has(l, "authentication failed")) { cauth = CA_BAD; return 1; }
    if (c_has(l, "doas: ") && c_has(l, "not permitted")) { cauth = CA_DENIED; return 1; }
    // its record of the command ("alice ran command ... as root"), its prompt
    return c_has(l, " ran command ") || c_has(l, "password:");
}
// the next whole line into OUT: 1; 0 none yet; -1 the child has ended
static int child_line(char *out, int max) {
    int i, k, n, a;
    long st[2];
    char *say;
    while (1) {
        if (cask) return 0;                // the password box is up
        i = 0; while (i < clen && cbuf[i] != 10) ++i;
        if (i < clen || ceof || clen >= 4095) {
            if (i == clen && clen == 0) {
                // doas would not run it as it was: its password asked for
                // (a box, then c4si again), or what it said as c4si's words
                if (cauth == CA_NEED || cauth == CA_BAD) {
                    if (cfd >= 0) uclose(cfd);
                    cfd = 0 - 1;
                    cask = 1;
                    ipw_box[0] = 0;
                    wk_passbox(iwin, A_IPW, "Administrator", cauth == CA_BAD ? "Wrong password. c4si is the administrator's: your password:"
                                                                             : "c4si is the administrator's: doas asks for your password again.", ipw_box, 129);
                    return 0;
                }
                if (cauth == CA_DENIED) {
                    cauth = CA_NONE;
                    say = "c4si: doas says you may not act as the administrator (/etc/doas.conf: the wheel group)\n";
                    clen = ustrlen(say); memcpy(cbuf, say, clen);
                    continue;
                }
                return 0 - 1;
            }
            k = 0; while (k < i && k < max - 1) { out[k] = cbuf[k]; ++k; }
            while (k > 0 && out[k - 1] == 13) --k;
            out[k] = 0;
            if (i < clen) ++i;
            k = 0; while (i + k < clen) { cbuf[k] = cbuf[i + k]; ++k; }
            clen = k;
            if (doas_line(out)) continue;
            return 1;
        }
        if (cpty) {
            // doas asks without a newline: the password typed once it has
            cbuf[clen] = 0;
            if (ipw[0] && !cpw_sent && c_has(cbuf, "password:")) {
                write(cfd, ipw, ustrlen(ipw));
                write(cfd, "\n", 1);
                cpw_sent = 1;
                clen = 0;
            }
            n = cfd >= 0 ? uread(cfd, cbuf + clen, 4095 - clen) : 0;
            if (n > 0) { clen = clen + n; continue; }
            if (cdone) { ceof = 1; continue; }
            st[0] = 0; st[1] = 0;
            if (uwaitpid(cpid, st, UWNOHANG) != cpid) return 0;
            // ended: what it wrote before then read, the next time round
            cst = st[1] ? 0 - 1 : st[0];
            cpid = 0 - 1;
            cdone = 1;
            continue;
        }
        a = uavail(cfd);
        if (a == 0) return 0;
        if (a < 0) { ceof = 1; continue; }
        n = uread(cfd, cbuf + clen, 4095 - clen);
        if (n <= 0) { ceof = 1; continue; }
        clen = clen + n;
    }
}
static int child_end() {
    int st;
    if (cfd >= 0) uclose(cfd);
    cfd = 0 - 1;
    st = cpid >= 0 ? uwait(cpid) : cpty ? cst : 0 - 1;
    cpid = 0 - 1;
    cask = 0;
    return st;
}
// the password the desktop's box took for Install C4IX, where doas asks
// for it each time (shell.c's admin_answer): kept while the window is open
void installer_pw(char *pw) { ui_ncpy(ipw, pw, 130); }
// the window's own box answered: c4si again with that password, or what
// doas would not do said as c4si's words
static void pw_answer(int yes) {
    char *say;
    if (!cask) return;
    cask = 0;
    if (yes && ipw_box[0]) {
        ui_ncpy(ipw, ipw_box, 130);
        memset(ipw_box, 0, 130);
        if (child_spawn() == 0) return;
        say = "c4si: doas could not be started\n";
    } else say = "c4si: the administrator's password was not given\n";
    memset(ipw_box, 0, 130);
    cauth = CA_NONE; cdone = 1; ceof = 1; cpid = 0 - 1; cst = 0 - 1;
    clen = ustrlen(say); memcpy(cbuf, say, clen);
}

// ---- small things ----
static char *cpy(char *to, char *s, int max) { int k; k = 0; while (s[k] && k < max - 1) { to[k] = s[k]; ++k; } to[k] = 0; return to; }
static char *num(char *o, int v) { char t[16]; return ustpcpy(o, uitoa(v, t)); }
static char *mb(char *o, int v) {
    if (v >= 1024) { o = num(o, v / 1024); *o = '.'; ++o; o = num(o, (v % 1024) * 10 / 1024); return ustpcpy(o, " GB"); }
    o = num(o, v);
    return ustpcpy(o, " MB");
}
static char *kbs(char *o, int kb) {
    if (kb <= 0) return ustpcpy(o, "-");
    if (kb < 1024) { o = num(o, kb); return ustpcpy(o, " KB"); }
    return mb(o, (kb + 512) / 1024);
}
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
static void out(char *a, char *b) { printf("installer: %s%s\n", a, b ? b : ""); }
// S across W pixels from (X, Y), at most MAXL lines: the lines drawn
static int wrap(int x, int y, int w, int maxl, char *s, int rgb) {
    char ln[200];
    int n, br, cols, lines;
    cols = w / CHW; if (cols > 199) cols = 199;
    lines = 0;
    while (s && *s && lines < maxl) {
        n = 0; while (s[n] && n < cols) ++n;
        if (s[n]) { br = n; while (br > 0 && s[br] != ' ') --br; if (br > 0) n = br; }
        memcpy(ln, s, n); ln[n] = 0;
        d_text(x, y + lines * LINE, rgb, F_SANS, ln);
        s = s + n; while (*s == ' ') ++s;
        ++lines;
    }
    return lines;
}

// ---- what c4si --probe says ----
static int p_word, p_lm, p_hv, p_bridged, p_guest, p_cd, p_pkgs, probed;
static int nd;
static char d_name[MAXD * 8], d_sys[MAXD * 16], d_model[MAXD * 72], d_date[MAXD * 16];
static int d_sect[MAXD], d_ro[MAXD], d_busy[MAXD], d_store[MAXD], d_parts[MAXD], d_conf[MAXD];
static int d_people[MAXD];             // @people (decision 11)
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
static int disk_usable(int d) { return !d_busy[d] && !d_ro[d]; }

// ---- /usr/share/install: the components and versions ----
static char comptxt[TXT], vertxt[VTXT];
static int ncomp, nver, lists_ok;
static char *c_name[MAXC], *c_group[MAXC], *c_summary[MAXC], *c_desc[MAXC], *c_required[MAXC];
static char *c_default[MAXC], *c_depends[MAXC], *c_service[MAXC], *c_hidden[MAXC];
static int c_kb[MAXC], c_here[MAXC], c_on[MAXC], c_svc[MAXC], c_had[MAXC], c_shown[MAXC];
static int c_cdkb[MAXC], c_netkb[MAXC];   // the sizes from the CD, and from the source checked
static char *v_id[MAXV], *v_title[MAXV], *v_word[MAXV], *v_longmode[MAXV], *v_screen[MAXV];
static char *v_offer[MAXV], *v_hv[MAXV], *v_bridged[MAXV], *v_summary[MAXV], *v_desc[MAXV];
static char *v_recovery[MAXV];
static int v_ok[MAXV], v_here[MAXV], v_in[MAXV];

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
// T's stanzas, in place (as c4si.c and setup.c read the same files)
static void stanzas(char *t, int kind) {
    char *p, *ln, *v, *e;
    int open;
    p = t;
    while (*p) { if (*p == 10 && p[1] == ' ') *p = ' '; ++p; }
    // (a line joined to the one before it: its leading spaces are one)
    p = t; e = t;
    while (*p) { if (*p != ' ' || p[1] != ' ') { *e = *p; ++e; } ++p; }
    *e = 0;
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
    ncomp = 0; nver = 0;
    if ((n = uslurp("/usr/share/install/components.txt", comptxt, TXT - 1)) < 0) return 0;
    comptxt[n] = 0; stanzas(comptxt, 0);
    if ((n = uslurp("/usr/share/install/versions.txt", vertxt, VTXT - 1)) < 0) return 0;
    vertxt[n] = 0; stanzas(vertxt, 1);
    return ncomp > 0 && nver > 0;
}

// ---- the choices ----
static int ch_disk = 0 - 1, ch_mode, ch_eject = 1, ch_swap = 0 - 1, ch_size = 1, ch_wait = 2;
static char ch_host[40];
static int host_caret;
// the person's account (plan-nonroot.md NR6b): the Confirm page's last rows.
// The password is kept only until its hash is made (Busybox's cryptpw, on
// its standard input), then wiped; the answers have the hash alone
static char acc_user[33], acc_pw1[130], acc_pw2[130], acc_hash[160];
static int acc_caret[3], acc_auto, acc_ask = 1, acc_fields_y;
static int vdef = 0 - 1, src_touched, built_c = 0 - 1, built_v = 0 - 1, understood;
// the menu's entries, as setup.c's: M_SHORT the one it starts and the
// recovery entry (the first choice), M_ALL every one in the list (not
// More's), M_TICKED as ticked (an upgrade's, the disk's own; and once a
// line is ticked by hand)
enum { M_SHORT = 0, M_ALL = 1, M_TICKED = 2 };
static int ch_menu;
static char *menun[3] = { "The default and recovery", "Every entry", "As ticked" };
// the hypervisor's network, as setup.c's: 0 NAT only, 1 bridged (the
// control on the LAN); shown where the one it starts is a hypervisor's
static int ch_net;
static char *netn[2] = { "NAT only", "Bridged" };
// where the packages come from: the CD, the internet repository, both
// (Both first: setup.c says why)
enum { S_CD = 0, S_BOTH = 1, S_NET = 2 };
static int ch_src, want_src, net_ok, net_pkgs, net_newer;
static char *srcn[3] = { "This CD", "Both: the newer of each", "The internet repository" };
static char *srcw[3] = { "cd", "both", "net" };
static char src_note[LN], src_was[LN], repo_said[200];
static char *repo_url, *repo_ca;       // -r, -c: 0 for c4si's own (the public repository)
// a guest has no CD: this system copied (S_CD: c4si copies where there
// are no packages), or the repository, and no Both. The drop-down's
// rows are then those two: src_row and row_src go between them and S_
static char *gsrcn[2] = { "This system, copied", "The internet repository" };
static int src_shown() { return p_pkgs || p_guest; }
static int src_row(int s) { return p_guest ? s == S_NET : s; }
static int row_src(int r) { return p_guest ? (r ? S_NET : S_CD) : r; }
static int src_step(int s, int right) {
    s = right ? (s < S_NET ? s + 1 : s) : (s > S_CD ? s - 1 : s);
    if (p_guest && s == S_BOTH) s = right ? S_NET : S_CD;
    return s;
}
void installer_repo(char *url, char *ca) { repo_url = url; repo_ca = ca; }
static int src_h() { return src_shown() ? 30 : 0; }       // the row it takes above the list
static char *sizes[12], *waitn[5], *swapn[3];
static int waits[5], swaps[3];
static char *gname[10], *gtitle[10];
static int ngroups = 9;
// the lists' rows and where each is scrolled to
static int nrow, rkind[MAXROW], rref[MAXROW], rlvl[MAXROW];
static char *rlabel[MAXROW];
static int sel_c, top_c, sel_d, top_d;
static int nvrow, vrow[MAXV + 4], sel_v, top_v;     // the versions, and up to three headings
static int focus;                      // the part of a page with the keys
static struct ui_drop dsize, dwait, dswap, dmenu, dnet, dsrc;
static char row_right[MAXC * 12];

static int up_mode() { return ch_mode == M_UPGRADE; }
// (what the disk has can be taken off it only with the CD's packages)
static int fixed(int c) { return is_yes(c_required[c]) || (up_mode() && c_had[c] && !p_pkgs); }
static int going(int c) { return up_mode() && c_shown[c] && c_had[c] && !c_on[c]; }
static int ngoing() { int c, n; n = 0; c = 0; while (c < ncomp) { if (going(c)) ++n; ++c; } return n; }
static int kb_chosen() { int c, kb; kb = 0; c = 0; while (c < ncomp) { if (c_shown[c] && c_on[c]) kb = kb + c_kb[c]; ++c; } return kb; }
// does group heading row R hold component C
static int under(int r, int c) {
    if (rref[r] < 0) return !ustrncmp(c_group[c], "games-", 6);
    return !ustrcmp(c_group[c], gname[rref[r]]);
}
// a heading's box: 0 none ticked, 1 some, 2 all
static int head_state(int r) {
    int c, n, k;
    n = 0; k = 0;
    c = 0; while (c < ncomp) { if (c_shown[c] && under(r, c)) { ++n; if (c_on[c]) ++k; } ++c; }
    return !k ? 0 : (k == n ? 2 : 1);
}

static int add_row(int kind, int ref, int lvl, char *label) {
    if (nrow >= MAXROW) return 0;
    rkind[nrow] = kind; rref[nrow] = ref; rlvl[nrow] = lvl; rlabel[nrow] = label;
    ++nrow;
    return 1;
}
// the components' rows for the disk chosen: what is on by default, or the
// disk's own on an upgrade (kept, and updated)
static void build_comps() {
    int g, c, any, games, sub;
    char *had;
    had = d_comps + ch_disk * 1024;
    nrow = 0; games = 0;
    c = 0;
    while (c < ncomp) {
        c_shown[c] = c_here[c] && !is_yes(c_hidden[c]);
        c_had[c] = up_mode() && (!d_conf[ch_disk] || has_word(had, c_name[c]));
        c_on[c] = is_yes(c_required[c]) || (up_mode() ? c_had[c] : c_default[c][0] != 'n' || (p_hv && !ustrcmp(c_name[c], "hypervisor")));
        c_svc[c] = 0;
        ++c;
    }
    g = 0;
    while (g < ngroups) {
        any = 0;
        c = 0; while (c < ncomp) { if (c_shown[c] && !ustrcmp(c_group[c], gname[g])) any = 1; ++c; }
        if (any) {
            sub = !ustrncmp(gname[g], "games-", 6);
            if (sub && !games) { add_row(RK_HEAD, 0 - 1, 0, "Games"); games = 1; }
            add_row(RK_HEAD, g, sub ? 1 : 0, gtitle[g]);
            c = 0;
            while (c < ncomp) {
                if (c_shown[c] && !ustrcmp(c_group[c], gname[g])) {
                    add_row(RK_COMP, c, sub ? 2 : 1, c_summary[c]);
                    if (c_service[c][0] && !up_mode()) add_row(RK_SVC, c, sub ? 3 : 2, "on at boot");
                }
                ++c;
            }
        }
        ++g;
    }
    c = 0;
    while (c < ncomp) { if (c_shown[c] && !c_group[c][0]) { c_shown[c] = 0; } ++c; }
    sel_c = 0; top_c = 0; src_touched = 0;
    built_c = ch_disk * 4 + ch_mode;
}
// after a change: what the ticked need is ticked; what needs one unticked
// is unticked; a server off is not on at boot. What it did into msg
static void deps(int *was) {
    int c, d, i, more, up;
    char t[64];
    up = 0;
    c = 0; while (c < ncomp) { if (c_on[c] && !was[c]) up = 1; ++c; }
    c = 0; while (c < ncomp) { if (c_svc[c] && !c_on[c]) { c_on[c] = 1; up = 1; } ++c; }
    more = 1;
    while (more) {
        more = 0;
        c = 0;
        while (c < ncomp) {
            if (c_shown[c]) {
                i = 0;
                while (word_of(c_depends[c], i, t, 64)) {
                    d = comp_of(t);
                    if (d >= 0 && c_shown[d] && c_on[c] && !c_on[d]) {
                        if (up) { c_on[d] = 1; ustpcpy(ustpcpy(ustpcpy(msg, c_summary[d]), ": ticked too, needed by "), c_summary[c]); }
                        else { c_on[c] = 0; ustpcpy(ustpcpy(ustpcpy(msg, c_summary[c]), ": unticked too, it needs "), c_summary[d]); }
                        more = 1;
                    }
                    ++i;
                }
            }
            ++c;
        }
    }
    c = 0; while (c < ncomp) { if (!c_on[c]) c_svc[c] = 0; ++c; }
    // the sources follow the desktop until ticked by hand
    c = comp_of("src"); d = comp_of("desktop");
    if (c >= 0 && d >= 0 && !src_touched && !up_mode() && c_on[d] != was[d] && c_shown[c]) {
        c_on[c] = c_on[d];
        if (c_on[c]) { i = comp_of("devel"); if (i >= 0) c_on[i] = 1; }
    }
}
static void toggle_row(int r) {
    int was[MAXC], c, st;
    c = 0; while (c < ncomp) { was[c] = c_on[c]; ++c; }
    msg[0] = 0;
    c = rref[r];
    if (rkind[r] == RK_COMP) {
        if (fixed(c)) { ustpcpy(ustpcpy(msg, c_summary[c]), up_mode() && c_had[c] ? ": on the disk already, it is updated" : ": always installed"); return; }
        c_on[c] = !c_on[c];
        if (!ustrcmp(c_name[c], "src")) src_touched = 1;
    } else if (rkind[r] == RK_SVC) c_svc[c] = !c_svc[c];
    else {
        st = head_state(r) != 2;
        c = 0; while (c < ncomp) { if (c_shown[c] && under(r, c) && !fixed(c)) c_on[c] = st; ++c; }
    }
    deps(was);
}
static void all_or_none(int on) {
    int was[MAXC], c;
    c = 0; while (c < ncomp) { was[c] = c_on[c]; ++c; }
    c = 0; while (c < ncomp) { if (c_shown[c] && !fixed(c)) c_on[c] = on; if (!on) c_svc[c] = 0; ++c; }
    msg[0] = 0;
    deps(was);
}

// ---- the versions ----
static int ver_needs(int v) {
    // 1 the CPU has no long mode; 2 no desktop; 3 no hypervisor tools
    int c;
    if (!v_ok[v]) return 1;
    if (is_yes(v_hv[v])) { c = comp_of("hypervisor"); if (c >= 0 && c_shown[c] && !c_on[c]) return 3; }
    if (is_yes(v_screen[v])) { c = comp_of("desktop"); if (c >= 0 && c_shown[c] && !c_on[c]) return 2; }
    return 0;
}
static int more_v(int v) { return ustrcmp(v_offer[v], "install") && ustrcmp(v_offer[v], "no"); }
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
    if (v >= 0 && v_here[v] && c >= 0 && c_on[c] && !ver_needs(v)) return v;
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
    ch_net = b; dnet.sel = b;
    if (vdef < 0 || !is_yes(v_hv[vdef]) || (t = twin(vdef, b)) < 0 || t == vdef || ver_needs(t)) return;
    if (ch_menu == M_TICKED) { v_in[vdef] = 0; v_in[t] = 1; }
    vdef = t;
}
static int hv_default() { return vdef >= 0 && is_yes(v_hv[vdef]); }
// this system's recovery entry (versions.txt's recovery: yes), or -1
static int rec_ver() { int v; v = 0; while (v < nver && !(v_here[v] && !ver_other(v) && is_yes(v_recovery[v]))) ++v; return v < nver ? v : 0 - 1; }
static void build_vers() {
    int v, adv, up, n;
    char *had, *s, *q;
    up = up_mode();
    had = d_vers + ch_disk * 256;
    nvrow = 0;
    vrow[nvrow] = 0 - 1; ++nvrow;                      // "In the menu"
    adv = 0;
    while (adv < 2) {
        if (adv == 1) {
            n = 0; v = 0; while (v < nver) { if (v_here[v] && !ver_other(v) && more_v(v)) n = 1; ++v; }
            if (n) { vrow[nvrow] = 0 - 2; ++nvrow; }  // "More"
        }
        v = 0;
        while (v < nver) {
            if (v_here[v] && !ver_other(v) && (adv ? more_v(v) : !ustrcmp(v_offer[v], "install"))) {
                v_in[v] = up && had[0] && has_word(had, v_id[v]);
                vrow[nvrow] = v; ++nvrow;
            }
            ++v;
        }
        ++adv;
    }
    // the other word's system beside it (I6): its versions, none ticked
    // but by hand (an upgrade's, as the disk's menu had them)
    if (other_shown() && nvrow < MAXV + 3) {
        vrow[nvrow] = 0 - 3; ++nvrow;                  // "Beside it"
        v = 0;
        while (v < nver && nvrow < MAXV + 4) {
            if (v_here[v] && ver_other(v) && ustrcmp(v_offer[v], "no")) { v_in[v] = up && had[0] && has_word(had, v_id[v]); vrow[nvrow] = v; ++nvrow; }
            ++v;
        }
    }
    // the default: the disk's, else def_pick's; the menu: the disk's own on
    // an upgrade, else the short one
    vdef = 0 - 1;
    ch_net = p_bridged != 0;
    if (up && d_def[ch_disk * 32]) vdef = ver_of(d_def + ch_disk * 32);
    if (vdef < 0) vdef = def_pick();
    if (vdef >= 0 && is_yes(v_hv[vdef])) ch_net = is_yes(v_bridged[vdef]);
    ch_menu = up && had[0] ? M_TICKED : M_SHORT;
    if (up && d_screen[ch_disk * 16]) {
        v = 0;
        while (v < 12) {
            s = sizes[v]; q = d_screen + ch_disk * 16;
            while (*s && *q) { if (*s == ' ') { ++s; continue; } if (*s != *q) break; ++s; ++q; }
            if (!*s && !*q) ch_size = v;
            ++v;
        }
    }
    if (up && d_timeout[ch_disk] >= 0) { v = 0; while (v < 5) { if (waits[v] == d_timeout[ch_disk]) ch_wait = v; ++v; } }
    dsize.sel = ch_size; dwait.sel = ch_wait; dmenu.sel = ch_menu; dnet.sel = ch_net;
    sel_v = 1; top_v = 0;
    built_v = built_c;
}
// what can be in the menu now (the components chosen say), and the default among them
static void vers_sync() {
    int r, v;
    r = 0;
    while (r < nvrow) { v = vrow[r]; if (v >= 0 && ver_needs(v)) v_in[v] = 0; ++r; }
    // a preset ticks its lines: the one it starts and the recovery entry,
    // or every one in the list (and the one it starts, where that is More's)
    if (ch_menu != M_TICKED) {
        if (vdef >= 0 && ver_needs(vdef)) vdef = 0 - 1;
        if (vdef < 0) vdef = def_pick();
        if (vdef >= 0 && ver_needs(vdef)) vdef = 0 - 1;
        r = 0;
        while (r < nvrow) {
            v = vrow[r];
            if (v >= 0 && !ver_other(v)) v_in[v] = !ver_needs(v) && (v == vdef || (ch_menu == M_SHORT ? v == rec_ver() : !ustrcmp(v_offer[v], "install")));
            ++r;
        }
    }
    if (vdef >= 0 && (ver_needs(vdef) || !v_in[vdef])) vdef = 0 - 1;
    if (vdef < 0) { r = 0; while (r < nvrow && !(vrow[r] >= 0 && v_in[vrow[r]])) ++r; if (r < nvrow) vdef = vrow[r]; }
}
static int n_in() { int r, n; n = 0; r = 0; while (r < nvrow) { if (vrow[r] >= 0 && v_in[vrow[r]]) ++n; ++r; } return n; }

// ---- the answers ----
static char ans[4096];
// PW's crypt hash into OUT (160): Busybox's cryptpw -m sha256, the password
// on its standard input (never an argument). 1, or 0
static int acc_make_hash(char *pw, char *out) {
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
static int write_answers() {
    char *o;
    int c, r, fd, n, first;
    o = ans;
    o = ustpcpy(o, "# the desktop's installer's answers (desktop/installer.c): c4si -a runs them\n");
    o = ustpcpy(o, "mode="); o = ustpcpy(o, ch_mode == M_UPGRADE ? "upgrade" : (ch_mode == M_REINSTALL ? "reinstall" : "install"));
    o = ustpcpy(o, "\ndisk="); o = ustpcpy(o, dn(ch_disk));
    if (!d_store[ch_disk]) {
        o = ustpcpy(o, "\ndisk_sectors="); o = num(o, d_sect[ch_disk]);
        o = ustpcpy(o, "\ndisk_model="); o = ustpcpy(o, dmodel(ch_disk));
    }
    if (ch_mode != M_UPGRADE && ch_swap >= 0) { o = ustpcpy(o, "\nswap="); o = num(o, ch_swap); }
    o = ustpcpy(o, "\ncomponents=");
    first = 1;
    c = 0; while (c < ncomp) { if (c_shown[c] && c_on[c]) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_name[c]); first = 0; } ++c; }
    if (up_mode()) {
        o = ustpcpy(o, "\nremove=");
        first = 1;
        c = 0; while (c < ncomp) { if (going(c)) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_name[c]); first = 0; } ++c; }
    }
    o = ustpcpy(o, "\nservices=");
    first = 1;
    c = 0; while (c < ncomp) { if (c_svc[c] && c_on[c]) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, c_service[c]); first = 0; } ++c; }
    if (!p_guest && built_v >= 0) {
        o = ustpcpy(o, "\nversions=");
        first = 1;
        r = 0; while (r < nvrow) { if (vrow[r] >= 0 && v_in[vrow[r]]) { if (!first) { *o = ' '; ++o; } o = ustpcpy(o, v_id[vrow[r]]); first = 0; } ++r; }
        if (vdef >= 0) { o = ustpcpy(o, "\ndefault="); o = ustpcpy(o, v_id[vdef]); }
        o = ustpcpy(o, "\nscreen=");
        c = 0; while (sizes[ch_size][c]) { if (sizes[ch_size][c] != ' ') { *o = sizes[ch_size][c]; ++o; } ++c; }
        o = ustpcpy(o, "\ntimeout="); o = num(o, waits[ch_wait]);
    }
    if (ch_host[0] && ch_mode != M_UPGRADE) { o = ustpcpy(o, "\nhostname="); o = ustpcpy(o, ch_host); }
    // the person (NR6b): its password's hash, made once and the password wiped
    if (acc_offered() && acc_user[0] && acc_ok()) {
        if (!acc_hash[0] && acc_make_hash(acc_pw1, acc_hash)) { memset(acc_pw1, 0, 130); memset(acc_pw2, 0, 130); }
        if (acc_hash[0]) {
            o = ustpcpy(o, "\nuser="); o = ustpcpy(o, acc_user);
            o = ustpcpy(o, "\npwhash="); o = ustpcpy(o, acc_hash);
            o = ustpcpy(o, acc_auto ? "\nautologin=yes" : "\nautologin=no");
            o = ustpcpy(o, acc_ask ? "\nadmin=password" : "\nadmin=nopass");
        }
    }
    if (ch_src != S_CD) {
        o = ustpcpy(o, "\nsource="); o = ustpcpy(o, srcw[ch_src]);
        if (repo_url) { o = ustpcpy(o, "\nrepo="); o = ustpcpy(o, repo_url); }
        if (repo_ca) { o = ustpcpy(o, "\nca="); o = ustpcpy(o, repo_ca); }
    }
    o = ustpcpy(o, "\neject="); o = num(o, ch_eject && !p_guest && !dry);
    *o = 10; ++o; *o = 0;
    uunlink(answers_path);
    // 0600: it may hold the account's hash (NR6b)
    if ((fd = uopen3(answers_path, O_WR + O_CREATE + O_TRUNCATE, 384 | UMODE_GIVEN)) < 0) return 0 - 1;
    n = write(fd, ans, o - ans);
    uclose(fd);
    return n == o - ans ? 0 : 0 - 1;
}

// ---- the jobs: probe, plan, install ----
static char plan[LN], plan_err[LN];
static int plan_ok;
static char *st_name[8], *st_label[8];
static int nst, cur_st, done_kb, all_kb, files, n_warn, ejected, t0, t1, failed, booted_disk, repo_pub;
// a guest's last words (c4si's @boots and @repo): how it boots from now
// on, and where pkg finds packages
static char gdone[480];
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

static char cur_path[LN], cur_comp[64], warns[4 * 96], err[LN], done_disk[16], wait_note[LN];

static int secs() { long t[2]; if (uclock(1, t) < 0) return 0; return t[0]; }
static void start_probe() {
    char *av[3];
    av[0] = "c4si"; av[1] = "--probe"; av[2] = 0;
    nd = 0; msg[0] = 0; wait_note[0] = 0;
    if (child_start(av, 2) < 0) { cpy(perr, "/bin/c4si could not be started", LN); page = PG_WELCOME; return; }
    job = J_PROBE;
}
static void probe_line(char *pl) {
    char t[32], *v;
    int d, k;
    if (!ustrncmp(pl, "@word ", 6)) p_word = uatoi(pl + 6);
    else if (!ustrncmp(pl, "@lm ", 4)) p_lm = uatoi(pl + 4);
    else if (!ustrncmp(pl, "@hv ", 4)) p_hv = uatoi(pl + 4);
    else if (!ustrncmp(pl, "@bridged ", 9)) p_bridged = uatoi(pl + 9);
    else if (!ustrncmp(pl, "@guest ", 7)) p_guest = uatoi(pl + 7);
    else if (!ustrncmp(pl, "@cd ", 4)) p_cd = uatoi(pl + 4);
    else if (!ustrncmp(pl, "@pkgs ", 6)) p_pkgs = uatoi(pl + 6);
    else if (!ustrncmp(pl, "@other ", 7)) { word_of(pl, 1, t, 32); p_other = uatoi(t); word_of(pl, 2, t, 32); p_otherkb = uatoi(t); }
    else if (!ustrncmp(pl, "@step ", 6)) cpy(wait_note, after(pl, 2), LN);
    else if (!ustrncmp(pl, "@disk ", 6) && nd < MAXD) {
        // @disk NAME SECTORS FLAGS SYSTEM MODEL...
        d = nd;
        word_of(pl, 1, dn(d), 8);
        word_of(pl, 2, t, 32); d_sect[d] = uatoi(t);
        word_of(pl, 3, tmp, LN);
        d_ro[d] = !ustrncmp(tmp, "ro", 2);
        d_busy[d] = 0; d_store[d] = 0; d_parts[d] = 0;
        k = 0;
        while (tmp[k]) {
            if (tmp[k] == ',') {
                if (!ustrncmp(tmp + k + 1, "busy", 4)) d_busy[d] = 1;
                if (!ustrncmp(tmp + k + 1, "store", 5)) d_store[d] = 1;
                if (!ustrncmp(tmp + k + 1, "parts=", 6)) d_parts[d] = uatoi(tmp + k + 7);
            }
            ++k;
        }
        word_of(pl, 4, dsys(d), 16);
        cpy(dmodel(d), after(pl, 5), 72);
        d_date[d * 16] = 0; d_conf[d] = 0; d_people[d] = 0 - 1;
        d_comps[d * 1024] = 0; d_vers[d * 256] = 0; d_def[d * 32] = 0; d_screen[d * 16] = 0; d_timeout[d] = 0 - 1; d_other[d] = 0;
        ++nd;
    }
    else if (!ustrncmp(pl, "@people ", 8)) {
        word_of(pl, 1, t, 32);
        if ((d = disk_of(t)) >= 0) d_people[d] = uatoi(after(pl, 2));
    }
    else if (!ustrncmp(pl, "@had ", 5)) {
        word_of(pl, 1, t, 32);
        if ((d = disk_of(t)) >= 0) {
            v = after(pl, 2);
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
    else if (!ustrncmp(pl, "@comp ", 6)) {
        word_of(pl, 1, tmp, LN);
        if ((k = comp_of(tmp)) >= 0) { word_of(pl, 2, t, 32); c_kb[k] = uatoi(t); c_cdkb[k] = c_kb[k]; c_here[k] = 1; }
    }
    else if (!ustrncmp(pl, "@version ", 9)) {
        word_of(pl, 1, tmp, LN);
        if ((k = ver_of(tmp)) >= 0) { word_of(pl, 2, t, 32); v_ok[k] = uatoi(t); v_here[k] = 1; }
    }
    else if (!ustrncmp(pl, "@error ", 7)) cpy(perr, pl + 7, LN);
    else if (!ustrncmp(pl, "c4si: ", 6) && !perr[0]) cpy(perr, pl + 6, LN);
}
static void probe_end(int st) {
    int d;
    probed = st == 0;
    if (!probed && !perr[0]) cpy(perr, "c4si --probe failed", LN);
    page = PG_WELCOME;
    // the disk chosen first: on an upgrade this system's C4IX; else the first that is blank
    sel_d = 0;
    if (start_up) { d = 0; while (d < nd && !d_mine(d)) ++d; if (d < nd) sel_d = d; }
    else { d = 0; while (d < nd && (!disk_usable(d) || d_c4ix(d) || !ustrcmp(dsys(d), "other"))) ++d; if (d < nd) sel_d = d; }
    ch_mode = sel_d < nd && d_mine(sel_d) ? M_UPGRADE : (sel_d < nd && d_c4ix(sel_d) ? M_REINSTALL : M_INSTALL);
    tmp[0] = 0;
    num(tmp, nd);
    out(probed ? "probed: disks " : "probe failed: ", probed ? tmp : perr);
}
static void start_plan() {
    char *av[5];
    plan[0] = 0; plan_err[0] = 0; plan_ok = 0;
    if (write_answers() < 0) { cpy(plan_err, "the answers could not be written to ", LN); ustrcat(plan_err, answers_path); return; }
    av[0] = "c4si"; av[1] = "-a"; av[2] = answers_path; av[3] = "--dry-run"; av[4] = 0;
    if (child_start(av, 4) < 0) { cpy(plan_err, "/bin/c4si could not be started", LN); return; }
    job = J_PLAN;
}
static void plan_line(char *pl) {
    if (!ustrncmp(pl, "@plan ", 6)) cpy(plan, pl + 6, LN);
    else if (!ustrncmp(pl, "@error ", 7)) cpy(plan_err, pl + 7, LN);
    else if (!ustrncmp(pl, "c4si: ", 6) && !plan_err[0] && !plan[0]) cpy(plan_err, pl + 6, LN);
}
static void plan_end(int st) {
    plan_ok = st == 0 && plan[0] && !plan_err[0];
    if (!plan_ok && !plan_err[0]) cpy(plan_err, "c4si's dry run did not say it fits", LN);
    out(plan_ok ? "plan: " : "plan refused: ", plan_ok ? plan : plan_err);
}
static void steps_init() {
    nst = 0;
    if (up_mode()) { st_name[nst] = "prepare"; st_label[nst] = "GRUB onto the disk (its partitions as they are)"; ++nst; }
    else {
        st_name[nst] = "prepare"; st_label[nst] = "Partition table and GRUB"; ++nst;
        st_name[nst] = "mkfs"; st_label[nst] = "ext2 filesystem on partition 1"; ++nst;
    }
    st_name[nst] = "copy"; st_label[nst] = ch_src == S_CD ? "Copying the components" : "Fetching and installing the components"; ++nst;
    st_name[nst] = "configure"; st_label[nst] = "GRUB's menu, the boot script, the records"; ++nst;
    st_name[nst] = "finish"; st_label[nst] = "Finishing: written out, unmounted"; ++nst;
    cur_st = 0 - 1;
}
static void start_install() {
    char *av[5];
    steps_init();
    done_kb = 0; all_kb = kb_chosen(); files = 0; n_warn = 0; ejected = 0 - 1; booted_disk = 0; repo_pub = 0; err[0] = 0; done_disk[0] = 0; failed = 0;
    cur_path[0] = 0; cur_comp[0] = 0; warns[0] = 0; warns[96] = 0; warns[192] = 0; warns[288] = 0;
    t0 = secs(); t1 = t0;
    page = PG_INSTALL;
    if (write_answers() < 0) { cpy(err, "The answers could not be written.", LN); failed = 1; return; }
    av[0] = "c4si"; av[1] = "-a"; av[2] = answers_path; av[3] = dry ? "--dry-run" : "--progress"; av[4] = 0;
    if (child_start(av, 4) < 0) { cpy(err, "/bin/c4si could not be started.", LN); failed = 1; return; }
    job = J_INSTALL;
    out(dry ? "planning (a dry run) on " : "installing on ", dn(ch_disk));
}
static void install_line(char *pl) {
    int i, k;
    char *o;
    if (!ustrncmp(pl, "@step ", 6)) {
        word_of(pl, 1, tmp, 32);
        i = 0; while (i < nst && ustrcmp(st_name[i], tmp)) ++i;
        if (i < nst) cur_st = i; else cpy(cur_path, after(pl, 2), LN);
    }
    else if (!ustrncmp(pl, "@comp ", 6)) { word_of(pl, 1, tmp, 64); k = comp_of(tmp); cpy(cur_comp, k >= 0 ? c_summary[k] : tmp, 64); }
    else if (!ustrncmp(pl, "@fetch ", 7)) {
        // @fetch NAME KB: a package coming from the repository
        word_of(pl, 1, tmp, 64);
        o = cur_path; o = ustpcpy(o, "fetching "); o = ustpcpy(o, tmp); o = ustpcpy(o, " ("); word_of(pl, 2, tmp, 32); o = kbs(o, uatoi(tmp)); o = ustpcpy(o, ")"); *o = 0;
    }
    else if (!ustrncmp(pl, "@progress ", 10)) {
        word_of(pl, 1, tmp, 32); done_kb = uatoi(tmp);
        word_of(pl, 2, tmp, 32); all_kb = uatoi(tmp);
        word_of(pl, 3, tmp, 32); files = uatoi(tmp);
        cpy(cur_path, after(pl, 4), LN);
    }
    else if (!ustrncmp(pl, "@warn ", 6)) {
        i = 0; while (i < 3) { cpy(warns + i * 96, warns + (i + 1) * 96, 96); ++i; }
        cpy(warns + 288, pl + 6, 96);
        ++n_warn;
        out("warning: ", pl + 6);
    }
    else if (!ustrncmp(pl, "@eject ", 7)) ejected = !ustrcmp(pl + 7, "ok");
    else if (!ustrncmp(pl, "@boots ", 7)) booted_disk = !ustrcmp(pl + 7, "disk") ? 1 : !ustrcmp(pl + 7, "other") ? 2 : 0;
    else if (!ustrncmp(pl, "@repo ", 6)) { repo_pub = 1; cpy(repo_said, pl + 6, 200); }
    else if (!ustrncmp(pl, "@repo-after ", 12)) { repo_pub = 2; cpy(repo_said, pl + 12, 200); }
    else if (!ustrncmp(pl, "@done ", 6)) {
        word_of(pl, 1, tmp, 32); done_kb = uatoi(tmp);
        word_of(pl, 2, tmp, 32); files = uatoi(tmp);
        word_of(pl, 3, done_disk, 16);
        cur_st = nst;
    }
    else if (!ustrncmp(pl, "@plan ", 6)) { cpy(plan, pl + 6, LN); cur_st = nst; cpy(done_disk, dn(ch_disk), 16); }
    else if (!ustrncmp(pl, "@error ", 7)) cpy(err, pl + 7, LN);
}
static void install_end(int st) {
    char *o;
    t1 = secs();
    if (st != 0 || err[0] || !done_disk[0]) {
        if (!err[0]) cpy(err, "c4si stopped without saying why.", LN);
        o = err + ustrlen(err);
        if (o - err < LN - 200) {
            if (dry) ustpcpy(o, " Nothing was written: it was a dry run.");
            else if (cur_st < 0) ustpcpy(o, " Nothing was written to the disk.");
            else if (up_mode()) ustpcpy(o, " The disk is partly upgraded: Back, and Upgrade it again (your files are as they were).");
            else ustpcpy(o, " The disk is not a system that boots: Back, and install again to mend it.");
        }
        failed = 1;
        out("stopped: ", err);
        return;
    }
    page = PG_DONE;
    o = msg;
    o = ustpcpy(o, dry ? "planned on " : (up_mode() ? "C4IX upgraded on " : "C4IX installed on "));
    o = ustpcpy(o, done_disk); o = ustpcpy(o, ": ");
    if (dry) o = ustpcpy(o, plan);
    else { o = num(o, files); o = ustpcpy(o, " files, "); o = kbs(o, done_kb); }
    *o = 0;
    out(msg, 0);
}
// Packages from: S. The repository's checked first (c4si --probe-source),
// a job: the CD's stays chosen until it says the repository can be used
static void start_net(int s) {
    char *av[8];
    int k, n;
    msg[0] = 0;
    if (s == S_CD) { ch_src = S_CD; dsrc.sel = src_row(S_CD); src_note[0] = 0; k = 0; while (k < ncomp) { c_kb[k] = c_cdkb[k]; ++k; } return; }
    n = 0;
    av[n++] = "c4si"; av[n++] = "--probe-source"; av[n++] = srcw[s];
    if (repo_url) { av[n++] = "--repo"; av[n++] = repo_url; }
    if (repo_ca) { av[n++] = "--ca"; av[n++] = repo_ca; }
    av[n] = 0;
    want_src = s; net_ok = 0; net_pkgs = 0; net_newer = 0;
    k = 0; while (k < ncomp) { c_netkb[k] = c_cdkb[k]; ++k; }
    if (child_start(av, n) < 0) { cpy(msg, "/bin/c4si could not be started", LN); dsrc.sel = src_row(ch_src); return; }
    cpy(src_was, src_note, LN);
    cpy(src_note, "Checking the network and the repository ...", LN);
    job = J_NET;
}
static void net_line(char *pl) {
    char t[32];
    int k;
    if (!ustrncmp(pl, "@net ok", 7)) net_ok = 1;
    else if (!ustrncmp(pl, "@net error ", 11)) cpy(msg, pl + 11, LN);
    else if (!ustrncmp(pl, "@net index ", 11)) { word_of(pl, 2, t, 32); net_pkgs = uatoi(t); }
    else if (!ustrncmp(pl, "@net newer ", 11)) { word_of(pl, 2, t, 32); net_newer = uatoi(t); }
    else if (!ustrncmp(pl, "@comp ", 6)) {
        word_of(pl, 1, tmp, LN);
        if ((k = comp_of(tmp)) >= 0) { word_of(pl, 2, t, 32); c_netkb[k] = uatoi(t); }
    }
}
static void net_end(int st) {
    char *o;
    int k;
    if (!net_ok || st != 0) {
        if (!msg[0]) cpy(msg, "c4si's check of the repository failed", LN);
        cpy(tmp, msg, LN);
        o = msg; o = ustpcpy(o, ch_src == S_CD ? (p_guest ? "The repository cannot be used, this system is copied: " : "The repository cannot be used, the packages come from this CD: ") : "The repository alone cannot be used, the choice stays as it was: "); cpy(o, tmp, LN - 80);
        if (ch_src == S_CD) src_note[0] = 0;
        else cpy(src_note, src_was, LN);       // the choice kept, and what its check found
        dsrc.sel = src_row(ch_src);
        out("source: ", msg);
        return;
    }
    ch_src = want_src; dsrc.sel = src_row(ch_src);
    k = 0; while (k < ncomp) { c_kb[k] = c_netkb[k]; ++k; }
    o = src_note; o = num(o, net_pkgs); o = ustpcpy(o, " packages there, the INDEX signed");
    if (ch_src == S_BOTH) { o = ustpcpy(o, ", "); o = num(o, net_newer); o = ustpcpy(o, " newer"); }
    *o = 0;
    out("source: ", srcw[ch_src]);
}

// ---- the pages ----
static char *step_names[7] = { "Welcome", "Disk", "Components", "Boot menu", "Confirm", "Install", "Done" };
static void draw_steps(int x, int y, int h) {
    int i, pg, cur;
    d_rect(x, y, STEP_W, h, C_TITLE);
    d_text(x + 12, y + 12, 0xffffff, F_BOLD, start_up ? "Upgrade C4IX" : "Install C4IX");
    if (dry) d_text(x + 12, y + 28, 0xffffff, F_SANS, "(a dry run)");
    cur = page == PG_PROBE ? PG_WELCOME : page;
    i = 0;
    while (i < 7) {
        pg = i + 1;
        if (pg == cur) d_rect(x + 6, y + 54 + i * 26, STEP_W - 12, 22, ui_mix(C_TITLE, 0xffffff, 1, 4));
        d_text(x + 14, y + 58 + i * 26, 0xffffff, pg == cur ? F_BOLD : F_SANS, pg < cur ? "+" : (pg == cur ? ">" : " "));
        d_text(x + 28, y + 58 + i * 26, (pg == PG_BOOT && p_guest) ? ui_mix(C_TITLE, 0xffffff, 1, 2) : 0xffffff, pg == cur ? F_BOLD : F_SANS, step_names[i]);
        ++i;
    }
}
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
static char *model_only(int d) {
    char *m;
    int k;
    m = dmodel(d);
    k = 0;
    while (m[k]) { if (m[k] == ',' && m[k + 1] == ' ') return m + k + 2; ++k; }
    return m;
}
static void disk_details(char *o, int d) {
    o = ustpcpy(o, dn(d)); o = ustpcpy(o, " ("); o = ustpcpy(o, dmodel(d)); o = ustpcpy(o, "), "); o = mb(o, d_sect[d] / 2048); o = ustpcpy(o, ". ");
    if (d_busy[d]) { ustpcpy(o, "It is in use (/ is on it, or a partition of it is mounted): it cannot be installed onto."); return; }
    if (d_ro[d]) { ustpcpy(o, "It is read-only: it cannot be installed onto."); return; }
    if (d_store[d]) { ustpcpy(o, "It is persist's store (drive 1), where this session's saved files are kept. Installing onto it erases it; the saved files go onto it with the system."); return; }
    if (d_mine(d)) { ustpcpy(o, "It has C4IX on it: upgrade it (your files kept, nothing erased) or reinstall (erased)."); return; }
    if (d_c4ix(d)) {
        if (p_word == 32) ustpcpy(o, "It has the 64-bit C4IX on it. From this 32-bit system it can only be reinstalled (erased); to upgrade it, boot the CD's 64-bit entry.");
        else ustpcpy(o, "It has the 32-bit C4IX on it. From this 64-bit system it can only be reinstalled (erased); to upgrade it, boot the CD's 32-bit Upgrade entry.");
        return;
    }
    if (!ustrcmp(dsys(d), "other")) { ustpcpy(o, "It has partitions that are not C4IX's: INSTALLING HERE ERASES THEM."); return; }
    ustpcpy(o, "It is empty. Installing here makes a partition table, GRUB, an ext2 partition for the system and a swap partition.");
}
static int choose_disk(int d) {
    sel_d = d;
    if (d < 0 || d >= nd) return 0;
    if (d_mine(d)) { if (ch_mode == M_INSTALL) ch_mode = M_UPGRADE; }
    else ch_mode = d_c4ix(d) ? M_REINSTALL : M_INSTALL;
    return 1;
}

static int dcols[4] = { 60, 80, 230, 300 };
static char *dlabels[4] = { "Disk", "Size", "Model", "On it now" };
static void page_welcome(int x, int y, int w, int h) {
    char *o, *p;
    int n, k, ncpu;
    d_text(x, y, C_DARK, F_BOLD, start_up ? "Upgrade the C4IX on one of this PC's disks" : "Install C4IX on this PC");
    wrap(x, y + 24, w, 3, start_up ? "This brings a C4IX installed on one of this PC's disks up to this CD's: its system files are replaced, your own files are kept."
                                   : "This installs C4IX from this CD onto one of this PC's disks, so that the PC boots it from the disk without the CD.", C_DARK);
    wrap(x, y + 64, w, 2, "You choose the disk, what to install and how it boots, then confirm. Nothing is written to any disk until you confirm.", C_DARK);
    if (page == PG_PROBE) {
        d_text(x, y + 110, C_DARK, F_SANS, "Looking at this PC: its disks, and what there is to install...");
        if (wait_note[0]) wrap(x, y + 128, w, 2, wait_note, C_SHADOW);
        return;
    }
    tmp[0] = 0;
    d_text(x, y + 110, C_DARK, F_BOLD, "This CD:");
    o = msg; o = ustpcpy(o, "C4IX "); o = num(o, p_word); o = ustpcpy(o, "-bit");
    if ((n = uslurp("/proc/version", tmp, 200)) > 0) {
        tmp[n] = 0; p = tmp;
        while (*p && ustrncmp(p, "release ", 8)) { while (*p && *p != 10) ++p; if (*p) ++p; }
        if (*p) { k = 0; while (p[k] && p[k] != 10) ++k; p[k] = 0; o = ustpcpy(o, ", "); cpy(o, p, 40); }
    }
    d_text(x + 80, y + 110, C_DARK, F_SANS, msg);
    ncpu = 1;
    if ((n = uslurp("/proc/cpuinfo", line, LN - 1)) > 0) {
        line[n] = 0; p = line;
        while (*p) { if (!ustrncmp(p, "processors", 10)) { while (*p && (*p < '0' || *p > '9')) ++p; ncpu = uatoi(p); break; } ++p; }
    }
    d_text(x, y + 128, C_DARK, F_BOLD, "This PC:");
    o = msg; o = num(o, ncpu); o = ustpcpy(o, ncpu == 1 ? " processor, " : " processors, ");
    o = ustpcpy(o, p_lm ? "x86-64 (long mode)" : "32-bit only (no long mode)");
    if (p_hv) o = ustpcpy(o, "; the hypervisor's control");
    if (p_guest) o = ustpcpy(o, "; a guest of the hypervisor");
    d_text(x + 80, y + 128, C_DARK, F_SANS, msg);
    d_text(x, y + 146, C_DARK, F_BOLD, "Disks:");
    o = msg; o = num(o, nd); o = ustpcpy(o, " found");
    d_text(x + 80, y + 146, nd ? C_DARK : C_RED, F_SANS, nd ? msg : "none found");
    k = y + 176;
    if (!p_cd && !p_guest) k = k + LINE * wrap(x, k, w, 3, "c4pc's boot disc is not in a drive: c4si copies GRUB and the system from it. Boot from the CD to install.", C_RED) + 8;
    if (!probed) wrap(x, k, w, 3, perr, C_RED);
    if (!lists_ok) wrap(x, k, w, 3, "/usr/share/install has not this system's lists (components.txt, versions.txt): nothing can be installed from here.", C_RED);
}
static void page_disk(int x, int y, int w, int h) {
    int i, d, ry, fg, n;
    char *o;
    d_text(x, y, C_DARK, F_BOLD, "Choose the disk to install onto");
    if (!nd) { wrap(x, y + 24, w, 4, "No IDE disk was found. SATA and AHCI disks are not supported yet: put the VM's disk on an IDE controller (or the PC's in IDE mode in its BIOS), then boot the CD again.", C_RED); return; }
    dcols[3] = w - 374;
    d_rect(x, y + 22, w, 8 * 20 + 22, C_WHITE);
    d_bevel(x, y + 22, w, 8 * 20 + 22, B_SUNKEN);
    ui_header(x + 2, y + 24, dcols, dlabels, 4);
    if (sel_d < top_d) top_d = sel_d;
    if (sel_d >= top_d + 8) top_d = sel_d - 7;
    i = 0;
    while (i < 8 && top_d + i < nd) {
        d = top_d + i;
        ry = y + 44 + i * 20;
        fg = disk_usable(d) ? C_DARK : C_SHADOW;
        if (d == sel_d) { d_rect(x + 2, ry, w - 4, 20, C_SEL); fg = C_WHITE; }
        d_text(x + 8, ry + 4, fg, F_BOLD, dn(d));
        o = tmp; o = mb(o, d_sect[d] / 2048); *o = 0;
        d_text(x + 2 + 60 + 5, ry + 4, fg, F_SANS, tmp);
        cpy(tmp, model_only(d), 36);
        d_text(x + 2 + 140 + 5, ry + 4, fg, F_SANS, tmp);
        o = now_on(tmp, d); *o = 0;
        d_text(x + 2 + 370 + 5, ry + 4, fg, F_SANS, tmp);
        ++i;
    }
    disk_details(msg, sel_d);
    n = wrap(x, y + 22 + 8 * 20 + 34, w, 4, msg, disk_usable(sel_d) && (d_c4ix(sel_d) || !ustrcmp(dsys(sel_d), "other") || d_store[sel_d]) ? C_RED : C_DARK);
    ry = y + 22 + 8 * 20 + 44 + n * LINE;
    if (disk_usable(sel_d) && d_c4ix(sel_d)) {
        if (d_mine(sel_d)) { ui_radio(x + 10, ry, "Upgrade: keep my files, nothing erased   (U)", ch_mode == M_UPGRADE); ry = ry + 22; }
        ui_radio(x + 10, ry, "Reinstall: erase the disk and install   (R)", ch_mode == M_REINSTALL);
    }
}
// the components' list: from Y, H high
static int list_rows(int h) { return (h - 4) / RH; }
static void draw_check3(int x, int y, int st, int dim) {
    ui_check(x, y, "", st == 2);
    if (st == 1) d_rect(x + 4, y + 4, 6, 6, dim ? C_SHADOW : C_DARK);
}
static char *row_desc(int r) {
    if (r < 0 || r >= nrow) return "";
    if (rkind[r] == RK_COMP) return c_desc[rref[r]];
    if (rkind[r] == RK_SVC) return "Started at every boot, by /etc/rc. Without it the server is there but off: its own command turns it on (sshd on, c4exporter on, ftpserver, httpd).";
    return "A group: its box ticks (or unticks) every one of it; a square in it says some are ticked.";
}
static void page_comps(int x, int y, int w, int h) {
    int lh, nr, i, r, ry, c, fg, st, kb, ix;
    char *o;
    d_text(x, y, C_DARK, F_BOLD, up_mode() ? (p_pkgs ? "What the disk has is updated; untick something to take it off" : "What to install (what the disk has is kept, and updated)") : "What to install");
    if (src_shown()) {
        d_text(x, y + 26, C_DARK, focus == 1 ? F_BOLD : F_SANS, "Packages from:");
        ui_drop(x + 100, y + 22, 210, &dsrc);
        if (focus == 1) d_recto(x + 98, y + 20, 214, 26, C_TITLE);
        if (src_note[0] && (ch_src != S_CD || job == J_NET)) d_text(x + 324, y + 26, C_SHADOW, F_SANS, src_note);
    }
    y = y + src_h();
    lh = h - 22 - 98 - src_h();
    nr = list_rows(lh);
    d_rect(x, y + 22, w, lh, C_WHITE);
    d_bevel(x, y + 22, w, lh, B_SUNKEN);
    if (sel_c < top_c) top_c = sel_c;
    if (sel_c >= top_c + nr) top_c = sel_c - nr + 1;
    i = 0;
    while (i < nr && top_c + i < nrow) {
        r = top_c + i;
        ry = y + 24 + i * RH;
        fg = C_DARK;
        if (r == sel_c) { d_rect(x + 2, ry, w - 20, RH, C_SEL); fg = C_WHITE; }
        ix = x + 6 + rlvl[r] * 18;
        if (rkind[r] == RK_HEAD) {
            draw_check3(ix, ry + 2, head_state(r), 0);
            d_text(ix + 18, ry + 3, fg, F_BOLD, rlabel[r]);
        } else {
            c = rref[r];
            st = rkind[r] == RK_COMP ? c_on[c] : c_svc[c];
            if (rkind[r] == RK_COMP && fixed(c) && r != sel_c) fg = C_SHADOW;
            ui_check(ix, ry + 2, "", st);
            d_text(ix + 18, ry + 3, fg, F_SANS, rlabel[r]);
            if (rkind[r] == RK_COMP) {
                o = row_right + c * 12;
                if (up_mode() && c_had[c]) ustpcpy(o, c_on[c] ? "installed" : "removed"); else { *kbs(o, c_kb[c]) = 0; }
                d_text(x + w - 26 - ui_len(o) * CHW, ry + 3, fg, F_SANS, o);
            }
        }
        ++i;
    }
    ui_scrollbar(x + w - 18, y + 24, lh - 4, nrow, nr, top_c);
    ry = y + 22 + lh + 8;
    i = 0;
    if (msg[0]) { i = wrap(x, ry, w, 2, msg, C_RED); ry = ry + LINE * i + 2; }
    if (focus == 1 && p_guest && ch_src == S_CD) wrap(x, ry, w, 4 - i, "This system, copied: its files onto the disk, nothing over the network (a guest of the hypervisor has no CD). The internet repository (https://pkgs.jaithe.dev/, its INDEX signed) has the packages, the newest of each. The network is checked first: an address from DHCP, the repository answering, its signature good.", C_DARK);
    else if (focus == 1) wrap(x, ry, w, 4 - i, ch_src == S_CD ? "From this CD: nothing comes over the network. The internet repository (https://pkgs.jaithe.dev/, its INDEX signed) may have newer packages; Both takes each from wherever it is newer. The network is checked first: an address from DHCP, the repository answering, its signature good." : src_note, C_DARK);
    else wrap(x, ry, w, 4 - i, row_desc(sel_c), C_DARK);
    kb = kb_chosen();
    o = tmp; o = ustpcpy(o, "Total "); o = kbs(o, kb); o = ustpcpy(o, " of "); o = mb(o, d_sect[ch_disk] / 2048); *o = 0;
    d_text(x + w - ui_len(tmp) * CHW - 4, y + h - 14 - src_h(), C_DARK, F_BOLD, tmp);
    d_text(x, y + h - 14 - src_h(), C_SHADOW, F_SANS, src_shown() ? "Space ticks; + all, - none; a letter jumps; Tab: Packages from" : "Space ticks; + all, - none; a letter jumps to a line");
}
static void page_boot(int x, int y, int w, int h, int foc) {
    int lh, nr, i, r, ry, v, fg, why;
    char *rt;
    vers_sync();
    d_text(x, y, C_DARK, F_BOLD, "How it boots: the disk's GRUB menu");
    lh = h - 22 - 162;
    nr = list_rows(lh);
    d_rect(x, y + 22, w, lh, C_WHITE);
    d_bevel(x, y + 22, w, lh, B_SUNKEN);
    if (sel_v < top_v) top_v = sel_v;
    if (sel_v >= top_v + nr) top_v = sel_v - nr + 1;
    i = 0;
    while (i < nr && top_v + i < nvrow) {
        r = top_v + i;
        ry = y + 24 + i * RH;
        v = vrow[r];
        if (v < 0) { d_text(x + 6, ry + 3, C_DARK, F_BOLD, v == 0 - 1 ? "In the menu (box), and the one it starts (dot):" : (v == 0 - 2 ? "More:" : (p_other == 64 ? "Beside it, the 64-bit system (partition 3):" : "Beside it, the 32-bit system (partition 3):"))); ++i; continue; }
        fg = C_DARK;
        if (r == sel_v) { d_rect(x + 2, ry, w - 20, RH, foc == 0 ? C_SEL : ui_mix(C_SEL, C_WHITE, 1, 2)); fg = C_WHITE; }
        why = ver_needs(v);
        if (why && r != sel_v) fg = C_SHADOW;
        ui_check(x + 24, ry + 2, "", v_in[v]);
        ui_radio(x + 44, ry + 1, "", v == vdef);
        d_text(x + 64, ry + 3, fg, F_SANS, v_summary[v]);
        rt = why == 1 ? "needs x86-64" : (why == 2 ? "needs Desktop" : (why == 3 ? "needs Hypervisor tools" : 0));
        if (rt) d_text(x + w - 26 - ui_len(rt) * CHW, ry + 3, fg, F_SANS, rt);
        ++i;
    }
    ui_scrollbar(x + w - 18, y + 24, lh - 4, nvrow, nr, top_v);
    ry = y + 22 + lh + 10;
    d_text(x, ry + 4, C_DARK, foc == 1 ? F_BOLD : F_SANS, "Screen size for the desktop:");
    ui_drop(x + 180, ry, 140, &dsize);
    d_text(x + 340, ry + 4, C_DARK, foc == 2 ? F_BOLD : F_SANS, "Menu waits:");
    ui_drop(x + 420, ry, 80, &dwait);
    d_text(x, ry + 34, C_DARK, foc == 3 ? F_BOLD : F_SANS, "Menu entries:");
    dmenu.sel = ch_menu;
    ui_drop(x + 180, ry + 30, 220, &dmenu);
    if (hv_default()) {
        d_text(x + 412, ry + 34, C_DARK, foc == 4 ? F_BOLD : F_SANS, "Network:");
        dnet.sel = ch_net;
        ui_drop(x + 470, ry + 30, 110, &dnet);
    }
    ry = ry + 64;
    if (msg[0]) { wrap(x, ry, w, 1, msg, C_RED); ry = ry + LINE + 2; }
    if (foc == 1) wrap(x, ry, w, 4, "The desktop's screen size, for the menu's desktop entries; the menu's own Screen size entry changes it at a boot.", C_DARK);
    else if (foc == 2) wrap(x, ry, w, 4, "How long the menu waits before it starts its default. 0: at once (Shift or Esc at the start still shows it).", C_DARK);
    else if (foc == 4) wrap(x, ry, w, 4, "Network for the machines. NAT only: the control and the machines behind the hypervisor's router, reaching your LAN through it. Bridged: the control on your LAN with its own address from its DHCP, and machines join it (vm net NAME bridge). Bridged needs a wired adapter that passes other MACs (VirtualBox: Promiscuous Mode Allow All); not over Wi-Fi.", C_DARK);
    else if (foc == 3) wrap(x, ry, w, 4, "Which entries the menu has: the one it starts and the recovery entry (a root shell, /etc/rc not run: for when the system does not come up), every entry in the list, or as ticked. Ticking a line by hand makes it As ticked.", C_DARK);
    else if (sel_v < nvrow && vrow[sel_v] >= 0 && ver_other(vrow[sel_v]) && !v_in[vrow[sel_v]]) wrap(x, ry, w, msg[0] ? 3 : 4, "Two systems on one disk: a version of the other word ticked puts that system beside this one, on a partition of its own (3), with the same components, users and servers. The menu has the entries of both; an upgrade upgrades both.", C_DARK);
    else wrap(x, ry, w, msg[0] ? 3 : 4, sel_v < nvrow && vrow[sel_v] >= 0 ? v_desc[vrow[sel_v]] : "Each ticked version is an entry in the disk's GRUB menu; the dot is the one it starts by itself.", C_DARK);
    d_text(x, y + h - 14, C_SHADOW, F_SANS, "Space: in the menu   D: the one it starts   Tab: the settings   Left/Right: change");
}
// "a, b and c" of the components ticked (SVC: the servers on at boot), into O
static char *list_of(char *o, int svc, int max) {
    int c, n, k, i;
    char *s;
    n = 0; c = 0; while (c < ncomp) { if (c_shown[c] && c_on[c] && (!svc || c_svc[c])) ++n; ++c; }
    if (!n) return ustpcpy(o, "none");
    k = 0; s = o;
    c = 0;
    while (c < ncomp) {
        if (c_shown[c] && c_on[c] && (!svc || c_svc[c])) {
            if (o - s > max - 50 && n - k > 1) { o = ustpcpy(o, " and "); o = num(o, n - k); return ustpcpy(o, " more"); }
            if (k) o = ustpcpy(o, k == n - 1 ? " and " : ", ");
            i = 0;
            while (c_summary[c][i] && !(c_summary[c][i] == ' ' && c_summary[c][i + 1] == '(') && i < 60) { *o = c_summary[c][i]; ++o; ++i; }
            ++k;
        }
        ++c;
    }
    *o = 0;
    return o;
}
static int erase() { return ch_mode != M_UPGRADE; }
static int confirm_fields_y;           // where page_confirm put the hostname's row (the mouse's)
// the account's rows as they must be: no name (root alone), or a name
// adduser takes and the password twice the same
static int acc_ok() {
    int k;
    if (!acc_user[0]) return 1;
    if (acc_user[0] == '-' || (acc_user[0] >= '0' && acc_user[0] <= '9') || !ustrcmp(acc_user, "root")) return 0;
    k = 0;
    while (acc_user[k]) { if (!((acc_user[k] >= 'a' && acc_user[k] <= 'z') || (acc_user[k] >= '0' && acc_user[k] <= '9') || acc_user[k] == '_' || acc_user[k] == '-')) return 0; ++k; }
    return (acc_pw1[0] && !ustrcmp(acc_pw1, acc_pw2)) || acc_hash[0];
}
// the account offered: an install, or an upgrade of a disk with root alone (decision 11)
static int acc_offered() { return erase() || (ch_disk >= 0 && d_people[ch_disk] == 0); }
static int can_go() { return plan_ok && job == J_NONE && (!erase() || understood || dry) && (!acc_offered() || acc_ok()); }
static void page_confirm(int x, int y, int w, int h, int foc) {
    int ry, n, r, sw, kb, lx;
    char *o;
    lx = x + 110;
    d_text(x, y, C_DARK, F_BOLD, erase() ? (dry ? "Ready to plan it (a dry run)" : "Ready to install") : "Ready to upgrade");
    ry = y + 26;
    d_text(x, ry, C_DARK, F_BOLD, "Disk:");
    o = msg; o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, ", "); o = mb(o, d_sect[ch_disk] / 2048); o = ustpcpy(o, ", "); o = ustpcpy(o, model_only(ch_disk)); *o = 0;
    d_text(lx, ry, C_DARK, F_SANS, msg); ry = ry + 18;
    d_text(x, ry, C_DARK, F_BOLD, "Action:");
    o = msg;
    if (!erase()) { o = ustpcpy(o, "upgrade the C4IX on "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, ngoing() ? ": your files kept" : ": nothing erased"); }
    else { o = ustpcpy(o, "ERASE "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, " and install (it now has: "); o = now_on(o, ch_disk); o = ustpcpy(o, ")"); }
    *o = 0;
    d_text(lx, ry, erase() ? C_RED : C_DARK, erase() ? F_BOLD : F_SANS, msg); ry = ry + 18;
    d_text(x, ry, C_DARK, F_BOLD, "Layout:");
    o = msg;
    if (job == J_PLAN) o = ustpcpy(o, "checking it: c4si --dry-run ...");
    else if (plan_ok && erase()) {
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
            word_of(plan, 17, tmp, 16); o = ustpcpy(o, " ("); o = ustpcpy(o, tmp); o = ustpcpy(o, "-bit system)");
        }
    } else if (plan_ok) {
        word_of(plan, 3, tmp, 16); kb = uatoi(tmp); word_of(plan, 5, tmp, 16);
        o = ustpcpy(o, "partitions as they are; "); o = kbs(o, kb); o = ustpcpy(o, " to write, "); o = kbs(o, uatoi(tmp)); o = ustpcpy(o, " free");
    } else o = ustpcpy(o, "-");
    *o = 0;
    d_text(lx, ry, C_DARK, F_SANS, msg); ry = ry + 18;
    d_text(x, ry, C_DARK, F_BOLD, "Components:");
    o = list_of(msg, 0, 200); o = ustpcpy(o, ": "); o = kbs(o, kb_chosen());
    if (ch_src == S_NET) o = ustpcpy(o, ", from the internet repository");
    if (ch_src == S_BOTH) o = ustpcpy(o, ", from this CD and the internet repository, the newer of each");
    *o = 0;
    ry = ry + LINE * wrap(lx, ry, w - 110, 3, msg, C_DARK) + 3;
    n = 0; r = 0; o = msg;
    while (r < ncomp) {
        if (going(r)) { if (n) o = ustpcpy(o, ", "); if (n < 8) o = ustpcpy(o, c_summary[r]); else if (n == 8) o = ustpcpy(o, "and more"); ++n; }
        ++r;
    }
    if (n) { d_text(x, ry, C_RED, F_BOLD, "Removed:"); ry = ry + LINE * wrap(lx, ry, w - 110, 2, msg, C_RED) + 3; }
    d_text(x, ry, C_DARK, F_BOLD, "On at boot:");
    list_of(msg, 1, 200);
    d_text(lx, ry, C_DARK, F_SANS, msg); ry = ry + 18;
    if (!p_guest) {
        d_text(x, ry, C_DARK, F_BOLD, "GRUB menu:");
        o = msg; n = 0; r = 0;
        while (r < nvrow) { if (vrow[r] >= 0 && v_in[vrow[r]]) { if (n) o = ustpcpy(o, ", "); o = ustpcpy(o, v_summary[vrow[r]]); if (vrow[r] == vdef) o = ustpcpy(o, " (starts)"); ++n; } ++r; }
        o = ustpcpy(o, "; "); o = ustpcpy(o, sizes[ch_size]); o = ustpcpy(o, "; waits "); o = num(o, waits[ch_wait]); o = ustpcpy(o, " s"); *o = 0;
        ry = ry + LINE * wrap(lx, ry, w - 110, 3, msg, C_DARK) + 3;
    } else { d_text(x, ry, C_DARK, F_BOLD, "Boots:"); d_text(lx, ry, C_DARK, F_SANS, "by the hypervisor (no GRUB): from its disk, once installed"); ry = ry + 18; }
    ry = ry + 8;
    d_rect(x, ry, w, 1, C_SHADOW);
    ry = ry + 10;
    confirm_fields_y = ry;
    if (erase()) {
        d_text(x, ry + 4, C_DARK, foc == 0 ? F_BOLD : F_SANS, "Hostname:");
        ui_field(lx, ry, 180, ch_host, host_caret, foc == 0);
        if (!p_guest) { d_text(lx + 200, ry + 4, C_DARK, foc == 1 ? F_BOLD : F_SANS, "Swap:"); ui_drop(lx + 240, ry, 110, &dswap); }
        ry = ry + 28;
    }
    if (!p_guest) { ui_check(x, ry, dry ? "Eject the CD afterwards (not in a dry run)" : "Eject the CD afterwards", ch_eject && !dry); if (foc == 2) d_recto(x - 3, ry - 3, 19, 19, C_TITLE); ry = ry + 24; }
    if (job == J_NONE && !plan_ok) { wrap(x, ry, w, 3, plan_err, C_RED); return; }
    if (erase() && !dry) {
        o = msg; o = ustpcpy(o, "I understand everything on "); o = ustpcpy(o, dn(ch_disk)); o = ustpcpy(o, " will be erased"); *o = 0;
        ui_check(x, ry, msg, understood);
        if (foc == 3) d_recto(x - 3, ry - 3, 19, 19, C_TITLE);
        ry = ry + 22;
        if (understood) wrap(x, ry, w, 2, "Pressing Install erases the disk: its partitions and their files.", C_RED);
        else wrap(x, ry, w, 2, "Tick this (Space) to install: everything on the disk now goes, its partitions and their files.", C_RED);
    } else if (!erase()) wrap(x, ry, w, 2, ngoing() ? "Your own files are kept. What is listed as removed is taken off the disk." : "Nothing is erased: your files are kept.", C_DARK);
    if (acc_offered()) {
        char stars[130];
        int k;
        ry = ry + 40;
        d_text(x, ry, C_DARK, F_BOLD, "Your account");
        d_text(x + 110, ry, C_DARK, F_SANS, erase() ? "(you act as root by doas; root has no password. No name: root alone)"
                                                    : "(this disk has root alone: add its person, or leave it empty)");
        ry = ry + 20;
        acc_fields_y = ry;
        d_text(x, ry + 4, C_DARK, foc == 4 ? F_BOLD : F_SANS, "Login name:");
        ui_field(lx, ry, 180, acc_user, acc_caret[0], foc == 4);
        ry = ry + 26;
        d_text(x, ry + 4, C_DARK, foc == 5 ? F_BOLD : F_SANS, "Password:");
        k = 0; while (acc_pw1[k] && k < 128) { stars[k] = '*'; ++k; } stars[k] = 0;
        if (acc_hash[0] && !acc_pw1[0]) ui_cpy(stars, "********");
        ui_field(lx, ry, 180, stars, acc_caret[1], foc == 5);
        d_text(lx + 200, ry + 4, C_DARK, foc == 6 ? F_BOLD : F_SANS, "Again:");
        k = 0; while (acc_pw2[k] && k < 128) { stars[k] = '*'; ++k; } stars[k] = 0;
        if (acc_hash[0] && !acc_pw2[0]) ui_cpy(stars, "********");
        ui_field(lx + 250, ry, 180, stars, acc_caret[2], foc == 6);
        ry = ry + 28;
        ui_check(x, ry, "Log in by itself at boot", acc_auto);
        if (foc == 7) d_recto(x - 3, ry - 3, 19, 19, C_TITLE);
        ui_check(x + 240, ry, "Ask my password for administrator tasks", acc_ask);
        if (foc == 8) d_recto(x + 237, ry - 3, 19, 19, C_TITLE);
        ry = ry + 22;
        if (acc_user[0] && !acc_ok()) wrap(x, ry, w, 1, acc_pw1[0] && ustrcmp(acc_pw1, acc_pw2) ? "The two passwords differ." : "A login name is a-z, 0-9, _ and - (not root), and has a password.", C_RED);
    }
}
static void page_install(int x, int y, int w, int h) {
    int i, ry, pct, s, rate, k;
    char *o;
    d_text(x, y, failed ? C_RED : C_DARK, F_BOLD, failed ? "Stopped" : (dry ? "Planning (a dry run)" : (up_mode() ? "Upgrading C4IX" : "Installing C4IX")));
    ry = y + 26;
    i = 0;
    while (i < nst) {
        d_text(x, ry, i == cur_st && failed ? C_RED : (i < cur_st ? C_OKG : C_DARK), F_BOLD, i < cur_st ? "+" : (i == cur_st ? (failed ? "!" : ">") : "-"));
        o = msg; o = ustpcpy(o, st_label[i]);
        if (!ustrcmp(st_name[i], "copy") && cur_comp[0] && i == cur_st) { o = ustpcpy(o, ": "); o = ustpcpy(o, cur_comp); }
        *o = 0;
        d_text(x + 18, ry, C_DARK, i == cur_st ? F_BOLD : F_SANS, msg);
        ry = ry + 18; ++i;
    }
    ry = ry + 10;
    pct = ui_progress(x, ry, w - 160, 20, done_kb, all_kb);
    o = msg; o = num(o, pct); o = ustpcpy(o, "%  "); o = kbs(o, done_kb); o = ustpcpy(o, " / "); o = kbs(o, all_kb); *o = 0;
    d_text(x + w - 150, ry + 4, C_DARK, F_SANS, msg);
    ry = ry + 28;
    cpy(msg, cur_path, (w / CHW) + 1);
    d_text(x, ry, C_SHADOW, F_SANS, msg);
    ry = ry + 18;
    s = (job == J_INSTALL ? secs() : t1) - t0;
    o = msg; o = num(o, files); o = ustpcpy(o, " files");
    if (s > 0 && done_kb > 0) {
        rate = done_kb / s;
        o = ustpcpy(o, "    "); o = kbs(o, rate); o = ustpcpy(o, "/s");
        if (job == J_INSTALL && rate > 0 && all_kb > done_kb) { o = ustpcpy(o, "    about "); o = num(o, (all_kb - done_kb) / rate + 1); o = ustpcpy(o, " s left"); }
    }
    *o = 0;
    d_text(x, ry, C_DARK, F_SANS, msg);
    ry = ry + 26;
    if (n_warn) {
        o = msg; o = num(o, n_warn); o = ustpcpy(o, n_warn == 1 ? " warning (the install goes on):" : " warnings (the install goes on):"); *o = 0;
        d_text(x, ry, C_RED, F_BOLD, msg); ry = ry + 18;
        k = 0; while (k < 4) { if (warns[k * 96]) { d_text(x + 10, ry, C_DARK, F_SANS, warns + k * 96); ry = ry + 16; } ++k; }
        ry = ry + 6;
    }
    if (failed) { wrap(x, ry, w, 5, err, C_RED); return; }
    if (job == J_INSTALL && !dry) wrap(x, y + h - 34, w, 2, "Cancel is off while it copies: stopped part-way, the disk would be half-written and boot nothing.", C_SHADOW);
}
static void page_done(int x, int y, int w, int h) {
    int ry, s;
    char *o;
    d_text(x, y, C_OKG, F_BOLD, dry ? "Planned: nothing was written" : (up_mode() ? "C4IX is upgraded" : "C4IX is installed"));
    s = t1 - t0;
    o = msg;
    if (dry) { o = ustpcpy(o, "A dry run: nothing was written. c4si planned: "); o = ustpcpy(o, plan); }
    else {
        o = ustpcpy(o, "C4IX is "); o = ustpcpy(o, up_mode() ? "upgraded" : "installed"); o = ustpcpy(o, " on "); o = ustpcpy(o, done_disk);
        o = ustpcpy(o, ": "); o = num(o, files); o = ustpcpy(o, " files, "); o = kbs(o, done_kb); o = ustpcpy(o, ", in ");
        if (s >= 60) { o = num(o, s / 60); o = ustpcpy(o, " min "); }
        o = num(o, s % 60); o = ustpcpy(o, " s.");
        if (up_mode() && !files) o = ustpcpy(o, " Its components were this CD's already: the kernel and the boot menu were written again.");
        if (n_warn) { o = ustpcpy(o, " "); o = num(o, n_warn); o = ustpcpy(o, n_warn == 1 ? " file was left out (the Install page named it)." : " files were left out (the Install page named them)."); }
    }
    *o = 0;
    ry = y + 26 + LINE * wrap(x, y + 26, w, 4, msg, C_DARK) + 12;
    if (dry) return;
    if (p_guest) { wrap(x, ry, w, 6, guest_done(), C_DARK); return; }
    if (ejected == 1) d_text(x, ry, C_OKG, F_SANS, "The CD has been ejected.");
    else if (ejected == 0) d_text(x, ry, C_RED, F_SANS, "The CD drive did not eject the disc: take the CD out.");
    else d_text(x, ry, C_DARK, F_SANS, "The CD is still in: take it out, or the PC may boot it again.");
    ry = ry + 24;
    o = msg;
    o = ustpcpy(o, "When the PC restarts, the disk's GRUB menu starts \"");
    o = ustpcpy(o, vdef >= 0 ? v_summary[vdef] : "its first entry");
    o = ustpcpy(o, "\" after "); o = num(o, waits[ch_wait]); o = ustpcpy(o, " s. If it boots the CD again, take the CD out, or put ");
    o = ustpcpy(o, done_disk); o = ustpcpy(o, " first in the BIOS's (the VM's) boot order.");
    *o = 0;
    ry = ry + LINE * wrap(x, ry, w, 4, msg, C_DARK) + 10;
    if (repo_pub) { o = msg; if (repo_pub == 2) { o = ustpcpy(o, "Packages: this disk's and the CD's first, then "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " for pkg upgrade (pkg repo --http: plain http, faster)."); } else { o = ustpcpy(o, "Packages: pkg asks "); o = ustpcpy(o, repo_said); o = ustpcpy(o, " first (/etc/pkg.conf), so pkg upgrade brings what is newer there."); } *o = 0; wrap(x, ry, w, 2, msg, C_DARK); }
}

// the buttons along the foot: Back, Next (what it does here), Cancel
static char *next_label() {
    if (page == PG_CONFIRM) return dry ? "Plan it" : (erase() ? "Install" : "Upgrade");
    if (page == PG_INSTALL) return failed ? "Close" : "Next >";
    if (page == PG_DONE) return dry || p_guest ? "Close" : "Restart now";
    return "Next >";
}
static int back_ok() { return job == J_NONE && page >= PG_DISK && page != PG_DONE && (page != PG_INSTALL || failed); }
static int next_ok() {
    if (job != J_NONE) return 0;
    if (page == PG_WELCOME) return probed && lists_ok && nd > 0;
    if (page == PG_DISK) return nd > 0 && disk_usable(sel_d);
    if (page == PG_BOOT) return n_in() > 0;
    if (page == PG_CONFIRM) return can_go();
    if (page == PG_INSTALL) return failed;
    return page != PG_PROBE;
}
static int cancel_ok() { return job != J_INSTALL; }
static void foot_button(int x, int y, int w, char *label, int ok, int deflt) {
    ui_button(x, y, w, 26, ok ? label : "", 0, deflt);
    if (!ok) d_text(x + (w - ui_len(label) * 6) / 2, y + 7, C_SHADOW, F_SANS, label);
}
static void buttons(int cw, int ch) {
    int y;
    y = ch - 36;
    d_rect(STEP_W, ch - BAR_H, cw - STEP_W, 1, C_SHADOW);
    foot_button(cw - 3 * 96 - 20, y, 90, "< Back", back_ok(), 0);
    foot_button(cw - 2 * 96 - 20, y, 96, next_label(), next_ok(), next_ok());
    foot_button(cw - 96 - 6, y, 90, page == PG_DONE ? "Close" : "Cancel", cancel_ok(), 0);
}

void installer_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    int x, y, pw, ph;
    d_rect(ox, oy, cw, ch, C_FACE);
    draw_steps(ox, oy, ch);
    x = ox + STEP_W + 16; y = oy + 14; pw = cw - STEP_W - 30; ph = ch - BAR_H - 24;
    if (page == PG_PROBE || page == PG_WELCOME) page_welcome(x, y, pw, ph);
    else if (page == PG_DISK) page_disk(x, y, pw, ph);
    else if (page == PG_COMPS) page_comps(x, y, pw, ph);
    else if (page == PG_BOOT) page_boot(x, y, pw, ph, focus);
    else if (page == PG_CONFIRM) page_confirm(x, y, pw, ph, focus);
    else if (page == PG_INSTALL) page_install(x, y, pw, ph);
    else page_done(x, y, pw, ph);
    buttons(ox + cw, oy + ch);
    // the open lists, over the rest
    if (page == PG_BOOT) {
        ph = y + 22 + (ph - 22 - 162) + 10;
        if (dsize.open) ui_drop_list(x + 180, ph, 140, &dsize);
        if (dwait.open) ui_drop_list(x + 420, ph, 80, &dwait);
        if (dmenu.open) ui_drop_list(x + 180, ph + 30, 220, &dmenu);
        if (dnet.open) ui_drop_list(x + 470, ph + 30, 110, &dnet);
    }
    if (page == PG_CONFIRM && dswap.open) ui_drop_list(x + 110 + 240, oy + confirm_fields_y, 110, &dswap);
    if (page == PG_COMPS && dsrc.open) ui_drop_list(x + 100, y + 22, 210, &dsrc);
}

// ---- going from page to page ----
static void go_confirm() {
    int n, k;
    if (ch_swap < 0) ch_swap = d_sect[ch_disk] / 2048 >= 2048 ? 512 : 256;
    if (p_guest) ch_swap = 0;
    k = 0; while (k < 3 && swaps[k] != ch_swap) ++k;
    dswap.sel = k < 3 ? k : 0;
    if (!ch_host[0]) {
        if ((n = uslurp("/etc/hostname", ch_host, 39)) > 0) { ch_host[n] = 0; k = 0; while (ch_host[k] && ch_host[k] != 10 && ch_host[k] != ' ') ++k; ch_host[k] = 0; }
        else cpy(ch_host, "c4ix", 40);
        host_caret = ustrlen(ch_host);
    }
    understood = 0;
    if (!p_guest && built_v >= 0) vers_sync();     // the preset's ticks, drawn or not
    page = PG_CONFIRM;
    focus = erase() ? 0 : (p_guest ? 4 : 2);
    start_plan();
}
static void go_next(struct win *w) {
    msg[0] = 0;
    if (!next_ok()) return;
    if (page == PG_WELCOME) { page = PG_DISK; return; }
    if (page == PG_DISK) {
        if (ch_disk != sel_d || built_c != sel_d * 4 + ch_mode) { ch_disk = sel_d; build_comps(); built_v = 0 - 1; }
        // Packages from's rows: a guest's two, or the CD's three
        dsrc.items = p_guest ? gsrcn : srcn; dsrc.n = p_guest ? 2 : 3; dsrc.sel = src_row(ch_src);
        page = PG_COMPS; focus = 0;
        return;
    }
    if (page == PG_COMPS) {
        if (p_guest) { go_confirm(); return; }
        if (built_v != built_c) build_vers();
        page = PG_BOOT; focus = 0;
        return;
    }
    if (page == PG_BOOT) { go_confirm(); return; }
    if (page == PG_CONFIRM) { start_install(); return; }
    if (page == PG_INSTALL) { win_close(w->id); return; }
    if (page == PG_DONE) {
        if (dry || p_guest) { win_close(w->id); return; }
        out("restarting", 0);
        if (!quit_after) run_command("reboot");
        win_close(w->id);
    }
}
static void go_back() {
    msg[0] = 0;
    if (!back_ok()) return;
    if (page == PG_INSTALL) { page = PG_CONFIRM; failed = 0; start_plan(); return; }
    if (page == PG_CONFIRM && p_guest) { page = PG_COMPS; return; }
    --page;
    focus = 0;
}
static void set_swap(int k) {
    if (k < 0 || k > 2 || swaps[k] == ch_swap) return;
    dswap.sel = k; ch_swap = swaps[k];
    start_plan();
}
static void set_default(int v) {
    if (v < 0) return;
    if (ver_needs(v)) { cpy(msg, "That version cannot be the one it starts: it cannot start here (its line says why).", LN); return; }
    vdef = v; v_in[v] = 1; msg[0] = 0;
    if (is_yes(v_hv[v])) { ch_net = is_yes(v_bridged[v]); dnet.sel = ch_net; }
}

// ---- input ----
static void key_list(int code, int *sel, int n, int page_rows) {
    if (code == KEY_UP && *sel > 0) --*sel;
    else if (code == KEY_DOWN && *sel < n - 1) ++*sel;
    else if (code == KEY_HOME) *sel = 0;
    else if (code == KEY_END) *sel = n - 1;
    else if (code == KEY_PGUP) { *sel = *sel - page_rows; if (*sel < 0) *sel = 0; }
    else if (code == KEY_PGDN) { *sel = *sel + page_rows; if (*sel > n - 1) *sel = n - 1; }
}
void installer_key(struct win *w, int code, int ch, int mods) {
    int r, k, c, v;
    if (job == J_INSTALL) { mark_win_dirty(w); return; }
    if (dsize.open || dwait.open || dswap.open || dmenu.open || dnet.open || dsrc.open) {
        if (dsrc.open) { ui_drop_key(&dsrc, code); if (!dsrc.open && job == J_NONE && row_src(dsrc.sel) != ch_src) start_net(row_src(dsrc.sel)); }
        else if (dsize.open) { ui_drop_key(&dsize, code); ch_size = dsize.sel; }
        else if (dnet.open) { ui_drop_key(&dnet, code); set_net(dnet.sel); }
        else if (dwait.open) { ui_drop_key(&dwait, code); ch_wait = dwait.sel; }
        else if (dmenu.open) { ui_drop_key(&dmenu, code); ch_menu = dmenu.sel; }
        else { ui_drop_key(&dswap, code); if (!dswap.open) set_swap(dswap.sel); }
        mark_win_dirty(w);
        return;
    }
    if (code == KEY_ESC) { if (page == PG_WELCOME || page == PG_DONE) win_close(w->id); else go_back(); mark_win_dirty(w); return; }
    if (code == KEY_ENTER) {
        if (page == PG_CONFIRM && focus == 0 && erase() && !can_go()) { focus = p_guest ? 3 : 1; mark_win_dirty(w); return; }
        go_next(w); mark_win_dirty(w); return;
    }
    if (page == PG_DISK) {
        key_list(code, &sel_d, nd, 8);
        if (code == KEY_UP || code == KEY_DOWN || code == KEY_HOME || code == KEY_END) choose_disk(sel_d);
        if ((ch == 'u' || ch == 'U') && d_mine(sel_d)) ch_mode = M_UPGRADE;
        if ((ch == 'r' || ch == 'R') && d_c4ix(sel_d)) ch_mode = M_REINSTALL;
    } else if (page == PG_COMPS) {
        if (code == KEY_TAB && src_shown()) focus = !focus;
        else if (focus == 1) {
            // Packages from: the repository checked before it is taken
            if (job == J_NONE && (code == KEY_LEFT || code == KEY_RIGHT) && src_step(ch_src, code == KEY_RIGHT) != ch_src) start_net(src_step(ch_src, code == KEY_RIGHT));
        }
        else if (ch == ' ') toggle_row(sel_c);
        else if (ch == '+' || ch == '-') all_or_none(ch == '+');
        else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
            r = 1;
            while (r < nrow) { k = (sel_c + r) % nrow; if ((rlabel[k][0] | 32) == (ch | 32)) { sel_c = k; break; } ++r; }
            msg[0] = 0;
        } else { key_list(code, &sel_c, nrow, 10); if (code == KEY_UP || code == KEY_DOWN) msg[0] = 0; }
    } else if (page == PG_BOOT) {
        if (focus == 4 && !hv_default()) focus = 0;
        if (code == KEY_TAB) focus = (focus + 1) % (hv_default() ? 5 : 4);
        else if (focus == 4) { if (code == KEY_LEFT || code == KEY_RIGHT) set_net(code == KEY_RIGHT); msg[0] = 0; }
        else if (focus == 3) { if (code == KEY_LEFT && ch_menu > 0) --ch_menu; if (code == KEY_RIGHT && ch_menu < M_TICKED) ++ch_menu; dmenu.sel = ch_menu; msg[0] = 0; }
        else if (focus == 1) { if (code == KEY_LEFT && ch_size > 0) --ch_size; if (code == KEY_RIGHT && ch_size < 11) ++ch_size; dsize.sel = ch_size; }
        else if (focus == 2) { if (code == KEY_LEFT && ch_wait > 0) --ch_wait; if (code == KEY_RIGHT && ch_wait < 4) ++ch_wait; dwait.sel = ch_wait; }
        else if (ch == ' ') { v = vrow[sel_v]; if (v >= 0) { if (ver_needs(v)) cpy(msg, "That version cannot start here, or needs a component not ticked (its line says which).", LN); else { if (!ver_other(v)) ch_menu = M_TICKED; v_in[v] = !v_in[v]; msg[0] = 0; } } }
        else if (ch == 'd' || ch == 'D') set_default(vrow[sel_v]);
        else {
            key_list(code, &sel_v, nvrow, 8);
            // the headings are passed over
            while (sel_v < nvrow - 1 && vrow[sel_v] < 0 && code != KEY_UP) ++sel_v;
            while (sel_v > 0 && vrow[sel_v] < 0) --sel_v;
            if (vrow[sel_v] < 0) { while (sel_v < nvrow - 1 && vrow[sel_v] < 0) ++sel_v; }
        }
    } else if (page == PG_CONFIRM) {
        if (code == KEY_TAB) {
            k = 0;
            while (k < 10) {
                focus = (focus + 1) % 9;
                ++k;
                if (focus == 0 && !erase()) continue;
                if (focus == 1 && (!erase() || p_guest)) continue;
                if (focus == 2 && p_guest) continue;
                if (focus == 3 && (!erase() || dry || !plan_ok)) continue;
                if (focus >= 4 && !acc_offered()) continue;
                break;
            }
        } else if (focus == 0 && erase()) {
            c = ustrlen(ch_host);
            if (ch == '-' && c == 0) { mark_win_dirty(w); return; }
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || code == KEY_BACK || code == KEY_DEL || code == KEY_LEFT || code == KEY_RIGHT || code == KEY_HOME || code == KEY_END)
                ui_field_key(ch_host, 33, &host_caret, code, ch, mods);
        } else if (focus == 1) { if (code == KEY_LEFT) set_swap(dswap.sel - 1); if (code == KEY_RIGHT) set_swap(dswap.sel + 1); }
        else if (focus == 2 && ch == ' ' && !dry) ch_eject = !ch_eject;
        else if (focus == 3 && ch == ' ') understood = !understood;
        else if (focus == 4 && acc_offered()) {
            if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || code == KEY_BACK || code == KEY_DEL || code == KEY_LEFT || code == KEY_RIGHT || code == KEY_HOME || code == KEY_END)
                ui_field_key(acc_user, 32, &acc_caret[0], code, ch, mods);
        } else if ((focus == 5 || focus == 6) && acc_offered()) {
            // a password changed: its hash made again
            if (acc_hash[0]) { acc_hash[0] = 0; acc_pw1[0] = 0; acc_pw2[0] = 0; acc_caret[1] = 0; acc_caret[2] = 0; }
            ui_field_key(focus == 5 ? acc_pw1 : acc_pw2, 128, &acc_caret[focus - 4], code, ch, mods);
        }
        else if (focus == 7 && ch == ' ') acc_auto = !acc_auto;
        else if (focus == 8 && ch == ' ') acc_ask = !acc_ask;
    }
    mark_win_dirty(w);
}

void installer_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    int px, py, pw, ph, r, lh, nr, k, by, ry, n;
    px = STEP_W + 16; py = 14; pw = cw - STEP_W - 30; ph = ch - BAR_H - 24;
    if (page == PG_BOOT) {
        ry = py + 22 + (ph - 22 - 162) + 10;
        if (hv_default() && (dnet.open || ((ev == E_DOWN || ev == E_DBL) && !dsize.open && !dwait.open && !dmenu.open))) { k = ui_drop_mouse(ev, x, y, px + 470, ry + 30, 110, &dnet); if (k == 2) set_net(dnet.sel); if (k) { focus = 4; mark_win_dirty(w); return; } }
        if (dsize.open || ((ev == E_DOWN || ev == E_DBL) && !dwait.open && !dmenu.open)) { k = ui_drop_mouse(ev, x, y, px + 180, ry, 140, &dsize); if (k == 2) ch_size = dsize.sel; if (k) { focus = 1; mark_win_dirty(w); return; } }
        if (dwait.open || ((ev == E_DOWN || ev == E_DBL) && !dmenu.open)) { k = ui_drop_mouse(ev, x, y, px + 420, ry, 80, &dwait); if (k == 2) ch_wait = dwait.sel; if (k) { focus = 2; mark_win_dirty(w); return; } }
        if (dmenu.open || ev == E_DOWN || ev == E_DBL) { k = ui_drop_mouse(ev, x, y, px + 180, ry + 30, 220, &dmenu); if (k == 2) ch_menu = dmenu.sel; if (k) { focus = 3; mark_win_dirty(w); return; } }
    }
    if (page == PG_CONFIRM && dswap.open) {
        k = ui_drop_mouse(ev, x, y, px + 110 + 240, confirm_fields_y, 110, &dswap);
        if (k == 2) set_swap(dswap.sel);
        if (k) { focus = 1; mark_win_dirty(w); return; }
    }
    // Packages from: its list, as page_comps puts it
    if (page == PG_COMPS && src_shown() && job == J_NONE && (dsrc.open || ev == E_DOWN || ev == E_DBL)) {
        k = ui_drop_mouse(ev, x, y, px + 100, py + 22, 210, &dsrc);
        if (k == 2 && row_src(dsrc.sel) != ch_src) start_net(row_src(dsrc.sel));
        if (k) { focus = 1; mark_win_dirty(w); return; }
    }
    // the wheel scrolls the list as far as its last row at the bottom, no
    // further (it went on to the last row at the top, the rest blank, the
    // thumb under the track); the chosen row follows, kept in sight
    if (ev == E_WHEEL) {
        if (page == PG_COMPS) {
            nr = list_rows(ph - 22 - 98 - src_h());
            top_c = top_c + y * 3;
            if (top_c > nrow - nr) top_c = nrow - nr;
            if (top_c < 0) top_c = 0;
            if (sel_c < top_c) sel_c = top_c;
            if (sel_c >= top_c + nr) sel_c = top_c + nr - 1;
        }
        if (page == PG_BOOT) {
            nr = list_rows(ph - 22 - 162);
            top_v = top_v + y * 3;
            if (top_v > nvrow - nr) top_v = nvrow - nr;
            if (top_v < 0) top_v = 0;
            if (sel_v < top_v) sel_v = top_v;
            if (sel_v >= top_v + nr) sel_v = top_v + nr - 1;
        }
        mark_win_dirty(w);
        return;
    }
    if (ev == E_MOVE && ui_scroll_active()) {
        if (page == PG_COMPS) { k = ui_scroll_drag(px + pw - 18, py + 24 + src_h(), y); if (k >= 0) { top_c = k; if (sel_c < top_c) sel_c = top_c; } }
        if (page == PG_BOOT) { k = ui_scroll_drag(px + pw - 18, py + 24, y); if (k >= 0) top_v = k; }
        mark_win_dirty(w);
        return;
    }
    if (ev == E_UP) { ui_scroll_end(); return; }
    if (ev != E_DOWN && ev != E_DBL) return;
    // the buttons
    by = ch - 36;
    if (ui_hit(x, y, cw - 3 * 96 - 20, by, 90, 26)) { go_back(); mark_win_dirty(w); return; }
    if (ui_hit(x, y, cw - 2 * 96 - 20, by, 96, 26)) { go_next(w); mark_win_dirty(w); return; }
    if (ui_hit(x, y, cw - 96 - 6, by, 90, 26)) { if (cancel_ok()) win_close(w->id); return; }
    if (job == J_INSTALL) return;
    if (page == PG_DISK && nd) {
        if (ui_hit(x, y, px, py + 44, pw, 8 * 20)) {
            r = top_d + (y - py - 44) / 20;
            if (r < nd) { choose_disk(r); if (ev == E_DBL) go_next(w); }
        } else if (disk_usable(sel_d) && d_c4ix(sel_d)) {
            // the radios, under the details
            disk_details(msg, sel_d);
            n = 0; k = 0;
            while (msg[k]) ++k;
            n = (k / (pw / CHW)) + 1; if (n > 4) n = 4;
            ry = py + 22 + 8 * 20 + 44 + n * LINE;
            if (d_mine(sel_d)) { if (ui_hit(x, y, px + 10, ry - 2, 300, 18)) ch_mode = M_UPGRADE; ry = ry + 22; }
            if (ui_hit(x, y, px + 10, ry - 2, 300, 18)) ch_mode = M_REINSTALL;
            msg[0] = 0;
        }
    } else if (page == PG_COMPS) {
        lh = ph - 22 - 98 - src_h(); nr = list_rows(lh);
        py = py + src_h();                               // the list, under Packages from
        if ((k = ui_scroll_click(x, y, px + pw - 18, py + 24, lh - 4, nrow, nr, top_c)) >= 0) { top_c = k; if (sel_c < top_c) sel_c = top_c; if (sel_c >= top_c + nr) sel_c = top_c + nr - 1; }
        else if (ui_hit(x, y, px, py + 24, pw - 18, nr * RH)) {
            r = top_c + (y - py - 24) / RH;
            if (r < nrow) {
                sel_c = r; msg[0] = 0; focus = 0;
                // the box, or a double click anywhere on the row: ticked
                if (ev == E_DBL || (x >= px + 6 + rlvl[r] * 18 - 2 && x < px + 6 + rlvl[r] * 18 + 16)) toggle_row(r);
            }
        }
    } else if (page == PG_BOOT) {
        lh = ph - 22 - 162; nr = list_rows(lh);         // as page_boot draws it
        if ((k = ui_scroll_click(x, y, px + pw - 18, py + 24, lh - 4, nvrow, nr, top_v)) >= 0) top_v = k;
        else if (ui_hit(x, y, px, py + 24, pw - 18, nr * RH)) {
            r = top_v + (y - py - 24) / RH;
            if (r < nvrow && vrow[r] >= 0) {
                sel_v = r; focus = 0; msg[0] = 0;
                if (x >= px + 40 && x < px + 58) set_default(vrow[r]);
                else if (x >= px + 20 && x < px + 40) { if (ver_needs(vrow[r])) cpy(msg, "That version cannot start here, or needs a component not ticked (its line says which).", LN); else v_in[vrow[r]] = !v_in[vrow[r]]; }
                else if (ev == E_DBL) set_default(vrow[r]);
            }
        }
    } else if (page == PG_CONFIRM) {
        // the fields sit under the summary, which wraps: where page_confirm last put them
        ry = confirm_fields_y;
        if (erase()) {
            if (ui_hit(x, y, px + 110, ry, 180, 22)) { focus = 0; host_caret = ui_field_hit(x, px + 110, 180, ch_host, host_caret); }
            else if (!p_guest && ui_hit(x, y, px + 110 + 240, ry, 110, 22)) {
                k = ui_drop_mouse(ev, x, y, px + 110 + 240, ry, 110, &dswap);
                focus = 1;
                if (k == 2) set_swap(dswap.sel);
            }
            ry = ry + 28;
        }
        if (!p_guest) { if (ui_hit(x, y, px, ry, 300, 16) && !dry) { ch_eject = !ch_eject; focus = 2; } ry = ry + 24; }
        if (erase() && !dry && ui_hit(x, y, px, ry, 400, 16)) { understood = !understood; focus = 3; }
        if (acc_offered() && acc_fields_y) {
            ry = acc_fields_y;
            if (ui_hit(x, y, px + 110, ry, 180, 22)) focus = 4;
            ry = ry + 26;
            if (ui_hit(x, y, px + 110, ry, 180, 22)) focus = 5;
            if (ui_hit(x, y, px + 110 + 250, ry, 180, 22)) focus = 6;
            ry = ry + 28;
            if (ui_hit(x, y, px, ry, 220, 16)) { acc_auto = !acc_auto; focus = 7; }
            if (ui_hit(x, y, px + 240, ry, 300, 16)) { acc_ask = !acc_ask; focus = 8; }
        }
    }
    mark_win_dirty(w);
}

// ---- the engine's lines, as they come; the keys -k typed ----
void installer_tick(struct win *w) {
    int r, any;
    if (job == J_NONE) return;
    any = 0;
    while ((r = child_line(line, LN)) > 0) {
        any = 1;
        if (job == J_PROBE) probe_line(line);
        else if (job == J_PLAN) plan_line(line);
        else if (job == J_NET) net_line(line);
        else install_line(line);
    }
    if (r < 0) {
        r = child_end();
        any = 1;
        if (job == J_PROBE) { job = J_NONE; probe_end(r); }
        else if (job == J_PLAN) { job = J_NONE; plan_end(r); }
        else if (job == J_NET) { job = J_NONE; net_end(r); }
        else { job = J_NONE; install_end(r); }
    }
    if (any || job == J_INSTALL) mark_win_dirty(w);
}
// one key of -k's a tick (every 40 ms) while nothing runs: '|' Enter, '~'
// Tab, '^' Esc, '<' '>' '{' '}' the arrows, '#' Backspace, '_' the wheel down
// a notch over the list (it says where the list is then), the rest themselves
void installer_fast(struct win *w) {
    int c, code, ph, nr, top, n;
    if (!feed || job != J_NONE || page == PG_PROBE) return;
    c = *feed;
    if (!c) { feed = 0; wk_timer(w->id, 2, 0); return; }
    ++feed;
    code = c;
    if (c == '|') { code = KEY_ENTER; c = 13; }
    else if (c == '~') { code = KEY_TAB; c = 9; }
    else if (c == '^') { code = KEY_ESC; c = 27; }
    else if (c == '<') { code = KEY_LEFT; c = 0; }
    else if (c == '>') { code = KEY_RIGHT; c = 0; }
    else if (c == '{') { code = KEY_UP; c = 0; }
    else if (c == '}') { code = KEY_DOWN; c = 0; }
    else if (c == '#') { code = KEY_BACK; c = 8; }
    else if (c == '_' && (page == PG_COMPS || page == PG_BOOT)) {
        // the wheel turned down a notch over the list, and where the list
        // is then said: the rows shown of how many (test-c4pc-install's
        // case 7: the last row at the bottom, not at the top)
        installer_mouse(w, E_WHEEL, 0, 1, wk_client_w(w), wk_client_h(w));
        ph = wk_client_h(w) - BAR_H - 24;
        if (page == PG_COMPS) { nr = list_rows(ph - 22 - 98 - src_h()); top = top_c; n = nrow; }
        else { nr = list_rows(ph - 22 - 162); top = top_v; n = nvrow; }
        if (nr > n) nr = n;
        printf("installer: wheel: rows %d to %d of %d\n", top + 1, top + nr, n);
        return;
    }
    else if (c >= 'a' && c <= 'z') code = c - 32;
    else if (c == '-') code = 189;
    else if (c == '+') code = 187;
    installer_key(w, code, c, 0);
}
// asked to close (its close box, Cancel): not while c4si writes the disk
int installer_ask_close(struct win *w) {
    if (job == J_INSTALL) { msgbox(w, "Install C4IX", "c4si is writing the disk: stopped part-way it would be half-written. Wait for it to finish.", 0, A_NONE); return 0; }
    return 1;
}
void installer_close(struct win *w) {
    if (cpid >= 0) { ukill(cpid, SIGTERM); child_end(); }
    else if (cfd >= 0) child_end();
    cask = 0;
    memset(ipw, 0, 130); memset(ipw_box, 0, 130);
    job = J_NONE;
    iwin = 0;
    if (quit_after) { out("closed", 0); desk_quit(); }
}
void installer_answer(struct win *w, int action, int yes) {
    if (action == A_IPW) pw_answer(yes);
    mark_win_dirty(w);
}
// Shut Down or Restart from Go while it installs: asked to wait (1: taken)
int installer_before_power(char *cmd) {
    struct win *w;
    if (!iwin || job != J_INSTALL || !(w = win_get(iwin))) return 0;
    msgbox(w, "Install C4IX", "C4IX is being installed: shutting down now would leave the disk half-written. Wait for it to finish.", 0, A_NONE);
    return 1;
}

// The window: one at a time. UP: an upgrade first (Go's Upgrade C4IX...).
// DRY: c4si --dry-run writes nothing. KEYS: -k's, typed as each page waits;
// the desktop ends when the window closes.
int installer_start(int up, int dry_run, char *keys) {
    struct win *w;
    int i;
    if (iwin && (w = win_get(iwin))) { win_raise(iwin); return iwin; }
    start_up = up; dry = dry_run; feed = keys; quit_after = keys != 0;
    i = win_open(K_INST, up ? "Upgrade C4IX" : "Install C4IX", 780, 560, 4);
    if (i < 0) return i;
    iwin = i;
    w = win_get(i);
    if (keys) wk_timer(i, 2, 40);
    sizes[0] = "800 x 600"; sizes[1] = "1024 x 768"; sizes[2] = "1280 x 720"; sizes[3] = "1280 x 800";
    sizes[4] = "1280 x 1024"; sizes[5] = "1366 x 768"; sizes[6] = "1440 x 900"; sizes[7] = "1600 x 900";
    sizes[8] = "1600 x 1200"; sizes[9] = "1680 x 1050"; sizes[10] = "1920 x 1080"; sizes[11] = "1920 x 1200";
    waits[0] = 0; waits[1] = 3; waits[2] = 5; waits[3] = 10; waits[4] = 30;
    waitn[0] = "0 s"; waitn[1] = "3 s"; waitn[2] = "5 s"; waitn[3] = "10 s"; waitn[4] = "30 s";
    swaps[0] = 512; swaps[1] = 256; swaps[2] = 0;
    swapn[0] = "512 MB"; swapn[1] = "256 MB"; swapn[2] = "none";
    dsize.items = sizes; dsize.n = 12; dsize.sel = ch_size; dsize.open = 0;
    dwait.items = waitn; dwait.n = 5; dwait.sel = ch_wait; dwait.open = 0;
    dmenu.items = menun; dmenu.n = 3; dmenu.sel = ch_menu; dmenu.open = 0;
    dnet.items = netn; dnet.n = 2; dnet.sel = ch_net; dnet.open = 0;
    dswap.items = swapn; dswap.n = 3; dswap.sel = 0; dswap.open = 0; dswap.up = 1;
    ch_src = S_CD; src_note[0] = 0;
    dsrc.items = srcn; dsrc.n = 3; dsrc.sel = S_CD; dsrc.open = 0;
    gname[0] = "system"; gtitle[0] = "System";
    gname[1] = "desktop"; gtitle[1] = "Desktop";
    gname[2] = "services"; gtitle[2] = "Services";
    gname[3] = "tools"; gtitle[3] = "Editors and tools";
    gname[4] = "development"; gtitle[4] = "Development";
    gname[5] = "games-3d"; gtitle[5] = "3D";
    gname[6] = "games-arcade"; gtitle[6] = "Arcade";
    gname[7] = "games-cards-puzzles"; gtitle[7] = "Cards and puzzles";
    gname[8] = "games-text"; gtitle[8] = "Text";
    // what there was before, from the start
    ch_disk = 0 - 1; built_c = 0 - 1; built_v = 0 - 1; ch_swap = 0 - 1; ch_host[0] = 0; ch_eject = 1;
    p_word = 0; p_lm = 0; p_hv = 0; p_bridged = 0; p_guest = 0; p_cd = 0; p_pkgs = 0; probed = 0; perr[0] = 0; nd = 0; p_other = 0;
    page = PG_PROBE; job = J_NONE; failed = 0; msg[0] = 0;
    lists_ok = load_lists();
    if (!lists_ok) { page = PG_WELCOME; out("no lists: ", "/usr/share/install"); }
    else start_probe();
    mark_dirty();
    return i;
}
int installer_open(int up) { return installer_start(up, 0, 0); }
