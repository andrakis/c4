// machines.c -- Machines: the hypervisor's machines, as Proxmox shows them
// (c4pc --hv: docs/c4pc-hypervisor.md, stage 3). The control C4IX's
// desktop has it in the Go menu and on the desktop when the hypervisor is
// there, and opens it at its start.
//
// A tree on the left: c4pc, the PC; under it the control C4IX (VM 0, this
// one: shown, not changed) and every machine -- each /vm/NAME/vm.cfg, and
// each the hypervisor has made. On the right the one chosen: a toolbar
// (Start, Shutdown, Stop, Restart, Pause or Resume, Attach, Delete) and
// tabs:
//   Summary   its state and settings, its CPU a second, and its screen large
//   Console   its screen, live, as VirtualBox's window shows it: a click
//             on it gives it the keys and the mouse (the pointer over it is
//             the machine's), Ctrl+Alt+Home or a click elsewhere lets go;
//             Full Screen (Attach): the PC's screen, keyboard and mouse
//             until Ctrl+Alt+Home. A machine that has stopped shows its
//             screen as it last was, dimmed, with Start
//   Hardware  memory, CPUs, MMU, its hard disk, swap and CD images, its
//             network (nat, lan, none or vm network's: Networks shows them); for
//             c4pc, what c4pc found of the PC (HOST)
//   Options   what it boots from, its kernel, boot archive and arguments,
//             start at boot
//   Load      four tabs of its own, the last minute, each graph with its
//             scale and its value now beside it: CPU (each CPU's
//             instructions a second and its time busy, %), Disk (each disk
//             image's reads and writes, and c4pc's own disks), Memory (used,
//             free, cached, swap), Network (each machine's card: bytes a
//             second each way, its frames, drops and address -- INFO's net)
//   Overview  btop's look, in the GUI: the processors across the top, then
//             memory, disks and network, and the machines and the control
//             C4IX's tasks, all at a glance
//   Log       its console, as c4pc keeps it (LOG: c4pc's own, the control
//             C4IX's, each guest's), scrolled
// View chooses between that and VMware's look: a library of the machines
// on the left, and on the right the one chosen -- its console when it
// runs, its devices and details and "Power on" when it does not, and its
// settings (the same form) a click away. The choice is kept in
// /etc/machines.cfg.
// Hardware and Options are a form: dropdowns where there is a choice,
// fields that take only what fits (red-edged otherwise), Browse... for a
// file; Apply writes vm.cfg, for the machine's next start. Create VM is one
// form as well, and runs `vm create` in a Terminal, which shows the disk
// image being written. A start that fails says why: `vm up`'s words, kept
// in /vm/NAME/start.log. Shut Down and Restart from the Go menu, with
// machines running, have them shut down here first (machines_before_power).
//
// The machine manager's window (HV_BASE) is read directly: state, info,
// start, stop, attach, THUMB (a screen scaled into our memory), LOG, HOST.
// INFO's and HOST's counters (heap, swap, blk<k>, idle<k>; io, diskio<k>,
// pidle<k>) are cumulative, read each second and differenced; a c4pc that
// has not got one shows "-" where it would go.
// What is slow -- `vm up`, which reads the kernel and the boot archive, and
// `vm create` -- runs as `vm`, in the background or in a Terminal.

#include "desktop.h"
#include "hvcall.h"
#include "logclean.h"               // the Log tab: a console's bytes as text to read
#include "wkgui.h"                 // GUI_CAPS, GUI_EV_*: the view of a machine
// cpustat.c's code is taskmgr.c's (or the shared library's): its declarations alone here
#ifdef C4IX_SHARED
#include "cpustat.h"
#else
#define C4IX_SHARED 1
#include "cpustat.h"
#undef C4IX_SHARED
#endif

enum { R_A0 = 0x564, R_A1 = 0x568, R_A2 = 0x56c, R_A3 = 0x570, R_CMD = 0x574, R_RES = 0x578, R_COUNT = 0x57c };
enum { C_START = 5, C_STOP = 6, C_ATTACH = 7, C_STATE = 9, C_INFO = 10, C_DELETE = 11, C_ATTACHED = 13, C_THUMB = 16, C_LOG = 17,
       C_PAUSE = 18, C_RESUME = 19, C_HOST = 21, C_NETINFO = 28, C_INPUT = 33, C_VIEW = 34, C_VIEWREQ = 35,
       C_BOOTDEV = 36, C_SPARSE = 39 };
enum { S_FREE = 0, S_MADE = 1, S_RUN = 2, S_HALT = 3, S_PAUSE = 4, S_NONE = 9 };
// the toolbar: Create VM, then seven buttons 74 wide, 78 apart, to the right
enum { N_TB = 7, TB = 78, TBW = 74 };
enum { MAXM = 16, NAMEW = 32, HIST = 60, MAXC = 8, TREE_W = 170, TOOL_H = 34, TAB_Y = 40, PAGE_Y = 62, ROW_H = 22,
       SW_MAX = 640, SH_MAX = 504, STRIP = 36, IMG_ID = 300, N_TABS = 8, LOGW = 32768, LOG_MAX = 800, LROW = 14,
       IMG_KEPT = 330, KEEP_MAX = 76800, C_EDGE = 0xd89a2b,
       CTL = 1,                                   // the control C4IX's row
       A_DEL = 45, A_BOOT = 46, A_BROWSE = 60, A_CBROWSE = 80,
       N_F = 13, FROW = 30, FLX = 170, N_NET = 10 };
// the form's fields (Hardware 0-6, Options 7-12) and Create VM's (C_*)
enum { F_MB = 0, F_CPUS = 1, F_MMU = 2, F_DISK = 3, F_SWAP = 4, F_CD = 5, F_NET = 6, F_NAME = 7, F_BOOT = 8, F_KERNEL = 9,
       F_ARCH = 10, F_ARGS = 11, F_AUTO = 12 };
enum { CF_NAME = 0, CF_SYS = 1, CF_ISO = 2, CF_MB = 3, CF_CPUS = 4, CF_DISK = 5, CF_SWAP = 6, CF_AUTO = 7, N_CF = 8 };
// the tabs, Load's own, and the counters' sizes: disks a machine, PC processors
// (Status: the state, memory and CPU that Summary showed above the screen,
// which needs the room; Summary keeps a line of it)
enum { T_SUM = 0, T_CON = 1, T_STAT = 2, T_HW = 3, T_OPT = 4, T_LOAD = 5, T_TOP = 6, T_LOG = 7 };
enum { L_CPU = 0, L_DISK = 1, L_MEM = 2, L_NET = 3, N_LTABS = 4, MAXB = 4, BNAME = 40, MAXP = 16 };
// what a graph's numbers are: thousands of instructions a second, %, KB a second, bytes a second
enum { G_KIPS = 0, G_PCT = 1, G_KBS = 2, G_BPS = 3 };
// screens and graphs are black whatever the scheme (a dark one makes C_DARK light)
enum { C_BLACK = 0x000000, C_GRID = 0x1c3a1c, C_RD = 0x40c040, C_WR = 0xd06060, C_LBL = 0x9aa0a8 };

struct machines {
    int n, sel, tab;                     // sel: 0 c4pc, 1 the control C4IX, 2.. a machine
    char name[MAXM * NAMEW];
    int id[MAXM], state[MAXM], mb[MAXM], cfg[MAXM], ncpu[MAXM];
    int proc[MAXM];                      // the PC processor a machine runs on (its INFO's "processor")
    long long cyc[MAXM];
    long long ccyc[MAXM * MAXC];         // each CPU's instructions, at the last look
    int rate[MAXM];                      // thousands of instructions a second
    int hist[MAXM * HIST], nhist[MAXM];
    int chist[MAXM * MAXC * HIST], nchist[MAXM];   // each CPU's, the last minute (row 0: c4pc's CPU 0 busy, %)
    long long up0, idle0;                // c4pc's CPU 0: up and idle, ms, at the last look
    int at_ms;
    int pid;                             // a `vm up` running, or 0
    char job[NAMEW];
    int restart;                         // a machine to start again once it has stopped: its id, or 0
    char status[120];
    int shown, sw, sh;                   // whose screen the images are (its row), and their size
    int power;                           // shutting the machines down before C4IX: since when (ms), or 0
    char power_cmd[16];                  // ... then this: shutdown, or reboot
    int ltop;                            // the Log's first line shown; -1: its end, following
    int lrows, ln;                       // its rows shown, and lines
    // the form (Hardware and Options): its row's vm.cfg, as being changed
    int form_row;                        // whose it is (-1 none)
    char fv[N_F * 128];
    int fcaret[N_F], focus;              // the field with the keyboard (-1 none)
    // Hardware's New... beside the hard disk's Browse...: the image to make
    // (vm mkdisk), its size and kind, while the panel is open (nd_on)
    int nd_on, nd_caret, nd_sparse, nd_focus;
    char nd_path[128], nd_mb[12];
    struct ui_drop dcpu, dmmu, dboot, dnet;
    int fauto;
    // Create VM
    int create;                          // its form is shown
    char cv[N_CF * 128];
    int ccaret[N_CF], cfocus;
    struct ui_drop csys, ccpus, cnet;
    int cauto, cmb_said;                 // Start at boot; the memory typed (not the system's)
    int cdisk_said;                      // the disk's size typed (not the system's default: cdisk_default)
    int dk, dn; char duse[64];           // Status's disk use: whose, its age in draws, what it says
    int csparse;                         // its disk image sparse (vm create's default; off: --full)
    // the look (View): 0 Proxmox's tree and tabs, 1 VMware's library and machine;
    // VMware's page: 0 the machine, 1 its settings (Hardware), 2 (Options)
    int view, vpage;
    int ltab;                            // Load's tab
    // each CPU's time busy, %, the last second (-1: c4pc does not say), and
    // its idle ms at the last look (INFO's idle<k>)
    int pct[MAXM * MAXC];
    long long cidle[MAXM * MAXC];
    // each machine's disks (INFO's blk<k>: bytes read, written, its size, what
    // it is), and KB a second read and written, the last minute
    int nb[MAXM], nbh[MAXM];
    char bname[MAXM * MAXB * BNAME];
    long long bsize[MAXM * MAXB], brd[MAXM * MAXB], bwr[MAXM * MAXB];
    int bhr[MAXM * MAXB * HIST], bhw[MAXM * MAXB * HIST];
    // its memory, KB, and swap, in 4 KB pages (-1: not known); the control's
    // free and cached (its own /proc/meminfo)
    int heap[MAXM], hused[MAXM], sslots[MAXM], sused[MAXM];
    int m_free, m_cached;
    // c4pc's own disks (HOST's io and diskio<k>): bytes so far, KB a second
    int has_io, npd, nioh;
    long long io_rd, io_wr, pdrd[MAXB], pdwr[MAXB];
    int iohr[HIST], iohw[HIST], pdhr[MAXB * HIST], pdhw[MAXB * HIST];
    // the PC's processors (HOST's pidle<k>): idle ms at the last look, % busy
    // now, and all of them busy, %, the last minute
    long long pidle[MAXP];
    int ppct[MAXP], npp, tot[HIST], ntot;
    // each machine's network card (INFO's net: frames in and out, bytes in
    // and out, dropped; netip): at the last look, and bytes a second each
    // way, the last minute; and the switch's, all of them together
    int hasnet[MAXM], nnh[MAXM];
    long long nrxf[MAXM], ntxf[MAXM], nrxb[MAXM], ntxb[MAXM], ndrop[MAXM];
    int nhr[MAXM * HIST], nht[MAXM * HIST];
    char nip[MAXM * 16];
    // and its port (INFO's netmode: "nat 10.4.0.3", "bridge A/N ... lease
    // N"), and the router's outside (the control's nic line)
    char nmode[MAXM * 64], nrouter[64];
    int nall[HIST], nnall;
    // the view of the chosen machine's screen (screen_box, GUEST): whose
    // (its id, 0 none), where in the window, its screen's size and VIEW's
    // flags, the frame count drawn; the view has the keys (grab, gid's), its
    // buttons held, the mouse locked to it; the 33 ms timer set; the machine
    // attached at the last look; vm view's: the keys at the next draw
    int vid, vx, vy, vw, vh, gw, gh, gflags, vseq;
    // the view's scale: 0 (the default) whole-number, sharp: the largest
    // whole multiple of its screen that fits, letterboxed, else fitted;
    // 1 fitted at any scale, its shape kept. Where its check box was last
    // drawn (Summary's line, Console's foot), -1 none
    int anyscale, scx, scy;
    int grab, gid, vbtn, locked, fast, att, want_grab, lx, ly;
    // a stopped machine's kept screen: whose row, for what box, its size
    // there; where its Start is; each row running at the last look
    int kept, kept_w, kept_h, ksw, ksh, stx, sty;
    int wasup[MAXM];
};

static struct machines *S(struct win *w) { return (struct machines *)w->st; }
static char buf[200], info_buf[2048], host_buf[2048], cfg[2048], path[128], vmpath[96], browse[WK_PATH];
static char nic0[64];                    // INFO 0's nic line: the PC's own address (hvweb's Web line)
// the hypervisor writes words (THUMB's pixels, VIEW's four), as the display reads them
static long thumb[SW_MAX * SH_MAX];
static long vinfo[4], kbuf[KEEP_MAX];
static char ppm[KEEP_MAX * 3 + 64];
static char *tabs[N_TABS];
static char *ltabs[N_LTABS];
static char *view_items[3];
static char vi_prox[48], vi_vmw[48];
static struct wk_menu view_menu[1];
// the control C4IX's tasks and CPUs, two snapshots a second apart (cpustat.h)
static struct cpusample cs_a, cs_b;
static int cs_have, tpct[CPU_MAXT], tord[CPU_MAXT];
static char logbuf[LOGW + 1];
static int log_at[LOG_MAX], log_len[LOG_MAX];   // the Log's rows: where each starts, its length
static char start_log[1024], why_title[64];
static char *cpu_items[4] = { "1", "2", "4", "8" };
static char *yn_items[2] = { "yes", "no" };
static char *boot_items[2] = { "its system's archive", "its disk (after c4si in it)" };
// (Linux on OpenRISC 1000: libjs's hypervisor, and c4pc's with the C4PC disc;
// on c4pc its Hard disk is its /home, 128 MB unless said)
enum { N_SYSI = 6, SYS_ISO = 5 };
static char *sys_items[N_SYSI] = { "C4IX, its desktop", "C4IX, its text console", "C4KE, at its shell", "C4DOS, grin and the games",
                                   "Linux on OpenRISC 1000 (jor1k)", "C4IX, an ISO file as its CD" };
static char *sys_names[N_SYSI] = { "c4ix", "c4ix-text", "c4ke", "c4dos", "linux-openrisc1000", "iso" };
static int sys_mb[N_SYSI] = { 256, 128, 128, 256, 64, 256 };
// ... and on the 64-bit hypervisor (c4pcw64.elf: this desktop 64-bit too),
// the systems of 64-bit words: vm create makes a machine of its hypervisor's
// word (bits=64 there); C4DOS's is its BUILD floppy (grin and the games are
// 32-bit only), and OpenRISC is libjs's alone
enum { N_SYSI64 = 5 };
static char *sys_items64[N_SYSI64] = { "C4IX 64-bit, its desktop", "C4IX 64-bit, its text console", "C4KE 64-bit, at its shell",
                                       "C4DOS 64-bit, its BUILD floppy", "C4IX 64-bit, an ISO file as its CD" };
static char *sys_names64[N_SYSI64] = { "c4ix", "c4ix-text", "c4ke", "c4dos", "iso" };
static int sys_mb64[N_SYSI64] = { 256, 128, 128, 256, 256 };
// ... and on c4pcw64.elf's hypervisor of both words (HOST's "words 32 64";
// plan-mixedword): the 64-bit systems, then the 32-bit ones, which vm
// create makes with bits=32 -- grin and the games are those
enum { N_SYSIMX = 9 };
static char *sys_itemsmx[N_SYSIMX] = { "C4IX 64-bit, its desktop", "C4IX 64-bit, its text console", "C4KE 64-bit, at its shell",
                                       "C4DOS 64-bit, its BUILD floppy", "C4IX 64-bit, an ISO file as its CD",
                                       "C4IX 32-bit, its desktop", "C4IX 32-bit, its text console", "C4KE 32-bit, at its shell",
                                       "C4DOS 32-bit, grin and the games" };
static char *sys_namesmx[N_SYSIMX] = { "c4ix", "c4ix-text", "c4ke", "c4dos", "iso", "c4ix", "c4ix-text", "c4ke", "c4dos" };
static int sys_mbmx[N_SYSIMX] = { 256, 128, 128, 256, 256, 256, 128, 128, 256 };
static int sys_bitsmx[N_SYSIMX] = { 0, 0, 0, 0, 0, 32, 32, 32, 32 };
// the list Create VM offers: this word's, or both (sys_pick); each one's
// bits= for vm create (0: the hypervisor's own), where the list has them
static char **sysv_items, **sysv_names;
static int *sysv_mb, sysv_n, sysv_iso = SYS_ISO, *sysv_bits;
static int line_get(char *text, char *key, char *out, int w);
// the hypervisor runs 32-bit machines beside its 64-bit ones
static int hv_mixed() {
    char w[40];
    if (sizeof(long) != 8 || !line_get(host_buf, "words", w, 40)) return 0;
    return w[0] == '3' && w[1] == '2';
}
static void sys_pick() {
    sysv_bits = 0;
    if (hv_mixed()) { sysv_items = sys_itemsmx; sysv_names = sys_namesmx; sysv_mb = sys_mbmx; sysv_n = N_SYSIMX; sysv_iso = 4; sysv_bits = sys_bitsmx; }
    else if (sizeof(long) == 8) { sysv_items = sys_items64; sysv_names = sys_names64; sysv_mb = sys_mb64; sysv_n = N_SYSI64; sysv_iso = N_SYSI64 - 1; }
    else { sysv_items = sys_items; sysv_names = sys_names; sysv_mb = sys_mb; sysv_n = N_SYSI; sysv_iso = SYS_ISO; }
}
// KERNEL (a machine's vm.cfg's) is a 32-bit system's (c4ix32.c4r ...)
static int kernel32(char *k) {
    while (*k) { if (!memcmp(k, "32.c4r", 6)) return 1; ++k; }
    return 0;
}
static char *f_label[N_F] = { "Memory (MB)", "CPUs", "MMU (memory protection)", "Hard disk image", "Swap image",
                              "CD/DVD (an ISO, pc, or none)", "Network", "Name", "Boots from", "Kernel", "Boot archive", "Kernel arguments", "Start at boot" };
static char *c_label[N_CF] = { "Name", "System", "ISO file", "Memory (MB)", "CPUs", "Hard disk image (MB, 0: none)",
                               "Swap image (MB, 0: none)", "Start at boot" };

// in one store (hvcall.h: nothing comes between, plan-spflush)
// The hypervisor's registers are a device's, root's alone under the MMU
// (plan-users U3): a desktop of anyone else that touched them would be
// ended. 1 if this one may (asked once: its user does not change), else 0;
// Machines then says so (plan-nonroot NR3). NR8: so it stays, the hypervisor's
// desktop being root's (its CD entries pass no --live); Machines as a root
// program of its own is a later plan (plan-machines-split)
static int hv_may = 0 - 1;
int machines_hv_may() {
    if (hv_may < 0) {
        if (!(__c4_info() & C4I_HV_BIT)) hv_may = 0;
        else if (!(__c4_info() & 0x80000)) hv_may = 1;
        else hv_may = uioperm(UIOPERM_DEV) == 0;
    }
    return hv_may;
}
static int hv(int c, long a0, long a1, long a2, long a3) { return machines_hv_may() ? hv_call(c, a0, a1, a2, a3) : 0 - 1; }

