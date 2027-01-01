// desktop.h -- what the desktop's modules share. docs/c4ix-desktop.md.
//
// The desktop is one C4IX task, the C4IX shell over the window kit
// (src/winkit, winkit.h): the kit has the windows, their chrome, the
// widgets, dialogs, the text grid, the screen savers and the Calculator
// and Text Editor (the kit's Notepad); these modules are C4IX's own:
//   shell.c     the display, the main loop, the desktop's icons and
//               picture, the taskbar and Go menu, Settings' choices kept
//   tools.c     each window kind's class (its hooks, below), and the
//               calls the tools were written against, over the kit's
//   host.c      what the kit asks of its host: memory and files
//   term.c      Terminal: a terminal running c4ix-sh over pipes
//   files.c     Files
//   taskmgr.c   System Monitor
//   apps.c      About and Settings
//   edit.c      Editor: the IDE, a VIM-mode editor that builds with b4ke
//   hl.c        the IDE's syntax colouring
//   explore.c   the IDE's Code tab: the code a C file compiles to, or a
//               compiled file's, with its source
//   wall.c      the desktop's picture
//   installer.c Install C4IX: the graphical installer, a wizard over install
//   pkggui.c    Packages: the package manager's window, over pkg
//   pkgq.c      ... its pkg half: pkg run in the background, its answers read
//
// Only the kit and shell.c touch the display. Everything else draws
// through the kit's d_* functions, which draw from the window's corner
// (the tools here are handed ox, oy = 0), clipped to it, and receives
// events in its own client coordinates.

#include "c4ix_user.h"
#include "wkwin.h"

enum { TASK_H = 30, SIGINT = 2, SIGTERM = 15 };

// window kinds (the kit's icons have the same numbers)
enum { K_TERM = 1, K_ABOUT = 2, K_FILES = 3, K_TASKS = 4, K_NOTE = 5, K_CALC = 6,
       K_MSG = 7, K_INPUT = 8, K_EDIT = 9, K_SETTINGS = 10, K_CLOCK = 11, K_VMS = 13, K_NETS = 14,
       K_INST = 15, K_APP = 16, K_PKGS = 17, N_KINDS = 18 };
// __c4_info's bit for c4pc's hypervisor (Machines; docs/c4pc-hypervisor.md)
enum { C4I_HV_BIT = 0x400000 };       // the hypervisor's control C4IX (a guest's is 0x800000: c4pc's C4I_HVG)

// dialog results reach the window that asked through its answer hook
enum { A_NONE = 0, A_DELETE = 1, A_RENAME = 2, A_NEWDIR = 3, A_OPEN = 4, A_SAVEAS = 5,
       A_RUN = 6, A_ENDPROC = 7, A_ADMIN = 8,
       A_PKGPW = 9, A_PKGBOOT = 10, A_PKGSAID = 11 };     // the Packages window's: its password, its restart, a word said

#define wm_mods (wk.mods)     // the modifiers held now, for a click
extern int wm_button;         // the button of the last press: 0 the left, 2 the right (tools.c)

// ---- tools.c: windows as the tools see them (struct win, wkwin.h) ----
int  win_open(int kind, char *title, int w, int h, int size);   // size: the tool's state
void win_close(int i);
void win_title(struct win *w, char *s);
void win_raise(int i);
int  win_focused();
void mark_dirty();                    // the whole scene is to be drawn again
void mark_win_dirty(struct win *w);   // only this window's contents changed
void mark_frame();                    // a program's framebuffer frame waits: drawn at once (shell.c)
int  now_ms();
void msgbox(struct win *owner, char *title, char *text, int yesno, int action);
void inputbox(struct win *owner, char *title, char *prompt, char *initial, int action);
char *dialog_text();                  // the text an input dialog was answered with
void run_command(char *cmd);          // a new Terminal running cmd, or a window game's own window
void desk_window_app(char *cmd);      // cmd's program is a game that plays in a window of its own
int  desk_which(char *cmd, char *path);   // the path of cmd's program, as the shell finds it; 0 none
void launch(int kind);                // a new window of that kind (the Go menu, the icons)
void desk_quit();                     // the desktop ends, as Go > Exit Desktop (shell.c)
struct wk_class *kind_class(int kind);

