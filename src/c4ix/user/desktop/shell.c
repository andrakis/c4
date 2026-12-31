// shell.c -- the C4IX desktop's shell, over the window kit (src/winkit).
// docs/c4ix-desktop.md.
//
// It owns the display: it takes it from the kernel, attaches the rings,
// and runs the loop that reads events, keeps the windows' programs going
// and draws. It draws what is the desktop's own -- its picture and icons
// under the windows, the taskbar and the Go menu over them -- and keeps
// Settings' choices in /etc/desktop.cfg. The windows are the kit's.
// The taskbar's tray has the volume: the sound card's master, which
// every program's sound goes through (libjs/guest/snd.h).

#include "desktop.h"
#define printf uprintf
#include "wkgui.h"

enum { START_W = 200, N_ICONS = 9, K_INSTALL = 0 - 9, K_GAMES = 0 - 10, T_HV = 9 };
// the sound card's master volume (libjs/guest/snd.h), written here and
// not through snd.c: the desktop is linked whole by the host's Makefile
// too, without the card's functions
enum { SND_MASTER = 0x4bc, SND_MUTE = 256, C4I_SND = 0x8000 };
static int running;
void desk_quit() { running = 0; }
static int vol_open, vol_drag;
int desk_aside;                    // the desktop stands aside: a program has the whole display
static int icon_t, icon_k;
static int cpu_shown, cpu_n;
static int frame_waiting;          // a program's framebuffer frame (term.c): no 25 ms wait

void mark_frame() { frame_waiting = 1; }
static char tbuf[128];

// ---- Settings' choices -------------------------------------------------------
//
// The colour scheme (the kit's), the desktop's own colour, its picture, the
// screen saver and its wait, the look, the screen's size, the volume, and
// the interface's font; and the order Files lists in.
static int swatches[8] = { 0x008080, 0x000040, 0x000000, 0x3a4a5a, 0x205030, 0x502850, 0xa09070, 0x606060 };
enum { T_MODERN = 8 };
static int cur_scheme, cur_bg;
static int cur_wall;               // the picture (wall.c) under everything, or the colour
static int cur_saver, cur_wait;    // the screen saver (savers.c, 0 none) and after how many minutes
static int cur_sort;               // Files' order: SORT_* * 2, plus 1 for descending
static int cur_tree = 180;         // Files' folder tree: its width (its splitter)
// The sizes offered: the window kit lays itself out at any of them, and
// the page scales the display to its pane. 640x480 still fits Settings,
// the Go menu and the desktop's icons. Where the display has modes of its
// own (c4pc on a PC: VMware's SVGA II, the BGA), the sizes offered are
// those, and the screen is put in the one chosen (GUI_MODE), the desktop
// drawn its size, pixel for pixel; the first choice is the mode the screen
// is in.
enum { MAX_SIZES = 32, SIZE_NAME = 12 };
static int size_w[MAX_SIZES], size_h[MAX_SIZES];
static char size_names[MAX_SIZES * SIZE_NAME];
static int n_sizes, has_modes;
static int cur_size;

static void sizes_init() {
    int v, i, cur;
    n_sizes = 0; cur = 0 - 1;
    if (*(long *)GUI_CAPS & GUI_CAP_MODES) {
        while (n_sizes < MAX_SIZES) {
            *(long *)GUI_MODEIX = n_sizes;
            v = *(long *)GUI_MODEWH;
            if (!v) break;
            size_w[n_sizes] = (v >> 16) & 0xffff; size_h[n_sizes] = v & 0xffff;
            ++n_sizes;
        }
        v = *(long *)GUI_MODE;
        i = 0;
        while (i < n_sizes) { if (size_w[i] == ((v >> 16) & 0xffff) && size_h[i] == (v & 0xffff)) cur = i; ++i; }
    }
    has_modes = n_sizes > 0;
    if (!has_modes) {
        n_sizes = 3;
        size_w[0] = 640; size_h[0] = 480; size_w[1] = 800; size_h[1] = 600; size_w[2] = 1024; size_h[2] = 768;
        cur = 1;
    } else if (cur < 0) cur = 0;
    i = 0;
    while (i < n_sizes) {
        ui_num(size_names + i * SIZE_NAME, size_w[i]);
        ui_cat(size_names + i * SIZE_NAME, "x");
        ui_num(size_names + i * SIZE_NAME + ui_len(size_names + i * SIZE_NAME), size_h[i]);
        ++i;
    }
    cur_size = cur;
}
// the screen in the size chosen, where it has modes
static void mode_apply() {
    if (has_modes) *(long *)GUI_MODE = (size_w[cur_size] << 16) | size_h[cur_size];
}
static int cur_vol, cur_mute;      // the volume, 0-100 as the tray shows it, and muted
static int cur_font, cur_fsize;    // the interface's face and size (the kit's, wk_font_use)

// the scheme the desktop starts in, and Settings' Defaults gives back:
// the hypervisor's control C4IX looks its own (Settings can change it)
int theme_default() { return (__c4_info() & C4I_HV_BIT) ? T_HV : T_MODERN; }

static void theme_init() {
    cur_scheme = theme_default();
    cur_bg = 0 - 1; cur_wall = 1; cur_saver = 1; cur_wait = 5; wk.style = S_FLAT;
    cur_size = 1; cur_vol = 100; cur_mute = 0; cur_font = 0; cur_fsize = 1;
}
static void theme_apply() { wk_scheme_use(cur_scheme, cur_bg); wk_font_use(cur_font, cur_fsize); }
int theme_count() { return wk_scheme_count(); }
char *theme_name(int i) { return wk_scheme_name(i); }
int theme_scheme() { return cur_scheme; }
int theme_bg() { return cur_bg; }
int theme_wall() { return cur_wall; }
int theme_saver() { return cur_saver; }
int theme_wait() { return cur_wait; }
int theme_sort() { return cur_sort; }
int theme_tree() { return cur_tree; }
int theme_font() { return cur_font; }
int theme_fsize() { return cur_fsize; }
int theme_swatch(int i) { return i >= 0 && i < 8 ? swatches[i] : 0; }

// /etc/desktop.cfg: "scheme N bg V wall W saver S wait M style L sort O
// res W H vol V mute M font F fsize Z tree T", read
// when the desktop starts, so a choice outlives Power Off (and, with
// persist, a reload of the page). Read into a buffer longer than any
// file it takes, zeroed, so looking a few bytes ahead stays inside it.
static char cfg[160];
static int cfg_num(char *s, int *v) {
    int n, neg, k;
    n = 0; neg = 0; k = 0;
    if (s[0] == '-') { neg = 1; ++s; ++k; }
    while (*s >= '0' && *s <= '9') { n = n * 10 + (*s - '0'); ++s; ++k; }
    *v = neg ? 0 - n : n;
    return k;
}
// ---- the administrator (plan-nonroot.md NR5b) ----
// Root's tasks the desktop runs for a user (the installer's c4si) go
// through doas: /etc/doas.conf says who may (the wheel group). Where doas
// would ask for the password, the desktop asks in a box of its own and types
// it at `doas /bin/sh -c :` on a pty of doas's own, its controlling terminal:
// doas reads a password from /dev/tty alone, which no pipe can be. Persist
// (doas.conf's) then lets the real `doas -n PROG` through without asking
// (its timestamp is the desktop's: doas's parent's). The real runs are on a
// pty of their own too (desk_admin_spawn: the Packages window's changes,
// the installer's c4si), where the password is typed again when doas asks:
// without persist, the installer keeps it while its window is open; the
// Packages window while its changes run. Otherwise it is in the desktop's
// memory only while it is typed.
long __c4ix_sys(int num, long a, long b, long c);
enum { DA_TTY = 281, DA_PTN = 5, DA_LOCK = 6, DA_SETSID = 13, DA_NONBLOCK = 2048, DA_KILL = 9, DA_SECS = 30 };
// 1 if S has W in it
static int da_has(char *s, char *w) {
    int i, j;
    i = 0;
    while (s[i]) {
        j = 0;
        while (w[j] && s[i + j] == w[j]) ++j;
        if (!w[j]) return 1;
        ++i;
    }
    return 0;
}
// /bin/doas with AV (N words, AV[0] "doas", AV[N] 0) started on a pty of its
// own, its controlling terminal: its pid, the pty's master (non-blocking)
// in *MFD; -1 if it could not be
static int da_spawn(char **av, int *mfd) {
    char pts[24];
    int m, s, pid, k, i;
    // the pty: /dev/ptmx, unlocked, its slave /dev/pts/N
    if ((m = uopen("/dev/ptmx", O_RDWR | DA_NONBLOCK)) < 0) return 0 - 1;
    if (__c4ix_sys(DA_TTY, DA_LOCK, m, 0) < 0 || (k = __c4ix_sys(DA_TTY, DA_PTN, m, 0)) < 0) { uclose(m); return 0 - 1; }
    ui_cpy(pts, "/dev/pts/");
    i = ui_len(pts);
    if (k >= 100) pts[i++] = '0' + k / 100 % 10;
    if (k >= 10) pts[i++] = '0' + k / 10 % 10;
    pts[i++] = '0' + k % 10;
    pts[i] = 0;
    pid = vfork();
    if (pid == 0) {
        // the child (vfork's: calls alone, then exec): a session of its own,
        // whose leader opening the slave without O_NOCTTY takes it as its
        // controlling terminal, /dev/tty; that as its 0, 1 and 2, and no more
        __c4ix_sys(DA_TTY, DA_SETSID, 0, 0);
        if ((s = uopen(pts, O_RDWR)) < 0) uexit(126);
        udup2(s, 0); udup2(s, 1); udup2(s, 2);
        k = 3;
        while (k < 64) { uclose(k); ++k; }
        uexecve("/bin/doas", av, uenviron());
        uexit(127);
    }
    if (pid < 0) { uclose(m); return 0 - 1; }
    *mfd = m;
    return pid;
}
// ... for the Packages window (pkgq.c, plan-pkggui P4): doas, and the
// program it runs, on a pty, read as they write; the password typed by
// the caller when doas asks for it
int desk_admin_spawn(char **av, int *mfd) { return da_spawn(av, mfd); }

// the last bytes doas_run's doas wrote (its complaint, where it had one)
static char da_said[64];
// /bin/doas with AV (N words, AV[0] "doas", AV[N] 0) on a pty of its own; PW
// (or 0) typed there once it asks ("... password:"). Its status, or -1
static int doas_run(char **av, int n, char *pw) {
    char buf[128], seen[64];
    int m, s, pid;
    long st[2];
    int k, i, ns, sent, t0, done;
    da_said[0] = 0;
    if ((pid = da_spawn(av, &m)) < 0) return 0 - 1;
    ns = 0; sent = 0; done = 0; st[0] = 0 - 1; st[1] = 0; seen[0] = 0;
    t0 = wk_now();
    while (!done) {
        if (uwaitpid(pid, st, UWNOHANG) == pid) done = 1;
        // what doas wrote: its last bytes kept, for its prompt
        while ((k = uread(m, buf, 128)) > 0) {
            i = 0;
            while (i < k) {
                if (ns == 63) { for (s = 0; s < 62; s++) seen[s] = seen[s + 1]; ns = 62; }
                seen[ns++] = buf[i++];
            }
            seen[ns] = 0;
        }
        if (pw && !sent && !done && da_has(seen, "password:")) {
            write(m, pw, ui_len(pw));
            write(m, "\n", 1);
            sent = 1;
        }
        if (!done && wk_now() - t0 > DA_SECS * 1000) { ukill(pid, DA_KILL); uwaitpid(pid, st, 0); st[0] = 0 - 1; done = 1; }
        if (!done) umsleep(20);
    }
    if (!pw) ui_cpy(da_said, seen);
    memset(buf, 0, 128);
    memset(seen, 0, 64);
    uclose(m);
    return st[1] ? 0 - 1 : st[0];
}
// may this desktop act as root now, asking nobody: root's, or doas -n lets it
int desk_admin_now() {
    char *av[6];
    if (!ugeteuid()) return 1;
    av[0] = "doas"; av[1] = "-n"; av[2] = "/bin/sh"; av[3] = "-c"; av[4] = ":"; av[5] = 0;
    return doas_run(av, 5, 0) == 0;
}
// what this desktop's user may do as the administrator, asked of doas
// quietly (-n): 2 now (root's desktop, a nopass rule, or persist's
// timestamp), 1 with a password, 0 never (doas.conf has no rule for them)
int desk_admin_may() {
    char *av[6];
    if (!ugeteuid()) return 2;
    av[0] = "doas"; av[1] = "-n"; av[2] = "/bin/sh"; av[3] = "-c"; av[4] = ":"; av[5] = 0;
    if (doas_run(av, 5, 0) == 0) return 2;
    return da_has(da_said, "not permitted") ? 0 : 1;
}
static char admin_pw[130];
static int admin_then;                 // what to do once the administrator has answered
enum { ADM_INSTALL = 1, ADM_UPGRADE = 2 };
static void admin_do(int what) {
    if (what == ADM_INSTALL) installer_open(0);
    else if (what == ADM_UPGRADE) installer_open(1);
}
// WHAT, as the administrator: at once if this desktop may, else after the box
static void admin_then_do(int what, char *why) {
    if (desk_admin_now()) { admin_do(what); return; }
    admin_then = what;
    admin_pw[0] = 0;
    wk_passbox(0, A_ADMIN, "Administrator", why, admin_pw, 129);
}
static void admin_answer(int yes) {
    char *av[5];
    int rc;
    if (!yes) { memset(admin_pw, 0, 130); return; }
    av[0] = "doas"; av[1] = "/bin/sh"; av[2] = "-c"; av[3] = ":"; av[4] = 0;
    rc = doas_run(av, 4, admin_pw);
    if (rc != 0) {
        memset(admin_pw, 0, 130);
        wk_msgbox(0, 0, "Administrator", "Wrong password, or you may not act as the administrator (/etc/doas.conf: the wheel group).", WK_OK);
        return;
    }
    // persist's timestamp lets the installer's doas -n through; where doas
    // asks each time (no persist in /etc/doas.conf), the installer types
    // the password on its pty, kept while its window is open (installer.c)
    if (!desk_admin_now()) installer_pw(admin_pw);
    memset(admin_pw, 0, 130);
    admin_do(admin_then);
}
// Install C4IX (UP: Upgrade), wherever it is asked for: as the administrator
void desk_admin_install(int up) {
    admin_then_do(up ? ADM_UPGRADE : ADM_INSTALL, up ? "Upgrading C4IX is the administrator's. Your password:"
                                                     : "Installing C4IX is the administrator's. Your password:");
}