static int same(char *a, char *b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
static char *fv(struct machines *t, int k) { return t->fv + k * 128; }
static char *cv(struct machines *t, int k) { return t->cv + k * 128; }
static char *mname(struct machines *t, int k) { return t->name + k * NAMEW; }
static int guest(struct machines *t, int k) { return k > CTL && k < t->n; }
static int up(struct machines *t, int k) { return t->state[k] == S_RUN || t->state[k] == S_PAUSE; }

// the value of "KEY value" in TEXT's lines, into OUT (W bytes): 1, or 0
static int line_get(char *text, char *key, char *out, int w) {
    char *p;
    int n, k;
    p = text; n = ui_len(key);
    while (*p) {
        while (*p == ' ' || *p == 9) ++p;
        k = 0; while (k < n && p[k] == key[k]) ++k;
        if (*p != '#' && k == n && (p[n] == ' ' || p[n] == 9 || p[n] == 10 || !p[n])) {
            p = p + n;
            while (*p == ' ' || *p == 9) ++p;
            k = 0;
            while (*p && *p != 10 && *p != 13 && k < w - 1) { out[k] = *p; ++k; ++p; }
            while (k > 0 && (out[k - 1] == ' ' || out[k - 1] == 9)) --k;
            out[k] = 0;
            return 1;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    out[0] = 0;
    return 0;
}
static long long num_of(char *s) {
    long long v;
    v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + *s - '0'; ++s; }
    return v;
}
// "key value" of the hypervisor's info text, as a number
static long long info_num(char *key) { line_get(info_buf, key, buf, 40); return num_of(buf); }

// /vm/NAME/vm.cfg into cfg: its length, or -1
static int cfg_read(char *name) {
    int k;
    upathjoin(path, 128, "/vm", name);
    upathjoin(path, 128, path, "vm.cfg");
    k = uslurp(path, cfg, sizeof cfg - 1);
    if (k < 0) { cfg[0] = 0; return 0 - 1; }
    cfg[k] = 0;
    return k;
}

// KEY's line in /vm/NAME/vm.cfg set to VALUE (or added; taken out for an
// empty VALUE): 1 if written
static int cfg_set(char *name, char *key, char *value) {
    char *out, *p, *q;
    int n, fd, done, k;
    if (cfg_read(name) < 0) return 0;
    if (!(out = (char *)ualloc(sizeof cfg + 256))) return 0;
    n = ui_len(key);
    p = cfg; q = out; done = 0;
    while (*p) {
        k = 0; while (k < n && p[k] == key[k]) ++k;
        if (k == n && (p[n] == ' ' || p[n] == 9 || p[n] == 10) && !done) {
            if (value[0]) { ui_cpy(q, key); ui_cat(q, " "); ui_cat(q, value); ui_cat(q, "\n"); }
            else *q = 0;
            q = q + ui_len(q);
            done = 1;
            while (*p && *p != 10) ++p;
            if (*p) ++p;
        } else {
            while (*p && *p != 10) { *q = *p; ++q; ++p; }
            if (*p) { *q = *p; ++q; ++p; }
        }
    }
    *q = 0;
    if (!done && value[0]) { if (q > out && q[-1] != 10) ui_cat(out, "\n"); ui_cat(out, key); ui_cat(out, " "); ui_cat(out, value); ui_cat(out, "\n"); }
    if ((fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE)) < 0) { free(out); return 0; }
    write(fd, out, ui_len(out));
    uclose(fd);
    free(out);
    return 1;
}

// ---- the counters (INFO's and HOST's), read each second ----

// past spaces, a number: its value into *V, and where it ends
static char *num_at(char *p, long long *v) {
    while (*p == ' ') ++p;
    *v = 0;
    while (*p >= '0' && *p <= '9') { *v = *v * 10 + *p - '0'; ++p; }
    return p;
}
// a value onto history H, which holds N (the caller counts)
static void hpush(int *h, int n, int v) {
    int i;
    if (n < HIST) { h[n] = v; return; }
    i = 0; while (i < HIST - 1) { h[i] = h[i + 1]; ++i; }
    h[HIST - 1] = v;
}
// KB a second, from a count of bytes then and now, DT ms apart
static int kbs(long long now, long long then, int dt) {
    if (dt <= 0 || !then || now < then) return 0;
    return (int)(((now - then) * 1000 / dt) / 1024);
}
// the share of DT ms that was not idle, from idle ms then and now; -1 unknown
static int busy_pct(long long now, long long then, int dt) {
    int p;
    if (dt <= 0 || !then || now < then) return 0 - 1;
    p = 100 - (int)((now - then) * 100 / dt);
    return p < 0 ? 0 : p > 100 ? 100 : p;
}
// row K's counters: nothing known yet
static void row_clear(struct machines *t, int k) {
    int c;
    c = 0; while (c < MAXC) { t->pct[k * MAXC + c] = 0 - 1; t->cidle[k * MAXC + c] = 0; ++c; }
    c = 0; while (c < MAXB) { t->brd[k * MAXB + c] = 0; t->bwr[k * MAXB + c] = 0; t->bsize[k * MAXB + c] = 0; ++c; }
    t->nb[k] = 0; t->nbh[k] = 0;
    t->heap[k] = 0 - 1; t->hused[k] = 0 - 1; t->sslots[k] = 0 - 1; t->sused[k] = 0 - 1;
    t->hasnet[k] = 0; t->nnh[k] = 0; t->nrxb[k] = 0; t->ntxb[k] = 0;
}
// row J's counters into row I (a row gone from the list: those after it move up)
static void row_move(struct machines *t, int i, int j) {
    memcpy((char *)(t->pct + i * MAXC), (char *)(t->pct + j * MAXC), MAXC * sizeof(int));
    memcpy((char *)(t->cidle + i * MAXC), (char *)(t->cidle + j * MAXC), MAXC * sizeof(long long));
    memcpy(t->bname + i * MAXB * BNAME, t->bname + j * MAXB * BNAME, MAXB * BNAME);
    memcpy((char *)(t->bsize + i * MAXB), (char *)(t->bsize + j * MAXB), MAXB * sizeof(long long));
    memcpy((char *)(t->brd + i * MAXB), (char *)(t->brd + j * MAXB), MAXB * sizeof(long long));
    memcpy((char *)(t->bwr + i * MAXB), (char *)(t->bwr + j * MAXB), MAXB * sizeof(long long));
    memcpy((char *)(t->bhr + i * MAXB * HIST), (char *)(t->bhr + j * MAXB * HIST), MAXB * HIST * sizeof(int));
    memcpy((char *)(t->bhw + i * MAXB * HIST), (char *)(t->bhw + j * MAXB * HIST), MAXB * HIST * sizeof(int));
    t->nb[i] = t->nb[j]; t->nbh[i] = t->nbh[j];
    t->heap[i] = t->heap[j]; t->hused[i] = t->hused[j]; t->sslots[i] = t->sslots[j]; t->sused[i] = t->sused[j];
    t->hasnet[i] = t->hasnet[j]; t->nnh[i] = t->nnh[j];
    t->nrxf[i] = t->nrxf[j]; t->ntxf[i] = t->ntxf[j]; t->nrxb[i] = t->nrxb[j]; t->ntxb[i] = t->ntxb[j]; t->ndrop[i] = t->ndrop[j];
    memcpy((char *)(t->nhr + i * HIST), (char *)(t->nhr + j * HIST), HIST * sizeof(int));
    memcpy((char *)(t->nht + i * HIST), (char *)(t->nht + j * HIST), HIST * sizeof(int));
    memcpy(t->nip + i * 16, t->nip + j * 16, 16);
    memcpy(t->nmode + i * 64, t->nmode + j * 64, 64);
}
// row K's memory and disks from info_buf (INFO's heap, heapused, swapslots,
// swapused, blk<k>): the disks' KB a second onto their histories
static void extras_from_info(struct machines *t, int k, int dt) {
    int b, at;
    long long rd, wr, sz;
    char key[12], *p;
    t->heap[k] = line_get(info_buf, "heap", buf, 30) ? (int)num_of(buf) : 0 - 1;
    t->hused[k] = line_get(info_buf, "heapused", buf, 30) ? (int)num_of(buf) : 0 - 1;
    t->sslots[k] = line_get(info_buf, "swapslots", buf, 30) ? (int)num_of(buf) : 0 - 1;
    t->sused[k] = line_get(info_buf, "swapused", buf, 30) ? (int)num_of(buf) : 0 - 1;
    b = 0;
    while (b < MAXB) {
        ui_cpy(key, "blk"); ui_num(key + 3, b);
        if (!line_get(info_buf, key, buf, 180)) break;
        p = num_at(buf, &rd); p = num_at(p, &wr); p = num_at(p, &sz);
        while (*p == ' ') ++p;
        at = k * MAXB + b;
        ui_ncpy(t->bname + at * BNAME, p, BNAME - 1);
        hpush(t->bhr + at * HIST, t->nbh[k], kbs(rd, t->brd[at], dt));
        hpush(t->bhw + at * HIST, t->nbh[k], kbs(wr, t->bwr[at], dt));
        t->brd[at] = rd; t->bwr[at] = wr; t->bsize[at] = sz;
        ++b;
    }
    t->nb[k] = b;
    if (b && t->nbh[k] < HIST) ++t->nbh[k];
}
// bytes a second, from a count then and now, DT ms apart (THEN -1: no look yet)
static int bps(long long now, long long then, int dt) {
    if (dt <= 0 || then < 0 || now < then) return 0;
    return (int)((now - then) * 1000 / dt);
}
// row K's network card from info_buf (INFO's net, netip): its bytes a
// second each way onto their histories
static void net_from_info(struct machines *t, int k, int dt) {
    long long fi, fo, bi, bo, dr;
    char *p;
    if (!line_get(info_buf, "net", buf, 120)) { t->hasnet[k] = 0; return; }
    p = num_at(buf, &fi); p = num_at(p, &fo); p = num_at(p, &bi); p = num_at(p, &bo); p = num_at(p, &dr);
    hpush(t->nhr + k * HIST, t->nnh[k], bps(bi, t->hasnet[k] ? t->nrxb[k] : 0 - 1, dt));
    hpush(t->nht + k * HIST, t->nnh[k], bps(bo, t->hasnet[k] ? t->ntxb[k] : 0 - 1, dt));
    if (t->nnh[k] < HIST) ++t->nnh[k];
    t->nrxf[k] = fi; t->ntxf[k] = fo; t->nrxb[k] = bi; t->ntxb[k] = bo; t->ndrop[k] = dr;
    t->hasnet[k] = 1;
    if (!line_get(info_buf, "netip", t->nip + k * 16, 16)) t->nip[k * 16] = 0;
    if (!line_get(info_buf, "netmode", t->nmode + k * 64, 64)) t->nmode[k * 64] = 0;
    if (k == CTL && !line_get(info_buf, "nic", t->nrouter, 64)) t->nrouter[0] = 0;
}
// the control C4IX's own: /proc/meminfo's heap, used, free, cached and swap
// (KB), and each of its CPUs' time busy and its tasks' shares (cpustat.h)
static char meminfo[1024];
static void control_own(struct machines *t) {
    int n, c, sys;
    n = uslurp("/proc/meminfo", meminfo, sizeof meminfo - 1);
    if (n > 0) {
        meminfo[n] = 0;
        if (line_get(meminfo, "heap", buf, 30)) t->heap[CTL] = (int)num_of(buf);
        if (line_get(meminfo, "used", buf, 30)) t->hused[CTL] = (int)num_of(buf);
        t->m_free = line_get(meminfo, "free", buf, 30) ? (int)num_of(buf) : 0 - 1;
        t->m_cached = line_get(meminfo, "cached", buf, 30) ? (int)num_of(buf) : 0 - 1;
        if (line_get(meminfo, "swap", buf, 30)) {
            t->sslots[CTL] = (int)num_of(buf) / 4;
            t->sused[CTL] = line_get(meminfo, "swapfree", buf, 30) ? t->sslots[CTL] - (int)num_of(buf) / 4 : 0 - 1;
        }
    }
    if (cs_have) memcpy((char *)&cs_a, (char *)&cs_b, sizeof cs_b);
    if (cpu_sample(&cs_b) < 0) return;
    if (cs_have) {
        c = 0;
        while (c < cs_b.h.ncpu && c < MAXC) { t->pct[CTL * MAXC + c] = cpu_load(&cs_a, &cs_b, c); ++c; }
        cpu_shares(&cs_a, &cs_b, tpct, &sys);
    }
    cs_have = 1;
}
// c4pc's own disks (HOST's io, diskio<k>) and the PC's processors (pidle<k>,
// and CPU 0's uptime and idle, which an older c4pc has alone): onto their
// histories, and all of them busy, %, onto tot
static void host_counters(struct machines *t, int dt) {
    int b, c, n, sum, cpu0;
    long long rd, wr, v;
    char key[12], *p;
    n = t->nioh;
    t->has_io = line_get(host_buf, "io", buf, 60);
    if (t->has_io) {
        p = num_at(buf, &rd); num_at(p, &wr);
        hpush(t->iohr, n, kbs(rd, t->io_rd, dt)); hpush(t->iohw, n, kbs(wr, t->io_wr, dt));
        t->io_rd = rd; t->io_wr = wr;
    }
    b = 0;
    while (b < MAXB) {
        ui_cpy(key, "diskio"); ui_num(key + 6, b);
        if (!line_get(host_buf, key, buf, 60)) break;
        p = num_at(buf, &rd); num_at(p, &wr);
        hpush(t->pdhr + b * HIST, n, kbs(rd, t->pdrd[b], dt)); hpush(t->pdhw + b * HIST, n, kbs(wr, t->pdwr[b], dt));
        t->pdrd[b] = rd; t->pdwr[b] = wr;
        ++b;
    }
    t->npd = b;
    if ((t->has_io || b) && t->nioh < HIST) ++t->nioh;
    c = 0;
    while (c < MAXP) {
        ui_cpy(key, "pidle"); ui_num(key + 5, c);
        if (!line_get(host_buf, key, buf, 40)) break;
        v = num_of(buf);
        t->ppct[c] = busy_pct(v, t->pidle[c], dt);
        t->pidle[c] = v;
        ++c;
    }
    t->npp = c;
    // all of them busy: their mean; or CPU 0's alone
    cpu0 = t->nchist[0] ? t->chist[t->nchist[0] - 1] : 0;
    sum = 0; n = 0; c = 0;
    while (c < t->npp) { if (t->ppct[c] >= 0) { sum = sum + t->ppct[c]; ++n; } ++c; }
    hpush(t->tot, t->ntot, n ? sum / n : cpu0);
    if (t->ntot < HIST) ++t->ntot;
}

// the machine called NAME in the list, or a new row for it
static int row_of(struct machines *t, char *name) {
    int k;
    k = CTL + 1;
    while (k < t->n) { if (same(mname(t, k), name)) return k; ++k; }
    if (t->n >= MAXM) return 0 - 1;
    k = t->n;
    ++t->n;
    ui_cpy(mname(t, k), name);
    mname(t, k)[NAMEW - 1] = 0;
    t->id[k] = 0; t->state[k] = S_NONE; t->mb[k] = 0; t->cfg[k] = 0; t->cyc[k] = 0; t->rate[k] = 0;
    t->nhist[k] = 0; t->nchist[k] = 0; t->ncpu[k] = 1;
    row_clear(t, k);
    return k;
}

// a value onto history H (N so far, HIST at most)
static void hist_add(int *h, int *n, int v) {
    int i;
    if (*n < HIST) { h[*n] = v; ++*n; return; }
    i = 0; while (i < HIST - 1) { h[i] = h[i + 1]; ++i; }
    h[HIST - 1] = v;
}
// where row K's CPUs' next values go in their histories: the next place,
// or, the minute full, the last, everything moved back one first
static int cpus_slot(struct machines *t, int k) {
    int c, i;
    if (t->nchist[k] < HIST) return t->nchist[k];
    c = 0;
    while (c < MAXC) {
        i = 0;
        while (i < HIST - 1) { t->chist[(k * MAXC + c) * HIST + i] = t->chist[(k * MAXC + c) * HIST + i + 1]; ++i; }
        ++c;
    }
    t->nchist[k] = HIST - 1;
    return HIST - 1;
}
// row K's CPUs from info_buf: their instructions since the last look, a
// second, onto their histories
static void cpus_from_info(struct machines *t, int k, int dt) {
    int c, nc, at;
    long long v;
    at = cpus_slot(t, k);
    nc = 0; c = 0;
    while (c < MAXC) {
        ui_cpy(buf, "cpu"); ui_num(buf + 3, c);
        line_get(info_buf, buf, buf + 100, 40);
        if (!buf[100]) break;
        v = num_of(buf + 100);
        if (dt > 0 && t->ccyc[k * MAXC + c] && v >= t->ccyc[k * MAXC + c])
            t->chist[(k * MAXC + c) * HIST + at] = (int)((v - t->ccyc[k * MAXC + c]) / dt);
        else t->chist[(k * MAXC + c) * HIST + at] = 0;
        t->ccyc[k * MAXC + c] = v;
        // its time busy: from its idle ms (idle<k>), where c4pc says
        ui_cpy(buf, "idle"); ui_num(buf + 4, c);
        if (line_get(info_buf, buf, buf + 100, 40)) {
            v = num_of(buf + 100);
            t->pct[k * MAXC + c] = busy_pct(v, t->cidle[k * MAXC + c], dt);
            t->cidle[k * MAXC + c] = v;
        } else t->pct[k * MAXC + c] = 0 - 1;
        ++c; ++nc;
    }
    t->ncpu[k] = nc ? nc : 1;
    line_get(info_buf, "processor", buf, 20);
    t->proc[k] = buf[0] ? (int)num_of(buf) : 0;
    ++t->nchist[k];
}

// The list again: the configured machines, then the made ones; each made
// one's instructions a second since the last look, and its CPUs'; the
// control C4IX's; c4pc's CPU 0's time busy
static void refresh(struct machines *t) {
    int k, id, n, now, dt, st, i;
    long long c, up0, idle0;
    char nm[64];
    if (!machines_hv_may()) return;
    now = __time();
    dt = t->at_ms ? now - t->at_ms : 0;
    t->at_ms = now;
    if (t->n < 2) {
        t->n = 2;
        ui_cpy(mname(t, 0), "c4pc"); ui_cpy(mname(t, CTL), "control");
        t->ncpu[0] = 1; t->ncpu[CTL] = 1; t->state[CTL] = S_RUN; t->id[CTL] = 0;
    }
    k = CTL + 1; while (k < t->n) { t->id[k] = 0; t->state[k] = S_NONE; t->cfg[k] = 0; ++k; }
    i = 0;
    while (ureaddir("/vm", i, nm) >= 0) {
        if (nm[0] != '.' && cfg_read(nm) >= 0 && (k = row_of(t, nm)) > CTL) {
            t->cfg[k] = 1;
            line_get(cfg, "mb", buf, 16);
            t->mb[k] = buf[0] ? uatoi(buf) : 256;
        }
        ++i;
    }
    n = *(long *)R_COUNT;
    id = 1;
    while (id < n) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st > 0 && hv(C_INFO, id, (long)info_buf, sizeof info_buf, 0) >= 0) {
            line_get(info_buf, "name", nm, NAMEW);
            if ((k = row_of(t, nm)) > CTL) {
                t->id[k] = id; t->state[k] = st;
                t->mb[k] = (int)info_num("mb");
                c = info_num("cycles");
                t->rate[k] = st == S_RUN && dt > 0 && t->cyc[k] && c >= t->cyc[k] ? (int)((c - t->cyc[k]) / dt) : 0;
                t->cyc[k] = c;
                if (st == S_RUN) { cpus_from_info(t, k, dt); extras_from_info(t, k, dt); net_from_info(t, k, dt); }
                else t->hasnet[k] = 0;
            }
        }
        ++id;
    }
    // the control C4IX: its CPUs
    if (hv(C_INFO, 0, (long)info_buf, sizeof info_buf, 0) >= 0) {
        t->mb[CTL] = (int)info_num("mb");
        cpus_from_info(t, CTL, dt);
        extras_from_info(t, CTL, dt);
        net_from_info(t, CTL, dt);
        if (!line_get(info_buf, "nic", nic0, sizeof nic0)) nic0[0] = 0;
        control_own(t);
        c = 0; i = 0; while (i < t->ncpu[CTL]) { c = c + t->ccyc[CTL * MAXC + i]; ++i; }
        t->rate[CTL] = dt > 0 && t->cyc[CTL] && c >= t->cyc[CTL] ? (int)((c - t->cyc[CTL]) / dt) : 0;
        t->cyc[CTL] = c;
    }
    // c4pc's CPU 0: the share of the time it was busy
    if (hv(C_HOST, (long)host_buf, sizeof host_buf, 0, 0) >= 0) {
        line_get(host_buf, "uptime", buf, 30); up0 = num_of(buf);
        line_get(host_buf, "idle", buf, 30); idle0 = num_of(buf);
        i = cpus_slot(t, 0);
        t->chist[i] = t->up0 && up0 > t->up0 ? (int)(100 - ((idle0 - t->idle0) * 100) / (up0 - t->up0)) : 0;
        ++t->nchist[0];
        t->up0 = up0; t->idle0 = idle0;
        host_counters(t, dt);
    } else host_buf[0] = 0;
    // a machine gone from both (its vm.cfg removed, deleted): out of the list
    k = CTL + 1;
    while (k < t->n) {
        if (!t->cfg[k] && !t->id[k]) {
            i = k;
            while (i < t->n - 1) {
                ui_cpy(mname(t, i), mname(t, i + 1));
                t->id[i] = t->id[i + 1]; t->state[i] = t->state[i + 1]; t->mb[i] = t->mb[i + 1]; t->cfg[i] = t->cfg[i + 1];
                t->cyc[i] = t->cyc[i + 1]; t->rate[i] = t->rate[i + 1]; t->nhist[i] = t->nhist[i + 1];
                t->ncpu[i] = t->ncpu[i + 1]; t->nchist[i] = t->nchist[i + 1]; t->proc[i] = t->proc[i + 1];
                memcpy((char *)(t->hist + i * HIST), (char *)(t->hist + (i + 1) * HIST), HIST * sizeof(int));
                memcpy((char *)(t->chist + i * MAXC * HIST), (char *)(t->chist + (i + 1) * MAXC * HIST), MAXC * HIST * sizeof(int));
                memcpy((char *)(t->ccyc + i * MAXC), (char *)(t->ccyc + (i + 1) * MAXC), MAXC * sizeof(long long));
                row_move(t, i, i + 1);
                ++i;
            }
            --t->n;
            if (t->sel >= t->n) t->sel = t->n - 1;
            if (t->form_row >= k) t->form_row = 0 - 1;
        } else ++k;
    }
    k = 1;
    while (k < t->n) { hist_add(t->hist + k * HIST, t->nhist + k, t->rate[k]); ++k; }
    // the switch's traffic: every card's bytes in, a second (what each sends another receives)
    c = 0; k = CTL;
    while (k < t->n) { if (t->hasnet[k] && t->nnh[k]) c = c + t->nhr[k * HIST + t->nnh[k] - 1]; ++k; }
    hpush(t->nall, t->nnall, (int)c);
    if (t->nnall < HIST) ++t->nnall;
}

// the chosen machine's screen into the images, at the size the page last
// had for it (Summary's or Console's), in strips that each fit the
// display's command ring
static void grab(struct machines *t) {
    int k, s, id;
    t->shown = 0 - 1;
    if (t->sel < CTL || (t->view ? t->vpage != 0 : t->tab > T_CON) || t->sw < 32 || t->sh < STRIP) return;
    if (t->sel > CTL && (!up(t, t->sel) || has_guest())) return;
    id = t->sel == CTL ? 0 : t->id[t->sel];
    if (hv(C_THUMB, id, (long)thumb, t->sw, t->sh) < 0) return;
    s = 0; k = 0;
    while (s < t->sh) { d_imgdef(IMG_ID + k, t->sw, STRIP, thumb + s * t->sw); s = s + STRIP; ++k; }
    t->shown = t->sel;
}

static void say(struct machines *t, char *s) { ui_cpy(t->status, s); }

// `vm ARGS...` in the background: its id, or -1
static int run_vm(struct machines *t, char *a1, char *a2) {
    char *av[4];
    int id;
    if (!vmpath[0] && !desk_which("vm", vmpath)) ui_cpy(vmpath, "/bin/vm");
    av[0] = "vm"; av[1] = a1; av[2] = a2; av[3] = 0;
    id = spawn(vmpath, a2 ? 3 : 2, av);
    return id;
}

static int not_guest(struct machines *t, int k) {
    if (k == 0) { say(t, "c4pc is the PC: there is nothing to do to it here."); return 1; }
    if (k == CTL) { say(t, "The control C4IX is this one: Go > Shut Down or Restart."); return 1; }
    return k >= t->n;
}

static void start_one(struct machines *t, int k) {
    int fd, o1, o2;
    if (not_guest(t, k) || up(t, k)) return;
    if (t->pid) { say(t, "Wait: another machine is being started."); return; }
    if (!t->cfg[k] && t->id[k]) {                       // made by `vm new`: as it was made
        if (hv(C_START, t->id[k], 0, 0, 0) < 0) say(t, "It did not start: is there memory for it?");
        else { ui_cpy(t->status, mname(t, k)); ui_cat(t->status, ": started"); }
        return;
    }
    // from its vm.cfg, as it says now: what was made of it before, gone first
    if (t->id[k]) hv(C_DELETE, t->id[k], 0, 0, 0);
    // what vm up says, into /vm/NAME/start.log (its output and errors)
    upathjoin(path, 128, "/vm", mname(t, k));
    upathjoin(path, 128, path, "start.log");
    fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE);
    if (fd >= 0) { o1 = udup(1); o2 = udup(2); udup2(fd, 1); udup2(fd, 2); }
    t->pid = run_vm(t, "up", mname(t, k));
    if (fd >= 0) { udup2(o1, 1); udup2(o2, 2); uclose(o1); uclose(o2); uclose(fd); }
    if (t->pid < 0) { t->pid = 0; say(t, "vm did not run (is /bin/vm there?)"); return; }
    ui_cpy(t->job, mname(t, k));
    ui_cpy(t->status, mname(t, k)); ui_cat(t->status, ": starting (vm up reads its kernel and boot archive)...");
}

static void stop_one(struct machines *t, int k, int now) {
    if (not_guest(t, k) || !up(t, k)) return;
    hv(C_STOP, t->id[k], now, 0, 0);
    ui_cpy(t->status, mname(t, k)); ui_cat(t->status, now ? ": stopped" : ": shutting down (SIGTERM, as the power button)");
}