// ---- the tools: each window kind's hooks (tools.c calls these) ----
int  term_open(char *cmd);
int  term_run(char *cmd);             // cmd in a window that is only its canvas, no shell
void term_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void term_key(struct win *w, int code, int ch, int mods);
void term_keyup(struct win *w, int code, int ch, int mods);
void term_drawn(struct win *w);
void term_tick(struct win *w);
extern int term_queued;           // bytes a Terminal's program has not had room for yet (term.c, put)
void term_close(struct win *w);
void term_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
int  term_pointer(struct win *w, int x, int y, int cw, int ch);   // PTR_LOCK over a canvas that asked (L 1)
int  term_lock_event(int *ev);        // a display event the locked mouse's (shell.c, before the kit): 1 taken
void term_lock_tick();                // each pass: the lock let go once its canvas no longer has it
void desk_unlock();                   // shell.c: the display lets the mouse go, the pointer an arrow
void term_command(struct win *w, int menu, int item);   // Edit: Copy, Paste, Select All, Copy All

int  files_open(char *path);
void files_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void files_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void files_key(struct win *w, int code, int ch, int mods);
void files_command(struct win *w, int menu, int item);
void files_answer(struct win *w, int action, int yes);
int  files_pointer(struct win *w, int x, int y, int cw, int ch);   // PTR_COLS over the tree's splitter

int  tasks_open();
int  tasks_open_perf();           // System Monitor on its Performance tab
int  tasks_cpu_usage();           // the machine's CPU use now, in percent (the taskbar's meter)
void tasks_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void tasks_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void tasks_key(struct win *w, int code, int ch, int mods);
void tasks_tick(struct win *w);
void tasks_answer(struct win *w, int action, int yes);

// ---- machines.c: Machines, the hypervisor's machines (c4pc --hv) ----
char *desk_env(char *name);              // the environment's NAME, or 0 (shell.c)
void desk_cfg(char *out, char *name);    // a setting's file: /etc's (root) or ~/.config/c4ix's (NR3)
int  machines_hv_may();                  // the hypervisor's registers are this desktop's to touch
int machines_before_power(char *cmd);     // Shut Down / Restart with guests running: 1 if Machines took it
int  machines_open();
int  machines_games_ok();              // the hypervisor runs 32-bit machines: the Games icon (plan-mixedword)
int  machines_games();                 // ... its click: vm games, and Machines
void machines_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void machines_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void machines_key(struct win *w, int code, int ch, int mods);
void machines_tick(struct win *w);
void machines_answer(struct win *w, int action, int yes);
void machines_command(struct win *w, int menu, int item);   // View: Proxmox's look or VMware's
void machines_keyup(struct win *w, int code, int ch, int mods);
void machines_fast(struct win *w);        // every 33 ms while a machine's screen is shown live
int  machines_pointer(struct win *w, int x, int y, int cw, int ch);   // PTR_LOCK over a view whose program has the pointer
int  machines_lock_ok(struct win *w);     // the mouse may be locked to its view (term.c's lock)
void machines_lock_ev(struct win *w, int type, int dx, int dy, int button);   // ... its events (0: let go)

// ---- netmgr.c: Networks, the hypervisor's networks (c4pc --hv) ----
int  netmgr_open();
void netmgr_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void netmgr_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void netmgr_key(struct win *w, int code, int ch, int mods);
void netmgr_tick(struct win *w);
void netmgr_answer(struct win *w, int action, int yes);

// ---- installer.c: Install C4IX, the graphical installer (c4si does the work) ----
int  installer_open(int up);
void desk_admin_install(int up);        // ... as the administrator: at once for root, else doas (NR5b)              // up: an upgrade first (Go's Upgrade C4IX...)
int  installer_start(int up, int dry, char *keys);   // desktop --install [-u] [-n] [-k KEYS]
void installer_repo(char *url, char *ca);           // ... [-r URL] [-c CA]: the repository, as setup's -r and -c
void installer_pw(char *pw);             // doas's password, where it asks each time (no persist): kept while open
int  installer_before_power(char *cmd);   // Shut Down / Restart while it installs: 1 if it took it
void installer_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void installer_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void installer_key(struct win *w, int code, int ch, int mods);
void installer_tick(struct win *w);
void installer_fast(struct win *w);
void installer_answer(struct win *w, int action, int yes);
int  installer_ask_close(struct win *w);
void installer_close(struct win *w);