// ---- whose settings (plan-nonroot.md NR3) ----
// root's are the machine's, in /etc as before; anyone else's are their own,
// in ~/.config/c4ix, where the desktop's first start copies the machine's
// over once (desk_cfg_init), so a person upgraded from root's desktop keeps
// its scheme and wallpaper
char *desk_env(char *name) {
    char **e;
    int n;
    n = ui_len(name);
    if (!(e = uenviron())) return 0;
    while (*e) { if (!memcmp(*e, name, n) && (*e)[n] == '=') return *e + n + 1; ++e; }
    return 0;
}
static char cfg_dir[256];
// NAME's file into OUT (256): /etc/NAME for root, else ~/.config/c4ix/NAME
void desk_cfg(char *out, char *name) {
    if (!cfg_dir[0]) ui_cpy(cfg_dir, "/etc");
    ui_cpy(out, cfg_dir);
    ui_cat(out, "/");
    ui_cat(out, name);
}
static void desk_cfg_seed(char *name) {
    char from[300], to[300], *buf;
    int n, fd;
    long st[8];
    desk_cfg(to, name);
    ui_cpy(from, "/etc/");
    ui_cat(from, name);
    if (ustat(to, st) == 0 || ustat(from, st) < 0 || st[1] > 4096) return;
    if (!(buf = wk_alloc(4097))) return;
    if ((n = uslurp(from, buf, 4096)) > 0 && (fd = uopen(to, O_WR + O_CREATE + O_TRUNCATE)) >= 0) {
        write(fd, buf, n);
        uclose(fd);
    }
    wk_free(buf);
}
static void desk_cfg_init() {
    char *home;
    if (!ugeteuid() || !(home = desk_env("HOME")) || !home[0] || ui_len(home) > 200) { ui_cpy(cfg_dir, "/etc"); return; }
    ui_cpy(cfg_dir, home);
    ui_cat(cfg_dir, "/.config");
    umkdir(cfg_dir);
    ui_cat(cfg_dir, "/c4ix");
    umkdir(cfg_dir);
    desk_cfg_seed("desktop.cfg");
    desk_cfg_seed("notepad.cfg");
    desk_cfg_seed("ide.cfg");
}

static void theme_load() {
    int fd, n, i, v, h, k;
    char path[300];
    desk_cfg(path, "desktop.cfg");
    if ((fd = uopen(path, O_RD)) < 0) return;
    memset(cfg, 0, 160);
    n = uread(fd, cfg, 143);
    uclose(fd);
    if (n <= 0) return;
    cfg[n] = 0;
    i = 0;
    while (i < n) {
        if (cfg[i] == 's' && cfg[i + 1] == 'c' && cfg[i + 6] == ' ') {
            cfg_num(cfg + i + 7, &v);
            if (v >= 0 && v < wk_scheme_count()) cur_scheme = v;
        }
        if (cfg[i] == 'b' && cfg[i + 1] == 'g' && cfg[i + 2] == ' ') { cfg_num(cfg + i + 3, &v); cur_bg = v; }
        if (cfg[i] == 'w' && cfg[i + 1] == 'a' && cfg[i + 2] == 'l' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); cur_wall = v != 0; }
        if (cfg[i] == 's' && cfg[i + 1] == 'a' && cfg[i + 5] == ' ') { cfg_num(cfg + i + 6, &v); if (v >= 0 && v < saver_count()) cur_saver = v; }
        if (cfg[i] == 's' && cfg[i + 1] == 't' && cfg[i + 5] == ' ') { cfg_num(cfg + i + 6, &v); if (v >= 0 && v < N_STYLES) wk.style = v; }
        if (cfg[i] == 'w' && cfg[i + 1] == 'a' && cfg[i + 2] == 'i' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); if (v >= 1 && v <= 60) cur_wait = v; }
        if (cfg[i] == 's' && cfg[i + 1] == 'o' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); if (v >= 0 && v < N_SORTS * 2) cur_sort = v; }
        if (cfg[i] == 'r' && cfg[i + 1] == 'e' && cfg[i + 2] == 's' && cfg[i + 3] == ' ') {
            k = cfg_num(cfg + i + 4, &v);
            cfg_num(cfg + i + 5 + k, &h);
            k = 0;
            while (k < n_sizes) { if (size_w[k] == v && size_h[k] == h) cur_size = k; ++k; }
        }
        if (cfg[i] == 'v' && cfg[i + 1] == 'o' && cfg[i + 2] == 'l' && cfg[i + 3] == ' ') { cfg_num(cfg + i + 4, &v); if (v >= 0 && v <= 100) cur_vol = v; }
        if (cfg[i] == 'm' && cfg[i + 1] == 'u' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); cur_mute = v != 0; }
        if (cfg[i] == 'f' && cfg[i + 1] == 'o' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); if (v >= 0 && v < WK_FACES) cur_font = v; }
        if (cfg[i] == 'f' && cfg[i + 1] == 's' && cfg[i + 5] == ' ') { cfg_num(cfg + i + 6, &v); if (v >= 0 && v < WK_SIZES) cur_fsize = v; }
        if (cfg[i] == 't' && cfg[i + 1] == 'r' && cfg[i + 4] == ' ') { cfg_num(cfg + i + 5, &v); if (v >= 100 && v < 2000) cur_tree = v; }
        ++i;
    }
    theme_apply();
}
static void theme_save() {
    int fd;
    char path[300];
    umkdir("/etc");
    desk_cfg(path, "desktop.cfg");
    if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) < 0) return;
    ui_cpy(cfg, "scheme ");
    ui_num(cfg + ui_len(cfg), cur_scheme);
    ui_cat(cfg, " bg ");
    if (cur_bg < 0) ui_cat(cfg, "-1"); else ui_num(cfg + ui_len(cfg), cur_bg);
    ui_cat(cfg, cur_wall ? " wall 1 saver " : " wall 0 saver ");
    ui_num(cfg + ui_len(cfg), cur_saver);
    ui_cat(cfg, " wait ");
    ui_num(cfg + ui_len(cfg), cur_wait);
    ui_cat(cfg, " style ");
    ui_num(cfg + ui_len(cfg), wk.style);
    ui_cat(cfg, " sort ");
    ui_num(cfg + ui_len(cfg), cur_sort);
    ui_cat(cfg, " res ");
    ui_num(cfg + ui_len(cfg), size_w[cur_size]);
    ui_cat(cfg, " ");
    ui_num(cfg + ui_len(cfg), size_h[cur_size]);
    ui_cat(cfg, " vol ");
    ui_num(cfg + ui_len(cfg), cur_vol);
    ui_cat(cfg, cur_mute ? " mute 1 font " : " mute 0 font ");
    ui_num(cfg + ui_len(cfg), cur_font);
    ui_cat(cfg, " fsize ");
    ui_num(cfg + ui_len(cfg), cur_fsize);
    ui_cat(cfg, " tree ");
    ui_num(cfg + ui_len(cfg), cur_tree);
    ui_cat(cfg, "\n");
    write(fd, cfg, ui_len(cfg));
    uclose(fd);
}
void theme_set(int scheme, int bg) {
    if (scheme >= 0 && scheme < wk_scheme_count()) cur_scheme = scheme;
    cur_bg = bg;
    cur_wall = 0;
    theme_apply();
    theme_save();
    wk_redraw_all();
}
// the picture on or off; the colour stays what it was
void theme_set_wall(int on) {
    cur_wall = on != 0;
    theme_save();
    wk_redraw_all();
}
void theme_set_style(int style) {
    wk.style = style >= 0 && style < N_STYLES ? style : S_FLAT;
    theme_save();
    wk_redraw_all();
}
// Files' order, kept as the rest are; each Files window sorts its own list
void theme_set_sort(int sort) {
    if (sort >= 0 && sort < N_SORTS * 2) cur_sort = sort;
    theme_save();
}
// Files' folder tree dragged to a width: the one a Files window opens with
void theme_set_tree(int w) {
    if (w >= 100 && w < 2000) cur_tree = w;
    theme_save();
}
void theme_set_saver(int which, int wait) {
    if (which >= 0 && which < saver_count()) cur_saver = which;
    if (wait >= 1 && wait <= 60) cur_wait = wait;
    theme_save();
    wk_redraw_all();
}

// The interface's font: the face and size the kit draws F_SANS and F_BOLD in
void theme_set_font(int face, int size) {
    if (face >= 0 && face < WK_FACES) cur_font = face;
    if (size >= 0 && size < WK_SIZES) cur_fsize = size;
    theme_apply();
    theme_save();
    wk_redraw_all();
}

// The screen's size: asked of the display now (the page sizes its canvas,
// the kit lays the windows out again, the picture is stretched to it)
int display_count() { return n_sizes; }
int display_modes() { return has_modes; }
char *display_name(int i) { return i >= 0 && i < n_sizes ? size_names + i * SIZE_NAME : ""; }
int display_cur() { return cur_size; }
void display_set(int i) {
    if (i < 0 || i >= n_sizes) return;
    cur_size = i;
    mode_apply();
    theme_save();
    if (wk.sw != size_w[i] || wk.sh != size_h[i]) wk_screen(size_w[i], size_h[i]);
    wk_redraw_all();
}

// The volume, to the sound card: its master, 0-255, from the tray's
// 0-100 squared, so the slider's middle sounds about half as loud
static void volume_apply() {
    int v;
    if (!(__c4_info() & C4I_SND)) return;
    v = cur_vol * cur_vol * 255 / 10000;
    *(long *)SND_MASTER = cur_mute ? v | SND_MUTE : v;
}

// Settings' Preview: the saver now, past the click that asked for it
static int saver_grace;
void saver_preview() {
    if (!cur_saver) return;
    saver_start(cur_saver);
    saver_grace = __time() + 150;
}

// ---- the desktop: its picture, and its icons ----------------------------------------

// (the last three: Machines and Games where the hypervisor is, Games only
// where it runs 32-bit machines; Install C4IX where c4si can run: each
// left out is taken out of the list, the rest moved up)
static char *icon_labels[N_ICONS] = { "Filesystem", "Terminal", "Text Editor", "IDE", "Calculator", "System Monitor", "Machines", "Games", "Install C4IX" };
static int icon_kinds[N_ICONS] = { 0, K_TERM, K_NOTE, K_EDIT, K_CALC, K_TASKS, K_VMS, K_GAMES, K_INSTALL };
// the icons shown: Install C4IX's only where it can be (installable)
static int n_icons = N_ICONS - 3;