// Pause, or Resume a paused one
static void pause_one(struct machines *t, int k) {
    if (not_guest(t, k)) return;
    ui_cpy(t->status, mname(t, k));
    if (t->state[k] == S_PAUSE) ui_cat(t->status, hv(C_RESUME, t->id[k], 0, 0, 0) < 0 ? ": not resumed" : ": resumed");
    else if (t->state[k] == S_RUN) ui_cat(t->status, hv(C_PAUSE, t->id[k], 0, 0, 0) < 0 ? ": not paused" : ": paused (Resume goes on)");
    else ui_cat(t->status, ": not running");
}
// ---- the view of a machine's screen. c4pc draws it into this window
// itself (the display's GUEST, GUI_CAP_GUEST), whenever it changed (VIEW's
// count, every 33 ms: machines_fast). While the view has the keys (a click
// on it; Ctrl+Alt+Home, a click elsewhere or another window lets go) the
// keys and the mouse are the machine's (INPUT), the pointer over it moved
// to the same place in the machine's screen; a program there that has the
// pointer (VIEW's flag 4) gets the mouse locked to the view (term.c's lock,
// machines_lock_ev). A machine that has stopped shows the screen c4pc kept
// of it (THUMB), which is saved in /vm/NAME/screen.ppm for after a restart ----
static int has_guest() { return (*(long *)GUI_CAPS & GUI_CAP_GUEST) != 0; }
static void pane_release(struct machines *t, char *why) {
    if (t->grab && t->gid) hv(C_INPUT, t->gid, 6, 0, 0);
    t->grab = 0; t->gid = 0; t->vbtn = 0; t->locked = 0;
    if (why) say(t, why);
}
static void pane_take(struct machines *t) {
    if (!t->vid || (t->grab && t->gid == t->vid)) return;
    pane_release(t, 0);
    t->grab = 1; t->gid = t->vid;
    hv(C_INPUT, t->gid, 6, 1, 0);
    ui_cpy(t->status, "Typing to "); ui_cat(t->status, mname(t, t->sel));
    ui_cat(t->status, ". Ctrl+Alt+Home, or a click outside its screen, lets go.");
}
// a point in the window, on the view, in the machine's pixels: x | y << 16
static int pane_xy(struct machines *t, int x, int y) {
    int gx, gy;
    gx = (x - t->vx) * t->gw / t->vw; gy = (y - t->vy) * t->gh / t->vh;
    if (gx < 0) gx = 0;
    if (gy < 0) gy = 0;
    if (gx >= t->gw) gx = t->gw - 1;
    if (gy >= t->gh) gy = t->gh - 1;
    return gx | gy << 16;
}
static int in_pane(struct machines *t, int x, int y) {
    return t->vid && t->vw > 0 && x >= t->vx && y >= t->vy && x < t->vx + t->vw && y < t->vy + t->vh;
}
static int ppm_num(int *p, int n) {
    int v;
    while (*p < n && (ppm[*p] < '0' || ppm[*p] > '9')) *p = *p + 1;
    v = 0;
    while (*p < n && ppm[*p] >= '0' && ppm[*p] <= '9') { v = v * 10 + ppm[*p] - '0'; *p = *p + 1; }
    return v;
}
static void kept_path(struct machines *t, int k) { upathjoin(path, 128, "/vm", mname(t, k)); upathjoin(path, 128, path, "screen.ppm"); }
// row K's machine's kept screen into kbuf: its size, w | h << 16, or 0.
// c4pc's (it stopped since c4pc started), else /vm/NAME/screen.ppm's
static int kept_get(struct machines *t, int k) {
    int w, h, n, p, i;
    if (t->id[k] && hv(C_VIEW, t->id[k], (long)vinfo, 0, 0) < 0 && (vinfo[2] & 2)) {
        w = vinfo[0]; h = vinfo[1];
        if (w > 0 && h > 0 && w * h <= KEEP_MAX && hv(C_THUMB, t->id[k], (long)kbuf, w, h) == 1) return w | h << 16;
    }
    kept_path(t, k);
    n = uslurp(path, ppm, KEEP_MAX * 3 + 64);
    if (n < 11 || ppm[0] != 'P' || ppm[1] != '6') return 0;
    p = 2; w = ppm_num(&p, n); h = ppm_num(&p, n); ppm_num(&p, n);
    p = p + 1;
    if (w <= 0 || h <= 0 || w * h > KEEP_MAX || p + w * h * 3 > n) return 0;
    i = 0;
    while (i < w * h) { kbuf[i] = (ppm[p] & 255) << 16 | (ppm[p + 1] & 255) << 8 | (ppm[p + 2] & 255); p = p + 3; ++i; }
    return w | h << 16;
}
// row K's machine has stopped: c4pc's kept screen of it into /vm/NAME/screen.ppm
static void kept_save(struct machines *t, int k) {
    int w, h, n, i, fd;
    if (!t->id[k] || hv(C_VIEW, t->id[k], (long)vinfo, 0, 0) >= 0 || !(vinfo[2] & 2)) return;
    w = vinfo[0]; h = vinfo[1];
    if (w <= 0 || h <= 0 || w * h > KEEP_MAX || hv(C_THUMB, t->id[k], (long)kbuf, w, h) != 1) return;
    ui_cpy(ppm, "P6\n"); ui_num(buf, w); ui_cat(ppm, buf); ui_cat(ppm, " "); ui_num(buf, h); ui_cat(ppm, buf); ui_cat(ppm, "\n255\n");
    n = ui_len(ppm); i = 0;
    while (i < w * h) { ppm[n] = kbuf[i] >> 16; ppm[n + 1] = kbuf[i] >> 8; ppm[n + 2] = kbuf[i]; n = n + 3; ++i; }
    kept_path(t, k);
    fd = uopen(path, O_WR + O_CREATE + O_TRUNCATE);
    if (fd >= 0) { write(fd, ppm, n); uclose(fd); }
}

static void attach_one(struct machines *t, int k) {
    if (not_guest(t, k)) return;
    pane_release(t, 0);
    if (t->state[k] == S_RUN) { hv(C_ATTACH, t->id[k], 0, 0, 0); t->att = t->id[k]; }
    else say(t, t->state[k] == S_PAUSE ? "It is paused: Resume it first." : "It is not running: Start it first.");
}

// Delete: asked first
static void delete_ask(struct win *w, int k) {
    struct machines *t;
    t = S(w);
    if (not_guest(t, k)) return;
    if (up(t, k)) { msgbox(w, mname(t, k), "Stop it first: a machine that runs, or is paused, is not deleted.", 0, A_NONE); return; }
    ui_cpy(why_title, "Delete "); ui_cat(why_title, mname(t, k));
    ui_cpy(start_log, "Delete "); ui_cat(start_log, mname(t, k));
    ui_cat(start_log, "? /vm/"); ui_cat(start_log, mname(t, k));
    ui_cat(start_log, " is removed -- its vm.cfg and its disk images -- and cannot be had back.");
    msgbox(w, why_title, start_log, 1, A_DEL);
}
// the chosen machine gone: out of the hypervisor, /vm/NAME's files, it
static void delete_one(struct machines *t, int k) {
    char dir[96], f[64];
    int n;
    if (not_guest(t, k) || up(t, k)) return;
    if (t->id[k] && hv(C_DELETE, t->id[k], 0, 0, 0) < 0) { say(t, "It could not be taken out of the hypervisor."); return; }
    upathjoin(dir, 96, "/vm", mname(t, k));
    n = 0;
    while (ureaddir(dir, 0, f) >= 0 && n < 1000) {
        upathjoin(path, 128, dir, f);
        if (uunlink(path) < 0) { ui_cpy(t->status, path); ui_cat(t->status, " could not be removed"); return; }
        ++n;
    }
    uunlink(dir);
    __c4_opcode(0, 0, 0, 252);              // sync (SYS_SYNC)
    ui_cpy(t->status, mname(t, k)); ui_cat(t->status, ": deleted");
    t->form_row = 0 - 1;
    refresh(t);
    if (t->sel >= t->n) t->sel = t->n - 1;
}

// ---- the form: Hardware and Options ----

// Network's choices: c4pc's networks (C_NETINFO's "network I NAME ..."
// lines: nat, lan, then vm network's), then none; and NAME if it is none of them (a network deleted)
static char *net_items[N_NET];
static char net_names[N_NET * 16];
static char net_info[4096];
static int net_list(char *name) {
    char *p;
    int n, k;
    n = 0;
    if (!(__c4_info() & C4I_HV_BIT) || hv(C_NETINFO, (long)net_info, sizeof net_info, 0, 0) < 0) net_info[0] = 0;
    p = net_info;
    while (*p && n < N_NET - 2) {
        if (p[0] == 'n' && p[1] == 'e' && p[2] == 't' && p[3] == 'w' && p[4] == 'o') {
            // "network I NAME ...": the third word
            k = 0; while (*p && *p != ' ') ++p; while (*p == ' ') ++p;
            while (*p && *p != ' ') ++p; while (*p == ' ') ++p;
            while (*p && *p != ' ' && *p != 10 && k < 15) { net_names[n * 16 + k] = *p; ++k; ++p; }
            net_names[n * 16 + k] = 0;
            net_items[n] = net_names + n * 16;
            ++n;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    // an older c4pc's, which does not say: its two
    if (!n) { ui_cpy(net_names, "nat"); net_items[0] = net_names; ui_cpy(net_names + 16, "lan"); net_items[1] = net_names + 16; n = 2; }
    net_items[n] = "none"; ++n;
    k = 0; while (k < n && !same(net_items[k], name)) ++k;
    if (k == n && name[0] && n < N_NET) { ui_ncpy(net_names + (N_NET - 1) * 16, name, 16); net_items[n] = net_names + (N_NET - 1) * 16; ++n; }
    return n;
}

static int drop_of(struct ui_drop *d, char *v, char **items, int n) {
    int k;
    d->items = items; d->n = n; d->open = 0; d->hover = 0; d->sel = 0;
    k = 0; while (k < n) { if (same(items[k], v)) d->sel = k; ++k; }
    return d->sel;
}
// row K's vm.cfg into the form
static void form_load(struct machines *t, int k) {
    int i;
    t->form_row = k; t->focus = 0 - 1; t->nd_on = 0; t->nd_focus = 0;
    i = 0; while (i < N_F) { fv(t, i)[0] = 0; t->fcaret[i] = 0; ++i; }
    if (!guest(t, k) || !t->cfg[k] || cfg_read(mname(t, k)) < 0) return;
    ui_cpy(fv(t, F_NAME), mname(t, k));
    line_get(cfg, "mb", fv(t, F_MB), 16); if (!fv(t, F_MB)[0]) ui_cpy(fv(t, F_MB), "256");
    line_get(cfg, "cpus", buf, 8); if (!buf[0]) ui_cpy(buf, "1");
    drop_of(&t->dcpu, buf, cpu_items, 4);
    line_get(cfg, "mmu", buf, 8); drop_of(&t->dmmu, same(buf, "no") ? "no" : "yes", yn_items, 2);
    line_get(cfg, "disk", fv(t, F_DISK), 128);
    line_get(cfg, "swap", fv(t, F_SWAP), 128);
    line_get(cfg, "cdrom", fv(t, F_CD), 128);
    // its network: vm.cfg's net line whole in the field (lan's address kept),
    // its first word the list's choice (bridge is lan; none said is nat)
    line_get(cfg, "net", fv(t, F_NET), 128);
    i = 0; while (fv(t, F_NET)[i] && fv(t, F_NET)[i] != ' ' && i < 15) { buf[i] = fv(t, F_NET)[i]; ++i; }
    buf[i] = 0;
    if (!buf[0]) ui_cpy(buf, "nat");
    if (same(buf, "bridge")) ui_cpy(buf, "lan");
    drop_of(&t->dnet, buf, net_items, net_list(buf));
    line_get(cfg, "boot", fv(t, F_ARCH), 128);
    drop_of(&t->dboot, "", boot_items, 2); t->dboot.sel = same(fv(t, F_ARCH), "-") ? 1 : 0;
    line_get(cfg, "kernel", fv(t, F_KERNEL), 128);
    line_get(cfg, "args", fv(t, F_ARGS), 128);
    line_get(cfg, "autostart", buf, 8); t->fauto = same(buf, "yes");
    i = 0; while (i < N_F) { t->fcaret[i] = ui_len(fv(t, i)); ++i; }
}
static int is_path_field(int f) { return f == F_DISK || f == F_SWAP || f == F_CD || f == F_KERNEL || f == F_ARCH; }
static int is_drop_field(int f) { return f == F_CPUS || f == F_MMU || f == F_BOOT || f == F_NET; }
static struct ui_drop *drop_for(struct machines *t, int f) { return f == F_CPUS ? &t->dcpu : f == F_MMU ? &t->dmmu : f == F_NET ? &t->dnet : &t->dboot; }
// a name for a machine: letters, digits, - and _ (vm.c's rule)
static int good_name(char *s) {
    int k;
    k = 0;
    while (s[k]) {
        if (!((s[k] >= 'a' && s[k] <= 'z') || (s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= '0' && s[k] <= '9') || s[k] == '-' || s[k] == '_')) return 0;
        ++k;
    }
    return k > 0 && k < 24 && !same(s, "images") && !same(s, "control");
}
// does field F hold what it may: the memory a number from 16 to 1024; a
// file named, one there (pc and none for the CD)
static int field_ok(struct machines *t, int f) {
    long st[4];
    char *v;
    v = fv(t, f);
    if (f == F_MB) return ui_num_ok(v, 16, 1024);
    // its own name, or one no machine has (not a number, which vm reads as one)
    if (f == F_NAME) {
        if (same(v, mname(t, t->form_row))) return 1;
        if (!good_name(v) || (v[0] >= '0' && v[0] <= '9')) return 0;
        upathjoin(path, 128, "/vm", v);
        return ureaddir(path, 0, buf) < 0;
    }
    if (!is_path_field(f) || !v[0]) return f != F_KERNEL;
    if (f == F_CD && (same(v, "pc") || same(v, "none"))) return 1;
    if (f == F_ARCH && same(v, "-")) return 1;
    // the host's system (libjs's hypervisor in the browser: vm.c host:)
    if ((f == F_KERNEL || f == F_ARCH) && !memcmp(v, "host:", 5) && v[5]) return 1;
    return ustat(v, st) >= 0 && st[0] == 2;
}
// the form's fields of tab TAB: the first and last
static void tab_fields(int tab, int *first, int *last) {
    if (tab == T_HW) { *first = F_MB; *last = F_NET; } else { *first = F_NAME; *last = F_AUTO; }
}
// "Boots from": DISK, boot - and --root hd0p1 first in args; or the system's
// archive again, and no --root. Into the form's ARGS and ARCH
// Options' Boots from: disk puts --root hd0p1 first; its archive again
// puts back the --root it had then (vm.cfg's archiveroot, vm.c boot_set's),
// and the archive kept (archive); every other argument stays as it is
static void bootfrom_args(struct machines *t, int disk) {
    char out[220], *p, sys[40], had[32], keep[128];
    int k, n0;
    out[0] = 0;
    had[0] = 0; keep[0] = 0;
    if (!disk && cfg_read(mname(t, t->form_row)) >= 0) { line_get(cfg, "archiveroot", had, 32); line_get(cfg, "archive", keep, 128); }
    if (disk) ui_cpy(out, "--root hd0p1");
    else if (had[0] && !same(had, "-")) { ui_cpy(out, "--root "); ui_cat(out, had); }
    p = fv(t, F_ARGS);
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        k = 0; while (p[k] && p[k] != ' ') ++k;
        if (k == 6 && !memcmp(p, "--root", 6)) { p = p + k; while (*p == ' ') ++p; while (*p && *p != ' ') ++p; continue; }
        if (out[0]) ui_cat(out, " ");
        n0 = ui_len(out);
        if (n0 + k < 126) { memcpy(out + n0, p, k); out[n0 + k] = 0; }
        p = p + k;
    }
    ui_ncpy(fv(t, F_ARGS), out, 127);
    if (disk) ui_cpy(fv(t, F_ARCH), "-");
    else {
        cfg_read(mname(t, t->form_row));
        line_get(cfg, "system", sys, 40);
        if (keep[0]) ui_cpy(fv(t, F_ARCH), keep);
        else if (!memcmp(fv(t, F_KERNEL), "host:", 5)) ui_cpy(fv(t, F_ARCH), same(sys, "c4dos") ? "host:c4dos" : "host:c4ix");
        else if (sizeof(long) == 8 && !kernel32(fv(t, F_KERNEL)))
            ui_cpy(fv(t, F_ARCH), same(sys, "c4dos") ? "/vm/images/c4dos64.tar" : same(sys, "c4ke") ? "/vm/images/c4ke64.tar" : "/vm/images/c4ix64.tar");
        else ui_cpy(fv(t, F_ARCH), same(sys, "c4dos") ? "/vm/images/c4dos.tar" : "/vm/images/c4ix.tar");
    }
    t->fcaret[F_ARGS] = ui_len(fv(t, F_ARGS)); t->fcaret[F_ARCH] = ui_len(fv(t, F_ARCH));
}
// `vm rename OLD NEW`, waited for: 1 renamed, 0 not (the console says why)
static int rename_one(char *old, char *new) {
    char *av[5];
    int id;
    if (!vmpath[0] && !desk_which("vm", vmpath)) ui_cpy(vmpath, "/bin/vm");
    av[0] = "vm"; av[1] = "rename"; av[2] = old; av[3] = new; av[4] = 0;
    id = spawn(vmpath, 4, av);
    return id >= 0 && uwait(id) == 0;
}
// Apply: the form's values into vm.cfg (each field that holds what it may),
// then the machine renamed if its Name was changed
static void form_apply(struct machines *t) {
    char *nm;
    int f, bad;
    if (!guest(t, t->form_row)) return;
    nm = mname(t, t->form_row);
    bad = 0; f = 0;
    while (f < N_F) { if (!is_drop_field(f) && f != F_AUTO && !field_ok(t, f)) bad = 1; ++f; }
    if (bad) { say(t, "Not written: a field edged in red holds what it may not."); return; }
    cfg_set(nm, "mb", fv(t, F_MB));
    cfg_set(nm, "cpus", cpu_items[t->dcpu.sel]);
    cfg_set(nm, "mmu", yn_items[t->dmmu.sel]);
    cfg_set(nm, "disk", fv(t, F_DISK)[0] ? fv(t, F_DISK) : "");
    cfg_set(nm, "swap", fv(t, F_SWAP));
    cfg_set(nm, "cdrom", fv(t, F_CD)[0] && !same(fv(t, F_CD), "none") ? fv(t, F_CD) : "");
    // its network: the line as it was when the choice is still its first
    // word (lan's address kept), else the choice
    f = 0; while (fv(t, F_NET)[f] && fv(t, F_NET)[f] != ' ' && f < 15) { buf[f] = fv(t, F_NET)[f]; ++f; }
    buf[f] = 0;
    if (same(buf, "bridge")) ui_cpy(buf, "lan");
    cfg_set(nm, "net", same(buf, net_items[t->dnet.sel]) ? fv(t, F_NET) : net_items[t->dnet.sel]);
    cfg_set(nm, "kernel", fv(t, F_KERNEL));
    cfg_set(nm, "boot", fv(t, F_ARCH)[0] ? fv(t, F_ARCH) : "-");
    cfg_set(nm, "args", fv(t, F_ARGS));
    if (!cfg_set(nm, "autostart", t->fauto ? "yes" : "no")) { say(t, "vm.cfg was not written."); return; }
    ui_cpy(t->status, nm); ui_cat(t->status, up(t, t->form_row) ? ": written, for its next start" : ": written");
    if (!same(fv(t, F_NAME), nm)) {
        if (rename_one(nm, fv(t, F_NAME))) {
            ui_cpy(t->status, nm); ui_cat(t->status, " is now "); ui_cat(t->status, fv(t, F_NAME));
            ui_ncpy(nm, fv(t, F_NAME), NAMEW - 1);          // its row, under the new name
            refresh(t);
        } else {
            ui_cpy(t->status, nm); ui_cat(t->status, ": not renamed (vm rename "); ui_cat(t->status, nm);
            ui_cat(t->status, " "); ui_cat(t->status, fv(t, F_NAME)); ui_cat(t->status, " in a Terminal says why)");
        }
    }
    form_load(t, t->form_row);
}

// ---- Create VM ----

// the form's rows, top down: Network is a list of its own (no text in cv);
// the ISO file's row is shown for "an ISO file" alone. Its rows' y, the
// Network row two lines high (nat's and lan's words)
// CF_SPARSE: the disk image sparse (plan-2gb A5), a checkbox; Linux on
// OpenRISC's /home too (plan or1k-sparse P2)
enum { CF_NET = 8, CF_SPARSE = 9, N_CROWS = 10, CF_W = 120, CF_X = 230 };
static int cf_order[N_CROWS] = { CF_NAME, CF_SYS, CF_ISO, CF_MB, CF_CPUS, CF_DISK, CF_SPARSE, CF_SWAP, CF_NET, CF_AUTO };
static int csys_or1k(struct machines *t);
static int cdisk_default(struct machines *t);
// row F shown: the ISO file's for an ISO
static int cf_shown(struct machines *t, int f) {
    if (f == CF_ISO) return t->csys.sel == sysv_iso;
    return 1;
}
static int crow_y(struct machines *t, int y, int f) {
    int k, py;
    k = 0; py = y + 28;
    while (k < N_CROWS && cf_order[k] != f) {
        if (cf_shown(t, cf_order[k])) py = py + FROW + (cf_order[k] == CF_NET ? 16 : 0);
        ++k;
    }
    return py;
}
// a machine of that name: one in the list (the hypervisor's, and each
// /vm/NAME/vm.cfg), or a folder /vm/NAME
static int name_taken(struct machines *t, char *s) {
    int k;
    k = CTL + 1;
    while (k < t->n) { if (same(mname(t, k), s)) return 1; ++k; }
    upathjoin(path, 128, "/vm", s);
    return ureaddir(path, 0, buf) >= 0 || ustat(path, (long *)buf) >= 0;
}
static void create_open(struct machines *t) {
    int i;
    sys_pick();
    t->create = 1; t->cfocus = CF_NAME; t->cauto = 0; t->cmb_said = 0; t->cdisk_said = 0; t->csparse = 1;
    i = 0; while (i < N_CF) { cv(t, i)[0] = 0; t->ccaret[i] = 0; ++i; }
    drop_of(&t->csys, "", sysv_items, sysv_n); t->csys.sel = 0;
    drop_of(&t->ccpus, "1", cpu_items, 4);
    drop_of(&t->cnet, "nat", net_items, net_list("nat"));
    ui_cpy(cv(t, CF_MB), "256"); ui_num(cv(t, CF_DISK), cdisk_default(t)); ui_cpy(cv(t, CF_SWAP), "0");
    i = 0; while (i < N_CF) { t->ccaret[i] = ui_len(cv(t, i)); ++i; }
}
static int cfield_ok(struct machines *t, int f) {
    long st[4];
    if (f == CF_NAME) {
        // letters and digits, not a digit first (vm reads that as a
        // machine's number), and no machine of that name already
        if (!good_name(cv(t, f)) || (cv(t, f)[0] >= '0' && cv(t, f)[0] <= '9')) return 0;
        return !name_taken(t, cv(t, f));
    }
    if (f == CF_ISO) return t->csys.sel != sysv_iso || (ustat(cv(t, f), st) >= 0 && st[0] == 2);
    if (f == CF_MB) return ui_num_ok(cv(t, f), 16, 1024);
    if (f == CF_DISK) return ui_num_ok(cv(t, f), 0, 1048575);    // vm says no past what its kernel and disk take
    if (f == CF_SWAP) return ui_num_ok(cv(t, f), 0, 2048);
    return 1;
}
static void create_go(struct machines *t) {
    char cmd[300];
    int f;
    if (good_name(cv(t, CF_NAME)) && name_taken(t, cv(t, CF_NAME))) {
        ui_cpy(t->status, "Not made: there is a machine "); ui_cat(t->status, cv(t, CF_NAME)); ui_cat(t->status, " already. Choose another name.");
        return;
    }
    f = 0;
    while (f < N_CF) { if (!cfield_ok(t, f)) { ui_cpy(t->status, "Not made: "); ui_cat(t->status, c_label[f]); ui_cat(t->status, " is not right (edged in red)."); return; } ++f; }
    // in a Terminal: the image being written shows there, and any error
    ui_cpy(cmd, "vm create "); ui_cat(cmd, cv(t, CF_NAME)); ui_cat(cmd, " "); ui_cat(cmd, cv(t, CF_MB));
    ui_cat(cmd, " "); ui_cat(cmd, cv(t, CF_DISK)); ui_cat(cmd, " ");
    ui_cat(cmd, t->csys.sel == sysv_iso ? cv(t, CF_ISO) : sysv_names[t->csys.sel]);
    if (t->ccpus.sel) { ui_cat(cmd, " cpus="); ui_cat(cmd, cpu_items[t->ccpus.sel]); }
    if (sysv_bits && sysv_bits[t->csys.sel] == 32) ui_cat(cmd, " bits=32");
    if (uatoi(cv(t, CF_SWAP)) > 0) { ui_cat(cmd, " swap="); ui_cat(cmd, cv(t, CF_SWAP)); }
    ui_cat(cmd, " net="); ui_cat(cmd, net_items[t->cnet.sel]);
    if (t->cauto) ui_cat(cmd, " autostart");
    if (!t->csparse && (uatoi(cv(t, CF_DISK)) > 0 || csys_or1k(t))) ui_cat(cmd, " --full");
    run_command(cmd);
    t->create = 0;
    ui_cpy(t->status, cv(t, CF_NAME)); ui_cat(t->status, ": being made in a Terminal; then Start.");
}

// Shut Down or Restart (CMD) from the Go menu while machines run: they
// shut down first, in Machines' window, each as its power button asks,
// with how it goes; then CMD. 1 if it was taken so, 0 if none run
int machines_before_power(char *cmd) {
    int n, id, st, i;
    struct win *w;
    struct machines *t;
    if (!machines_hv_may()) return 0;
    n = 0; id = 1;
    while (id < *(long *)R_COUNT) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st == S_RUN || st == S_PAUSE) ++n;
        ++id;
    }
    if (!n) return 0;
    if ((i = machines_open()) < 0) return 0;
    w = win_get(i);
    t = S(w);
    ui_ncpy(t->power_cmd, cmd, 15);
    t->power = now_ms();
    if (!t->power) t->power = 1;
    id = 1;
    while (id < *(long *)R_COUNT) {
        st = hv(C_STATE, id, 0, 0, 0);
        if (st == S_PAUSE) { hv(C_RESUME, id, 0, 0, 0); st = S_RUN; }
        if (st == S_RUN) hv(C_STOP, id, 0, 0, 0);
        ++id;
    }
    refresh(t);
    mark_win_dirty(w);
    return 1;
}
// how many of the list run (or are paused)
static int n_running(struct machines *t) {
    int k, n;
    n = 0; k = CTL + 1;
    while (k < t->n) { if (up(t, k)) ++n; ++k; }
    return n;
}