int  note_open(char *path);       // the kit's Notepad, as the Text Editor

// ---- pkgq.c and pkggui.c: Packages, the package manager's window (plan-pkggui) ----
enum { PQ_MAX = 512, PQ_REPOS = 8, PQ_LINE = 240 };
// a package's flags: installed (from the system's own disk: DISK), a newer
// one in a repository, held by pkg revert, a 32-bit one on a 64-bit system,
// not for this system, in no repository, the system's own
enum { PF_INST = 1, PF_UPD = 2, PF_HELD = 4, PF_DISK = 8, PF_COMPAT = 16, PF_NOFIT = 32, PF_LOCAL = 64, PF_SYS = 128,
       PF_OFFLINE = 256 };       // P5: its repository could not be reached (its list a kept one): it needs the network
enum { PB_NONE = 0, PB_READ = 1, PB_FETCH = 2, PB_REFRESH = 3 };   // what pkg is doing
// P4: a package's mark, and where the changes are: planned (pkg -n), run,
// ended, or stopped by doas (a wrong password, one needed, not allowed)
enum { MK_NONE = 0, MK_INSTALL = 1, MK_REMOVE = 2, MK_UPGRADE = 3, MK_REINSTALL = 4,
       MK_UNHOLD = 5 };          // P5: not a mark, a step: pkg revert --undo (the hold lifted, then the upgrades)
enum { AP_NONE = 0, AP_PLANNING = 1, AP_PLANNED = 2, AP_RUNNING = 3, AP_DONE = 4, AP_FAILED = 5,
       AP_BADPW = 6, AP_NEEDPW = 7, AP_DENIED = 8 };
enum { PQ_MARKS = 64, PQ_CHG = 128, PQ_LOG = 8192 };
struct pq_chg { char name[48], ver[40], arch[8]; int kb, op; };   // a change of the plan
struct pq_job { int pid, fd, eof, done, st, len, cap; char *buf; };
struct pq_pkg {
    char *st;                     // its stanza, as pkg show gave it
    char name[48], ver[40], inst[40], arch[8], group[32], summary[100];
    int size, kb, flags, repo;    // installed bytes, download KB, PF_*, its repository (or -1)
};
struct pq_repo { char url[160], state[12], serial[40], why[160]; int age; };   // pkg show's @index
struct pq_state {
    struct pq_pkg *pk;            // the packages
    int n;
    struct pq_repo repo[PQ_REPOS];
    int nrepo;
    char arch[16];                // @system's: this system's arch,
    int compat32, uid;            // ... whether it runs 32-bit programs, who asked
    char msg[PQ_LINE];            // what pkg said that was not a package
    int have, busy;               // a list has been read; PB_*
    char refresh_err[PQ_LINE];    // Refresh's pkg update, where it failed
    char fname[64];               // whose file list (pkg files NAME) ...
    char *ftext;                  // ... pkg's answer
    int fdone;
    // P4: the changes. AP_*, what doas said, the step (one pkg command
    // each: removals, installs, upgrades, reinstalls) and its MK_*
    int ap, ap_said, apstep, napstep, apop;
    struct pq_chg chg[PQ_CHG];    // the plan: @need and @remove
    int nchg, total_kb;
    char *aplog;                  // what pkg and doas said, a line each (errors, @done)
    int aplen;
    int pn, ndone, nerr;          // the run: packages begun, done, errors
    int pdone, pall;              // ... @progress, of the package now
    char pcur[48], ppath[160];
    int restart;                  // @restart: a new kernel is in
    int unhold;                   // P5: these changes are pkg revert --undo's
};
extern struct pq_state *pq;
void pq_open();                   // the kept list, then a fetch of whatever is stale
void pq_refresh();                // pkg update, then the list again
void pq_files(char *name);        // NAME's files (pq->ftext once pq->fdone)
int  pq_tick();                   // what pkg said read in: 1 if anything changed
int  pq_running();
void pq_close();
int  pq_find(char *name);         // the package of that name, or providing it: its index, or -1
int  pq_field(char *st, char *key, char *v, int vn);
int  pq_vercmp(char *a, char *b);
int  pq_inlist(char *list, char *w);
int  pq_mark(char *name);         // P4: NAME's mark (MK_*)
void pq_set_mark(char *name, int op);
int  pq_nmarks();
void pq_unmark_all();
void pq_plan();                   // the marks' plan, pkg -n -P as the user
void pq_plan_unhold();            // P5: pkg revert --undo's plan (the hold lifted, then the upgrades)
void pq_apply(char *pw);          // the marks applied, through doas (PW typed when it asks; "" none)
void pq_apply_again(char *pw);    // ... again from the step doas stopped
void pq_ap_reset();
int  pq_ap_tick();
int  pq_changing();               // the changes are running: the window waits for them
// shell.c, for the Packages window (plan-pkggui P4)
int  desk_admin_spawn(char **av, int *mfd);   // doas AV on a pty of its own: its pid, the pty in *MFD
int  desk_admin_may();            // 2 now, 1 with a password, 0 never (doas -n asked)
void desk_power(char *cmd);       // "reboot" or "shutdown", as Go's rows do it
int  pkgs_open();
void pkgs_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void pkgs_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void pkgs_key(struct win *w, int code, int ch, int mods);
void pkgs_fast(struct win *w);
void pkgs_close(struct win *w);
int  pkgs_ask(struct win *w);     // asked to close: not while packages are changing
void pkgs_command(struct win *w, int menu, int item);   // its right-click menu
void pkgs_answer(struct win *w, int action, int yes);
int  pkgs_pointer(struct win *w, int x, int y, int cw, int ch);