// is one of BUF's lines WANT
static int has_line(char *buf, char *want) {
    char *p;
    int k;
    p = buf;
    while (*p) {
        k = 0;
        while (want[k] && p[k] == want[k]) ++k;
        if (!want[k] && (p[k] == 10 || p[k] == 13 || !p[k])) return 1;
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
// VMware's clipboard, as c4pc's VMware drive has it (src/c4pc/pc/vmware.c):
// its file clipboard is the host's text, and clipboard.set written is
// the host's from then on. The drive is the one whose N:.c4pc-drive says
// "kind vmware"; it is written as persist writes drive 1, by the disk's
// registers (uioperm under the MMU).
enum { VD_FD = 0x124, VD_WNAME = 0x178, VD_WADDR = 0x17c, VD_WLEN = 0x180, VD_WCLOSE = 0x184,
       VD_C4I_MMU = 0x80000, VD_LAST = 4096, VD_MAX = 65536 };
static int vmw_n = 0 - 2;              // its drive: -2 not looked for yet, -1 none
static char vmw_last[VD_LAST];         // the host's text last seen (or set from here)
static int vmw_last_n;
static char vmw_buf[VD_MAX];
static int vmw_find() {
    char name[16], buf[256];
    int k, n;
    if (vmw_n != 0 - 2) return vmw_n;
    vmw_n = 0 - 1;
    k = 2;
    while (k < 10 && vmw_n < 0) {
        name[0] = '0' + k; name[1] = ':'; ustrcpy(name + 2, ".c4pc-drive");
        if ((n = uslurp(name, buf, 256)) > 0 && has_line(buf, "kind vmware")) vmw_n = k;
        ++k;
    }
    return vmw_n;
}
static void vmw_seen(char *s, int n) {
    if (n > VD_LAST) n = VD_LAST;
    memcpy(vmw_last, s, n);
    vmw_last_n = n;
}
static int vmw_push(char *s, int n) {
    char name[24];
    int fd;
    name[0] = '0' + vmw_n; name[1] = ':'; ustrcpy(name + 2, "clipboard.set");
    *(long *)VD_WNAME = (long)name;
    fd = *(long *)VD_WNAME;
    if (fd < 0) return 0;
    if (n > 0) { *(long *)VD_FD = fd; *(long *)VD_WADDR = (long)s; *(long *)VD_WLEN = n; }
    *(long *)VD_WCLOSE = fd;
    vmw_seen(s, n);                    // the host has it now: not taken back as new
    return 1;
}
static int vmw_pull(char **s, int *n) {
    char name[24];
    int k, i, j;
    name[0] = '0' + vmw_n; name[1] = ':'; ustrcpy(name + 2, "clipboard");
    if ((k = uslurp(name, vmw_buf, VD_MAX - 1)) <= 0) return 0;     // the host's has nothing
    i = 0; j = 0;                      // a Windows host's CR LF, LF
    while (i < k) { if (vmw_buf[i] != 13) { vmw_buf[j] = vmw_buf[i]; ++j; } ++i; }
    k = j;
    if (k == vmw_last_n || (k > VD_LAST && vmw_last_n == VD_LAST))
        if (!memcmp(vmw_buf, vmw_last, k < VD_LAST ? k : VD_LAST)) return 0;
    vmw_seen(vmw_buf, k);
    *s = vmw_buf;
    *n = k;
    return 1;
}
static void vmw_clip_init() {
    if (vmw_find() < 0) return;
    // the drive's registers are root's (plan-users U3): a user's desktop
    // touching them would be ended, so it goes without the host's clipboard
    // (plan-nonroot NR3)
    if ((__c4_info() & VD_C4I_MMU) && uioperm(UIOPERM_DEV) < 0) return;
    wk_clip_host.push = vmw_push;
    wk_clip_host.pull = vmw_pull;
}

// / on a disk (booted from an install c4si made): nothing to install or upgrade
static int root_on_disk() {
    char buf[512];
    int k, n;
    if ((n = uslurp("/proc/mounts", buf, 512)) > 0) {
        k = 0;
        while (k + 7 < n) { if (!memcmp(buf + k, " / ext2", 7)) return 1; ++k; }
    }
    return 0;
}
// booted from c4pc's disc: a CD drive whose label is C4PC (N:.c4pc-drive)
static int on_disc() {
    char name[16], buf[512];
    int k, n;
    k = 2;
    while (k < 10) {
        name[0] = '0' + k; name[1] = ':'; ustrcpy(name + 2, ".c4pc-drive");
        if ((n = uslurp(name, buf, 512)) > 0 && has_line(buf, "label C4PC")) return 1;
        ++k;
    }
    return 0;
}
// the first disk has a partition 1 (/proc/disks: "hd0p1 SECTORS rw ...")
static int has_hd0p1() {
    char buf[512];
    int k, n;
    if ((n = uslurp("/proc/disks", buf, 511)) <= 0) return 0;
    buf[n] = 0;
    k = 0;
    while (k + 6 < n) { if (!memcmp(buf + k, "hd0p1 ", 6)) return 1; ++k; }
    return 0;
}
// an installed C4IX on hd0 to bring up to the system running (install -u,
// which checks it is one): booted from c4pc's disc, or a guest of the
// hypervisor (no CD needed there), and / not on a disk
static int upgradable() {
    if (root_on_disk() || !has_hd0p1()) return 0;
    return (__c4_info() & 0x800000) || on_disc();
}
// Booted from c4pc's disc (a CD drive whose label is C4PC: N:.c4pc-drive),
// and / not on a disk already: c4si (src/c4ix/user/c4si.c) can be run
static int installable() {
    char buf[512];
    int k, n;
    if (root_on_disk()) return 0;
    // a guest of c4pc's hypervisor with a disk: c4si needs no CD there
    // (the hypervisor's window is a device's: uioperm first, under the MMU)
    if ((__c4_info() & 0x800000) && (n = uslurp("/proc/disks", buf, 511)) > 0) {
        buf[n] = 0;
        // a disk with a partition already has it: c4si has been
        k = 0;
        while (k + 6 < n) { if (!memcmp(buf + k, "hd0p1 ", 6)) return 0; ++k; }
        if (!memcmp(buf, "hd0 ", 4)) return 1;
    }
    return on_disc();
}

// the icons' labels: the scheme's light colour, or white where that is
// dark (the Hypervisor scheme's is its bevels' 0x45474d, unreadable there)
static int label_rgb() {
    int c;
    c = C_LIGHT;
    if (((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255) < 384) return 0xffffff;
    return c;
}
// icon K's place: down the left, as many to a column as fit above the
// taskbar, then the next column (nine with Games and Install C4IX: two
// columns on an 800x600 screen)
static int icons_per() { int n; n = (wk.sh - TASK_H - 14) / 72; return n < 1 ? 1 : n; }
static int icon_x(int k) { return (k / icons_per()) * 88; }
static int icon_y(int k) { return 14 + (k % icons_per()) * 72; }
static void icon(int x, int y, char *label, int kind) {
    int lw;
    if (kind == 0) {                               // Filesystem
        gui_rect(x + 10, y, 28, 20, C_FACE); d_bevel(x + 10, y, 28, 20, B_RAISED);
        gui_rect(x + 13, y + 3, 22, 14, 0x008080);
        gui_rect(x + 8, y + 22, 32, 8, C_FACE); d_bevel(x + 8, y + 22, 32, 8, B_RAISED);
    } else if (kind == K_INSTALL) {                // a disk, and an arrow down onto it
        gui_rect(x + 9, y + 18, 30, 12, C_FACE); d_bevel(x + 9, y + 18, 30, 12, B_RAISED);
        gui_rect(x + 31, y + 23, 4, 2, 0x00a000);
        gui_rect(x + 21, y, 6, 10, 0x2050c0);
        gui_rect(x + 17, y + 10, 14, 2, 0x2050c0); gui_rect(x + 19, y + 12, 10, 2, 0x2050c0); gui_rect(x + 21, y + 14, 6, 2, 0x2050c0);
    } else if (kind == K_GAMES) {                  // a pad: its cross and two buttons
        gui_rect(x + 8, y + 8, 32, 16, C_FACE); d_bevel(x + 8, y + 8, 32, 16, B_RAISED);
        gui_rect(x + 13, y + 15, 9, 3, 0x202020); gui_rect(x + 16, y + 12, 3, 9, 0x202020);
        gui_rect(x + 28, y + 13, 4, 4, 0xc03030); gui_rect(x + 33, y + 16, 4, 4, 0x3060c0);
    } else if (kind == K_TERM) {
        gui_rect(x + 8, y, 32, 26, C_FACE); d_bevel(x + 8, y, 32, 26, B_RAISED);
        gui_rect(x + 11, y + 3, 26, 18, 0x000000);
        gui_text2(x + 13, y + 5, 0xc0c0c0, 10, F_MONO, 0, ">_", 2);
        gui_rect(x + 12, y + 28, 24, 3, C_FACE);
    } else {
        gui_rect(x + 14, y + 4, 20, 24, 0xffffff); gui_recto(x + 14, y + 4, 20, 24, C_SHADOW);
        if (kind == K_NOTE) { gui_rect(x + 17, y + 10, 14, 1, 0x4060c0); gui_rect(x + 17, y + 14, 14, 1, 0x4060c0); gui_rect(x + 17, y + 18, 10, 1, 0x4060c0); }
        else d_icon(kind, x + 16, y + 8);
    }
    lw = ui_len(label) * 6;
    // over the picture, a shadow to read it by
    if (wall_shown()) d_text(x + 25 - lw / 2, y + 37, 0x000000, F_SANS, label);
    d_text(x + 24 - lw / 2, y + 36, label_rgb(), F_SANS, label);
}

// under the windows: the picture (or the colour, when only the damage is
// drawn; a whole redraw has cleared to it), then the icons that reach in
static void desktop(int x, int y, int w, int h) {
    int k;
    if (!wall_draw(x, y, w, h) && wk_part) gui_rect(x, y, w, h, C_DESK);
    k = 0;
    while (k < n_icons) {
        // an icon's label is centred under it and can be wider than it
        if (wk_in_damage(icon_x(k), icon_y(k), 80, 52)) icon(icon_x(k) + 18, icon_y(k), icon_labels[k], icon_kinds[k]);
        ++k;
    }
}

// ---- the Go menu: a banner down the left, then the tools -----------------------------
//
// A row starts something, or opens another menu beside it: Accessories or
// Games, and in that a group of games. The tools are listed here. The games
// and the ports' programs list themselves in /etc/desktop.apps
// (games/README.md, ports/README.md).

enum { GO_RUN = 0 - 1, GO_OFF = 0 - 2, GO_CMD = 0 - 3 };
enum { M_GO, M_GAMES, M_ACC, M_GROUPS, N_MENUS = 32, N_GAMES = 192, APPS_MAX = 8192, GO_ROW = 26, GO_DEPTH = 3 };
struct go_item { char *label; int kind; int opens; char *cmd; int menu; };
static struct go_item start_items[] = {
    { "Terminal", K_TERM }, { "Files", K_FILES }, { "Text Editor", K_NOTE }, { "IDE", K_EDIT },
    { "Calculator", K_CALC }, { "System Monitor", K_TASKS }, { "Packages", K_PKGS }, { "Machines", K_VMS }, { "Networks", K_NETS }, { "Settings", K_SETTINGS },
    { "About C4IX", K_ABOUT }, { "-", 0 },
    { "Accessories", 0, M_ACC }, { "Games", 0, M_GAMES }, { "Install C4IX...", GO_CMD, 0, "setup" }, { "Upgrade C4IX...", GO_CMD, 0, "setup -u" },
    { "Run...", GO_RUN }, { "-", 0 },
    { "Restart", GO_CMD, 0, "reboot" }, { "Shut Down", GO_CMD, 0, "shutdown" }, { "Exit Desktop", GO_OFF }
};
static int n_start;
static char notepad_path[300];
// The rows of every menu but Go, each menu's together (games_load)
static struct go_item game_items[N_GAMES];
static int n_games, n_menus;
static int menu_first[N_MENUS], menu_n[N_MENUS];

// Go's row that runs CMD taken out (one that cannot be used here)
static void go_drop(char *cmd) {
    int k;
    k = 0;
    while (k < n_start && !(start_items[k].kind == GO_CMD && ui_eq(start_items[k].cmd, cmd))) ++k;
    if (k >= n_start) return;
    while (k + 1 < n_start) { memcpy((char *)&start_items[k], (char *)&start_items[k + 1], sizeof(struct go_item)); ++k; }
    --n_start;
}
static struct go_item *menu_items(int m) { return m ? &game_items[menu_first[m]] : start_items; }
static int menu_count(int m) { return m ? menu_n[m] : n_start; }

// the field at s ends at the next |: the one after it, or 0 if this was the last
static char *next_field(char *s) {
    while (*s && *s != '|') ++s;
    if (!*s) return 0;
    *s = 0;
    return s + 1;
}

// path is DIR and the command's program, its first word
static void program_path(char *path, char *dir, char *cmd) {
    char *d;
    int k;
    ui_cpy(path, dir);
    d = path + ui_len(path);
    k = 0;
    while (cmd[k] && cmd[k] != ' ' && k < 80) { d[k] = cmd[k]; ++k; }
    d[k] = 0;
}

// A command's program is on the disk: at the path it names, or else by name
// in /usr/games/bin, where a game's programs are (vfs-games.py), or in /bin,
// where a port's are
static int program_there(char *cmd) {
    char path[96];
    int k;
    long st[8];
    k = 0;
    while (cmd[k] && cmd[k] != ' ' && cmd[k] != '/') ++k;
    if (cmd[k] == '/') { program_path(path, "", cmd); return ustat(path, st) == 0; }
    program_path(path, "/usr/games/bin/", cmd);
    if (ustat(path, st) == 0) return 1;
    program_path(path, "/bin/", cmd);
    return ustat(path, st) == 0;
}

static void game_add(char *label, int kind, char *cmd, int menu, int opens) {
    struct go_item *it;
    it = &game_items[n_games];
    ++n_games;
    it->label = label; it->kind = kind; it->cmd = cmd; it->menu = menu; it->opens = opens;
}

// the menu of a group in menu top, new the first time it is named; 0 if there is no room
static int game_group(int top, char *name) {
    int k;
    k = 0;
    while (k < n_games) {
        if (game_items[k].opens && game_items[k].menu == top && ui_eq(game_items[k].label, name)) return game_items[k].opens;
        ++k;
    }
    if (n_menus == N_MENUS || n_games == N_GAMES) return 0;
    game_add(name, 0, 0, top, n_menus);
    ++n_menus;
    return n_menus - 1;
}

// the word w is one of s's, which are separated by spaces
static int has_word(char *s, char *w) {
    int n;
    n = ui_len(w);
    while (*s) {
        while (*s == ' ') ++s;
        if (!memcmp(s, w, n) && (s[n] == 0 || s[n] == ' ')) return 1;
        while (*s && *s != ' ') ++s;
    }
    return 0;
}

// A line of /etc/desktop.apps: CATEGORY|NAME|COMMAND|FLAGS, cut up where it
// is. CATEGORY is Games or Accessories (the ports' programs: vi), or
// Games/GROUP for a menu of its own within Games. Any other category is not
// this menu's. Nor is a line whose program is not on the disk. FLAGS, which may be left out, are words: `window` says the
// program plays in a window of its own, with no Terminal, from here and from
// Files (tools.c, run_command). docs/c4-explorer.md's W2 would add `single`
// to them, and its fields after them.
static void game_line(char *s) {
    char *name, *cmd, *group, *flags;
    int menu, top;
    if (!(name = next_field(s)) || !(cmd = next_field(name))) return;
    if ((flags = next_field(cmd))) next_field(flags);
    if (flags && cmd[0] && has_word(flags, "window")) desk_window_app(cmd);
    group = s;
    while (*group && *group != '/') ++group;
    if (*group) { *group = 0; ++group; }
    top = ui_eq(s, "Games") ? M_GAMES : ui_eq(s, "Accessories") ? M_ACC : 0;
    if (!top || !name[0] || !cmd[0] || !program_there(cmd)) return;
    menu = group[0] ? game_group(top, group) : top;
    if (menu && n_games < N_GAMES) game_add(name, GO_CMD, cmd, menu, 0);
}

// In a menu, its groups first, then by name
static int game_before(struct go_item *a, struct go_item *b) {
    char *p, *q;
    if (a->menu != b->menu) return a->menu < b->menu;
    if (!a->opens != !b->opens) return a->opens != 0;
    p = a->label; q = b->label;
    while (*p && *p == *q) { ++p; ++q; }
    return (*p & 255) < (*q & 255);
}

// /etc/desktop.apps as games_load read it: its buffer (the rows' labels and
// commands are in it), and its size and change count then (ustat), so that
// Go reads it again when a package (pkg, docs/c4ix-packages.md) changed it
static char *apps_buf;
static int apps_size = -1, apps_mtime = -1;

static int apps_changed() {
    long st[8];
    if (ustat("/etc/desktop.apps", st) < 0) { st[1] = -1; st[3] = -1; }
    return st[1] != apps_size || st[3] != apps_mtime;
}

static void games_load() {
    struct go_item t;
    char *buf, *s, *e;
    int fd, n, k, j;
    long st[8];
    n_menus = M_GROUPS;
    n_games = 0;
    k = 0;
    while (k < N_MENUS) { menu_first[k] = 0; menu_n[k] = 0; ++k; }
    if (apps_buf) { wk_free(apps_buf); apps_buf = 0; }
    if (ustat("/etc/desktop.apps", st) < 0) { st[1] = -1; st[3] = -1; }
    apps_size = st[1];
    apps_mtime = st[3];
    if ((fd = uopen("/etc/desktop.apps", O_RD)) < 0) return;
    if (!(buf = wk_alloc(APPS_MAX))) { uclose(fd); return; }
    apps_buf = buf;
    n = uread(fd, buf, APPS_MAX - 1);
    uclose(fd);
    s = buf;
    while (n > 0 && *s) {
        e = s;
        while (*e && *e != 10) ++e;
        k = *e;
        *e = 0;
        game_line(s);
        s = k ? e + 1 : e;
    }
    k = 1;
    while (k < n_games) {
        memcpy((char *)&t, (char *)&game_items[k], sizeof(struct go_item));
        j = k;
        while (j > 0 && game_before(&t, &game_items[j - 1])) {
            memcpy((char *)&game_items[j], (char *)&game_items[j - 1], sizeof(struct go_item));
            --j;
        }
        memcpy((char *)&game_items[j], (char *)&t, sizeof(struct go_item));
        ++k;
    }
    k = n_games;
    while (k > 0) { --k; menu_first[game_items[k].menu] = k; ++menu_n[game_items[k].menu]; }
}

// Games is in the menu only where there is one to list, and Machines
// and Networks only on c4pc's hypervisor. A row moves whole: its command came with it
// (the 64-bit desktop, with no games, had Shut Down rebooting and Restart
// doing nothing, 2026-11-24)
// Go's rows as the desktop began, before start_games took out those whose
// menu is empty: put back each time it is read again
static struct go_item start_all[sizeof(start_items) / sizeof(start_items[0])];
static int n_start_all = -1;

static void start_games() {
    int k, n;
    if (n_start_all < 0) {
        n_start_all = n_start;
        memcpy((char *)start_all, (char *)start_items, n_start * sizeof(struct go_item));
    } else {
        n_start = n_start_all;
        memcpy((char *)start_items, (char *)start_all, n_start * sizeof(struct go_item));
    }
    games_load();
    k = 0;
    n = 0;
    while (k < n_start) {
        if ((!start_items[k].opens || menu_n[start_items[k].opens]) &&
            ((start_items[k].kind != K_VMS && start_items[k].kind != K_NETS) || (__c4_info() & C4I_HV_BIT))) {
            if (n != k) memcpy((char *)&start_items[n], (char *)&start_items[k], sizeof(struct go_item));
            ++n;
        }
        ++k;
    }
    n_start = n;
}

// What is open: Go, then what it opened, each over the last
struct go_panel { int menu, x, y, w, h, rows, colw, hot; };
static struct go_panel go_open[GO_DEPTH];
static int go_depth;               // how many: 0 is the menu shut
static int go_x;                   // where the pointer was

static int start_height() {
    int k, h;
    h = 6; k = 0;
    while (k < n_start) { h = h + (start_items[k].label[0] == '-' ? 8 : GO_ROW); ++k; }
    return h;
}

static void go_start() {
    struct go_panel *p;
    // a package installed or removed since: its rows in, or out
    if (apps_changed()) start_games();
    p = &go_open[0];
    p->menu = M_GO; p->hot = 0 - 1;
    p->x = 2; p->w = START_W; p->h = start_height();
    p->y = wk.sh - TASK_H - p->h;
    p->rows = n_start; p->colw = START_W - 29;
    go_depth = 1;
}

// where row k of a menu is: Go's right of its banner and with its rules,
// the others in columns
static void go_row_at(struct go_panel *p, int k, int *x, int *y) {
    int j, t;
    if (p->menu) {
        *x = p->x + 3 + k / p->rows * p->colw;
        *y = p->y + 3 + k % p->rows * GO_ROW;
        return;
    }
    t = p->y + 3;
    j = 0;
    while (j < k) { t = t + (start_items[j].label[0] == '-' ? 8 : GO_ROW); ++j; }
    *x = p->x + 26;
    *y = t;
}

// Open the menu that row k of level l opens, beside that row: as many rows
// as fit above the taskbar to a column, as many columns as that takes, and
// over its parent if the screen has no room to the right.
static void go_flyout(int l, int k) {
    struct go_panel *p, *q;
    struct go_item *items;
    int x, y, n, wide, j, room;
    p = &go_open[l];
    q = &go_open[l + 1];
    q->menu = menu_items(p->menu)[k].opens;
    q->hot = 0 - 1;
    n = menu_count(q->menu);
    items = menu_items(q->menu);
    wide = 0;
    j = 0;
    while (j < n) { if (ui_len(items[j].label) > wide) wide = ui_len(items[j].label); ++j; }
    q->colw = wide * (7 + wk.fsize) + 34;
    room = (wk.sh - TASK_H - 6) / GO_ROW;
    q->rows = n < room ? n : room;
    q->w = (n + q->rows - 1) / q->rows * q->colw + 6;
    q->h = q->rows * GO_ROW + 6;
    go_row_at(p, k, &x, &y);
    q->x = x + p->colw - 1;
    if (q->x + q->w > wk.sw) q->x = wk.sw - q->w;
    if (q->x < 0) q->x = 0;
    q->y = y - 3;
    if (q->y + q->h > wk.sh - TASK_H) q->y = wk.sh - TASK_H - q->h;
    if (q->y < 0) q->y = 0;
    go_depth = l + 2;
}

static void draw_go_panel(struct go_panel *p) {
    struct go_item *items;
    int n, k, x, y, a, rgb;
    char c[2], *banner;
    gui_rect(p->x, p->y, p->w, p->h, C_FACE);
    d_bevel(p->x, p->y, p->w, p->h, B_RAISED);
    if (p->menu == M_GO) {
        gui_rect(p->x + 3, p->y + 3, 22, p->h - 6, ui_style == S_FLAT ? C_TITLE : C_SHADOW);
        c[1] = 0;
        banner = "C4IX";
        k = 0;
        while (k < 4) { c[0] = banner[k]; gui_text2(p->x + 8, p->y + p->h - 30 - (3 - k) * 18, C_WHITE, 16, F_BOLD, 0, c, 1); ++k; }
    }
    items = menu_items(p->menu);
    n = menu_count(p->menu);
    k = 0;
    while (k < n) {
        go_row_at(p, k, &x, &y);
        if (items[k].label[0] == '-') {
            gui_rect(x + 2, y + 3, p->w - 32, 1, C_SHADOW); gui_rect(x + 2, y + 4, p->w - 32, 1, C_LIGHT);
        } else {
            rgb = k == p->hot ? C_WHITE : C_DARK;
            if (k == p->hot) gui_rect(x, y, p->colw, GO_ROW, C_SEL);
            if (items[k].kind > 0) d_icon(items[k].kind, x + 6, y + 5);
            d_text(x + (p->menu == M_GO ? 30 : 10), y + 7, rgb, F_SANS, items[k].label);
            // a row that opens a menu has an arrow at its right
            a = 0;
            while (items[k].opens && a < 5) { gui_rect(x + p->colw - 14 + a, y + 8 + a, 1, 9 - a - a, rgb); ++a; }
        }
        ++k;
    }
}

static void draw_start() {
    int l;
    l = 0;
    while (l < go_depth) { draw_go_panel(&go_open[l]); ++l; }
}

static int go_hit(struct go_panel *p, int px, int py) {
    struct go_item *items;
    int n, k, x, y;
    items = menu_items(p->menu);
    n = menu_count(p->menu);
    k = 0;
    while (k < n) {
        go_row_at(p, k, &x, &y);
        if (items[k].label[0] != '-' && ui_hit(px, py, x, y, p->colw, GO_ROW)) return k;
        ++k;
    }
    return 0 - 1;
}

// the topmost menu at (x, y), or -1
static int go_under(int x, int y) {
    struct go_panel *p;
    int l;
    l = go_depth;
    while (l > 0) {
        --l;
        p = &go_open[l];
        if (ui_hit(x, y, p->x, p->y, p->w, p->h)) return l;
    }
    return 0 - 1;
}

// The pointer moved. Over a row, that row lights, and if it opens a menu the
// menu opens; what any other row had open closes. Except on the way across:
// moving right, over the rows below the one that opened a menu, nothing
// changes, so the menu is still there when the pointer arrives.
static void go_move(int x, int y) {
    struct go_panel *p;
    int l, k, depth, hot;
    l = go_under(x, y);
    if (l < 0) {
        go_x = x;
        p = &go_open[go_depth - 1];
        if (p->hot >= 0) { p->hot = 0 - 1; wk_redraw_all(); }
        return;
    }
    p = &go_open[l];
    k = go_hit(p, x, y);
    if (l < go_depth - 1 && k != p->hot && x > go_x) { go_x = x; return; }
    go_x = x;
    depth = go_depth;
    hot = p->hot;
    if (l < go_depth - 1 && k == hot) {
        // back on the row that opened the next: that one stays, what it opened goes
        go_depth = l + 2;
        if (go_open[l + 1].hot >= 0 || depth != go_depth) { go_open[l + 1].hot = 0 - 1; wk_redraw_all(); }
        return;
    }
    p->hot = k;
    go_depth = l + 1;
    if (k >= 0 && menu_items(p->menu)[k].opens) go_flyout(l, k);
    if (k != hot || depth != go_depth) wk_redraw_all();
}

static void start_pick(struct go_item *it) {
    if (it->kind > 0) launch(it->kind);
    else if (it->kind == GO_RUN) inputbox(0, "Run", "Program to run:", "", A_RUN);
    else if (it->kind == GO_OFF) running = 0;
    else if (it->kind == GO_CMD) {
        // with the hypervisor's machines running, they shut down first (machines.c);
        // while C4IX is being installed, it is asked to wait (installer.c)
        if ((ui_eq(it->cmd, "shutdown") || ui_eq(it->cmd, "reboot")) && (installer_before_power(it->cmd) || machines_before_power(it->cmd))) return;
        // Install C4IX... and Upgrade C4IX...: the graphical installer's window
        // (setup, the text one, is the same choices in a Terminal)
        // c4si is root's: a user's desktop asks for the administrator first (NR5b)
        if (ui_eq(it->cmd, "setup") || ui_eq(it->cmd, "setup -u")) { desk_admin_install(it->cmd[5] != 0); return; }
        run_command(it->cmd);
    }
}

// Shut Down or Restart (CMD "shutdown", "reboot") asked for by a window (the
// Packages window's new kernel): as Go's rows do it
void desk_power(char *cmd) {
    if (installer_before_power(cmd) || machines_before_power(cmd)) return;
    run_command(cmd);
}

// A press: as a move first (a touch has none before it), then a row that
// starts something does, a row that opens a menu has done, and anywhere else
// shuts the menu.
static void go_press(int x, int y) {
    struct go_item *it;
    int l, k;
    go_x = x;
    go_move(x, y);
    l = go_under(x, y);
    k = l < 0 ? 0 - 1 : go_hit(&go_open[l], x, y);
    it = k < 0 ? 0 : &menu_items(go_open[l].menu)[k];
    if (it && it->opens) return;
    go_depth = 0;
    wk_redraw_all();
    if (it) start_pick(it);
}

// ---- Alt+Tab: the windows, and the games it put in the background ------------------
//
// A game on the whole display goes to the background with Alt+Tab (the
// kernel parks it: include/display.h) and the desktop is back; its button
// on the taskbar, after the windows', brings it back, as Alt+Tab here does.
// Held Alt, each Tab steps on (Shift+Tab back) through the window in
// front, the parked games, the last parked first, and the other windows
// from the top down; a box in the middle names the one stepped to, and
// letting Alt go brings it to the front -- a window raised, a game given
// the display (DISP_RESUME). So one Alt+Tab is the way back to where you
// were. Esc lets it be.
enum { AT_MAX = 24, KEY_ALT = 18, AT_W = 360, AT_H = 64 };
static int at_on, at_sel, at_n;
static int at_ids[AT_MAX];         // a window's number, or minus a parked game's task id
static int resume_id;              // a game to give the display to, at the loop's next turn
static long tinfo[TASKINFO_WORDS];

static int n_parked() { int k; k = 0; while (udisplay(DISP_PARKED, k)) ++k; return k; }

// a task's name, from utaskinfo
static char *task_name(int id) {
    int i;
    i = 0;
    while (utaskinfo(i, tinfo)) { if (tinfo[0] == id) return (char *)(tinfo + 8); ++i; }
    return "game";
}
static int at_has(int id) {
    int k;
    k = 0;
    while (k < at_n) { if (at_ids[k] == id) return 1; ++k; }
    return 0;
}
static void at_add(int id) { if (at_n < AT_MAX && !at_has(id)) { at_ids[at_n] = id; ++at_n; } }
static void at_build() {
    struct win *w, *f;
    int k, id;
    at_n = 0;
    f = win_get(wk_focus());
    if (f && f->used && !f->dialog) at_add(f->id);
    k = 0;
    while ((id = udisplay(DISP_PARKED, k))) { at_add(0 - id); ++k; }
    w = f ? f->below : 0;
    while (w) { if (w->used && !w->dialog) at_add(w->id); w = w->below; }
    w = win_first();
    while (w) { if (w->used && !w->dialog) at_add(w->id); w = w->next; }
}
// the one stepped to, to the front
static void at_pick() {
    int v;
    at_on = 0;
    v = at_sel < at_n ? at_ids[at_sel] : 0;
    if (v > 0 && wk_alive(v)) wk_raise(v);
    else if (v < 0) resume_id = 0 - v;
    wk_redraw_all();
}
// its keys: 1 taken
static int at_key(int down, int code, int mods) {
    if (down && code == KEY_TAB && (mods & M_ALT) && !(mods & M_CTRL)) {
        if (!at_on) { at_build(); at_on = 1; at_sel = 0; }
        if (at_n) at_sel = (at_sel + ((mods & M_SHIFT) ? at_n - 1 : 1)) % at_n;
        wk_redraw_all();
        return 1;
    }
    if (!at_on) return 0;
    if (!down && code == KEY_ALT) { at_pick(); return 1; }
    if (down && code == KEY_ESC) { at_on = 0; wk_redraw_all(); }
    return 1;
}
// its box, over everything
static void draw_alttab() {
    int x, y, v, kind;
    char *name;
    struct win *w;
    if (!at_on || !at_n) return;
    x = (wk.sw - AT_W) / 2; y = (wk.sh - AT_H) / 2;
    gui_rect(x, y, AT_W, AT_H, C_FACE);
    d_bevel(x, y, AT_W, AT_H, B_RAISED);
    v = at_ids[at_sel];
    kind = ICON_TASKS; name = "";
    if (v > 0 && (w = win_get(v))) { kind = w->kind; name = w->title; }
    else if (v < 0) name = task_name(0 - v);
    d_icon(kind, x + 14, y + 14);
    d_text(x + 40, y + 14, C_DARK, F_BOLD, name);
    ui_num(tbuf, at_sel + 1);
    ui_cat(tbuf, " of ");
    ui_num(tbuf + ui_len(tbuf), at_n);
    ui_cat(tbuf, v < 0 ? ": in the background" : ": a window");
    d_text(x + 40, y + 36, C_SHADOW, F_SANS, tbuf);
}

// ---- the taskbar ----------------------------------------------------------------------

static int n_buttons() {
    struct win *w;
    int n;
    n = 0; w = win_first();
    while (w) { if (w->used && !w->dialog) ++n; w = w->next; }
    n = n + n_parked();
    return n;
}
static int button_w() { int n, w; n = n_buttons(); if (!n) return 150; w = (wk.sw - 64 - 178) / n - 4; return w > 150 ? 150 : w; }

// The CPU meter beside the tray: System Monitor's number (tasks_cpu_usage),
// taken every two seconds; a click opens System Monitor on Performance.
// The tray: the volume's speaker, then the clock, in one panel.
enum { CPU_W = 66, TRAY_W = 96 };
static int cpu_x() { return wk.sw - 170; }
static int tray_x() { return wk.sw - 4 - TRAY_W; }

// ---- the volume: the tray's speaker, and the popup it opens ---------------------------
//
// A slider (loud at the top, as Windows has it) and Mute, over the tray.
// Each change goes to the sound card at once; the choice is remembered
// when the popup closes, or when Mute is clicked.
enum { VOL_W = 76, VOL_H = 190, VOL_TOP = 34, VOL_LEN = 100 };
static int vol_x() { return wk.sw - 4 - VOL_W; }
static int vol_y() { return wk.sh - TASK_H - VOL_H; }

// the speaker, 16 by 16 at x, y: its waves by the volume, a red cross muted
static void speaker(int x, int y) {
    gui_rect(x + 1, y + 6, 4, 5, C_DARK);
    gui_rect(x + 5, y + 5, 2, 7, C_DARK);
    gui_rect(x + 7, y + 3, 2, 11, C_DARK);
    if (cur_mute) {
        gui_line(x + 11, y + 5, x + 15, y + 11, 0xd02020); gui_line(x + 11, y + 11, x + 15, y + 5, 0xd02020);
        gui_line(x + 12, y + 5, x + 16, y + 11, 0xd02020); gui_line(x + 12, y + 11, x + 16, y + 5, 0xd02020);
        return;
    }
    if (cur_vol > 0) gui_rect(x + 11, y + 6, 1, 5, C_DARK);
    if (cur_vol > 33) { gui_rect(x + 13, y + 4, 1, 9, C_DARK); gui_rect(x + 12, y + 3, 1, 1, C_DARK); gui_rect(x + 12, y + 13, 1, 1, C_DARK); }
    if (cur_vol > 66) { gui_rect(x + 15, y + 3, 1, 11, C_DARK); gui_rect(x + 14, y + 2, 1, 1, C_DARK); gui_rect(x + 14, y + 14, 1, 1, C_DARK); }
}

static void draw_volume() {
    int x, y, ty, k;
    x = vol_x(); y = vol_y();
    gui_rect(x, y, VOL_W, VOL_H, C_FACE);
    if (ui_style == S_FLAT) gui_recto(x, y, VOL_W, VOL_H, C_SHADOW); else d_bevel(x, y, VOL_W, VOL_H, B_RAISED);
    d_text(x + 16, y + 10, C_DARK, F_BOLD, "Volume");
    // the track, its marks, and the thumb where the volume is
    gui_rect(x + VOL_W / 2 - 2, y + VOL_TOP, 4, VOL_LEN, C_SHADOW);
    gui_rect(x + VOL_W / 2 - 1, y + VOL_TOP + 1, 2, VOL_LEN - 2, C_DARK);
    k = 0;
    while (k <= 10) { gui_rect(x + VOL_W / 2 + 14, y + VOL_TOP + k * VOL_LEN / 10, k % 5 ? 3 : 6, 1, C_SHADOW); ++k; }
    ty = y + VOL_TOP + (100 - cur_vol) * VOL_LEN / 100 - 5;
    gui_rect(x + VOL_W / 2 - 11, ty, 22, 10, ui_style == S_FLAT ? C_TITLE : C_FACE);
    if (ui_style != S_FLAT) d_bevel(x + VOL_W / 2 - 11, ty, 22, 10, B_RAISED);
    ui_num(tbuf, cur_vol);
    ui_cat(tbuf, "%");
    d_text(x + VOL_W / 2 - ui_len(tbuf) * 3, y + VOL_TOP + VOL_LEN + 8, C_DARK, F_SANS, tbuf);
    // Mute: a check box
    k = y + VOL_H - 26;
    gui_rect(x + 12, k, 13, 13, C_WHITE);
    if (ui_style == S_FLAT) gui_recto(x + 12, k, 13, 13, C_SHADOW); else d_bevel(x + 12, k, 13, 13, B_SUNKEN);
    if (cur_mute) {
        gui_line(x + 15, k + 6, x + 17, k + 9, C_DARK); gui_line(x + 17, k + 9, x + 22, k + 3, C_DARK);
        gui_line(x + 15, k + 7, x + 17, k + 10, C_DARK); gui_line(x + 17, k + 10, x + 22, k + 4, C_DARK);
    }
    d_text(x + 31, k, C_DARK, F_SANS, "Mute");
}

// the volume for a point on the slider
static void vol_slide(int y) {
    int v;
    v = 100 - (y - vol_y() - VOL_TOP) * 100 / VOL_LEN;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v != cur_vol) { cur_vol = v; volume_apply(); wk_redraw_all(); }
}

static void vol_close() {
    vol_open = 0; vol_drag = 0;
    theme_save();
    wk_redraw_all();
}

static void draw_taskbar() {
    int k, i, bx, bw, secs, h, m, f, ty;
    char *p;
    struct win *w;
    ty = wk.sh - TASK_H;
    gui_rect(0, ty, wk.sw, TASK_H, C_FACE);
    gui_rect(0, ty + (ui_style == S_FLAT ? 0 : 1), wk.sw, 1, ui_style == S_FLAT ? C_SHADOW : C_LIGHT);
    gui_rect(2, ty + 4, 56, 22, ui_style == S_FLAT && go_depth ? C_LIGHT : C_FACE);
    if (ui_style != S_FLAT || go_depth) d_bevel(2, ty + 4, 56, 22, go_depth ? B_PRESSED : B_RAISED);
    // C4IX's mark: a cake (C4IX, C4KE -- cakes), its candle lit
    k = ty + 4;
    gui_rect(8, k + 13, 15, 6, 0x8b5a2b);
    gui_rect(8, k + 10, 15, 3, 0xf0a0c8); gui_rect(10, k + 13, 2, 2, 0xf0a0c8); gui_rect(17, k + 13, 2, 3, 0xf0a0c8);
    gui_rect(15, k + 4, 2, 6, 0xf4f4f4); gui_rect(15, k + 1, 2, 3, 0xffb020);
    d_text(28, ty + 9, C_DARK, F_BOLD, "Go");
    f = wk_focus();
    bw = button_w();
    k = 0; w = win_first();
    while (w) {
        i = w->id;
        if (w->used && !w->dialog) {
            bx = 64 + k * (bw + 4);
            if (ui_style == S_FLAT) {
                gui_rect(bx, ty + 4, bw, 22, i == f ? C_LIGHT : C_FACE);
                if (i == f) gui_rect(bx, ty + 24, bw, 2, C_TITLE);
            } else {
                gui_rect(bx, ty + 4, bw, 22, i == f ? 0xe0e0e0 : C_FACE);
                d_bevel(bx, ty + 4, bw, 22, i == f ? B_PRESSED : B_RAISED);
            }
            d_icon(w->kind, bx + 4, ty + 7);
            wk_clip_screen(bx + 22, ty + 4, bw - 26, 22);
            d_text(bx + 24, ty + 9, C_DARK, i == f ? F_BOLD : F_SANS, w->title);
            wk_noclip();
            ++k;
        }
        w = w->next;
    }
    // the parked games: a button each, its task's name
    i = 0;
    while ((f = udisplay(DISP_PARKED, i))) {
        bx = 64 + k * (bw + 4);
        gui_rect(bx, ty + 4, bw, 22, C_FACE);
        if (ui_style != S_FLAT) d_bevel(bx, ty + 4, bw, 22, B_RAISED);
        d_icon(ICON_TASKS, bx + 4, ty + 7);
        wk_clip_screen(bx + 22, ty + 4, bw - 26, 22);
        d_text(bx + 24, ty + 9, C_SHADOW, F_SANS, task_name(f));
        wk_noclip();
        ++k; ++i;
    }
    gui_rect(cpu_x(), ty + 4, CPU_W, 22, C_FACE);
    if (ui_style != S_FLAT) d_bevel(cpu_x(), ty + 4, CPU_W, 22, B_SUNKEN);
    gui_rect(cpu_x() + 5, ty + 8, 8, 14, 0x000000);
    h = (cpu_shown * 14 + 50) / 100;
    if (h > 0) gui_rect(cpu_x() + 5, ty + 22 - h, 8, h, 0x00e000);
    ui_cpy(tbuf, "CPU ");
    ui_num(tbuf + 4, cpu_shown);
    ui_cat(tbuf, "%");
    d_text(cpu_x() + 17, ty + 9, C_DARK, F_SANS, tbuf);
    gui_rect(tray_x(), ty + 4, TRAY_W, 22, C_FACE);
    if (ui_style != S_FLAT) d_bevel(tray_x(), ty + 4, TRAY_W, 22, B_SUNKEN);
    if (vol_open && ui_style == S_FLAT) gui_rect(tray_x() + 1, ty + 5, 24, 20, C_LIGHT);
    speaker(tray_x() + 5, ty + 7);
    secs = gui_clock();
    h = secs / 3600; m = (secs / 60) % 60;
    p = tbuf;
    if (h % 12 == 0) { *p = '1'; ++p; *p = '2'; ++p; }
    else { if (h % 12 >= 10) { *p = '1'; ++p; } *p = '0' + (h % 12) % 10; ++p; }
    *p = ':'; ++p; *p = '0' + m / 10; ++p; *p = '0' + m % 10; ++p;
    *p = ' '; ++p; *p = h < 12 ? 'A' : 'P'; ++p; *p = 'M'; ++p; *p = 0;
    d_text(tray_x() + 32, ty + 9, C_DARK, F_SANS, tbuf);
}

// over the windows: the taskbar, and the Go menu while it is open
static void front() {
    // a window on the whole screen (an app window's WA_FULL) has it all
    if (wk_fullscreen_top()) { draw_alttab(); return; }
    if (wk_in_damage(0, wk.sh - TASK_H, wk.sw, TASK_H)) draw_taskbar();
    if (go_depth) draw_start();
    if (vol_open) draw_volume();
    draw_alttab();
}

static int popup() { return go_depth || vol_open; }
// something of the shell's over that part of the screen (appwin.c's present at once)
int desk_covered(int x, int y, int w, int h) {
    if (desk_aside || saver_active() || go_depth || vol_open || at_on) return 1;
    if (!wk_fullscreen_top() && y + h > wk.sh - TASK_H) return 1;
    return 0;
}

// ---- input the shell takes before the windows, and where there are none ----

static int mouse_front(int ev, int x, int y, int b) {
    int k, bw, ty, n, id;
    struct win *w;
    if (wk_fullscreen_top() && !go_depth && !vol_open) return 0;
    ty = wk.sh - TASK_H;
    if (vol_open) {
        if (ev == E_MOVE) {
            if (vol_drag && (b & 1)) vol_slide(y);
            else vol_drag = 0;
            return 1;
        }
        if (ev != E_DOWN) return 0;
        if (ui_hit(x, y, vol_x() + VOL_W / 2 - 12, vol_y() + VOL_TOP - 6, 24, VOL_LEN + 12)) { vol_drag = 1; vol_slide(y); return 1; }
        if (ui_hit(x, y, vol_x() + 8, vol_y() + VOL_H - 30, VOL_W - 12, 20)) {
            cur_mute = !cur_mute; volume_apply(); theme_save(); wk_redraw_all();
            return 1;
        }
        if (ui_hit(x, y, vol_x(), vol_y(), VOL_W, VOL_H)) return 1;
        // elsewhere, the speaker too: the popup closes, and the click goes no further
        vol_close();
        return 1;
    }
    if (ev == E_MOVE) {
        if (!go_depth) return 0;
        go_move(x, y);
        return 1;
    }
    if (ev != E_DOWN) return 0;
    if (go_depth) { go_press(x, y); return 1; }
    if (y < ty) return 0;
    if (wk_modal()) return 1;
    if (ui_hit(x, y, 2, ty + 4, 56, 22)) { go_start(); wk_redraw_all(); return 1; }
    if (ui_hit(x, y, cpu_x(), ty + 4, CPU_W, 22)) { tasks_open_perf(); wk_redraw_all(); return 1; }
    if (ui_hit(x, y, tray_x(), ty + 4, 26, 22)) { vol_open = 1; vol_drag = 0; wk_redraw_all(); return 1; }
    bw = button_w();
    k = 0; w = win_first();
    while (w) {
        if (w->used && !w->dialog) {
            if (ui_hit(x, y, 64 + k * (bw + 4), ty + 4, bw, 22)) {
                if (w->id == wk_focus()) w->min = 1;
                else wk_raise(w->id);
                wk_redraw_all();
                return 1;
            }
            ++k;
        }
        w = w->next;
    }
    // a parked game's: the display its again
    n = 0;
    while ((id = udisplay(DISP_PARKED, n))) {
        if (ui_hit(x, y, 64 + k * (bw + 4), ty + 4, bw, 22)) { resume_id = id; return 1; }
        ++k; ++n;
    }
    return 1;
}

// the desktop icons: a double click opens
static void mouse_desk(int ev, int x, int y, int b) {
    int k, i, t;
    if (ev != E_DOWN) return;
    t = now_ms();
    k = 0 - 1;
    i = 0;
    while (i < n_icons) { if (ui_hit(x, y, icon_x(i) + 14, icon_y(i) - 2, 56, 64)) k = i; ++i; }
    if (k >= 0 && k == icon_k && t - icon_t < 500) {
        if (icon_kinds[k] == 0) files_open("/");
        else if (icon_kinds[k] == K_INSTALL) desk_admin_install(0);       // the graphical installer (installer.c)
        else if (icon_kinds[k] == K_GAMES) machines_games();        // a 32-bit C4DOS, in Machines' view (vm games)
        else launch(icon_kinds[k]);
        icon_k = 0 - 1;
    } else { icon_k = k; icon_t = t; }
}

static int key(int down, int code, int ch, int mods) {
    icon_k = 0 - 1;
    if (at_key(down, code, mods)) return 1;
    // Ctrl+Shift+Esc: System Monitor, from anywhere
    if (code == KEY_ESC && (mods & M_CTRL) && (mods & M_SHIFT)) { tasks_open(); return 1; }
    if (go_depth && code == KEY_ESC) { go_depth = 0; wk_redraw_all(); return 1; }
    if (vol_open && code == KEY_ESC) { vol_close(); return 1; }
    return 0;
}

// a key let go: Alt, ending an Alt+Tab
static int keyup(int code, int ch, int mods) { return at_key(0, code, mods); }

static int pointer(int x, int y) { return go_depth || vol_open || y >= wk.sh - TASK_H ? PTR_ARROW : 0 - 1; }

// a dialog no window asked: Run
static void answer(int dialog, int yes) {
    if (dialog == A_RUN && yes && dialog_text()[0]) run_command(dialog_text());
    if (dialog == A_ADMIN) admin_answer(yes);
}

// the screen changed size: the taskbar along its new bottom, and the picture stretched again
static void resized() {
    go_depth = 0;
    wk_set_area(0, 0, wk.sw, wk.sh - TASK_H);
    wall_resize();
}

static struct wk_shell shell = {
    .desktop = desktop, .front = front, .popup = popup, .mouse_front = mouse_front,
    .mouse_desk = mouse_desk, .key = key, .pointer = pointer, .answer = answer, .resized = resized,
    .keyup = keyup
};

// ---- starting and stopping ------------------------------------------------------------

// What changed since boot, kept (persist save) before the machine stops:
// the page keeps it, and the next boot lays it back. Where there is no
// drive to keep it on, persist says so on the console and nothing waits.
static void save_files() {
    char *av[3];
    int pid;
    gui_clear(C_DARK);
    gui_text2(wk.sw / 2 - 120, wk.sh / 2 - 20, 0xffffff, 22, F_BOLD, 0, "Saving your files...", 0 - 1);
    gui_show();
    av[0] = "persist"; av[1] = "save"; av[2] = 0;
    if ((pid = spawn("/bin/persist", 2, av)) > 0) uwait(pid);
}

static void shutdown_screen() {
    gui_clear(C_DARK);
    gui_text2(wk.sw / 2 - 200, wk.sh / 2 - 20, 0xff8c1a, 22, F_BOLD, 0, "C4IX has stopped. You can close this page.", 0 - 1);
    gui_show();
}

// The ring's command half takes the largest frame the desktop sends, one
// of the picture's tiles (wall.c): an eighth of the screen each way, 128x96
// at 1024x768, 48 KB. A frame longer than half of it is placed only when
// the ring's head happens to allow (gui_frame), so the half is 128 KB --
// or, where the screen has larger modes (c4pc: 1920x1200's tile is 144 KB,
// 2560x1600's 250 KB), twice the largest one's tile, and some (ring_size).
// GUI_M_REL: the mouse's motion while it is locked to the display, which
// only a canvas that asked for it (window.h's L) has it be (term.c)
enum { RING = 262144, EVENTS = GUI_M_MOVE | GUI_M_BUTTONS | GUI_M_KEYS | GUI_M_WHEEL | GUI_M_WINDOW | GUI_M_REL };
static int ring;                   // the display's ring, in bytes (ring_size)
// its command half, in words: what one frame -- a picture's tile -- may take (wall.c)
int desk_ring_words() { return ring / 2 / sizeof(long) - 3; }
static int ring_size() {
    int i, t, n;
    n = RING;
    i = 0;
    while (i < n_sizes) {
        t = 2 * ((size_w[i] + 7) / 8) * ((size_h[i] + 7) / 8) * sizeof(long) + 65536;
        if (t > n) n = (t + 4095) & ~4095;
        ++i;
    }
    return n;
}

// The display lets the mouse go, and the kit draws its pointer again
void desk_unlock() { gui_cursor(GUI_PTR_ARROW); wk_repoint(); }

// ---- the graphical login (plan-nonroot.md NR4) -------------------------------
// desktop --greeter, run by /bin/session -g as the greeter user (never root):
// the display shows a login box and nothing else -- no Go menu, no icons, no
// Terminal, none of the desktop's windows. It holds nothing worth taking: it
// cannot read /etc/shadow, and only asks. A name and password go up its
// standard output to session ("try NAME", then the password's line), which
// checks them as root (cryptpw, /etc/shadow), logs the try, holds the
// waits after wrong ones, and answers down its standard input: "ok" (the box
// ends, and session runs NAME's desktop) or "no WHY", shown. Shut Down and
// Restart are asked of session too. The password is wiped once sent.
enum { G_W = 440, G_H = 250, G_NAME = 33, G_PW = 128, G_F_NAME = 0, G_F_PW = 1 };
struct login { char name[G_NAME]; char pw[G_PW]; int cn, cp, focus, fails, wait_until; char msg[128]; };
static int greeter_rc;
static char g_host[64], g_hn[48];
static char g_people[200];

// field K of a ':' line, into OUT (N)
static void g_field(char *l, int k, char *out, int n) {
    int i;
    while (k > 0 && *l) { if (*l == ':') --k; ++l; }
    i = 0;
    while (*l && *l != ':' && i < n - 1) out[i++] = *l++;
    out[i] = 0;
}
// NAME and PW asked of session: 1 if they log in; else WHY (128) says why not
static int g_ask(char *name, char *pw, char *why) {
    char a[128], c;
    int k;
    write(1, "try ", 4);
    write(1, name, ui_len(name));
    write(1, "\n", 1);
    write(1, pw, ui_len(pw));
    write(1, "\n", 1);
    k = 0;
    while (uread(0, &c, 1) == 1 && c != 10) if (k < 127) a[k++] = c;
    a[k] = 0;
    if (ui_eq(a, "ok")) return 1;
    ui_cpy(why, k > 3 && a[0] == 'n' && a[1] == 'o' && a[2] == ' ' ? a + 3 : "The login is not answering.");
    return 0;
}

static void g_try(int w, struct login *l) {
    char why[128];
    if (wk_now() - l->wait_until < 0) { ui_cpy(l->msg, "Wait a moment, then try again."); return; }
    if (!l->name[0]) { ui_cpy(l->msg, "Type your name."); l->focus = G_F_NAME; return; }
    if (g_ask(l->name, l->pw, why)) {
        memset(l->pw, 0, G_PW);
        greeter_rc = 0;
        running = 0;
        return;
    }
    memset(l->pw, 0, G_PW);
    l->cp = 0;
    ui_cpy(l->msg, why);
    if (!(why[0] == 'W' && why[1] == 'a' && why[2] == 'i' && why[3] == 't')) {
        // 2 s, and 3 s more for each wrong one in a row after it (as session holds them)
        l->wait_until = wk_now() + 2000 + 3000 * l->fails;
        ++l->fails;
    }
    l->focus = l->name[0] ? G_F_PW : G_F_NAME;
}

// Shut Down and Restart: asked of session, root's
static void g_power(char *cmd) {
    write(1, "power ", 6);
    write(1, cmd, ui_len(cmd));
    write(1, "\n", 1);
}

static void login_draw(int w, int cw, int ch, int focused) {
    struct login *l;
    char stars[G_PW];
    int k;
    l = (struct login *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    d_text(20, 16, C_DARK, F_BOLD, g_host);
    d_text(20, 52, C_DARK, F_SANS, "Name:");
    ui_field(110, 48, 300, l->name, l->cn, l->focus == G_F_NAME);
    d_text(20, 86, C_DARK, F_SANS, "Password:");
    k = 0;
    while (l->pw[k] && k < G_PW - 1) { stars[k] = '*'; ++k; }
    stars[k] = 0;
    ui_field(110, 82, 300, stars, l->cp, l->focus == G_F_PW);
    if (g_people[0]) d_text(20, 118, C_DARK, F_SANS, g_people);
    if (l->msg[0]) d_text(20, 142, 0xc02020, F_SANS, l->msg);
    ui_button(20, ch - 44, 100, 28, "Log In", 0, 1);
    ui_button(cw - 230, ch - 44, 100, 28, "Restart", 0, 0);
    ui_button(cw - 120, ch - 44, 100, 28, "Shut Down", 0, 0);
}
static void login_mouse(int w, int ev, int x, int y, int button) {
    struct login *l;
    int cw, ch;
    if (ev != E_DOWN) return;
    l = (struct login *)wk_state(w);
    wk_size(w, &cw, &ch);
    if (ui_hit(x, y, 110, 48, 300, 22)) l->focus = G_F_NAME;
    else if (ui_hit(x, y, 110, 82, 300, 22)) l->focus = G_F_PW;
    else if (ui_hit(x, y, 20, ch - 44, 100, 28)) g_try(w, l);
    else if (ui_hit(x, y, cw - 230, ch - 44, 100, 28)) g_power("reboot");
    else if (ui_hit(x, y, cw - 120, ch - 44, 100, 28)) g_power("shutdown");
    wk_invalidate(w, 0, 0, 0, 0);
}
static void login_key(int w, int down, int code, int ch, int mods) {
    struct login *l;
    if (!down) return;
    l = (struct login *)wk_state(w);
    if (code == KEY_TAB) l->focus = l->focus == G_F_NAME ? G_F_PW : G_F_NAME;
    else if (code == KEY_ENTER) {
        if (l->focus == G_F_NAME && l->name[0]) l->focus = G_F_PW;
        else g_try(w, l);
    } else if (l->focus == G_F_NAME) {
        // a name as adduser takes it: a-z, 0-9, _ and - (and editing keys)
        if (ch > 32 && !((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) return;
        ui_field_key(l->name, G_NAME - 1, &l->cn, code, ch, mods);
        l->msg[0] = 0;
    } else {
        ui_field_key(l->pw, G_PW - 1, &l->cp, code, ch, mods);
        l->msg[0] = 0;
    }
    wk_invalidate(w, 0, 0, 0, 0);
}
static int login_close(int w) { return 0; }   // the box stays: nothing behind it is anyone's
static void login_timer(int w, int id) { wk_invalidate(w, 0, 0, 0, 0); }
static void login_open(int w, char *arg) { wk_timer(w, 1, 1000); }
static struct wk_class login_class = {
    .kind = 0, .open = login_open, .draw = login_draw, .mouse = login_mouse, .key = login_key,
    .close = login_close, .timer = login_timer
};

// the greeter's own shell: the desktop's colour under the box, and nothing
// it would answer to (no menu, no keys of its own, no icons)
static void g_desktop(int x, int y, int w, int h) { d_rect(x, y, w, h, C_DESK); }
static void g_front() { }
static int g_popup() { return 0; }
static int g_mouse_front(int ev, int x, int y, int button) { return 0; }
static void g_mouse_desk(int ev, int x, int y, int button) { }
static int g_key(int down, int code, int ch, int mods) { return 0; }
static int g_pointer(int x, int y) { return 0 - 1; }
static void g_answer(int dialog, int result) { }
static void g_resized() { wk_set_area(0, 0, wk.sw, wk.sh); wk_redraw_all(); }
static int g_keyup(int code, int ch, int mods) { return 0; }
static struct wk_shell greeter_shell = {
    .desktop = g_desktop, .front = g_front, .popup = g_popup, .mouse_front = g_mouse_front,
    .mouse_desk = g_mouse_desk, .key = g_key, .pointer = g_pointer, .answer = g_answer, .resized = g_resized,
    .keyup = g_keyup
};

// the people who may log in, as a hint under the fields: uid 1000 up with a shell
static void g_people_load() {
    char *buf, *p, f[64], sh[128];
    int n, k;
    g_people[0] = 0;
    if (!(buf = wk_alloc(16385))) return;
    if ((n = uslurp("/etc/passwd", buf, 16384)) > 0) {
        buf[n] = 0;
        p = buf;
        while (*p) {
            g_field(p, 2, f, 64);
            k = uatoi(f);
            g_field(p, 6, sh, 128);
            if (k >= 1000 && k < 65534 && sh[0] && !ui_eq(sh, "/bin/false")) {
                g_field(p, 0, f, 64);
                if (ui_len(g_people) + ui_len(f) + 3 < 190) {
                    ui_cat(g_people, g_people[0] ? ", " : "People here: ");
                    ui_cat(g_people, f);
                }
            }
            while (*p && *p != 10) ++p;
            if (*p) ++p;
        }
    }
    wk_free(buf);
}

static int greeter_main() {
    long *region;
    int ev[4], k, w;
    greeter_rc = 1;
    if (!ugeteuid()) { printf("desktop --greeter: not as root: session -g runs it as the greeter\n"); return 1; }
    if (!gui_present()) { printf("desktop: not fitted\n"); return 1; }
    if (!udisplay_take(0)) { printf("desktop --greeter: a program has the display\n"); return 1; }
    theme_init();
    sizes_init();
    ring = ring_size();
    if (!(region = (long *)ualloc(ring))) { printf("desktop --greeter: no memory for the display's ring\n"); udisplay_give(); return 1; }
    theme_apply();
    ui_cpy(cfg_dir, "/etc");           // the machine's look (/etc/desktop.cfg), not the greeter's own
    theme_load();
    if (!gui_attach(region, ring, size_w[cur_size], size_h[cur_size])) { printf("desktop --greeter: the display refused the ring\n"); udisplay_give(); return 1; }
    gui_events(EVENTS);
    mode_apply();
    wk_init(&greeter_shell);
    wk_set_area(0, 0, wk.sw, wk.sh);
    k = uslurp("/etc/hostname", g_hn, 40);
    if (k < 0) k = 0;
    g_hn[k] = 0;
    k = 0; while (g_hn[k]) { if (g_hn[k] == 10 || g_hn[k] == 13) g_hn[k] = 0; else ++k; }
    ui_cpy(g_host, "Log in to ");
    ui_cat(g_host, g_hn[0] ? g_hn : "C4IX");
    g_people_load();
    login_class.size = sizeof(struct login);
    if ((w = wk_open(&login_class, "C4IX", G_W, G_H, WK_FIXED + WK_CENTER, 0)) < 0) { gui_detach(); udisplay_give(); return 1; }
    running = 1;
    wk_redraw_all();
    while (running) {
        while (gui_poll(ev)) wk_event(ev);
        wk_tick();
        if (wk_dirty()) { wk_redraw(0); wk_drawn(); }
        if (!running) break;
        k = wk_next_timer();
        if (k < 0 || k > 1000) k = 1000;
        if (k < 1) k = 1;
        uevwait(k, gui_events_ring(), !wk_dirty());
    }
    wk_close_all();
    gui_detach();
    udisplay_give();
    return greeter_rc;
}

int main(int argc, char **argv) {
    long *region;
    int k, busy, secs, clock_min, last_tick, last_draw, input, start_ms, second_draw;
    int last_input, last_frame, aside, aside_at, aside_seen, ev[4];
    int inst, inst_up, inst_dry;
    char *inst_keys, *inst_repo, *inst_ca;

    // desktop --install [-u] [-n] [-k KEYS] [-r URL] [-c CA]: the graphical
    // installer open at once, in place of a Terminal (the CD's "Install
    // C4IX (graphical)" entry); -u an upgrade, -n a dry run, -k keys typed
    // into it and the desktop ended when it closes (test-c4pc-install), -r
    // and -c the repository and its CA, as setup's (test-c4si-net)
    inst = 0; inst_up = 0; inst_dry = 0; inst_keys = 0; inst_repo = 0; inst_ca = 0;
    // desktop --greeter: the graphical login and nothing else (NR4, above)
    if (argc == 2 && ui_eq(argv[1], "--greeter")) return greeter_main();
    k = 1;
    while (k < argc) {
        if (ui_eq(argv[k], "--install")) inst = 1;
        else if (ui_eq(argv[k], "-u")) inst_up = 1;
        else if (ui_eq(argv[k], "-n")) inst_dry = 1;
        else if (ui_eq(argv[k], "-k") && k + 1 < argc) { ++k; inst_keys = argv[k]; }
        else if (ui_eq(argv[k], "-r") && k + 1 < argc) { ++k; inst_repo = argv[k]; }
        else if (ui_eq(argv[k], "-c") && k + 1 < argc) { ++k; inst_ca = argv[k]; }
        else { printf("usage: desktop [--install [-u] [-n] [-k KEYS] [-r REPO-URL] [-c CA-FILE]] | desktop --greeter\n"); return 1; }
        ++k;
    }

    if (!gui_present()) { printf("desktop: not fitted\n"); return 0; }
    // Run in the background (init --desktop has the console's shell run
    // "desktop &"), the desktop's stdin is a pipe that has ended: sh.c
    // gives a background job no input. The desktop never reads it, but
    // its sleep (SYS_EVWAIT, below) wakes for every pipe it reads, and one
    // at its end is always ready, so the desktop would never sleep. Its
    // stdin becomes its stdout, which is no pipe it reads. Fd 0 stays
    // open: the Terminals' spawns (term.c, start) save and put back 0.
    if (uavail(STDIN) < 0) udup2(STDOUT, STDIN);
    // the display, from the kernel, giving way to a game that asks for it
    // (include/display.h, and "aside" below)
    if (!udisplay_take(DISP_YIELDS)) {
        // the screen is the seat's user's and root's (plan-users.md U3)
        printf(ugeteuid() ? "desktop: the screen is another user's\n" : "desktop: a program has the display\n");
        return 1;
    }
    theme_init();
    sizes_init();                      // the screen's modes, where it has them
    ring = ring_size();
    if (!(region = (long *)ualloc(ring))) { printf("desktop: no memory for the display's ring\n"); udisplay_give(); return 1; }
    vmw_clip_init();                   // the host's clipboard, under VMware
    theme_apply();                     // the default scheme, unless the file names one
    desk_cfg_init();                   // whose settings: root's /etc, a user's ~/.config/c4ix
    theme_load();
    // at the size Settings chose: 800x600 unless the file names another
    if (!gui_attach(region, ring, size_w[cur_size], size_h[cur_size])) { printf("desktop: the display refused the ring\n"); udisplay_give(); return 1; }
    // GUI_M_WINDOW too: a resize or a focus change from the page means the
    // canvas may have been cleared, and the scene is drawn again
    gui_events(EVENTS);
    mode_apply();
    volume_apply();
    n_start = sizeof(start_items) / sizeof(start_items[0]);
    // Machines on the desktop where the hypervisor is; Install C4IX, on the
    // desktop and in Go, only booted from c4pc's disc; Upgrade C4IX, in Go,
    // only where hd0 has a partition 1 to upgrade too
    n_icons = N_ICONS - 3;
    if (__c4_info() & C4I_HV_BIT) ++n_icons;
    else { icon_labels[N_ICONS - 3] = icon_labels[N_ICONS - 2]; icon_kinds[N_ICONS - 3] = icon_kinds[N_ICONS - 2]; }
    if (machines_games_ok()) ++n_icons;
    else { icon_labels[n_icons] = icon_labels[N_ICONS - 1]; icon_kinds[n_icons] = icon_kinds[N_ICONS - 1]; }
    if (installable()) ++n_icons;
    else go_drop("setup");
    if (!upgradable()) go_drop("setup -u");
    start_games();
    // the kit's Notepad, as this desktop has always called it
    notepad_name = "Text Editor";
    notepad_about = "Text Editor for C4IX: edits text in the RAM filesystem.";
    notepad_home = "/";
    notepad_untitled = "/tmp/untitled.txt";
    notepad_filebox = 1;
    notepad_filter = "All Files (*)|*|Text Documents (*.txt)|*.txt|C Source (*.c;*.h)|*.c;*.h";
    // its Format menu's choices, kept beside the desktop's and the IDE's
    desk_cfg(notepad_path, "notepad.cfg");
    notepad_cfg = notepad_path;
    umkdir("/etc");
    wk_init(&shell);
    wall_pick();                       // the picture for this desktop and screen (wall.c)
    icon_k = 0 - 1;
    // a session's desktop (/bin/session, NR3): Exit Desktop is Log Out
    if (desk_env("C4IX_SESSION")) {
        int gi;
        gi = 0;
        while (gi < (int)(sizeof start_items / sizeof start_items[0])) { if (start_items[gi].kind == GO_OFF) start_items[gi].label = "Log Out"; ++gi; }
        printf("desktop: running on the display, %s's. Go > Log Out ends the session.\n", desk_env("USER") ? desk_env("USER") : "a user");
    } else
    printf("desktop: running on the display. Go > Exit Desktop to come back here.\n");

    if (inst) { installer_repo(inst_repo, inst_ca); installer_start(inst_up, inst_dry, inst_keys); }
    else term_open(0);
    // the hypervisor's control C4IX: its System Monitor and Machines, at once
    if (__c4_info() & C4I_HV_BIT) { launch(K_TASKS); machines_open(); }
    running = 1; wk_redraw_all();
    clock_min = 0 - 1; last_tick = 0; last_draw = 0;
    start_ms = now_ms(); second_draw = 0;
    last_input = __time(); last_frame = 0;
    aside = 0; aside_at = 0; aside_seen = 0;
    while (running) {
        busy = 0; input = 0;
        // A game asks for the whole display (wolf3d, include/display.h): give
        // way, between frames, and stand aside until it has gone -- reading
        // the terminals' pipes, so their programs run on, but drawing
        // nothing and reading no events, which go to the game. Then the
        // display again, at the desktop's size, and the whole scene drawn on it.
        // A game Alt+Tab put in the background, asked for (its button, Alt+Tab
        // here): it has the display again, and the desktop stands aside as below
        if (!aside && resume_id) { k = resume_id; resume_id = 0; at_on = 0; if (udisplay(DISP_RESUME, k)) aside = 1; }
        if (!aside && udisplay(DISP_STATE, 0) == 1 && udisplay(DISP_YIELD, 0)) aside = 1;
        // Standing aside, on the kernel's log with who has the display, and
        // when it comes back (dmesg). A watchdog: aside for 10 s with nobody
        // having the display, or a task that is gone (it died without the
        // kernel handing the display back), and the desktop takes it back,
        // said on the log too -- rather than drawing nothing for ever, as the
        // control on Cyron did twice (vm0-frozen-1229, -1231)
        if (aside && !desk_aside) { aside_at = __time(); aside_seen = aside_at; udisplay(DISP_NOTE, 1); }
        desk_aside = aside;
        if (aside) {
            if (udisplay(DISP_STATE, 0) == 2) {
                k = 1;
                if (__time() - aside_seen >= 1000) {
                    aside_seen = __time();
                    if (__time() - aside_at >= 10000 && (!udisplay(DISP_INFO, 0) || !udisplay(DISP_INFO, 5))) {
                        printf("desktop: aside %d s, and no live task has the display (holder %d): taking it back\n",
                               (__time() - aside_at) / 1000, udisplay(DISP_INFO, 0));
                        if (udisplay(DISP_RECLAIM, 0) == 1) k = 0;
                    }
                }
                if (k) {
                    wk_tick();
                    app_tick();                // (their presents read at once: nothing is shown)
                    uevwait(100, 0, 1);
                    continue;
                }
            }
            aside = 0; desk_aside = 0;
            udisplay(DISP_NOTE, 0);
            gui_attach(region, ring, wk.sw, wk.sh);
            gui_events(EVENTS);
            gui_cursor(saver_active() ? GUI_PTR_NONE : GUI_PTR_ARROW);
            wk_repoint();
            wk.mods = 0;
            last_input = __time();
            wk_redraw_all();
        }
        while (gui_poll(ev)) {
            busy = 1; input = 1;
            last_input = __time();
            // a screen saver running: the first key or movement ends it, and
            // goes no further (except while a Preview's click is let go)
            if (saver_active()) {
                if (ev[0] == GUI_EV_RESIZE) { wk_event(ev); continue; }
                if (__time() - saver_grace < 0) continue;
                if (ev[0] == GUI_EV_FOCUS) continue;
                saver_stop();
                gui_cursor(GUI_PTR_ARROW);
                wk_repoint();
                wk_redraw_all();
                continue;
            }
            // the mouse locked to a canvas: its motion and buttons the program's
            if (term_lock_event(ev)) continue;
            wk_event(ev);
        }
        // the first frame, once more half a second in, in case the page was
        // not yet showing the display when it came
        if (!second_draw && now_ms() - start_ms >= 500) { second_draw = 1; wk_redraw_all(); }
        // the windows closed meanwhile freed; the terminals' pipes read; the timers due
        wk_tick();
        app_tick();
        term_lock_tick();
        // the CPU meter, every other MACHINE second, and a redraw only when
        // it moved: machine time is what its numbers count (cpustat's ms)
        // and what the desktop sleeps on. Host time runs at another rate
        // whenever the machine is not paced to it.
        if (__time() - last_tick >= 1000) {
            last_tick = __time();
            cpu_n = cpu_n + 1;
            if (cpu_n >= 2) {
                cpu_n = 0;
                k = tasks_cpu_usage();
                if (k != cpu_shown) { cpu_shown = k; wk_dirty_rect(0, wk.sh - TASK_H, wk.sw, TASK_H); }
            }
        }
        secs = gui_clock() / 60;
        if (secs != clock_min) { clock_min = secs; wk_dirty_rect(0, wk.sh - TASK_H, wk.sw, TASK_H); }
        // The screen saver: after cur_wait minutes with no input, and then
        // a frame every SAVER_MS in place of the desktop's own drawing
        if (!saver_active() && cur_saver && __time() - last_input >= cur_wait * 60000) {
            saver_start(cur_saver);
            gui_cursor(GUI_PTR_NONE);
        }
        if (saver_active()) {
            if (__time() - last_frame >= SAVER_MS) {
                saver_frame();
                gui_show();
                last_frame = __time();
            }
            k = SAVER_MS - (__time() - last_frame);
            if (k < 1) k = 1;
            uevwait(k, gui_events_ring(), 0);
            continue;
        }
        // A redraw: the whole scene, or what is damaged. Input gets one at
        // once; a program pouring out text (raycast, top) gets at most one
        // every 25 ms -- it can print far faster than a person can read.
        // A game's frame gets one at once too: it sends the next only when
        // told this one was drawn (wk_drawn), so it cannot flood the
        // desktop, and held back it would be held to 40 frames a second.
        if (wk_dirty() && (input || frame_waiting || __time() - last_draw >= 25)) {
            frame_waiting = 0;
            wk_redraw(0);
            last_draw = __time();
            wk_drawn();                // the frames just shown have been read: their programs may draw again
            busy = 1;
        }
        // Nothing to do: sleep until there is. That is an event (a key, the
        // mouse), output on a terminal's pipe, or the next thing due -- a
        // redraw held back by the 25 ms above, a window's timer, the meter
        // -- and the kernel watches for the first two itself (SYS_EVWAIT).
        // While a redraw is held back the pipes are not watched: a program
        // pouring out text would wake it at once, with nothing to do until
        // the 25 ms are up.
        if (!busy) {
            if (wk_dirty()) k = 25 - (__time() - last_draw);
            else k = 1000 - (__time() - last_tick);
            secs = wk_next_timer();
            if (secs >= 0 && secs < k) k = secs;
            if (!second_draw && k > 100) k = 100;   // the half-second first-frame redraw
            if (term_queued && k > 50) k = 50;      // a Terminal's input waiting for room in its pipe (term.c)
            if (k < 1) k = 1;
            uevwait(k, gui_events_ring(), !wk_dirty());
        }
    }

    wk_close_all();
    save_files();
    shutdown_screen();
    gui_detach();
    udisplay_give();
    printf("desktop: shut down\n");
    return 0;
}