// the desktop's Games icon (shell.c; plan-mixedword X6): there where the
// hypervisor runs 32-bit machines (the games are 32-bit: c4pc.elf's and
// c4pc64.elf's, and c4pcw64.elf's that says "words 32 64")
int machines_games_ok() {
    char w[40];
    if (!(__c4_info() & C4I_HV_BIT)) return 0;
    if (sizeof(long) == 4) return 1;
    if (!machines_hv_may()) return 0;
    if (hv(C_HOST, (long)host_buf, sizeof host_buf, 0, 0) < 0) return 0;
    return line_get(host_buf, "words", w, 40) && w[0] == '3' && w[1] == '2';
}
// ... its click: `vm games` in the background (it makes, starts and asks
// for the view of machine games), and Machines, which shows it
int machines_games() {
    char *av[3];
    if (!vmpath[0] && !desk_which("vm", vmpath)) ui_cpy(vmpath, "/bin/vm");
    av[0] = "vm"; av[1] = "games"; av[2] = 0;
    if (spawn(vmpath, 2, av) < 0) return 0 - 1;
    return machines_open();
}
int machines_open() {
    int i, k;
    struct win *w;
    w = win_first();
    while (w) { if (w->used && w->kind == K_VMS) { win_raise(w->id); return w->id; } w = w->next; }
    i = win_open(K_VMS, "Machines", 820, 600, sizeof(struct machines));
    if (i < 0) return i;
    w = win_get(i);
    S(w)->ltop = 0 - 1; S(w)->form_row = 0 - 1; S(w)->focus = 0 - 1; S(w)->shown = 0 - 1; S(w)->kept = 0 - 1;
    // which look: as last chosen (/etc/machines.cfg), Proxmox's at first
    k = uslurp("/etc/machines.cfg", buf, 60);
    if (k > 0) { buf[k] = 0; line_get(buf, "view", buf + 100, 8); S(w)->view = same(buf + 100, "1"); }
    view_marks(S(w)->view);
    wk_menu(i, view_menu, 1);
    if (!(__c4_info() & C4I_HV_BIT)) say(S(w), "No hypervisor here: GRUB's \"C4PC hypervisor\" entries boot one.");
    else {
        // the hypervisor's window is a device's: the desktop may read it
        // only once it has asked (under the MMU), and only root may ask
        if (!machines_hv_may()) say(S(w), "Machines drives the hypervisor, which only root may: as another user, vm through doas (doas vm list).");
        else { refresh(S(w)); say(S(w), "Ready."); }
    }
    S(w)->sel = S(w)->n > CTL + 1 ? CTL + 1 : 0;
    mark_dirty();
    return i;
}

// the Log's source for row K: 0 c4pc's, 1 the control's, id + 1 a guest's
static int log_which(struct machines *t, int k) { return k == 0 ? 0 : k == CTL ? 1 : t->id[k] ? t->id[k] + 1 : 0 - 1; }
static void log_fetch(struct machines *t) {
    int w;
    logbuf[0] = 0;
    if ((w = log_which(t, t->sel)) < 0 || hv(C_LOG, (long)logbuf, LOGW + 1, w, 0) < 0) logbuf[0] = 0;
    logbuf[LOGW] = 0;
    logclean(logbuf);                  // its control codes, a program's own screen, UTF-8 (logclean.h)
}
// /vm/NAME/start.log, its last 400 bytes from a line's start, into start_log
static void why(char *name) {
    int n, k;
    char *p;
    upathjoin(path, 128, "/vm", name);
    upathjoin(path, 128, path, "start.log");
    start_log[0] = 0;
    if ((n = uslurp(path, logbuf, LOGW)) <= 0) return;
    logbuf[n] = 0;
    while (n > 0 && (logbuf[n - 1] == 10 || logbuf[n - 1] == 13 || logbuf[n - 1] == ' ')) logbuf[--n] = 0;
    k = n > 400 ? n - 400 : 0;
    if (k) { while (logbuf[k] && logbuf[k] != 10) ++k; if (logbuf[k]) ++k; }
    p = logbuf + k;
    k = 0;
    while (*p && k < (int)sizeof start_log - 1) { start_log[k] = *p == 10 ? ' ' : *p; ++k; ++p; }
    start_log[k] = 0;
    logbuf[0] = 0;
}
// the last of the lines in S (newlines turned to spaces by why: its last sentence)
static char *last_line(char *s) {
    char *p, *q;
    p = s; q = s;
    while (*p) { if (p[0] == 'v' && p[1] == 'm' && p[2] == ':' && p > s) q = p; ++p; }
    return q;
}

// row K chosen and its screen shown (Summary's or Console's, VMware's page), the window raised
static void show_row(struct win *w, struct machines *t, int k) {
    if (k != t->sel) { t->sel = k; t->shown = 0 - 1; t->ltop = 0 - 1; t->form_row = 0 - 1; logbuf[0] = 0; }
    t->vpage = 0;
    if (!t->view && t->tab != T_SUM && t->tab != T_CON) t->tab = T_CON;
    win_raise(w->id);
}
static int row_by_id(struct machines *t, int id) {
    int k;
    k = CTL + 1;
    while (k < t->n) { if (t->id[k] == id) return k; ++k; }
    return 0 - 1;
}
// what changes once a second: a machine that stopped (its screen kept),
// Full Screen left (the machine shown here), vm view's ask
static void watch(struct win *w, struct machines *t) {
    int k, a;
    k = CTL + 1;
    while (k < t->n) {
        if (t->wasup[k] && t->state[k] == S_HALT) { kept_save(t, k); if (t->kept == k) t->kept = 0 - 1; }
        t->wasup[k] = up(t, k);
        ++k;
    }
    a = hv(C_ATTACHED, 0, 0, 0, 0);
    if (t->att && a <= 0 && (k = row_by_id(t, t->att)) > CTL) {
        show_row(w, t, k);
        ui_cpy(t->status, "Back from Full Screen: "); ui_cat(t->status, mname(t, k)); ui_cat(t->status, ". Click its screen to type to it.");
    }
    t->att = a > 0 ? a : 0;
    // a machine's own ask to boot from its disk (BOOTDEV: c4si at its
    // install's end, vm boot in it): `vm boots` puts it in its vm.cfg, for
    // its starts from here (its restart has it already); said
    if (hv(C_BOOTDEV, (long)buf, 48, 1, 0) > 0) {
        if ((k = run_vm(t, "boots", 0)) >= 0) uwait(k);
        k = 0; while (buf[k] && buf[k] != ' ') ++k;
        if (buf[k]) {
            buf[k] = 0;
            ui_cpy(t->status, buf); ui_cat(t->status, " boots from its "); ui_cat(t->status, buf + k + 1); ui_cat(t->status, " now (it asked): its Options say so");
            t->form_row = 0 - 1;
        }
    }
    if (hv(C_VIEWREQ, (long)buf, 0, 32, 0) > 0) {
        k = CTL + 1;
        while (k < t->n && !same(mname(t, k), buf)) ++k;
        if (k >= t->n && buf[0] >= '0' && buf[0] <= '9') k = row_by_id(t, (int)num_of(buf));
        if (k <= CTL || k >= t->n) { ui_cpy(t->status, "vm view: there is no machine "); ui_cat(t->status, buf); }
        else {
            show_row(w, t, k);
            t->want_grab = up(t, k);
            ui_cpy(t->status, mname(t, k)); ui_cat(t->status, up(t, k) ? ": its screen (vm view)" : ": not running (vm view)");
        }
    }
}

void machines_tick(struct win *w) {
    struct machines *t;
    long st[2];
    int r, k;
    t = S(w);
    if (!(__c4_info() & C4I_HV_BIT)) return;
    // shutting the machines down before C4IX: when none runs, C4IX's turn
    if (t->power) {
        refresh(t);
        if (!n_running(t)) {
            t->power = 0;
            say(t, "Every machine has shut down.");
            run_command(t->power_cmd);
        }
        mark_win_dirty(w);
        return;
    }
    if (t->pid && (r = uwaitpid(t->pid, st, UWNOHANG)) != 0) {
        ui_cpy(t->status, t->job);
        t->pid = 0;
        if (r > 0 && !st[0] && !st[1]) ui_cat(t->status, ": started");
        else {
            why(t->job);
            ui_cat(t->status, ": did not start: ");
            ui_ncpy(t->status + ui_len(t->status), last_line(start_log), 118 - ui_len(t->status));
            ui_cpy(why_title, t->job); ui_cat(why_title, " did not start");
            msgbox(w, why_title, start_log[0] ? start_log : "vm up said nothing (vm up NAME in a Terminal)", 0, A_NONE);
        }
    }
    refresh(t);
    if (!t->view && t->tab == T_LOG) log_fetch(t);
    if (t->restart) {
        k = CTL + 1;
        while (k < t->n && t->id[k] != t->restart) ++k;
        if (k >= t->n) t->restart = 0;
        else if (t->state[k] != S_RUN) { t->restart = 0; start_one(t, k); }
    }
    watch(w, t);
    if (t->grab && wk_focus() != w->id) pane_release(t, "Machines lost the keys: click the machine's screen to type to it again.");
    grab(t);
    mark_win_dirty(w);
}

// every 33 ms while a machine's screen is shown live: drawn again when it
// changed, only the view (its draw covers it whole), or all of the window
// when its size or kind did
void machines_fast(struct win *w) {
    struct machines *t;
    int seq;
    t = S(w);
    if (t->grab && wk_focus() != w->id) { pane_release(t, "Machines lost the keys: click the machine's screen to type to it again."); mark_win_dirty(w); }
    if (!t->vid) return;
    seq = hv(C_VIEW, t->vid, (long)vinfo, 0, 0);
    if (seq < 0 || vinfo[0] != t->gw || vinfo[1] != t->gh || vinfo[2] != t->gflags) {
        if ((vinfo[2] & 4) != (t->gflags & 4)) wk_repoint();
        t->gw = vinfo[0]; t->gh = vinfo[1]; t->gflags = vinfo[2]; t->vseq = seq;
        mark_win_dirty(w);
        return;
    }
    if (seq != t->vseq) { t->vseq = seq; wk_invalidate_covered(w->id, t->vx, t->vy, t->vw, t->vh); }
}

// ---- drawing ----

static void state_text(struct machines *t, int k, char *out) {
    int s;
    s = t->state[k];
    if (k == 0) ui_cpy(out, "the PC");
    else if (k == CTL) ui_cpy(out, "running (this C4IX)");
    else if (s == S_RUN) ui_cpy(out, "running");
    else if (s == S_PAUSE) ui_cpy(out, "paused");
    else if (s == S_HALT) ui_cpy(out, "stopped");
    else if (s == S_MADE) ui_cpy(out, "made, not started");
    else ui_cpy(out, "stopped");
    if (guest(t, k) && t->pid && same(t->job, mname(t, k))) ui_cpy(out, "starting...");
}

// a monitor: its screen green when it runs, amber paused
static void icon(int x, int y, int st) {
    d_rect(x, y + 1, 16, 11, C_BLACK);
    d_rect(x + 2, y + 3, 12, 7, st == S_RUN ? 0x30c030 : st == S_PAUSE ? 0xe0a000 : 0x707070);
    d_rect(x + 6, y + 12, 4, 2, C_SHADOW);
    d_rect(x + 3, y + 14, 10, 1, C_SHADOW);
}

// ---- a disk image's use (plan-2gb A5): what vm info says ----
enum { MS_FMAP = 257, MS_FHOLE = 306, MS_STATFS = 251, MS_FMAP_RUN = 0x40000000 };
static int msys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }
// IMAGE's MB, the MB of it on VM 0's disk (its blocks), and VM 0's free MB
// there, as "16 of 16 MB on VM 0's disk, 939 MB free" into OUT (where no disk
// of VM 0's holds it, "16 MB, not on a disk of VM 0's"); 0, or -1 (no file)
static int disk_use(char *image, char *out) {
    int fd, r, lbn, nb, spb, run;
    long st[16], fs[8];
    int used, k;
    long long size;
    if (ustat2(image, st, 15) < 0) return 0 - 1;
    size = sizeof(long) == 4 ? ((long long)st[9] << 32) | ((long long)st[8] & 0xFFFFFFFFll) : (long long)st[1];
    if ((fd = uopen(image, 0)) < 0) return 0 - 1;
    // a file no disk of VM 0's holds (the browser's hypervisor keeps /vm in memory): its size alone
    if (msys(MS_FMAP, fd, 0, (long)fs) < 0 || (spb = fs[2]) < 1) {
        uclose(fd);
        ui_num(out, (int)((size + 1048575) / 1048576)); ui_cat(out, " MB, not on a disk of VM 0's");
        return 0;
    }
    nb = (int)((size / 512 + spb - 1) / spb);
    used = 0; lbn = 0;
    while (lbn < nb) {
        if ((r = msys(MS_FMAP, fd, lbn | MS_FMAP_RUN, (long)fs)) < 0) break;
        run = r > 0 ? r : 1;
        if (!r && (k = msys(MS_FHOLE, fd, lbn, nb - lbn)) > 0) run = k;   // a hole, at once (an older kernel: a block a call)
        if (run > nb - lbn) run = nb - lbn;
        if (r > 0) used = used + run;
        lbn = lbn + run;
    }
    uclose(fd);
    // blocks to MB: SPB sectors a block, 2048 an MB
    ui_num(out, (int)(((long long)used * spb + 2047) / 2048)); ui_cat(out, " of ");
    ui_num(out + ui_len(out), (int)((size + 1048575) / 1048576)); ui_cat(out, " MB on VM 0's disk");
    if (msys(MS_STATFS, (long)image, (long)fs, 0) >= 0 && fs[0] > 0 && fs[0] <= 1048576) {
        ui_cat(out, ", "); ui_num(out + ui_len(out), fs[2] / (1048576 / fs[0])); ui_cat(out, " MB free");
    }
    return 0;
}
// "Start at boot" as the vm.cfg read into CFG says: yes or no, and its
// order among those that start (vm order: 1 first)
static void start_text(char *out) {
    char o[8];
    line_get(cfg, "autostart", out, 8);
    ui_cpy(out, same(out, "yes") ? "yes" : "no");
    if (line_get(cfg, "order", o, 8) && o[0] && same(out, "yes")) { ui_cat(out, ", order "); ui_cat(out, o); }
}
static void field(int x, int y, char *label, char *value) {
    d_text(x, y, C_DARK, F_SANS, label);
    d_text(x + 104, y, C_DARK, F_BOLD, value);
}

// a value as a graph shows it, in KIND's units: "850 K/s", "12.3 M/s", "45%", "1.2 MB/s"
static void gfmt(int v, int kind, char *out) {
    if (v < 0) { ui_cpy(out, "-"); return; }
    if (kind == G_PCT) { ui_num(out, v); ui_cat(out, "%"); return; }
    if (kind == G_BPS && v < 1024) { ui_num(out, v); ui_cat(out, " B/s"); return; }
    if (kind == G_BPS) { kind = G_KBS; v = v / 1024; }
    if (kind == G_KBS) {
        if (v < 1024) { ui_num(out, v); ui_cat(out, " KB/s"); }
        else if (v < 102400) { ui_num(out, v / 1024); ui_cat(out, "."); ui_num(out + ui_len(out), (v % 1024) * 10 / 1024); ui_cat(out, " MB/s"); }
        else { ui_num(out, v / 1024); ui_cat(out, " MB/s"); }
        return;
    }
    if (v < 1000) { ui_num(out, v); ui_cat(out, " K/s"); }
    else if (v < 100000) { ui_num(out, v / 1000); ui_cat(out, "."); ui_num(out + ui_len(out), (v % 1000) / 100); ui_cat(out, " M/s"); }
    else if (v < 1000000) { ui_num(out, v / 1000); ui_cat(out, " M/s"); }
    else { ui_num(out, v / 1000000); ui_cat(out, "."); ui_num(out + ui_len(out), (v % 1000000) / 100000); ui_cat(out, " G/s"); }
}
// a size in KB: "512 KB", "12.3 MB", "1.2 GB"
static void kbfmt(long long v, char *out) {
    if (v < 0) { ui_cpy(out, "-"); return; }
    if (v < 1024) { ui_num(out, (int)v); ui_cat(out, " KB"); }
    else if (v < 1024 * 1024) { ui_num(out, (int)(v / 1024)); ui_cat(out, "."); ui_num(out + ui_len(out), (int)((v % 1024) * 10 / 1024)); ui_cat(out, " MB"); }
    else { ui_num(out, (int)(v / (1024 * 1024))); ui_cat(out, "."); ui_num(out + ui_len(out), (int)((v % (1024 * 1024)) * 10 / (1024 * 1024))); ui_cat(out, " GB"); }
}
// a scale: V rounded up to 1, 2 or 5 times a power of ten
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
// A graph of the last N values of H (the last minute), in COL, on black:
// MAX its top (0: the minute's largest, rounded up), which is written in
// its top left, and the value now in its top right -- an auto-scaled graph
// without them could not be read (the user)
static void graphc(int *h, int n, int x, int y, int w, int ht, int max, int kind, int col) {
    int k, px, py, qx, qy;
    char s[32];
    d_rect(x, y, w, ht, C_BLACK);
    k = 1; while (k < 4) { d_rect(x, y + (ht * k) / 4, w, 1, C_GRID); ++k; }
    if (!max) { max = 1; k = 0; while (k < n) { if (h[k] > max) max = h[k]; ++k; } max = nice_top(max); }
    k = 1;
    while (k < n) {
        px = x + w - 1 - (n - k) * (w - 2) / (HIST - 1);
        qx = x + w - 1 - (n - 1 - k) * (w - 2) / (HIST - 1);
        py = y + ht - 2 - (int)(((long long)(h[k - 1] > max ? max : h[k - 1]) * (ht - 4)) / max);
        qy = y + ht - 2 - (int)(((long long)(h[k] > max ? max : h[k]) * (ht - 4)) / max);
        d_line(px, py, qx, qy, col);
        ++k;
    }
    if (ht >= 26) {
        gfmt(max, kind, s); d_text(x + 4, y + 2, C_LBL, F_SANS, s);
        gfmt(n ? h[n - 1] : 0 - 1, kind, s); d_text(x + w - 6 - ui_len(s) * 6, y + 2, col, F_BOLD, s);
    }
}
static void graph(int *h, int n, int x, int y, int w, int ht, int max, int kind) { graphc(h, n, x, y, w, ht, max, kind, C_GREEN); }
// a bar: LABEL, then its value of TOTAL (KB) and the share, and the bar under, in COL
static void bar(int x, int y, int w, char *label, long long v, long long total, int col) {
    char s[64], t2[24];
    int fill;
    d_text(x, y, C_DARK, F_SANS, label);
    if (v < 0 || total <= 0) ui_cpy(s, "-");
    else {
        kbfmt(v, s); ui_cat(s, " of "); kbfmt(total, t2); ui_cat(s, t2);
        ui_cat(s, ", "); ui_num(s + ui_len(s), (int)(v * 100 / total)); ui_cat(s, "%");
    }
    d_text(x + w - ui_len(s) * 6 - 4, y, C_DARK, F_BOLD, s);
    d_rect(x, y + 16, w, 8, C_BLACK);
    if (v > 0 && total > 0) { fill = (int)(v * (w - 2) / total); if (fill > w - 2) fill = w - 2; d_rect(x + 1, y + 17, fill, 6, col); }
}

// the screen box: as large as fits W x H at 4:3 (its size kept for grab)
// a stopped machine's kept screen, dimmed, fitted to the box, and Start over it
static void kept_box(struct machines *t, int k, int x, int y, int w, int h) {
    int sw, sh, s, i, j, kw, kh, wh, row, n;
    d_rect(x, y, w, h, C_BLACK);
    if (t->kept != k || t->kept_w != w || t->kept_h != h) {
        t->kept = k; t->kept_w = w; t->kept_h = h; t->ksw = 0; t->ksh = 0;
        wh = kept_get(t, k);
        kw = wh & 0xffff; kh = wh >> 16;
        if (kw > 0 && kh > 0) {
            sw = w; if (sw > SW_MAX) sw = SW_MAX;
            sh = sw * kh / kw;
            if (sh > h) { sh = h; sw = sh * kw / kh; }
            if (sh > SH_MAX) { sh = SH_MAX; sw = sh * kw / kh; }
            sh = sh / STRIP * STRIP;
            if (sh >= STRIP && sw > 0) {
                j = 0;
                while (j < sh) {
                    row = (j * kh / sh) * kw; n = j * sw; i = 0;
                    while (i < sw) { thumb[n + i] = (kbuf[row + i * kw / sw] >> 1) & 0x7f7f7f; ++i; }
                    ++j;
                }
                s = 0; i = 0;
                while (s < sh) { d_imgdef(IMG_KEPT + i, sw, STRIP, thumb + s * sw); s = s + STRIP; ++i; }
                t->ksw = sw; t->ksh = sh;
            }
        }
    }
    if (t->ksw) { s = 0; i = 0; while (s < t->ksh) { d_image(IMG_KEPT + i, x + (w - t->ksw) / 2, y + (h - t->ksh) / 2 + s); s = s + STRIP; ++i; } }
    ui_cpy(buf, mname(t, k)); ui_cat(buf, t->state[k] == S_HALT ? " has stopped" : " is not running");
    d_text(x + w / 2 - ui_len(buf) * 3, y + h / 2 - 30, 0xe0e0e0, F_BOLD, buf);
    t->stx = x + w / 2 - 60; t->sty = y + h / 2 - 8;
    ui_button(t->stx, t->sty, 120, 28, "Start", 0, 1);
}

static void screen_box(struct machines *t, int x, int y, int w, int h) {
    int s, k, sw, sh, id;
    k = t->sel;
    // a running machine's, live: c4pc draws it, its shape kept, at a
    // whole-number scale where one fits (Sharp), letterboxed
    if (guest(t, k) && up(t, k) && t->id[k] && has_guest()) {
        id = t->id[k];
        t->vseq = hv(C_VIEW, id, (long)vinfo, 0, 0);
        t->gw = vinfo[0]; t->gh = vinfo[1]; t->gflags = vinfo[2];
        if (t->vseq >= 0 && t->gw > 0 && t->gh > 0) {
            sw = w; sh = w * t->gh / t->gw;
            if (sh > h) { sh = h; sw = h * t->gw / t->gh; }
            // sharp: every pixel of its screen n x n of ours, where n >= 1
            // fits (a scale such as 0.9 drops rows and columns unevenly,
            // and its text looks smeared); a screen larger than the box
            // is fitted still
            if (!t->anyscale) {
                s = w / t->gw; if (h / t->gh < s) s = h / t->gh;
                if (s >= 1) { sw = t->gw * s; sh = t->gh * s; }
            }
            d_rect(x, y, w, h, C_BLACK);
            t->vid = id; t->vx = x + (w - sw) / 2; t->vy = y + (h - sh) / 2; t->vw = sw; t->vh = sh;
            d_guest(id, t->vx, t->vy, sw, sh);
            if (t->grab && t->gid == id) { d_recto(t->vx - 2, t->vy - 2, sw + 4, sh + 4, C_EDGE); d_recto(t->vx - 1, t->vy - 1, sw + 2, sh + 2, C_EDGE); }
            if (t->gflags & 8) {
                d_rect(t->vx, t->vy + sh / 2 - 14, sw, 28, 0x303030);
                d_text(t->vx + sw / 2 - 66, t->vy + sh / 2 - 6, 0xe0a000, F_BOLD, "Paused: Resume goes on");
            }
            return;
        }
    }
    // a stopped one's screen as it last was
    if (guest(t, k) && !up(t, k)) { kept_box(t, k, x, y, w, h); return; }
    sw = w; if (sw > SW_MAX) sw = SW_MAX;
    sh = sw * 3 / 4;
    if (sh > h) { sh = h; sw = sh * 4 / 3; }
    sh = sh / STRIP * STRIP; if (sh > SH_MAX) sh = SH_MAX;
    sw = sh * 4 / 3;
    if (sw != t->sw || sh != t->sh) { t->sw = sw; t->sh = sh; t->shown = 0 - 1; }
    x = x + (w - sw) / 2;
    d_rect(x, y, sw, sh, C_BLACK);
    if (t->shown == t->sel && t->sel >= CTL && (t->sel == CTL || up(t, t->sel))) {
        s = 0; k = 0;
        while (s < sh) { d_image(IMG_ID + k, x, y + s); s = s + STRIP; ++k; }
    } else d_text(x + sw / 2 - 33, y + sh / 2 - 6, 0xa0a0a0, F_SANS, t->sel >= CTL && (t->sel == CTL || up(t, t->sel)) ? "..." : "Not running");
}