// ---- appwin.c: app windows, a program's own (include/wkapp.h) ----
int  app_adopt(int pid, int fin, int fout, int aux_in, int aux_out, int child);   // term.c's op A
extern int app_fast_frames;       // presents drawn at once, past the kit's redraw (N3b)
// shell.c: what the shell has over the windows -- the Go menu, the volume,
// Alt+Tab, a screen saver, the taskbar -- covers that part of the screen, or
// the desktop stands aside for a program on the whole display (desk_aside)
int  desk_covered(int x, int y, int w, int h);
extern int desk_aside;
void app_tick();                  // each pass (shell.c): the connections' records
void app_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void app_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void app_key(struct win *w, int code, int ch, int mods);
void app_keyup(struct win *w, int code, int ch, int mods);
void app_command(struct win *w, int menu, int item);
void app_drawn(struct win *w);
void app_fast(struct win *w);             // its timer: a throbber turning
void app_answer(struct win *w, int dialog, int result);   // a kit dialog it asked for, answered
void app_close(struct win *w);
int  app_ask(struct win *w);
int  app_pointer(struct win *w, int x, int y, int cw, int ch);
int  app_lock_ok(struct win *w);  // the mouse may be locked to it (term.c's lock)
void app_lock_take(struct win *w);
int  app_locked();                // the window it is locked to, or 0
void app_unlock(struct win *w);
void app_lock_ev(struct win *w, int type, int dx, int dy, int button);

int  edit_pointer(struct win *w, int x, int y, int cw, int ch);   // PTR_* for the pointer there
int  edit_open(char *path);
void edit_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void edit_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void edit_key(struct win *w, int code, int ch, int mods);
void edit_command(struct win *w, int menu, int item);
void edit_answer(struct win *w, int action, int yes);
void edit_tick(struct win *w);
void edit_close(struct win *w);

// edit.c's text grid, from IDE Settings' font: a cell's width and height,
// the font's size and face (the Code tab draws in it too)
extern int ide_cw, ide_ch, ide_fs, ide_face;

// hl.c: the IDE's syntax colouring. The languages, and what a character is.
enum { L_TEXT = 0, L_C = 1, L_JS = 2, L_LISP = 3, L_FORTH = 4, L_SH = 5, L_B4K = 6, HL_MAX = 1024 };
enum { HC_TEXT = 0, HC_KW = 1, HC_TYPE = 2, HC_STR = 3, HC_COM = 4, HC_NUM = 5, HC_PRE = 6 };
int  hl_lang(char *path);                        // L_* by the file's name
int  hl_inwords(char *s, int n, char *list);     // S[0..N) one of LIST's words (" a b ")
int  hl_line(char *s, int n, int st, int lang);  // colour a line; the C comment state after it
int  hl_at(int i);                               // HC_* of the line's character I

// explore.c: the IDE's Code tab, which edit.c holds as an opaque int *
int *xp_new();
void xp_free(int *x);
int  xp_compile(int *x, char *path, char *dir);   // cc -g -c PATH in the background; 0 if it cannot
int  xp_load(int *x, char *path, char *dir);      // the compiled file PATH itself; 0 if it is not one
int  xp_tick(int *x);                            // 1 when the compile ended and the tab changed
int  xp_busy(int *x);
int  xp_opt(int *x);                             // 1 if it compiles with -O
void xp_cursor(int *x, int line);                // the cursor on LINE (1-based): its function
int  xp_band(int *x, int line);                  // the band beside LINE, or -1
void xp_draw(int *x, int ox, int oy, int cw, int ch, int *cols, int modified, int focused);
int  xp_mouse(int *x, int ev, int px, int py, int cw, int ch);   // 1 used, 0 not, 2 a line (xp_goto), -1, -2
int  xp_key(int *x, int code, int ch, int mods);                 // 1 used, 0 not, 2 a line (xp_goto)
int  xp_goto(int *x, char *path);                // the line asked for, its file into PATH (C4IX_PATH_MAX bytes)

void about_open();
void about_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);

int  settings_open();
void settings_draw(struct win *w, int ox, int oy, int cw, int ch, int focused);
void settings_mouse(struct win *w, int ev, int x, int y, int cw, int ch);
void settings_key(struct win *w, int code, int ch, int mods);

// ---- shell.c: the colour scheme, the look, the picture and the saver ----
// each choice used at once, redrawn, and remembered in /etc/desktop.cfg
int  theme_count();
char *theme_name(int i);
int  theme_scheme();               // the scheme in use
int  theme_default();              // the scheme the desktop starts in (Modern, or Hypervisor's)
int  theme_bg();                   // the desktop's own colour, or -1 for the scheme's
void theme_set(int scheme, int bg); // the picture off
void theme_set_wall(int on);        // the picture (wall.c) on or off
int  theme_wall();
int  theme_saver();
int  theme_wait();
void theme_set_saver(int which, int wait);   // the screen saver and its minutes
void theme_set_style(int style);   // S_FLAT, S_CLASSIC or S_WIN31
void saver_preview();              // the chosen saver now (Settings)
int  theme_swatch(int i);          // the desktop colours Settings offers, 0..7
// Files' order: by one of these, SORT_* * 2, plus 1 for descending; folders first either way
enum { SORT_NAME = 0, SORT_TYPE = 1, SORT_SIZE = 2, SORT_DATE = 3, N_SORTS = 4 };
int  theme_sort();
void theme_set_sort(int sort);
// Files' folder tree: its width, as its splitter was last left
int  theme_tree();
void theme_set_tree(int w);
// the interface's font: one of the kit's faces and sizes (WK_FACES, WK_SIZES)
int  theme_font();
int  theme_fsize();
void theme_set_font(int face, int size);

// the screen's size (Settings): one of the sizes offered, asked of the
// display at once and when the desktop starts, and remembered with the rest
int  display_count();
int  display_modes();              // 1: the sizes are the screen's own modes (c4pc), chosen with Apply
char *display_name(int i);         // "800x600"
int  display_cur();                // the one in use
void display_set(int i);

// ---- wall.c: the desktop's picture ----
int  wall_load(char *path);
int  wall_pick();                             // the picture for this desktop and screen shape
int  wall_draw(int x, int y, int w, int h);   // 0: no picture, fill with C_DESK
int  wall_shown();
void wall_resize();                           // the screen changed size: the tiles again
int  desk_ring_words();                       // shell.c: the display ring's command half, in words