static void rate_text(struct machines *t, int k, char *out) {
    if (k > CTL && t->state[k] != S_RUN) ui_cpy(out, "-");
    else if (t->rate[k] >= 1000) { ui_num_commas(out, t->rate[k] / 1000); ui_cat(out, " M instructions/s"); }
    else { ui_num(out, t->rate[k]); ui_cat(out, " K instructions/s (idle)"); }
}

// hvweb (docs/c4pc-hvweb.md): its address, or off; its password shown on a click
static char web_pw[80];
static int pw_bx, pw_by, pw_show;
static void web_line(struct machines *t, char *out) {
    char c[512], a[40], *p, *m;
    int port, k, n;
    port = 8080;
    if ((n = uslurp("/etc/hvweb.conf", c, sizeof c - 1)) > 0) {
        c[n] = 0; p = c;
        while (*p) { if (!memcmp(p, "port ", 5)) port = (int)num_of(p + 5); while (*p && *p != 10) ++p; if (*p) ++p; }
    }
    // (root's folder: Machines, as root, reads it; a pid file is not proof it runs)
    if (uslurp("/etc/hvweb/hvweb.pid", a, sizeof a - 1) <= 0) { ui_cpy(out, "off (hvweb on, at its console, turns it on)"); return; }
    // bridged: the control machine's own address; in NAT the PC's (its forward)
    m = t->nmode + CTL * 64;
    p = !memcmp(m, "bridge ", 7) ? m + 7 : nic0;
    k = 0; while (p[k] >= '0' && p[k] <= '9' || p[k] == '.') { if (k < 39) a[k] = p[k]; ++k; }
    a[k < 39 ? k : 39] = 0;
    ui_cpy(out, "http://"); ui_cat(out, a[0] ? a : "this PC"); ui_cat(out, ":"); ui_num(c, port); ui_cat(out, c); ui_cat(out, "/");
}

static void draw_host_summary(struct machines *t, int x, int y, int w, int h) {
    int k, g, mbs, n;
    char *p;
    ui_group(x, y, w, 236, "c4pc, the PC");
    line_get(host_buf, "processor", buf, 80); field(x + 12, y + 22, "Processor", buf[0] ? buf : "-");
    line_get(host_buf, "processors", buf, 80); field(x + 12, y + 42, "Processors", buf[0] ? buf : "1");
    line_get(host_buf, "memory", buf, 40); field(x + 12, y + 62, "Memory", buf[0] ? buf : "-");
    // the disks' MB, added
    mbs = 0; p = host_buf;
    while (*p) { if (!memcmp(p, "disk ", 5)) mbs = mbs + (int)num_of(p + 5); while (*p && *p != 10) ++p; if (*p) ++p; }
    ui_num_commas(buf, mbs); ui_cat(buf, " MB on the disks"); field(x + 12, y + 82, "Storage", buf);
    ui_num(buf, t->n - CTL - 1); field(x + 12, y + 102, "Machines", buf);
    k = CTL + 1; g = 0; while (k < t->n) { if (t->state[k] == S_RUN) ++g; ++k; }
    ui_num(buf, g); field(x + 12, y + 122, "Running", buf);
    web_line(t, buf); field(x + 12, y + 142, "Web", buf);
    // the password: root's file, shown only when asked (never on the console)
    if (pw_show) {
        if ((n = uslurp("/etc/hvweb/password", web_pw, sizeof web_pw - 1)) > 0) { web_pw[n] = 0; while (n > 0 && web_pw[n - 1] == 10) web_pw[--n] = 0; }
        else ui_cpy(web_pw, "none (hvweb on makes one; root's to read)");
        field(x + 12, y + 162, "Password", web_pw);
    }
    pw_bx = x + w - 140; pw_by = y + 140;
    ui_button(pw_bx, pw_by, 128, 22, pw_show ? "Hide password" : "Show password", 0, 0);
    d_text(x + 12, y + 190, C_DARK, F_SANS, t->view ? "New VM makes a machine; the control C4IX is this one." : "Create VM makes a machine; the control C4IX is this one.");
    d_text(x + 12, y + 208, C_DARK, F_SANS, "Hardware: what c4pc found. Load: its time busy. Log: what it said.");
    if (h > 330) {
        ui_group(x, y + 246, w, h - 246, "CPU 0: its time busy, %, the last minute");
        graph(t->chist, t->nchist[0], x + 8, y + 264, w - 16, h - 272, 100, G_PCT);
    }
}

// the view's scale's check box at X, Y (its place kept for the click)
static int org_x, org_y;                 // the window's place on the screen, as draw_all last drew it
static void scale_box(struct machines *t, int x, int y) {
    ui_check(x, y, "Sharp: whole-number scale", !t->anyscale);
    t->scx = x - org_x; t->scy = y - org_y;
}

// the state, memory and CPUs, in two columns; the CPU beside them (Status)
static void draw_status(struct machines *t, int x, int y, int w, int h) {
    int k, cx, gw, gh;
    k = t->sel;
    if (k == 0) { draw_host_summary(t, x, y, w, h); return; }
    gw = w / 3;
    ui_group(x, y, w - gw - 8, 132, "Status");
    state_text(t, k, buf); field(x + 10, y + 20, "State", buf);
    buf[0] = 0; if (k == CTL) ui_cpy(buf, "0"); else if (t->id[k]) ui_num(buf, t->id[k]); else ui_cpy(buf, "-");
    field(x + 10, y + 40, "ID", buf);
    ui_num(buf, t->mb[k]); ui_cat(buf, " MB"); field(x + 10, y + 60, "Memory", buf);
    ui_num(buf, t->ncpu[k]); field(x + 10, y + 80, "CPUs", buf);
    cx = x + (w - gw - 8) / 2;
    if (k == CTL) {
        field(cx, y + 20, "System", "C4IX (the control)");
        field(cx, y + 40, "Its disks", "the PC's");
        field(cx, y + 60, "Settings", "its GRUB entry's");
    } else if (t->cfg[k] && cfg_read(mname(t, k)) >= 0) {
        line_get(cfg, "system", buf, 30); field(cx, y + 20, "System", buf[0] ? buf : "-");
        line_get(cfg, "disk", buf, 60); field(cx, y + 40, "Hard disk", buf[0] ? ui_base(buf) : "none");
        line_get(cfg, "cdrom", buf, 60); field(cx, y + 60, "CD/DVD", !buf[0] ? "none" : same(buf, "pc") ? "the PC's drive" : ui_base(buf));
        start_text(buf); field(cx, y + 80, "Start at boot", buf);
        // what its image takes of VM 0's disk (a sparse one: what its guest has written), now and then
        if (t->dk != k || ++t->dn >= 10) {
            t->dk = k; t->dn = 0; t->duse[0] = 0;
            if (line_get(cfg, "disk", buf, 128) && buf[0] && disk_use(buf, t->duse) < 0) t->duse[0] = 0;
        }
        if (t->duse[0]) field(cx, y + 100, "Its image", t->duse);
    } else d_text(cx, y + 20, C_DARK, F_SANS, "made by vm new: no vm.cfg");
    gh = h > 260 ? 200 : 112;
    ui_group(x + w - gw, y, gw, gh, "CPU, a second");
    rate_text(t, k, buf); d_text(x + w - gw + 8, y + 18, C_DARK, F_SANS, buf);
    graph(t->hist + k * HIST, t->nhist[k], x + w - gw + 8, y + 34, gw - 16, gh - 42, 0, G_KIPS);
}

// a machine's screen, as large as the page has room for; above it a line
// of its state (the rest on Status) and the scale's box
static void draw_summary(struct machines *t, int x, int y, int w, int h) {
    int k;
    k = t->sel;
    if (k == 0) { draw_host_summary(t, x, y, w, h); return; }
    state_text(t, k, buf);
    ui_cat(buf, "   "); ui_num(buf + ui_len(buf), t->mb[k]); ui_cat(buf, " MB, ");
    ui_num(buf + ui_len(buf), t->ncpu[k]); ui_cat(buf, t->ncpu[k] == 1 ? " CPU   " : " CPUs   ");
    rate_text(t, k, buf + ui_len(buf));
    d_text(x, y + 2, C_DARK, F_SANS, buf);
    scale_box(t, x + w - 190, y);
    ui_group(x, y + 22, w, h - 22, "Screen");
    screen_box(t, x + 8, y + 40, w - 16, h - 48);
}

static void draw_console(struct machines *t, int x, int y, int w, int h) {
    if (t->sel == 0) { d_text(x + 8, y + 8, C_DARK, F_SANS, "c4pc has no screen of its own here: choose a machine."); return; }
    screen_box(t, x, y + 4, w, h - 70);
    if (t->sel == CTL) { d_text(x + (w - 300) / 2, y + h - 52, C_DARK, F_SANS, "The control C4IX's screen: the one you are at."); return; }
    ui_button(x + (w - 220) / 2, y + h - 58, 220, 26, "Full Screen (Attach)", 0, 1);
    if (w >= 640) scale_box(t, x, y + h - 53);
    d_text(x + (w - 460) / 2, y + h - 24, C_DARK, F_SANS, "Click its screen to type to it. Ctrl+Alt+Home lets go, and comes back from Full Screen.");
}

// what c4pc found of the PC: its HOST lines, a row each
static void draw_host_hw(struct machines *t, int x, int y, int w) {
    char *p, key[24];
    int r, k;
    d_rect(x, y, w, 330, C_WHITE); d_bevel(x, y, w, 330, B_SUNKEN);
    d_text(x + 8, y + 4, C_DARK, F_BOLD, "Hardware");
    d_text(x + 150, y + 4, C_DARK, F_BOLD, "What c4pc found");
    p = host_buf; r = 0;
    while (*p && r < 14) {
        k = 0; while (*p && *p != ' ' && *p != 10 && k < 23) { key[k] = *p; ++k; ++p; }
        key[k] = 0;
        while (*p == ' ') ++p;
        k = 0; while (*p && *p != 10 && k < 120) { buf[k] = *p; ++k; ++p; }
        buf[k] = 0;
        if (*p) ++p;
        if (same(key, "uptime") || same(key, "idle")) continue;
        d_text(x + 8, y + 24 + r * ROW_H, C_DARK, F_SANS, key);
        d_text(x + 150, y + 24 + r * ROW_H, C_DARK, F_SANS, buf);
        ++r;
    }
    if (!r) d_text(x + 8, y + 24, C_DARK, F_SANS, "(this c4pc says nothing of its hardware: an older one)");
}
static void draw_ctl_hw(struct machines *t, int x, int y, int w) {
    int n;
    d_rect(x, y, w, 150, C_WHITE); d_bevel(x, y, w, 150, B_SUNKEN);
    ui_num(buf, t->mb[CTL]); ui_cat(buf, " MB"); field(x + 8, y + 8, "Memory", buf);
    ui_num(buf, t->ncpu[CTL]); field(x + 8, y + 30, "CPUs", buf);
    field(x + 8, y + 52, "MMU", (__c4_info() & 0x80000) ? "yes" : "no");
    n = uslurp("/proc/disks", buf, 190); if (n < 0) n = 0; buf[n] = 0;
    { char *p; p = buf; while (*p) { if (*p == 10) *p = ' '; ++p; } }
    field(x + 8, y + 74, "Disks", buf[0] ? buf : "none");
    d_text(x + 8, y + 110, C_DARK, F_SANS, "The control C4IX's settings are its GRUB entry's: shown, not changed here.");
}

// ---- New disk image (Hardware's New...): vm mkdisk FILE MB [--sparse], and
// the hard disk's field given the image, which Apply then writes ----
// the panel opened: /vm/NAME/diskN.img, the first N not there (disk0.img is
// vm create's), 2048 MB, sparse
static void nd_open(struct machines *t) {
    char num[8];
    int n;
    n = 1;
    while (n < 99) {
        ui_cpy(t->nd_path, "/vm/"); ui_cat(t->nd_path, mname(t, t->sel)); ui_cat(t->nd_path, "/disk");
        ui_num(num, n); ui_cat(t->nd_path, num); ui_cat(t->nd_path, ".img");
        if (uslurp(t->nd_path, buf, 1) < 0) break;
        ++n;
    }
    ui_cpy(t->nd_mb, "2048"); t->nd_caret = 4; t->nd_sparse = 1; t->nd_focus = 1; t->nd_on = 1;
    t->focus = 0 - 1;
    say(t, "A new disk image: its size, sparse or whole, then Make.");
}
// Make: vm mkdisk, waited for (sparse at once; whole, its zeros written)
static void nd_make(struct machines *t) {
    char *av[6];
    int id, mb;
    mb = uatoi(t->nd_mb);
    if (mb < 1 || mb > 1048575) { say(t, "A size of 1 to 1048575 MB."); return; }
    if (!vmpath[0] && !desk_which("vm", vmpath)) ui_cpy(vmpath, "/bin/vm");
    av[0] = "vm"; av[1] = "mkdisk"; av[2] = t->nd_path; av[3] = t->nd_mb; av[4] = t->nd_sparse ? "--sparse" : 0; av[5] = 0;
    say(t, t->nd_sparse ? "Making it..." : "Making it: writing its zeros...");
    if ((id = spawn(vmpath, t->nd_sparse ? 5 : 4, av)) < 0 || uwait(id) != 0) {
        ui_cpy(t->status, "vm mkdisk did not make "); ui_cat(t->status, t->nd_path); ui_cat(t->status, " (room? vm mkdisk in a Terminal says why).");
        return;
    }
    ui_ncpy(fv(t, F_DISK), t->nd_path, 127);
    t->fcaret[F_DISK] = ui_len(fv(t, F_DISK));
    t->nd_on = 0;
    ui_cpy(t->status, "Made "); ui_cat(t->status, t->nd_path); ui_cat(t->status, t->nd_sparse ? " (sparse)" : "");
    ui_cat(t->status, ": Apply gives it to the machine.");
}
// the panel, where Apply and Revert are while it is open
static void draw_newdisk(struct machines *t, int x, int y, int w, int focused) {
    d_text(x + 8, y + 5, C_DARK, F_BOLD, "New disk image");
    d_text(x + FLX, y + 5, C_DARK, F_SANS, t->nd_path);
    d_text(x + 8, y + FROW + 5, C_DARK, F_SANS, "Size (MB)");
    ui_field(x + FLX, y + FROW, 90, t->nd_mb, t->nd_caret, focused && t->nd_focus);
    ui_check(x + FLX + 104, y + FROW + 4, "sparse (VM 0's disk gives it what the machine writes)", t->nd_sparse);
    ui_button(x + FLX, y + 2 * FROW + 4, 90, 26, "Make", 0, 1);
    ui_button(x + FLX + 100, y + 2 * FROW + 4, 90, 26, "Cancel", 0, 0);
    d_text(x + 8, y + 2 * FROW + 40, C_DARK, F_SANS, "Made, it is the hard disk here; Apply gives it to the machine, from its next start.");
}
static int newdisk_mouse(struct machines *t, int x, int y, int fx, int fy) {
    if (ui_hit(x, y, fx + FLX, fy + FROW, 90, 22)) { t->nd_focus = 1; t->nd_caret = ui_field_hit(x, fx + FLX, 90, t->nd_mb, t->nd_caret); return 1; }
    if (ui_hit(x, y, fx + FLX + 104, fy + FROW, 300, 22)) { t->nd_sparse = !t->nd_sparse; return 1; }
    if (ui_hit(x, y, fx + FLX, fy + 2 * FROW + 4, 90, 26)) { nd_make(t); return 1; }
    if (ui_hit(x, y, fx + FLX + 100, fy + 2 * FROW + 4, 90, 26)) { t->nd_on = 0; say(t, "No new disk image."); return 1; }
    return 0;
}

// the form's rows of tab TAB, at X, Y
static void draw_form(struct machines *t, int x, int y, int w, int focused) {
    int f, first, last, r, fy, fw;
    tab_fields(t->tab, &first, &last);
    f = first; r = 0;
    while (f <= last) {
        fy = y + 8 + r * FROW;
        d_text(x + 8, fy + 5, C_DARK, F_SANS, f_label[f]);
        fw = w - FLX - 16;
        if (is_path_field(f)) fw = fw - 90;
        if (f == F_DISK) fw = fw - 72;   // and New... (nd_open)
        if (is_drop_field(f)) ui_drop(x + FLX, fy, 220, drop_for(t, f));
        else if (f == F_AUTO) ui_check(x + FLX, fy + 4, "start it when the hypervisor starts", t->fauto);
        else {
            ui_field(x + FLX, fy, fw, fv(t, f), t->fcaret[f], focused && t->focus == f);
            if (!field_ok(t, f)) ui_field_bad(x + FLX, fy, fw);
        }
        if (f == F_DISK) ui_button(x + FLX + fw + 8, fy, 64, 22, "New...", t->nd_on, 0);
        if (is_path_field(f)) ui_button(x + FLX + fw + 8 + (f == F_DISK ? 72 : 0), fy, 82, 22, "Browse...", 0, 0);
        ++f; ++r;
    }
    fy = y + 8 + r * FROW + 8;
    if (t->nd_on) { draw_newdisk(t, x, fy, w, focused); return; }
    ui_button(x + FLX, fy, 90, 26, "Apply", 0, 1);
    ui_button(x + FLX + 100, fy, 90, 26, "Revert", 0, 0);
    d_text(x + 8, fy + 36, C_DARK, F_SANS, t->tab == T_HW ? "The machine has these at its next start. CD: an ISO file, pc (the PC's drive) or none. Networks: Go > Networks."
                                                     : "Name: renames it and its folder, running or not. Boots from its disk: once c4si has put C4IX on its hd0.");
}
static void draw_form_lists(struct machines *t, int x, int y) {
    int f, first, last, r;
    tab_fields(t->tab, &first, &last);
    f = first; r = 0;
    while (f <= last) { if (is_drop_field(f)) ui_drop_list(x + FLX, y + 8 + r * FROW, 220, drop_for(t, f)); ++f; ++r; }
}
static void draw_cfgtab(struct machines *t, int x, int y, int w, int focused) {
    if (t->sel == 0) {
        if (t->tab == T_HW) draw_host_hw(t, x, y, w);
        else d_text(x + 8, y + 8, C_DARK, F_SANS, "c4pc's options are its GRUB entry's (the hypervisor's: --hv).");
        return;
    }
    if (t->sel == CTL) { draw_ctl_hw(t, x, y, w); return; }
    if (!t->cfg[t->sel]) { d_text(x + 8, y + 8, C_DARK, F_SANS, "This machine has no vm.cfg (vm new made it)."); return; }
    if (t->form_row != t->sel) form_load(t, t->sel);
    draw_form(t, x, y, w, focused);
}

// Load: each CPU's instructions a second (c4pc: CPU 0's time busy, %)
// the PC's processors (HOST: "processors N (the firmware's tables), c4pc on M"): N,
// and in *USED how many c4pc runs on
static int host_cpus(int *used) {
    char *p;
    int n;
    line_get(host_buf, "processors", buf, 80);
    n = (int)num_of(buf);
    p = buf; *used = 1;
    while (*p) { if (!memcmp(p, " on ", 4)) *used = (int)num_of(p + 4); ++p; }
    if (*used < 1) *used = 1;
    if (n < *used) n = *used;
    return n;
}
// processor C's machines: their CPUs' instructions a second, added up
// (each machine's history ends now), and their names onto buf
static int psum[HIST];
static void proc_graph(struct machines *t, int c, int gx, int gy, int gw, int gh) {
    int j, i, q, n, at, named;
    n = 0; i = 0; named = 0;
    while (i < HIST) { psum[i] = 0; ++i; }
    j = CTL + 1;
    while (j < t->n) {
        if (t->state[j] == S_RUN && t->proc[j] == c) {
            ui_cat(buf, named ? ", " : " ");
            ui_cat(buf, mname(t, j));
            ++named;
            if (t->nchist[j] > n) n = t->nchist[j];
            q = 0;
            while (q < t->ncpu[j] && q < MAXC) {
                i = 0;
                while (i < t->nchist[j]) {
                    at = HIST - t->nchist[j] + i;
                    psum[at] = psum[at] + t->chist[(j * MAXC + q) * HIST + i];
                    ++i;
                }
                ++q;
            }
        }
        ++j;
    }
    // its machines' instructions a second now, and its time busy
    if (n) { ui_cat(buf, " -- "); gfmt(psum[HIST - 1], G_KIPS, buf + ui_len(buf)); }
    if (c < t->npp && t->ppct[c] >= 0) { ui_cat(buf, ", "); ui_num(buf + ui_len(buf), t->ppct[c]); ui_cat(buf, "% busy"); }
    d_text(gx, gy - 16, C_DARK, F_SANS, buf);
    if (n) graph(psum + HIST - n, n, gx, gy, gw, gh, 0, G_KIPS);
    else {
        d_rect(gx, gy, gw, gh, C_BLACK);
        d_text(gx + 8, gy + 8, 0xa0a0a0, F_SANS, "no machine on it now");
    }
}
// CPU C of row K's busy share now, ", 45% busy", onto buf ("" if not known)
static void pct_text(struct machines *t, int k, int c) {
    int p;
    p = k == 0 ? (c < t->npp ? t->ppct[c] : c == 0 && t->nchist[0] ? t->chist[t->nchist[0] - 1] : 0 - 1) : t->pct[k * MAXC + c];
    if (p < 0) { ui_cat(buf, ", busy: -"); return; }
    ui_cat(buf, ", "); ui_num(buf + ui_len(buf), p); ui_cat(buf, "% busy");
}
static void draw_load_cpu(struct machines *t, int x, int y, int w, int h) {
    int k, c, n, cols, rows, gw, gh, gx, gy, used;
    k = t->sel;
    n = k == 0 ? host_cpus(&used) : t->ncpu[k];
    if (n < 1) n = 1;
    if (n > MAXC) n = MAXC;
    if (k > CTL && t->state[k] != S_RUN) { d_text(x + 8, y + 8, C_DARK, F_SANS, "It is not running."); return; }
    cols = n > 1 ? 2 : 1; rows = (n + cols - 1) / cols;
    gw = (w - (cols - 1) * 10) / cols; gh = (h - 8) / rows - 20;
    if (gh > 200) gh = 200;
    c = 0;
    while (c < n) {
        gx = x + (c % cols) * (gw + 10); gy = y + (c / cols) * (gh + 20);
        if (k == 0) {
            // the PC's processor C: CPU 0's time busy; one c4pc runs the
            // control C4IX's CPU C on, its instructions; one unused, said
            ui_cpy(buf, "Processor "); ui_num(buf + 10, c);
            if (c > 0 && c >= t->ncpu[CTL] && c < used) {
                // one of the machines' (hv.c's pool): theirs, added up
                ui_cat(buf, ": machines, instructions a second:");
                proc_graph(t, c, gx, gy + 16, gw, gh);
                ++c;
                continue;
            }
            if (c == 0) { ui_cat(buf, ": its time busy"); pct_text(t, 0, 0); }
            else if (c < used) {
                ui_cat(buf, ": the control's CPU "); ui_num(buf + ui_len(buf), c); ui_cat(buf, ", ");
                gfmt(t->nchist[CTL] ? t->chist[(CTL * MAXC + c) * HIST + t->nchist[CTL] - 1] : 0 - 1, G_KIPS, buf + ui_len(buf));
                pct_text(t, CTL, c);
            } else ui_cat(buf, ": not used by c4pc");
            d_text(gx, gy, C_DARK, F_SANS, buf);
            if (c == 0) graph(t->chist, t->nchist[0], gx, gy + 16, gw, gh, 100, G_PCT);
            else if (c < used) graph(t->chist + (CTL * MAXC + c) * HIST, t->nchist[CTL], gx, gy + 16, gw, gh, 0, G_KIPS);
            else {
                d_rect(gx, gy + 16, gw, gh, C_BLACK);
                d_text(gx + 8, gy + 24, 0xa0a0a0, F_SANS, "idle: GRUB's desktop entries (--cpus all) run C4IX on it");
            }
        } else {
            ui_cpy(buf, "CPU "); ui_num(buf + 4, c); ui_cat(buf, ": ");
            gfmt(t->nchist[k] ? t->chist[(k * MAXC + c) * HIST + t->nchist[k] - 1] : 0 - 1, G_KIPS, buf + ui_len(buf));
            ui_cat(buf, " instructions");
            pct_text(t, k, c);
            d_text(gx, gy, C_DARK, F_SANS, buf);
            graph(t->chist + (k * MAXC + c) * HIST, t->nchist[k], gx, gy + 16, gw, gh, 0, G_KIPS);
        }
        ++c;
    }
    if (k == 0 && used > t->ncpu[CTL]) {
        ui_cpy(buf, "Machines: processors "); ui_num(buf + 21, t->ncpu[CTL]);
        ui_cat(buf, " and up, a machine on the one with fewest; the control C4IX: those below");
        d_text(x, y + h - 14, C_DARK, F_SANS, buf);
    } else if (k == 0) d_text(x, y + h - 14, C_DARK, F_SANS, "c4pc's CPU 0 runs the control C4IX's CPU 0 and the machines in turn");
}

// Disk: c4pc's own disks, or the machine's: each one's reads and writes a
// second, the last minute, as btop's disks box has them, and its share of
// all of c4pc's disk access now (IO%)
static char *host_disk_name(int b, char *out) {
    char *p;
    int n, k;
    p = host_buf; n = 0; out[0] = 0;
    while (*p) {
        if (!memcmp(p, "disk ", 5)) {
            if (n == b) { p = p + 5; k = 0; while (*p && *p != 10 && k < 60) { out[k] = *p; ++k; ++p; } out[k] = 0; return out; }
            ++n;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    ui_cpy(out, "disk "); ui_num(out + 5, b);
    return out;
}
static void disk_block(struct machines *t, int x, int y, int w, char *name, long long size, int *hr, int *hw, int n, long long rd, long long wr) {
    char s[80], s2[24];
    int r, wv, iop, all;
    d_text(x, y, C_DARK, F_BOLD, name);
    r = n ? hr[n - 1] : 0; wv = n ? hw[n - 1] : 0;
    all = t->nioh ? t->iohr[t->nioh - 1] + t->iohw[t->nioh - 1] : 0;
    iop = all > 0 ? (r + wv) * 100 / all : 0 - 1;
    s[0] = 0;
    if (size > 0) { kbfmt(size / 1024, s); ui_cat(s, "   "); }
    ui_cat(s, "IO% "); if (iop < 0) ui_cat(s, "-"); else ui_num(s + ui_len(s), iop > 100 ? 100 : iop);
    d_text(x + w - ui_len(s) * 6 - 4, y, C_DARK, F_SANS, s);
    ui_cpy(s, "R  "); kbfmt(rd / 1024, s2); ui_cat(s, s2); ui_cat(s, " in all");
    d_text(x, y + 18, C_RD, F_SANS, "R");
    graphc(hr, n, x + 16, y + 16, w - 16, 26, 0, G_KBS, C_RD);
    ui_cpy(s, "read "); kbfmt(rd / 1024, s2); ui_cat(s, s2); ui_cat(s, ", written "); kbfmt(wr / 1024, s2); ui_cat(s, s2);
    d_text(x, y + 48, C_WR, F_SANS, "W");
    graphc(hw, n, x + 16, y + 46, w - 16, 26, 0, G_KBS, C_WR);
    d_text(x + 16, y + 76, C_LBL, F_SANS, s);
}
static void draw_load_disk(struct machines *t, int x, int y, int w, int h) {
    int k, b, gw, at, yy;
    char nm[64];
    k = t->sel;
    if (k == 0) {
        if (!t->has_io && !t->npd) {
            d_text(x + 8, y + 8, C_DARK, F_SANS, "This c4pc does not count its disks' reads and writes (HOST io, diskio): an older one.");
            return;
        }
        gw = (w - 10) / 2;
        d_text(x, y, C_DARK, F_BOLD, "All of c4pc's disk access, the last minute");
        d_text(x, y + 20, C_RD, F_SANS, "Read"); d_text(x + gw + 10, y + 20, C_WR, F_SANS, "Written");
        graphc(t->iohr, t->nioh, x, y + 36, gw, 90, 0, G_KBS, C_RD);
        graphc(t->iohw, t->nioh, x + gw + 10, y + 36, gw, 90, 0, G_KBS, C_WR);
        ui_cpy(buf, "In all: read "); kbfmt(t->io_rd / 1024, buf + ui_len(buf)); ui_cat(buf, ", written "); kbfmt(t->io_wr / 1024, buf + ui_len(buf));
        d_text(x, y + 132, C_DARK, F_SANS, buf);
        yy = y + 158; b = 0;
        while (b < t->npd && yy + 92 < y + h) {
            disk_block(t, x, yy, w, host_disk_name(b, nm), 0, t->pdhr + b * HIST, t->pdhw + b * HIST, t->nioh, t->pdrd[b], t->pdwr[b]);
            yy = yy + 98; ++b;
        }
        return;
    }
    if (k > CTL && t->state[k] != S_RUN && t->state[k] != S_PAUSE) { d_text(x + 8, y + 8, C_DARK, F_SANS, "It is not running."); return; }
    if (!t->nb[k]) {
        d_text(x + 8, y + 8, C_DARK, F_SANS, "c4pc does not say what this machine's disks read and write (an older c4pc), or it has none.");
        return;
    }
    yy = y; b = 0;
    while (b < t->nb[k] && yy + 92 < y + h) {
        at = k * MAXB + b;
        // c4pc names them hd<k> and swap (it sees extents, not files): hd0
        // and swap are vm.cfg's disk and swap lines' images
        ui_ncpy(nm, t->bname + at * BNAME, 20);
        if (k > CTL && t->cfg[k] && (same(nm, "hd0") || same(nm, "swap")) && cfg_read(mname(t, k)) >= 0
            && line_get(cfg, same(nm, "hd0") ? "disk" : "swap", buf, 60) && buf[0]) {
            ui_cat(nm, ": "); ui_ncpy(nm + ui_len(nm), ui_base(buf), 40);
        }
        disk_block(t, x, yy, w, nm, t->bsize[at],t->bhr + at * HIST, t->bhw + at * HIST, t->nbh[k], t->brd[at], t->bwr[at]);
        yy = yy + 98; ++b;
    }
}

// Memory: used, free, cached, swap (the control's from its own
// /proc/meminfo; a guest's heap and swap from INFO; c4pc: the PC's, and
// what each machine was given)
static void draw_load_mem(struct machines *t, int x, int y, int w, int h) {
    int k, j, yy;
    long long total, given;
    k = t->sel;
    if (k == 0) {
        line_get(host_buf, "memory", buf, 80);
        total = num_of(buf) * 1024;
        given = 0; j = CTL; while (j < t->n) { if (j == CTL || up(t, j)) given = given + (long long)t->mb[j] * 1024; ++j; }
        d_text(x, y, C_DARK, F_BOLD, "The PC's memory");
        bar(x, y + 22, w, "Given to the machines (the control C4IX's and those running)", given, total, 0xd0a040);
        yy = y + 60;
        j = CTL;
        while (j < t->n && yy + 30 < y + h) {
            if (j == CTL || up(t, j)) {
                ui_cpy(buf, j == CTL ? "control (this C4IX)" : mname(t, j)); ui_cat(buf, ": its heap in use");
                bar(x, yy, w, buf, t->hused[j], t->heap[j] > 0 ? t->heap[j] : (long long)t->mb[j] * 1024, 0x40a0d0);
                yy = yy + 34;
            }
            ++j;
        }
        return;
    }
    if (k > CTL && !up(t, k)) { d_text(x + 8, y + 8, C_DARK, F_SANS, "It is not running."); return; }
    total = t->heap[k] > 0 ? t->heap[k] : (long long)t->mb[k] * 1024;
    ui_cpy(buf, "Total: "); kbfmt(total, buf + ui_len(buf)); ui_cat(buf, " (its heap: what its programs and files have)");
    d_text(x, y, C_DARK, F_BOLD, buf);
    bar(x, y + 24, w, "Used", t->hused[k], total, 0xd06060);
    bar(x, y + 60, w, "Free", t->hused[k] >= 0 ? total - t->hused[k] : 0 - 1, total, 0x60c060);
    bar(x, y + 96, w, k == CTL ? "Cached (files kept from the host)" : "Cached (inside it: not seen from here)", k == CTL ? t->m_cached : 0 - 1, total, 0x40a0d0);
    bar(x, y + 132, w, "Swap used", t->sused[k] >= 0 ? (long long)t->sused[k] * 4 : 0 - 1, t->sslots[k] > 0 ? (long long)t->sslots[k] * 4 : 0, 0xd0a040);
    if (t->hused[k] < 0) d_text(x, y + 172, C_LBL, F_SANS, "c4pc does not say this machine's heap and swap (INFO heap, swap): an older c4pc.");
}

// a count, as "1234", "12k" or "4M"
static void cntfmt(long long v, char *out) {
    if (v < 10000) { ui_num(out, (int)v); return; }
    if (v < 10000000) { ui_num(out, (int)(v / 1000)); ui_cat(out, "k"); return; }
    ui_num(out, (int)(v / 1000000)); ui_cat(out, "M");
}
// the first word of S into OUT (W bytes)
static void first_word(char *s, char *out, int w) {
    int k;
    k = 0;
    while (s[k] && s[k] != ' ' && k < w - 1) { out[k] = s[k]; ++k; }
    out[k] = 0;
}
// " (given)" or " (leased)" after S, as netmode M says
static void k_given(char *m, char *s) {
    int k;
    k = 0;
    while (m[k]) {
        if (m[k] == ' ' && m[k + 1] == 'g' && m[k + 2] == 'i') { ui_cat(s, " (given)"); return; }
        if (m[k] == ' ' && m[k + 1] == 'l' && m[k + 2] == 'e') { ui_cat(s, " (leased)"); return; }
        ++k;
    }
}
// row J's address and where it is, from its netmode: "10.4.0.3, inside
// (NAT)", "192.168.1.23/24 on the LAN (leased)", "on the LAN, waiting for
// an address" (docs/c4pc-network.md, "Bridged"); else its netip alone
static void net_where(struct machines *t, int j, char *s) {
    char *m, a[24];
    m = t->nmode + j * 64;
    if (!ui_len(m)) { ui_cpy(s, t->nip[j * 16] ? t->nip + j * 16 : "-"); return; }
    if (m[0] == 'n' && m[1] == 'o') { ui_cpy(s, "unplugged: on no network"); return; }
    if (m[0] == 'n') {
        first_word(m + 4, a, 24); ui_cpy(s, a);
        // "nat 10.3.0.3 net lab": the network's name, when it is not nat
        m = m + 4; while (*m && !(m[0] == ' ' && m[1] == 'n' && m[2] == 'e' && m[3] == 't' && m[4] == ' ')) ++m;
        if (*m && !(m[5] == 'n' && m[6] == 'a' && m[7] == 't' && !m[8])) { first_word(m + 5, a, 24); ui_cat(s, ", on "); ui_cat(s, a); return; }
        ui_cat(s, ", inside (NAT)");
        return;
    }
    if (m[7] == 'w') { ui_cpy(s, "on the LAN, waiting for an address"); return; }
    first_word(m + 7, a, 24);
    ui_cpy(s, a);
    ui_cat(s, " on the LAN");
    k_given(m, s);
}
// row J's card, as a block at X, Y, W wide (64 high): its name, address
// and segment, frames and drops (the control: the router's outside), and
// bytes a second received and sent, the last minute
static void net_block(struct machines *t, int j, int x, int y, int w) {
    char s[96], n2[16];
    int gw;
    gw = (w - 150 - 10) / 2;
    d_text(x, y + 10, C_DARK, F_BOLD, j == CTL ? "control" : mname(t, j));
    if (!t->hasnet[j]) { d_text(x, y + 26, C_LBL, F_SANS, up(t, j) || j == CTL ? "no network card" : "not running"); return; }
    net_where(t, j, s);
    d_text(x, y + 26, C_LBL, F_SANS, s);
    ui_cpy(s, "in "); cntfmt(t->nrxf[j], n2); ui_cat(s, n2); ui_cat(s, ", out "); cntfmt(t->ntxf[j], n2); ui_cat(s, n2);
    if (t->ndrop[j]) { ui_cat(s, ", dropped "); cntfmt(t->ndrop[j], n2); ui_cat(s, n2); }
    d_text(x, y + 40, t->ndrop[j] ? C_WR : C_LBL, F_SANS, s);
    if (j == CTL && t->nrouter[0]) {
        ui_cpy(s, "the router outside: ");
        if (t->nrouter[0] == 'w') ui_cat(s, "waiting for DHCP"); else { first_word(t->nrouter, n2, 16); ui_cat(s, n2); }
        d_text(x, y + 54, C_LBL, F_SANS, s);
    }
    d_text(x + 150, y - 2, C_RD, F_SANS, "received"); graphc(t->nhr + j * HIST, t->nnh[j], x + 150, y + 12, gw, 40, 0, G_BPS, C_RD);
    d_text(x + 160 + gw, y - 2, C_WR, F_SANS, "sent"); graphc(t->nht + j * HIST, t->nnh[j], x + 160 + gw, y + 12, gw, 40, 0, G_BPS, C_WR);
}
// Network: each machine's card (c4pc: all of them); a machine's own alone
static void draw_load_net(struct machines *t, int x, int y, int w, int h) {
    int j, yy, any;
    d_text(x, y, C_DARK, F_BOLD, "Network");
    j = CTL; any = 0; while (j < t->n) { if (t->hasnet[j]) any = 1; ++j; }
    if (!any) { d_text(x, y + 18, C_LBL, F_SANS, "c4pc does not say what the machines' network cards send (INFO's net): an older c4pc, or none has one."); return; }
    if (t->sel > 0) {
        d_text(x, y + 18, C_LBL, F_SANS, "Its card on the machines' switch: frames in and out, and bytes a second each way.");
        net_block(t, t->sel, x, y + 50, w);
        return;
    }
    d_text(x, y + 18, C_LBL, F_SANS, "The machines' switch: each machine's card, frames in and out, and bytes a second each way.");
    yy = y + 50; j = CTL;
    while (j < t->n && yy + 64 < y + h) {
        if (j == CTL || t->id[j] || t->cfg[j]) { net_block(t, j, x, yy, w); yy = yy + 72; }
        ++j;
    }
}

// Load: its own tabs
static void draw_load(struct machines *t, int x, int y, int w, int h) {
    ltabs[0] = "CPU"; ltabs[1] = "Disk"; ltabs[2] = "Memory"; ltabs[3] = "Network";
    ui_tabs(x, y, ltabs, N_LTABS, t->ltab);
    d_rect(x, y + 22, w, 1, C_SHADOW);
    y = y + 30; h = h - 30;
    if (t->ltab == L_CPU) draw_load_cpu(t, x, y, w, h);
    else if (t->ltab == L_DISK) draw_load_disk(t, x, y, w, h);
    else if (t->ltab == L_MEM) draw_load_mem(t, x, y, w, h);
    else draw_load_net(t, x, y, w, h);
}

// Log: its source's lines (c4pc's, the control's, a guest's), scrolled
static void draw_log(struct machines *t, int x, int y, int w, int h) {
    int n, k, rows, cols, top, c, i2;
    char *p, line[160];
    d_rect(x, y, w - 16, h, C_BLACK);
    if (!logbuf[0]) log_fetch(t);
    rows = (h - 8) / LROW; cols = (w - 24) / 7;
    if (cols > 159) cols = 159;
    if (cols < 20) cols = 20;
    // a row each line, or as many as a long one takes: wrapped, not cut off
    n = 0; p = logbuf;
    while (*p) {
        c = 0; while (p[c] && p[c] != 10) ++c;
        k = 0;
        while (k < c || (!c && !k)) {
            if (n == LOG_MAX) { i2 = 0; while (i2 < LOG_MAX - 1) { log_at[i2] = log_at[i2 + 1]; log_len[i2] = log_len[i2 + 1]; ++i2; } --n; }
            log_at[n] = p - logbuf + k; log_len[n] = c - k > cols ? cols : c - k; ++n;
            k = k + cols;
            if (!c) break;
        }
        p = p + c;
        if (*p) ++p;
    }
    t->lrows = rows; t->ln = n;
    top = t->ltop < 0 || t->ltop > n - rows ? (n > rows ? n - rows : 0) : t->ltop;
    if (!n) d_text(x + 6, y + 6, 0xa0a0a0, F_SANS, guest(t, t->sel) && !t->id[t->sel] ? "Not made yet: its log is its console's, once it runs." : "Nothing yet.");
    k = top;
    while (k < n && k < top + rows) {
        p = logbuf + log_at[k]; c = 0;
        while (c < log_len[k]) { line[c] = p[c]; ++c; }
        line[c] = 0;
        d_text(x + 4, y + 4 + (k - top) * LROW, 0xd0d0d0, F_MONO, line);
        ++k;
    }
    ui_scrollbar(x + w - 16, y, h, n, rows, top);
}

static int csys_or1k(struct machines *t);
// Create VM's form, over the page: each field, and beside it what it
// takes; under the buttons, what to do once the machine is made
static char *cf_hint(struct machines *t, int f) {
    if (f == CF_NAME) return "letters, digits, - and _ (23 at most); one no machine has";
    if (f == CF_SYS) return "what it runs";
    if (f == CF_MB) return "16 to 1024 MB";
    if (f == CF_CPUS) return "processors it has";
    if (f == CF_DISK && csys_or1k(t)) return "its /home, kept from one start to the next (0: 128 MB)";
    if (f == CF_DISK) return "0 to 1048575 MB (1 TB): 512 or more to install C4IX on it";
    if (f == CF_SWAP) return "0 to 2048 MB: where C4IX's MMU puts pages";
    return "";
}
// Network's words: nat's and lan's, the chosen one bold; another network's,
// or none's, alone
static void draw_cnet_hint(struct machines *t, int x, int y) {
    char *n;
    n = net_items[t->cnet.sel];
    if (same(n, "nat") || same(n, "lan")) {
        d_text(x, y - 3, C_DARK, same(n, "nat") ? F_BOLD : F_SANS, "nat: behind c4pc's router, out of the LAN's reach");
        d_text(x, y + 15, C_DARK, same(n, "lan") ? F_BOLD : F_SANS, "lan: on the PC's own LAN (bridged), its address by DHCP");
    } else if (same(n, "none")) d_text(x, y + 5, C_DARK, F_SANS, "none: no network card");
    else {
        ui_cpy(buf, n); ui_cat(buf, ": a network of its own, behind its router (Go > Networks)");
        d_text(x, y + 5, C_DARK, F_SANS, buf);
    }
}
static void draw_create(struct machines *t, int x, int y, int w, int focused) {
    int k, f, fy, fw;
    d_text(x + 8, y + 4, C_DARK, F_BOLD, "Create VM");
    k = 0;
    while (k < N_CROWS) {
        f = cf_order[k]; ++k;
        if (!cf_shown(t, f)) continue;
        fy = crow_y(t, y, f);
        d_text(x + 8, fy + 5, C_DARK, F_SANS, f == CF_NET ? "Network" : f == CF_SPARSE ? "Sparse image" : f == CF_DISK && csys_or1k(t) ? "/home disk (MB)" : c_label[f]);
        fw = f == CF_ISO ? w - CF_X - 16 - 90 : f == CF_SYS ? 280 : CF_W;
        if (f == CF_SYS) ui_drop(x + CF_X, fy, fw, &t->csys);
        else if (f == CF_CPUS) ui_drop(x + CF_X, fy, fw, &t->ccpus);
        else if (f == CF_NET) ui_drop(x + CF_X, fy, fw, &t->cnet);
        else if (f == CF_AUTO) ui_check(x + CF_X, fy + 4, "start it when the hypervisor starts", t->cauto);
        else if (f == CF_SPARSE) ui_check(x + CF_X, fy + 4, "VM 0's disk gives it what it writes, as it writes", t->csparse);
        else {
            ui_field(x + CF_X, fy, fw, cv(t, f), t->ccaret[f], focused && t->cfocus == f);
            if (!cfield_ok(t, f) && (f != CF_NAME || cv(t, f)[0])) ui_field_bad(x + CF_X, fy, fw);
        }
        if (f == CF_ISO) ui_button(x + CF_X + fw + 8, fy, 82, 22, "Browse...", 0, 0);
        else if (f == CF_NET) draw_cnet_hint(t, x + CF_X + fw + 12, fy + 5);
        else if (f != CF_AUTO && f != CF_SPARSE) d_text(x + CF_X + fw + 12, fy + 5, f == CF_NAME && cv(t, f)[0] && !cfield_ok(t, f) ? C_WR : C_LBL, F_SANS,
                                      f == CF_NAME && cv(t, f)[0] && good_name(cv(t, f)) && name_taken(t, cv(t, f)) ? "there is a machine of that name already" : cf_hint(t, f));
    }
    fy = crow_y(t, y, N_CROWS) + 10;
    ui_button(x + CF_X, fy, 100, 26, "Create", 0, 1);
    ui_button(x + CF_X + 110, fy, 100, 26, "Cancel", 0, 0);
    d_text(x + 8, fy + 44, C_DARK, F_BOLD, "Installing C4IX on its disk, once it is made");
    d_text(x + 8, fy + 64, C_DARK, F_SANS, "1. Start it, and in it (its Console) type c4si in a Terminal: C4IX goes onto its hard disk (hd0), erased.");
    d_text(x + 8, fy + 82, C_DARK, F_SANS, "2. Restart it: c4si has it boot from its disk from then on.");
    d_text(x + 8, fy + 100, C_DARK, F_SANS, "From then on it starts from its own disk, and every change made in it is kept.");
}
static void create_lists(struct machines *t, int x, int y) {
    ui_drop_list(x + CF_X, crow_y(t, y, CF_NET), CF_W, &t->cnet);
    ui_drop_list(x + CF_X, crow_y(t, y, CF_CPUS), CF_W, &t->ccpus);
    ui_drop_list(x + CF_X, crow_y(t, y, CF_SYS), 280, &t->csys);
}
// the shutting down's page: each machine and how it is, and the buttons
static void draw_power(struct machines *t, int x, int y, int w, int h) {
    int k, r, secs;
    d_text(x + 8, y + 8, C_DARK, F_BOLD, same(t->power_cmd, "reboot") ? "Restarting: the machines shut down first" : "Shutting down: the machines shut down first");
    d_text(x + 8, y + 30, C_DARK, F_SANS, "Each is asked as its power button asks (SIGTERM), so that it unmounts its disks cleanly.");
    r = 0; k = CTL + 1;
    while (k < t->n) {
        if (t->id[k]) {
            icon(x + 12, y + 60 + r * ROW_H, t->state[k]);
            d_text(x + 36, y + 62 + r * ROW_H, C_DARK, F_SANS, mname(t, k));
            d_text(x + 220, y + 62 + r * ROW_H, C_DARK, F_SANS, t->state[k] == S_RUN ? "shutting down..." : "stopped");
            ++r;
        }
        ++k;
    }
    secs = (now_ms() - t->power) / 1000;
    ui_num(buf, secs); ui_cat(buf, " s; "); ui_num(buf + ui_len(buf), n_running(t)); ui_cat(buf, " still running");
    d_text(x + 8, y + 72 + r * ROW_H, C_DARK, F_SANS, buf);
    ui_button(x + 8, y + 100 + r * ROW_H, 160, 26, "Stop them now", 0, secs >= 30);
    ui_button(x + 180, y + 100 + r * ROW_H, 100, 26, "Cancel", 0, 0);
}
static int power_rows(struct machines *t) {
    int k, n;
    n = 0; k = CTL + 1; while (k < t->n) { if (t->id[k]) ++n; ++k; }
    return n;
}

// ---- Overview: btop's look, in the GUI ----
//
// Everything at a glance, as btop lays it out: the processors across the
// top (all of them busy, the last minute, and each one's bar and share),
// then memory and disks side by side, the network under them, and on the
// right the machines and the control C4IX's busiest tasks.
static void box(int x, int y, int w, int h, char *title) {
    d_recto(x, y, w, h, C_SHADOW);
    d_rect(x + 8, y - 6, ui_len(title) * 7 + 8, 12, C_FACE);
    d_text(x + 12, y - 7, C_TITLE, F_BOLD, title);
}
// a bar with its share at the right: "P0 [=====    ] 45%"
static void pbar(int x, int y, int w, char *label, int pct, int col) {
    char s[12];
    d_text(x, y, C_DARK, F_SANS, label);
    d_rect(x + 34, y + 3, w - 34 - 40, 8, C_BLACK);
    if (pct > 0) d_rect(x + 35, y + 4, (w - 36 - 40) * (pct > 100 ? 100 : pct) / 100, 6, col);
    if (pct < 0) ui_cpy(s, "-"); else { ui_num(s, pct); ui_cat(s, "%"); }
    d_text(x + w - ui_len(s) * 6 - 2, y, C_DARK, F_BOLD, s);
}
// a bar for a narrow box: LABEL and the share, the bar, then "V of TOTAL"
static void nbar(int x, int y, int w, char *label, long long v, long long total, int col) {
    char s[40], t2[24];
    int fill;
    d_text(x, y, C_DARK, F_SANS, label);
    if (v < 0 || total <= 0) ui_cpy(s, "-");
    else { ui_num(s, (int)(v * 100 / total)); ui_cat(s, "%"); }
    d_text(x + w - ui_len(s) * 6 - 2, y, C_DARK, F_BOLD, s);
    d_rect(x, y + 15, w, 7, C_BLACK);
    if (v > 0 && total > 0) { fill = (int)(v * (w - 2) / total); if (fill > w - 2) fill = w - 2; d_rect(x + 1, y + 16, fill, 5, col); }
    if (v >= 0 && total > 0) { kbfmt(v, s); ui_cat(s, " of "); kbfmt(total, t2); ui_cat(s, t2); d_text(x, y + 24, C_LBL, F_SANS, s); }
}
// a machine's state in a word, for the list
static char *state_word(struct machines *t, int k) {
    if (k == CTL) return "running";
    if (t->state[k] == S_RUN) return "running";
    if (t->state[k] == S_PAUSE) return "paused";
    if (t->state[k] == S_HALT) return "stopped";
    return t->id[k] ? "made" : "off";
}
// how long c4pc has been up (HOST's uptime, ms): "up 2h 03m"
static void uptime_text(char *out) {
    long long ms;
    int m;
    line_get(host_buf, "uptime", buf, 30);
    ms = num_of(buf);
    m = (int)(ms / 60000);
    ui_cpy(out, "up "); ui_num(out + 3, m / 60); ui_cat(out, "h ");
    if (m % 60 < 10) ui_cat(out, "0");
    ui_num(out + ui_len(out), m % 60); ui_cat(out, "m");
}
static void draw_top(struct machines *t, int x, int y, int w, int h) {
    int ch1, gw, c, n, used, pct, cols, px, py, k, j, lw, rw2, my, mh, nh, yy, i, best, r, all;
    long long total, given;
    char s[64], lab[8];
    // the processors
    ch1 = h * 36 / 100;
    box(x, y + 6, w, ch1 - 6, "cpu");
    uptime_text(s); d_text(x + w - ui_len(s) * 6 - 10, y + 12, C_LBL, F_SANS, s);
    gw = w - 270;
    ui_cpy(buf, "all of c4pc's processors busy: "); gfmt(t->ntot ? t->tot[t->ntot - 1] : 0 - 1, G_PCT, buf + ui_len(buf));
    d_text(x + 10, y + 14, C_DARK, F_SANS, buf);
    graph(t->tot, t->ntot, x + 10, y + 32, gw - 10, ch1 - 42, 100, G_PCT);
    n = host_cpus(&used);
    if (n > MAXP) n = MAXP;
    cols = n > 6 ? 2 : 1;
    px = x + gw + 10; py = y + 32;
    line_get(host_buf, "processor", s, 60);
    d_text(px, y + 14, C_DARK, F_BOLD, s[0] ? s : "the PC");
    c = 0;
    while (c < n) {
        pct = c < t->npp ? t->ppct[c] : c == 0 && t->nchist[0] ? t->chist[t->nchist[0] - 1] : c < t->ncpu[CTL] ? t->pct[CTL * MAXC + c] : 0 - 1;
        ui_cpy(lab, "P"); ui_num(lab + 1, c);
        pbar(px + (c % cols) * 126, py + (c / cols) * 16, cols > 1 ? 120 : 246, lab, pct, pct > 80 ? 0xd06060 : pct > 50 ? 0xd0a040 : 0x60c060);
        ++c;
    }
    j = CTL + 1; k = 0; i = 0; while (j < t->n) { if (t->state[j] == S_RUN) ++k; if (t->id[j] || t->cfg[j]) ++i; ++j; }
    ui_cpy(s, "machines: "); ui_num(s + 10, k); ui_cat(s, " running of "); ui_num(s + ui_len(s), i);
    d_text(px, y + ch1 - 22, C_DARK, F_SANS, s);
    // memory and disks side by side, the network under them; the list on the right
    my = y + ch1 + 10; mh = h - ch1 - 10;
    lw = w * 46 / 100; rw2 = w - lw - 8;
    nh = mh * 30 / 100;
    box(x, my, lw / 2 - 4, mh - nh - 8, "mem");
    line_get(host_buf, "memory", buf, 80); total = num_of(buf) * 1024;
    given = 0; j = CTL; while (j < t->n) { if (j == CTL || up(t, j)) given = given + (long long)t->mb[j] * 1024; ++j; }
    yy = my + 10;
    ui_cpy(s, "Total: "); kbfmt(total, s + 7); d_text(x + 8, yy, C_DARK, F_SANS, s);
    nbar(x + 8, yy + 18, lw / 2 - 20, "Machines", given, total, 0xd0a040);
    nbar(x + 8, yy + 56, lw / 2 - 20, "Control used", t->hused[CTL], t->heap[CTL], 0xd06060);
    nbar(x + 8, yy + 94, lw / 2 - 20, "Cached", t->m_cached, t->heap[CTL], 0x40a0d0);
    nbar(x + 8, yy + 132, lw / 2 - 20, "Swap", t->sused[CTL] >= 0 ? (long long)t->sused[CTL] * 4 : 0 - 1, (long long)t->sslots[CTL] * 4, 0xa060d0);
    box(x + lw / 2 + 4, my, lw / 2 - 4, mh - nh - 8, "disks");
    yy = my + 10; px = x + lw / 2 + 12;
    if (t->has_io) {
        d_text(px, yy, C_DARK, F_BOLD, "c4pc, all");
        ui_cpy(s, "R "); gfmt(t->nioh ? t->iohr[t->nioh - 1] : 0, G_KBS, s + ui_len(s));
        ui_cat(s, " W "); gfmt(t->nioh ? t->iohw[t->nioh - 1] : 0, G_KBS, s + ui_len(s));
        d_text(px + 8, yy + 14, C_LBL, F_SANS, s);
        graphc(t->iohr, t->nioh, px, yy + 30, lw / 2 - 20, 20, 0, G_KBS, C_RD);
        graphc(t->iohw, t->nioh, px, yy + 52, lw / 2 - 20, 20, 0, G_KBS, C_WR);
        yy = yy + 80;
    } else { d_text(px, yy, C_LBL, F_SANS, "no disk counts:"); d_text(px, yy + 14, C_LBL, F_SANS, "an older c4pc"); yy = yy + 34; }
    // each running machine's disks, a line each
    j = CTL;
    while (j < t->n && yy + 30 < my + mh - nh - 10) {
        k = 0;
        while ((j == CTL || up(t, j)) && k < t->nb[j] && yy + 30 < my + mh - nh - 10) {
            i = j * MAXB + k;
            ui_ncpy(s, j == CTL ? "control" : mname(t, j), 12); ui_cat(s, " ");
            ui_ncpy(s + ui_len(s), ui_base(t->bname + i * BNAME), 12);
            d_text(px, yy, C_DARK, F_SANS, s);
            ui_cpy(s, "R "); gfmt(t->nbh[j] ? t->bhr[i * HIST + t->nbh[j] - 1] : 0, G_KBS, s + ui_len(s));
            ui_cat(s, " W "); gfmt(t->nbh[j] ? t->bhw[i * HIST + t->nbh[j] - 1] : 0, G_KBS, s + ui_len(s));
            d_text(px + 8, yy + 14, C_LBL, F_SANS, s);
            yy = yy + 32; ++k;
        }
        ++j;
    }
    box(x, my + mh - nh, lw, nh - 4, "net");
    j = CTL; k = 0; while (j < t->n) { if (t->hasnet[j]) ++k; ++j; }
    if (k) { ui_cpy(s, "the switch, all its machines: "); ui_num(s + ui_len(s), k); ui_cat(s, k == 1 ? " card" : " cards"); }
    else ui_cpy(s, "no network: c4pc does not say (an older c4pc)");
    d_text(x + 10, my + mh - nh + 10, C_LBL, F_SANS, s);
    graphc(t->nall, t->nnall, x + 10, my + mh - nh + 28, lw - 20, nh - 40, 0, G_BPS, 0xa060d0);
    // the machines, then the control C4IX's busiest tasks
    px = x + lw + 8;
    box(px, my, rw2, mh - 4, "proc");
    yy = my + 10;
    d_text(px + 8, yy, C_TITLE, F_BOLD, "ID  Machine");
    d_text(px + rw2 - 210, yy, C_TITLE, F_BOLD, "State");
    d_text(px + rw2 - 150, yy, C_TITLE, F_BOLD, "CPU/s");
    d_text(px + rw2 - 82, yy, C_TITLE, F_BOLD, "CPUs");
    d_text(px + rw2 - 42, yy, C_TITLE, F_BOLD, "MB");
    yy = yy + 18; j = CTL;
    while (j < t->n && yy + 16 < my + mh) {
        if (j == CTL || t->id[j] || t->cfg[j]) {
            if (j == CTL) ui_cpy(s, "0   control"); else { ui_num(s, t->id[j]); ui_cat(s, t->id[j] < 10 ? "   " : "  "); ui_ncpy(s + ui_len(s), mname(t, j), 14); }
            d_text(px + 8, yy, C_DARK, F_SANS, s);
            d_text(px + rw2 - 210, yy, t->state[j] == S_RUN || j == CTL ? 0x60c060 : C_LBL, F_SANS, state_word(t, j));
            gfmt(j == CTL || t->state[j] == S_RUN ? t->rate[j] : 0 - 1, G_KIPS, s); d_text(px + rw2 - 150, yy, C_DARK, F_SANS, s);
            ui_num(s, t->ncpu[j]); d_text(px + rw2 - 82, yy, C_DARK, F_SANS, s);
            ui_num(s, t->mb[j]); d_text(px + rw2 - 42, yy, C_DARK, F_SANS, s);
            yy = yy + 16;
        }
        ++j;
    }
    yy = yy + 8;
    d_text(px + 8, yy, C_TITLE, F_BOLD, "PID Program");
    d_text(px + rw2 - 150, yy, C_TITLE, F_BOLD, "Mem");
    d_text(px + rw2 - 60, yy, C_TITLE, F_BOLD, "Cpu%");
    yy = yy + 18;
    // its tasks by their share, the largest first
    all = cs_have ? cs_b.h.ntasks : 0;
    i = 0; while (i < all) { tord[i] = i; ++i; }
    i = 0;
    while (i < all) {
        best = i; r = i + 1;
        while (r < all) { if (tpct[tord[r]] > tpct[tord[best]]) best = r; ++r; }
        r = tord[i]; tord[i] = tord[best]; tord[best] = r;
        ++i;
    }
    i = 0;
    while (i < all && yy + 16 < my + mh) {
        r = tord[i];
        if (cs_b.t[r].id != cs_b.h.idle && memcmp(cs_b.t[r].name, "idle", 4)) {
            ui_num(s, cs_b.t[r].id); ui_cat(s, cs_b.t[r].id < 10 ? "   " : cs_b.t[r].id < 100 ? "  " : " ");
            ui_ncpy(s + ui_len(s), cs_b.t[r].name, CPUSTAT_NAME);
            d_text(px + 8, yy, C_DARK, F_SANS, s);
            kbfmt(cs_b.t[r].mem / 1024, s); d_text(px + rw2 - 150, yy, C_DARK, F_SANS, s);
            ui_num(s, tpct[r]); d_text(px + rw2 - 60, yy, C_DARK, F_SANS, s);
            yy = yy + 16;
        }
        ++i;
    }
}

// ---- VMware's look: a library on the left, the machine on the right ----
//
// The toolbar and the list are the tree's (the same places, VMware's
// words); on the right the one chosen: its console while it runs, its
// devices and details and "Power on" while it does not, and its settings
// -- Hardware and Options, the same form -- a click away.
static char *vtabs[2];
static void draw_vmw_dev(struct machines *t, int k, int x, int y, int w) {
    int r;
    ui_group(x, y, w, 170, "Devices");
    r = 0;
    ui_num(buf, t->mb[k]); ui_cat(buf, " MB"); field(x + 10, y + 20, "Memory", buf);
    ui_num(buf, t->ncpu[k]); field(x + 10, y + 40, "Processors", buf);
    if (t->cfg[k] && cfg_read(mname(t, k)) >= 0) {
        line_get(cfg, "disk", buf, 60); field(x + 10, y + 60, "Hard Disk", buf[0] ? ui_base(buf) : "none");
        line_get(cfg, "cdrom", buf, 60); field(x + 10, y + 80, "CD/DVD", !buf[0] ? "none" : same(buf, "pc") ? "the PC's drive" : ui_base(buf));
        line_get(cfg, "swap", buf, 60); field(x + 10, y + 100, "Swap", buf[0] ? ui_base(buf) : "none");
        line_get(cfg, "mmu", buf, 8); field(x + 10, y + 120, "MMU", same(buf, "no") ? "no" : "yes");
    }
    field(x + 10, y + 140, "Display", "the hypervisor's screen");
}
static void draw_vmw_details(struct machines *t, int k, int x, int y, int w) {
    ui_group(x, y, w, 130, "Virtual Machine Details");
    state_text(t, k, buf); field(x + 10, y + 20, "State", buf);
    ui_cpy(buf, "/vm/"); ui_cat(buf, mname(t, k)); ui_cat(buf, "/vm.cfg"); field(x + 10, y + 40, "Configuration", t->cfg[k] ? buf : "none (vm new made it)");
    if (t->cfg[k] && cfg_read(mname(t, k)) >= 0) {
        line_get(cfg, "system", buf, 30); field(x + 10, y + 60, "System", buf[0] ? buf : "-");
        start_text(buf); field(x + 10, y + 80, "Start at boot", buf);
        line_get(cfg, "boot", buf, 60); field(x + 10, y + 100, "Boots from", same(buf, "-") ? "its disk" : "its system's archive");
    }
}
static void draw_vmw(struct machines *t, int x, int y, int w, int h, int focused) {
    int k, run;
    k = t->sel;
    // its name, large, and its state
    d_rect(x, y, w, 30, C_FACE);
    d_text(x + 8, y + 6, C_DARK, F_BOLD, k == 0 ? "c4pc (this PC)" : k == CTL ? "control (this C4IX)" : mname(t, k));
    state_text(t, k, buf); d_text(x + w - ui_len(buf) * 6 - 10, y + 8, C_LBL, F_SANS, buf);
    d_rect(x, y + 30, w, 1, C_SHADOW);
    y = y + 38; h = h - 38;
    if (k == 0) { draw_host_summary(t, x, y, w, h); return; }
    if (t->vpage) {
        vtabs[0] = "Hardware"; vtabs[1] = "Options";
        ui_tabs(x, y, vtabs, 2, t->vpage - 1);
        ui_button(x + w - 90, y, 90, 22, "Back", 0, 0);
        t->tab = t->vpage == 1 ? T_HW : T_OPT;
        draw_cfgtab(t, x, y + 30, w, focused);
        return;
    }
    run = k == CTL || up(t, k);
    if (run) {
        screen_box(t, x, y, w, h - 34);
        if (k == CTL) d_text(x + 8, y + h - 24, C_LBL, F_SANS, "The control C4IX's own screen: the one you are at.");
        else {
            ui_button(x, y + h - 28, 150, 24, "Full Screen (Attach)", 0, 1);
            d_text(x + 160, y + h - 23, C_LBL, F_SANS, "Click its screen to type. Ctrl+Alt+Home lets go and comes back.");
        }
        if (k > CTL) ui_button(x + w - 100, y + h - 28, 100, 24, "Settings...", 0, 0);
        return;
    }
    // not running: VMware's page
    ui_button(x, y, 280, 26, "Power on this virtual machine", 0, 1);
    ui_button(x, y + 32, 280, 26, "Edit virtual machine settings", 0, 0);
    draw_vmw_dev(t, k, x, y + 72, w / 2 - 6);
    draw_vmw_details(t, k, x + w / 2 + 6, y + 72, w / 2 - 6);
    if (h - 252 >= 120) screen_box(t, x, y + 252, w, h - 252);
}
// its mouse, on the right: 1 if it took the event
static int vmw_mouse(struct win *w, struct machines *t, int ev, int x, int y, int cw, int ch) {
    int px, py, pw, ph, k, j;
    k = t->sel;
    px = TREE_W + 18; pw = cw - TREE_W - 30;
    py = TOOL_H + 46; ph = ch - TOOL_H - 80;
    if (k == 0) return 0;
    if (t->vpage) {
        if (guest(t, k) && t->form_row == k && form_mouse(w, t, ev, x, y, px, py + 30, pw)) return 1;
        if (ev != E_DOWN) return 0;
        if (ui_hit(x, y, px + pw - 90, py, 90, 22)) { t->vpage = 0; t->form_row = 0 - 1; t->shown = 0 - 1; return 1; }
        vtabs[0] = "Hardware"; vtabs[1] = "Options";
        j = ui_tab_hit(x, y, px, py, vtabs, 2);
        if (j >= 0) { t->vpage = j + 1; t->form_row = 0 - 1; return 1; }
        return 0;
    }
    if (ev != E_DOWN) return 0;
    if (k == CTL || up(t, k)) {
        if (k > CTL && ui_hit(x, y, px, py + ph - 28, 150, 24)) { attach_one(t, k); return 1; }
        if (k > CTL && ui_hit(x, y, px + pw - 100, py + ph - 28, 100, 24)) { t->vpage = 1; t->form_row = 0 - 1; return 1; }
        return 0;
    }
    if (ui_hit(x, y, px, py, 280, 26)) { start_one(t, k); return 1; }
    if (ui_hit(x, y, px, py + 32, 280, 26)) { t->vpage = 1; t->form_row = 0 - 1; return 1; }
    return 0;
}

// ---- View: which look, kept in /etc/machines.cfg ----
static void view_marks(int v) {
    vi_prox[0] = 0; vi_vmw[0] = 0;
    if (v == 0) { vi_prox[0] = WK_CHECKED; ui_cpy(vi_prox + 1, "Proxmox-style: a tree and tabs"); }
    else ui_cpy(vi_prox, "Proxmox-style: a tree and tabs");
    if (v == 1) { vi_vmw[0] = WK_CHECKED; ui_cpy(vi_vmw + 1, "VMware-style: a library and the machine"); }
    else ui_cpy(vi_vmw, "VMware-style: a library and the machine");
    view_items[0] = vi_prox; view_items[1] = vi_vmw; view_items[2] = 0;
    view_menu[0].title = "View"; view_menu[0].items = view_items;
}
static void view_set(struct machines *t, int v) {
    int fd;
    t->view = v ? 1 : 0; t->vpage = 0; t->shown = 0 - 1; t->form_row = 0 - 1;
    view_marks(t->view);
    umkdir("/etc");
    if ((fd = uopen("/etc/machines.cfg", O_WR + O_CREATE + O_TRUNCATE)) >= 0) { write(fd, t->view ? "view 1\n" : "view 0\n", 7); uclose(fd); }
}
void machines_command(struct win *w, int menu, int item) {
    if (menu == 0 && (item == 0 || item == 1)) { view_set(S(w), item); grab(S(w)); }
    mark_win_dirty(w);
}

static void draw_all(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct machines *t;
    int k, y, rx, rw, bx;
    t = S(w);
    tabs[0] = "Summary"; tabs[1] = "Console"; tabs[2] = "Status"; tabs[3] = "Hardware"; tabs[4] = "Options"; tabs[5] = "Load"; tabs[6] = "Overview"; tabs[7] = "Log";
    d_rect(ox, oy, cw, ch, C_FACE);
    org_x = ox; org_y = oy; t->scx = 0 - 1;            // (scale_box sets it where it draws one)
    pw_bx = 0;                                         // (draw_host_summary sets it where it draws its button)
    // the toolbar: the same buttons in both looks, VMware's words in its
    ui_button(ox + 6, oy + 5, 100, 24, t->view ? "New VM" : "Create VM", 0, 0);
    bx = ox + cw - 6 - N_TB * TB;
    ui_button(bx, oy + 5, TBW, 24, t->view ? "Power On" : "Start", 0, 0);
    ui_button(bx + TB, oy + 5, TBW, 24, t->view ? "Shut Down" : "Shutdown", 0, 0);
    ui_button(bx + 2 * TB, oy + 5, TBW, 24, t->view ? "Power Off" : "Stop", 0, 0);
    ui_button(bx + 3 * TB, oy + 5, TBW, 24, "Restart", 0, 0);
    ui_button(bx + 4 * TB, oy + 5, TBW, 24, guest(t, t->sel) && t->state[t->sel] == S_PAUSE ? "Resume" : t->view ? "Suspend" : "Pause", 0, 0);
    ui_button(bx + 5 * TB, oy + 5, TBW, 24, t->view ? "Full Screen" : "Attach", 0, 0);
    ui_button(bx + 6 * TB, oy + 5, TBW, 24, "Delete", 0, 0);
    // the tree: c4pc, and under it the control C4IX and the machines
    d_rect(ox + 4, oy + TOOL_H, TREE_W, ch - TOOL_H - 26, C_WHITE);
    d_bevel(ox + 4, oy + TOOL_H, TREE_W, ch - TOOL_H - 26, B_SUNKEN);
    y = oy + TOOL_H + 4;
    k = 0;
    while (k < t->n) {
        if (k == t->sel) d_rect(ox + 6, y - 1, TREE_W - 4, ROW_H - 2, C_SEL);
        if (k == 0) { d_icon(K_VMS, ox + 10, y + 1); d_text(ox + 30, y + 3, k == t->sel ? C_WHITE : C_DARK, F_BOLD, t->view ? "c4pc (this PC)" : "c4pc"); }
        else {
            if (!t->view) d_rect(ox + 14, y + 2, 1, ROW_H - 6, C_SHADOW);
            icon(ox + 22, y + 2, k == CTL ? S_RUN : t->state[k]);
            buf[0] = 0;
            if (k == CTL) ui_cpy(buf, "0 control (this C4IX)");
            else { if (t->id[k]) { ui_num(buf, t->id[k]); ui_cat(buf, " "); } ui_cat(buf, mname(t, k)); }
            d_text(ox + 44, y + 3, k == t->sel ? C_WHITE : C_DARK, k == CTL ? F_BOLD : F_SANS, buf);
        }
        y = y + ROW_H;
        ++k;
    }
    // the page
    rx = ox + TREE_W + 10; rw = cw - TREE_W - 14;
    if (t->power || t->create) {
        d_rect(ox + 2, oy + TOOL_H, cw - 4, ch - TOOL_H - 26, C_FACE);
        if (t->power) draw_power(t, ox + 8, oy + TOOL_H + 4, cw - 16, ch - TOOL_H - 34);
        else { draw_create(t, ox + 8, oy + TOOL_H + 4, cw - 16, focused); create_lists(t, ox + 8, oy + TOOL_H + 4); }
        d_bevel(ox + 2, oy + ch - 22, cw - 4, 20, B_SUNKEN);
        d_text(ox + 8, oy + ch - 18, C_DARK, F_SANS, t->status);
        return;
    }
    if (t->view) {
        // VMware's: the machine on the right
        d_bevel(rx, oy + TOOL_H, rw, ch - TOOL_H - 26, B_RAISED);
        draw_vmw(t, rx + 8, oy + TOOL_H + 8, rw - 16, ch - TOOL_H - 26 - 16, focused);
        d_bevel(ox + 2, oy + ch - 22, cw - 4, 20, B_SUNKEN);
        d_text(ox + 8, oy + ch - 18, C_DARK, F_SANS, t->status);
        if (t->vpage && guest(t, t->sel) && t->form_row == t->sel) draw_form_lists(t, rx + 8, oy + TOOL_H + 46 + 30);
        return;
    }
    d_bevel(rx, oy + PAGE_Y, rw, ch - PAGE_Y - 26, B_RAISED);
    ui_tabs(rx + 4, oy + TAB_Y, tabs, N_TABS, t->tab);
    if (t->tab == T_SUM) draw_summary(t, rx + 8, oy + PAGE_Y + 10, rw - 16, ch - PAGE_Y - 44);
    else if (t->tab == T_CON) draw_console(t, rx + 8, oy + PAGE_Y + 8, rw - 16, ch - PAGE_Y - 40);
    else if (t->tab == T_STAT) draw_status(t, rx + 8, oy + PAGE_Y + 10, rw - 16, ch - PAGE_Y - 44);
    else if (t->tab == T_HW || t->tab == T_OPT) draw_cfgtab(t, rx + 8, oy + PAGE_Y + 10, rw - 16, focused);
    else if (t->tab == T_LOAD) draw_load(t, rx + 8, oy + PAGE_Y + 10, rw - 16, ch - PAGE_Y - 44);
    else if (t->tab == T_TOP) draw_top(t, rx + 8, oy + PAGE_Y + 10, rw - 16, ch - PAGE_Y - 44);
    else draw_log(t, rx + 8, oy + PAGE_Y + 8, rw - 16, ch - PAGE_Y - 40);
    d_bevel(ox + 2, oy + ch - 22, cw - 4, 20, B_SUNKEN);
    d_text(ox + 8, oy + ch - 18, C_DARK, F_SANS, t->status);
    // an open dropdown's list, over the rest
    if ((t->tab == T_HW || t->tab == T_OPT) && guest(t, t->sel) && t->form_row == t->sel) draw_form_lists(t, rx + 8, oy + PAGE_Y + 10);
}

void machines_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct machines *t;
    int want;
    t = S(w);
    // only the machine's screen being drawn again (a frame of its): it covers all of that
    if (t->vid && t->vw > 0 && d_damage_within(ox + t->vx, oy + t->vy, t->vw, t->vh)) { d_guest(t->vid, ox + t->vx, oy + t->vy, t->vw, t->vh); return; }
    t->vid = 0; t->vw = 0; t->stx = 0 - 1000;
    draw_all(w, ox, oy, cw, ch, focused);
    // the machine with the keys no longer shown (another one, tab or page): let go
    if (t->grab && t->gid != t->vid) pane_release(t, 0);
    if (t->want_grab && t->vid) { t->want_grab = 0; pane_take(t); mark_win_dirty(w); }
    want = t->vid != 0;
    if (want != t->fast) { wk_timer(w->id, 2, want ? 33 : 0); t->fast = want; }
}

// ---- the view's input: the mouse on it (the pointer the machine's),
// keys while it has them, the locked mouse (term.c) ----
static int pane_mouse(struct win *w, struct machines *t, int ev, int x, int y) {
    int b, steps;
    // (the wheel's steps come as y: it turns where the pointer last was)
    steps = 0;
    if (ev == E_WHEEL) { steps = y; x = t->lx; y = t->ly; }
    else { t->lx = x; t->ly = y; }
    if (!in_pane(t, x, y)) {
        // a button let go off it, held since it was pressed on it: the machine's
        if (t->vbtn && ev == E_UP && t->gid) { b = wm_button; t->vbtn = t->vbtn & ~(1 << (b & 3)); hv(C_INPUT, t->gid, 3, pane_xy(t, x, y), t->vbtn); return 1; }
        if (t->grab && (ev == E_DOWN || ev == E_DBL)) { pane_release(t, "Machines has the keys again."); mark_win_dirty(w); }
        return 0;
    }
    if (ev == E_DOWN || ev == E_DBL) { if (!t->grab || t->gid != t->vid) { pane_take(t); mark_win_dirty(w); } }
    if (t->gflags & 1) return 1;            // a text screen: the keys alone
    if (t->locked) return 1;                // the locked mouse's come by machines_lock_ev
    if (ev == E_WHEEL) { hv(C_INPUT, t->vid, 4, steps > 0 ? 1 : 0 - 1, t->vbtn); return 1; }
    b = wm_button & 3;
    if (ev == E_DOWN || ev == E_DBL) t->vbtn = t->vbtn | (1 << b);
    else if (ev == E_UP) t->vbtn = t->vbtn & ~(1 << b);
    hv(C_INPUT, t->vid, 3, pane_xy(t, x, y), t->vbtn);
    return 1;
}
void machines_keyup(struct win *w, int code, int ch, int mods) {
    struct machines *t;
    t = S(w);
    if (t->grab && t->gid) hv(C_INPUT, t->gid, 2, code | mods << 16, ch);
}
int machines_pointer(struct win *w, int x, int y, int cw, int ch) {
    struct machines *t;
    t = S(w);
    if (t->grab && t->gid == t->vid && (t->gflags & 4) && in_pane(t, x, y)) return PTR_LOCK;
    return PTR_ARROW;
}
int machines_lock_ok(struct win *w) {
    struct machines *t;
    t = S(w);
    return t->grab && t->gid && t->gid == t->vid && (t->gflags & 4);
}
// the locked mouse: its motion and buttons the machine's; type 0: let go
void machines_lock_ev(struct win *w, int type, int dx, int dy, int b) {
    struct machines *t;
    t = S(w);
    if (!type) { t->locked = 0; if (t->vbtn && t->gid) { t->vbtn = 0; hv(C_INPUT, t->gid, 5, 0, 0); } return; }
    if (!t->gid) return;
    t->locked = 1;
    if (type == GUI_EV_REL) { if (dx || dy) hv(C_INPUT, t->gid, 5, (dx & 0xffff) | (dy & 0xffff) << 16, t->vbtn); return; }
    if (type == GUI_EV_DOWN) t->vbtn = t->vbtn | (1 << (b & 3));
    else t->vbtn = t->vbtn & ~(1 << (b & 3));
    hv(C_INPUT, t->gid, 5, 0, t->vbtn);
}

// ---- input ----

// the form's mouse: its row's field, drop, Browse, check; Apply, Revert.
// 1 if it took the event
static int form_mouse(struct win *w, struct machines *t, int ev, int x, int y, int fx, int fy, int fwid) {
    int f, first, last, r, ry, fw, k;
    tab_fields(t->tab, &first, &last);
    // an open list first: it is over the rest
    f = first; r = 0;
    while (f <= last) {
        if (is_drop_field(f) && drop_for(t, f)->open) {
            k = ui_drop_mouse(ev, x, y, fx + FLX, fy + 8 + r * FROW, 220, drop_for(t, f));
            if (k == 2 && f == F_BOOT) bootfrom_args(t, t->dboot.sel);
            if (k) return 1;
        }
        ++f; ++r;
    }
    if (ev != E_DOWN && ev != E_DBL) return 0;
    f = first; r = 0;
    while (f <= last) {
        ry = fy + 8 + r * FROW;
        fw = fwid - FLX - 16;
        if (is_path_field(f)) fw = fw - 90;
        if (f == F_DISK) fw = fw - 72;
        if (f == F_DISK && ui_hit(x, y, fx + FLX + fw + 8, ry, 64, 22)) { nd_open(t); return 1; }
        if (is_drop_field(f)) { if (ui_drop_mouse(ev, x, y, fx + FLX, ry, 220, drop_for(t, f))) { t->focus = 0 - 1; t->nd_focus = 0; return 1; } }
        else if (f == F_AUTO) { if (ui_hit(x, y, fx + FLX, ry, 300, 22)) { t->fauto = !t->fauto; return 1; } }
        else if (ui_hit(x, y, fx + FLX, ry, fw, 22)) {
            t->focus = f; t->fcaret[f] = ui_field_hit(x, fx + FLX, fw, fv(t, f), t->fcaret[f]); t->nd_focus = 0;
            return 1;
        }
        if (is_path_field(f) && ui_hit(x, y, fx + FLX + fw + 8 + (f == F_DISK ? 72 : 0), ry, 82, 22)) {
            ui_ncpy(browse, fv(t, f)[0] && !same(fv(t, f), "pc") && !same(fv(t, f), "-") ? fv(t, f) : "/vm/", WK_PATH - 1);
            wk_filebox(w->id, A_BROWSE + f, 0, "*", browse, WK_PATH);
            return 1;
        }
        ++f; ++r;
    }
    ry = fy + 8 + r * FROW + 8;
    if (t->nd_on) return newdisk_mouse(t, x, y, fx, ry);
    if (ui_hit(x, y, fx + FLX, ry, 90, 26)) { form_apply(t); return 1; }
    if (ui_hit(x, y, fx + FLX + 100, ry, 90, 26)) { form_load(t, t->sel); say(t, "As vm.cfg has it."); return 1; }
    return 0;
}
// Create VM's System: Linux on OpenRISC 1000, whose disk is its /home
static int csys_or1k(struct machines *t) { return !ustrcmp(sysv_names[t->csys.sel], "linux-openrisc1000"); }
// Create VM's disk for its System, as vm create's when not told: C4IX's
// (its desktop, its text console, an ISO) 2048 MB where the hypervisor
// holds a sparse disk's writes (C_SPARSE: VM 0, which has no map of its
// own, gets -2; an older c4pc's, and libjs's before, know no C_SPARSE), so
// it costs nothing until written, and HOST's diskcap at most (libjs's 2047);
// else 0, none. Linux on OpenRISC's is its /home
// (plan B, B7): 128 MB
static int cdisk_default(struct machines *t) {
    char *s;
    int cap;
    if (csys_or1k(t)) return 128;
    s = sysv_names[t->csys.sel];
    if (ustrcmp(s, "c4ix") && ustrcmp(s, "c4ix-text") && ustrcmp(s, "iso")) return 0;
    if (hv(C_SPARSE, 0, 0, 0, 0) != 0 - 2) return 0;
    // at most HOST's diskcap (the browser's: 2047, its kernel's files under 2 GB)
    cap = hv(C_HOST, (long)host_buf, sizeof host_buf, 0, 0) >= 0 && line_get(host_buf, "diskcap", buf, 30) ? uatoi(buf) : 0;
    return cap > 0 && cap < 2048 ? cap : 2048;
}
// Create VM's System chosen: its memory and its disk, unless one was typed.
// Its network stays as chosen (nat at first, Linux on OpenRISC too)
static void csys_chosen(struct machines *t) {
    if (!t->cmb_said) { ui_num(cv(t, CF_MB), sysv_mb[t->csys.sel]); t->ccaret[CF_MB] = ui_len(cv(t, CF_MB)); }
    if (!t->cdisk_said) ui_num(cv(t, CF_DISK), cdisk_default(t));
    t->ccaret[CF_DISK] = ui_len(cv(t, CF_DISK));
}
// Create VM's mouse
static void create_mouse(struct win *w, struct machines *t, int ev, int x, int y, int cx, int cy, int cwid) {
    int f, k, fy, fw;
    // an open list first
    if (t->csys.open) {
        k = ui_drop_mouse(ev, x, y, cx + CF_X, crow_y(t, cy, CF_SYS), 280, &t->csys);
        if (k == 2) csys_chosen(t);
        if (k) return;
    }
    if (t->ccpus.open) { if (ui_drop_mouse(ev, x, y, cx + CF_X, crow_y(t, cy, CF_CPUS), CF_W, &t->ccpus)) return; }
    if (t->cnet.open) { if (ui_drop_mouse(ev, x, y, cx + CF_X, crow_y(t, cy, CF_NET), CF_W, &t->cnet)) return; }
    if (ev != E_DOWN && ev != E_DBL) return;
    k = 0;
    while (k < N_CROWS) {
        f = cf_order[k]; ++k;
        if (!cf_shown(t, f)) continue;
        fy = crow_y(t, cy, f);
        fw = f == CF_ISO ? cwid - CF_X - 16 - 90 : CF_W;
        if (f == CF_SYS) { if (ui_drop_mouse(ev, x, y, cx + CF_X, fy, 280, &t->csys)) return; }
        else if (f == CF_CPUS) { if (ui_drop_mouse(ev, x, y, cx + CF_X, fy, fw, &t->ccpus)) return; }
        else if (f == CF_NET) { if (ui_drop_mouse(ev, x, y, cx + CF_X, fy, fw, &t->cnet)) return; }
        else if (f == CF_AUTO) { if (ui_hit(x, y, cx + CF_X, fy, 300, 22)) { t->cauto = !t->cauto; return; } }
        else if (f == CF_SPARSE) { if (ui_hit(x, y, cx + CF_X, fy, 360, 22)) { t->csparse = !t->csparse; return; } }
        else if (ui_hit(x, y, cx + CF_X, fy, fw, 22)) { t->cfocus = f; t->ccaret[f] = ui_field_hit(x, cx + CF_X, fw, cv(t, f), t->ccaret[f]); return; }
        if (f == CF_ISO && ui_hit(x, y, cx + CF_X + fw + 8, fy, 82, 22)) {
            ui_ncpy(browse, cv(t, f)[0] ? cv(t, f) : "/", WK_PATH - 1);
            wk_filebox(w->id, A_CBROWSE + f, 0, "*.iso", browse, WK_PATH);
            return;
        }
    }
    fy = crow_y(t, cy, N_CROWS) + 10;
    if (ui_hit(x, y, cx + CF_X, fy, 100, 26)) create_go(t);
    else if (ui_hit(x, y, cx + CF_X + 110, fy, 100, 26)) { t->create = 0; say(t, "Not made."); }
}

void machines_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct machines *t;
    int k, rx, rw, bx, top;
    t = S(w);
    if (t->power) {
        if (ev != E_DOWN) return;
        // Stop them now, or Cancel (they go on shutting down; C4IX does not)
        k = power_rows(t);
        if (ui_hit(x, y, 16, TOOL_H + 4 + 100 + k * ROW_H, 160, 26)) {
            k = CTL + 1;
            while (k < t->n) { if (t->state[k] == S_RUN) hv(C_STOP, t->id[k], 1, 0, 0); ++k; }
            say(t, "Stopped at once.");
        } else if (ui_hit(x, y, 188, TOOL_H + 4 + 100 + k * ROW_H, 100, 26)) {
            t->power = 0;
            say(t, "Shutting down C4IX was cancelled; the machines asked to shut down go on doing so.");
        }
        mark_win_dirty(w);
        return;
    }
    if (t->create) { create_mouse(w, t, ev, x, y, 8, TOOL_H + 4, cw - 16); mark_win_dirty(w); return; }
    if (pane_mouse(w, t, ev, x, y)) return;
    if (ev == E_DOWN && guest(t, t->sel) && !up(t, t->sel) && ui_hit(x, y, t->stx, t->sty, 120, 28)) { start_one(t, t->sel); mark_win_dirty(w); return; }
    rx = TREE_W + 10; rw = cw - TREE_W - 14;
    // VMware's look: the right side's own
    if (t->view && vmw_mouse(w, t, ev, x, y, cw, ch)) { grab(t); mark_win_dirty(w); return; }
    // the Log's scroll bar and wheel
    if (!t->view && t->tab == T_LOG) {
        if (ev == E_WHEEL) {
            top = t->ltop < 0 ? (t->ln > t->lrows ? t->ln - t->lrows : 0) : t->ltop;
            top = top + y * 3;
            if (top >= t->ln - t->lrows) top = 0 - 1;
            else if (top < 0) top = 0;
            t->ltop = top;
            mark_win_dirty(w);
            return;
        }
        if (ev == E_MOVE && ui_scroll_active()) {
            top = ui_scroll_drag(rx + 8 + rw - 16 - 16, PAGE_Y + 8, y);
            if (top >= 0) { t->ltop = top >= t->ln - t->lrows ? 0 - 1 : top; mark_win_dirty(w); }
            return;
        }
        if (ev == E_UP) { ui_scroll_end(); return; }
        if (ev == E_DOWN) {
            top = t->ltop < 0 ? (t->ln > t->lrows ? t->ln - t->lrows : 0) : t->ltop;
            top = ui_scroll_click(x, y, rx + 8 + rw - 16 - 16, PAGE_Y + 8, ch - PAGE_Y - 40, t->ln, t->lrows, top);
            if (top >= 0) { t->ltop = top >= t->ln - t->lrows ? 0 - 1 : top; mark_win_dirty(w); return; }
        }
    }
    // the form (an open list takes moves and lets-go too)
    if (!t->view && (t->tab == T_HW || t->tab == T_OPT) && guest(t, t->sel) && t->form_row == t->sel) {
        if (form_mouse(w, t, ev, x, y, rx + 8, PAGE_Y + 10, rw - 16)) { mark_win_dirty(w); return; }
    }
    if (ev != E_DOWN && ev != E_DBL) return;
    bx = cw - 6 - N_TB * TB;
    if (ui_hit(x, y, 6, 5, 100, 24)) { create_open(t); mark_win_dirty(w); return; }
    if (y >= 5 && y < 29 && x >= bx) {
        k = (x - bx) / TB;
        if (k == 0) start_one(t, t->sel);
        else if (k == 1) stop_one(t, t->sel, 0);
        else if (k == 2) stop_one(t, t->sel, 1);
        else if (k == 3 && guest(t, t->sel) && t->state[t->sel] == S_RUN) { t->restart = t->id[t->sel]; stop_one(t, t->sel, 1); }
        else if (k == 3) start_one(t, t->sel);
        else if (k == 4) pause_one(t, t->sel);
        else if (k == 5) attach_one(t, t->sel);
        else if (k == 6) delete_ask(w, t->sel);
        mark_win_dirty(w);
        return;
    }
    if (ui_hit(x, y, 4, TOOL_H, TREE_W, ch - TOOL_H - 26)) {
        k = (y - TOOL_H - 4) / ROW_H;
        if (k >= 0 && k < t->n && k != t->sel) { t->sel = k; t->shown = 0 - 1; t->ltop = 0 - 1; t->form_row = 0 - 1; t->vpage = 0; logbuf[0] = 0; grab(t); }
        if (ev == E_DBL && guest(t, k) && t->state[k] == S_RUN) attach_one(t, k);
        mark_win_dirty(w);
        return;
    }
    if (t->view) return;
    k = ui_tab_hit(x, y, rx + 4, TAB_Y, tabs, N_TABS);
    if (k >= 0) { t->tab = k; t->shown = 0 - 1; t->ltop = 0 - 1; t->form_row = 0 - 1; logbuf[0] = 0; grab(t); mark_win_dirty(w); return; }
    // Load's own tabs
    if (t->tab == T_LOAD) {
        ltabs[0] = "CPU"; ltabs[1] = "Disk"; ltabs[2] = "Memory"; ltabs[3] = "Network";
        k = ui_tab_hit(x, y, rx + 8, PAGE_Y + 10, ltabs, N_LTABS);
        if (k >= 0) { t->ltab = k; mark_win_dirty(w); return; }
    }
    if (t->sel == 0 && pw_bx && ui_hit(x, y, pw_bx - org_x, pw_by - org_y, 128, 22)) {
        pw_show = !pw_show;
        mark_win_dirty(w);
        return;
    }
    if ((t->tab == T_SUM || t->tab == T_CON) && t->sel > 0 && t->scx >= 0 && ui_hit(x, y, t->scx, t->scy, 190, 16)) {
        t->anyscale = !t->anyscale;
        mark_win_dirty(w);
        return;
    }
    if (t->tab == T_CON && guest(t, t->sel) && ui_hit(x, y, rx + 8 + (rw - 16 - 220) / 2, ch - 40 - 58 + 8, 220, 26)) {
        attach_one(t, t->sel);
        return;
    }
}

void machines_key(struct win *w, int code, int ch, int mods) {
    struct machines *t;
    int f, first, last;
    t = S(w);
    if (t->grab && t->gid) {
        if (code == KEY_HOME && (mods & M_CTRL) && (mods & M_ALT)) { pane_release(t, "Machines has the keys again (Ctrl+Alt+Home)."); wk_repoint(); mark_win_dirty(w); return; }
        hv(C_INPUT, t->gid, 1, code | mods << 16, ch);
        return;
    }
    if (t->create) {
        if (code == KEY_ESC) { t->create = 0; say(t, "Not made."); }
        else if (t->csys.open) { if (ui_drop_key(&t->csys, code) == 2) csys_chosen(t); }
        else if (t->ccpus.open) ui_drop_key(&t->ccpus, code);
        else if (t->cnet.open) ui_drop_key(&t->cnet, code);
        else if (code == KEY_ENTER) create_go(t);
        else if (code == KEY_TAB) {
            f = t->cfocus;
            while (1) { f = (f + 1) % N_CF; if (f == CF_NAME || f == CF_MB || f == CF_DISK || f == CF_SWAP || (f == CF_ISO && t->csys.sel == sysv_iso)) break; }
            t->cfocus = f;
        } else if (t->cfocus == CF_MB || t->cfocus == CF_DISK || t->cfocus == CF_SWAP) {
            if (ui_numfield_key(cv(t, t->cfocus), 9, t->ccaret + t->cfocus, code, ch, mods)) {
                if (t->cfocus == CF_MB) t->cmb_said = 1;
                if (t->cfocus == CF_DISK) t->cdisk_said = 1;
            }
        } else if (t->cfocus >= 0) ui_field_key(cv(t, t->cfocus), 127, t->ccaret + t->cfocus, code, ch, mods);
        mark_win_dirty(w);
        return;
    }
    // the form's field with the keyboard
    if ((t->view ? t->vpage != 0 : t->tab == T_HW || t->tab == T_OPT) && guest(t, t->sel) && t->form_row == t->sel) {
        tab_fields(t->tab, &first, &last);
        f = first;
        while (f <= last) {
            if (is_drop_field(f) && drop_for(t, f)->open) {
                if (ui_drop_key(drop_for(t, f), code) == 2 && f == F_BOOT) bootfrom_args(t, t->dboot.sel);
                mark_win_dirty(w);
                return;
            }
            ++f;
        }
        if (t->nd_on && t->nd_focus) {
            if (code == KEY_ENTER) nd_make(t);
            else if (code == KEY_ESC) { t->nd_on = 0; say(t, "No new disk image."); }
            else ui_numfield_key(t->nd_mb, 7, &t->nd_caret, code, ch, mods);
            mark_win_dirty(w);
            return;
        }
        if (t->focus >= first && t->focus <= last) {
            if (code == KEY_ENTER) form_apply(t);
            else if (code == KEY_ESC) t->focus = 0 - 1;
            else if (code == KEY_TAB) {
                f = t->focus;
                while (1) { ++f; if (f > last) f = first; if (!is_drop_field(f) && f != F_AUTO) break; }
                t->focus = f;
            } else if (t->focus == F_MB) ui_numfield_key(fv(t, F_MB), 5, t->fcaret + F_MB, code, ch, mods);
            else ui_field_key(fv(t, t->focus), 127, t->fcaret + t->focus, code, ch, mods);
            mark_win_dirty(w);
            return;
        }
    }
    if (code == KEY_UP && t->sel > 0) { --t->sel; t->shown = 0 - 1; t->form_row = 0 - 1; t->ltop = 0 - 1; t->vpage = 0; logbuf[0] = 0; }
    else if (code == KEY_DOWN && t->sel < t->n - 1) { ++t->sel; t->shown = 0 - 1; t->form_row = 0 - 1; t->ltop = 0 - 1; t->vpage = 0; logbuf[0] = 0; }
    else if (code == KEY_TAB && (mods & M_CTRL)) { t->tab = (t->tab + 1) % N_TABS; t->form_row = 0 - 1; t->ltop = 0 - 1; logbuf[0] = 0; }
    else if (!t->view && t->tab == T_LOG && (code == KEY_PGUP || code == KEY_PGDN)) {
        f = t->ltop < 0 ? (t->ln > t->lrows ? t->ln - t->lrows : 0) : t->ltop;
        f = f + (code == KEY_PGUP ? 0 - t->lrows : t->lrows);
        if (f < 0) f = 0;
        t->ltop = f >= t->ln - t->lrows ? 0 - 1 : f;
    }
    else return;
    grab(t);
    mark_win_dirty(w);
}

void machines_answer(struct win *w, int action, int yes) {
    struct machines *t;
    t = S(w);
    if (action == A_DEL) { if (yes) delete_one(t, t->sel); mark_win_dirty(w); return; }
    if (action >= A_BROWSE && action < A_BROWSE + N_F && yes) {
        ui_ncpy(fv(t, action - A_BROWSE), browse, 127);
        t->fcaret[action - A_BROWSE] = ui_len(fv(t, action - A_BROWSE));
    }
    if (action == A_CBROWSE + CF_ISO && yes) { ui_ncpy(cv(t, CF_ISO), browse, 127); t->ccaret[CF_ISO] = ui_len(cv(t, CF_ISO)); }
    mark_win_dirty(w);
}
