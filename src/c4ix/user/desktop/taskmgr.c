// taskmgr.c -- System Monitor: programs, tasks and load. docs/c4ix-desktop.md.
//
// Applications: the desktop's windows (Close, Show, New Task).
// Processes: every C4IX task, from utaskinfo, with the CPU share each
// took over the last second and the memory it holds (Kill). Performance:
// a CPU gauge and a scrolling history, and the memory in use and free.
//
// Memory is the snapshot's too: a task's image, stack, library data and
// what it allocated, and the machine's heap as the host counts it. What
// no task holds -- the files, which are RAM, the shared libraries' code,
// the kernel's own tables -- is System's.
//
// CPU use is cpustat.h's, the same as top's: each second, one snapshot of
// the kernel's accounting, and the share of the machine each task took
// since the last. As NT does it, the kernel's own work -- syscalls and
// switches -- is the System row, not the program's, and the idle task and
// the time the machine napped are idle; CPU usage is
// everything but idle, and the rows add up to 100.
//
// With several CPUs (docs/c4ix-smp.md S4) the machine is all of them, as
// in NT: the usage is their average, the idle row is every CPU's idle
// task together, and Load draws a history for each CPU.
//
// Network (docs/c4pc-network.md): the card as ifconfig shows it -- its
// address, mask, gateway, DNS and MAC, and where it is: bridged onto the
// PC's LAN, behind the switch's router (NAT), or on the machines' switch
// alone -- its counts, a minute of bytes a second each way, and the
// sockets as netstat lists them. All of it is SYS_NETCTL's (ops 0 and 3),
// read each second, so a new address (a bridged machine's lease) shows at
// the next; a kernel or machine with no card (libjs's page without ?net)
// has loopback alone, and says so.

#include "desktop.h"
#include "cpustat.h"
#include "c4ix_net.h"

enum { MAXP = CPU_MAXT + 2, HIST = 60, ROW_H = 16, TAB_Y = 6, PAGE_Y = 28, NAMEW = 24,
       CPU_SHOW = 8,            // histories drawn, at most
       NTABS = 4, T_NET = 3,    // the tabs; Network's
       MAXSOCK = 64 };          // sockets listed, at most (the kernel's NSOCK)

struct tasks {
    int tab, sel, top, asel;
    int n;                                     // rows: idle, System, then the tasks
    int id[MAXP], state[MAXP], privs[MAXP], sys[MAXP], cpu[MAXP];
    int on[MAXP];                              // the CPU running it, -1 none (several CPUs)
    int ival[MAXP];                            // Interval: thousands of cycles in the last sample
    int mem[MAXP];                             // bytes held; -1 for the idle row, which shows none
    int heap, heapused;                        // the heap, when the host says (else 0)
    int largest;                               // ... its biggest block, KB (/proc/meminfo)
    int swap, swapfree;                        // swap, KB, 0 if there is none
    int pgin, pgout, held;                     // pages in and out a second, tasks held (mmu.c)
    int swin, swout, swms;                     // the counts as last read, and when
    long long time[MAXP];                      // CPU Time, in cycles
    char name[MAXP * NAMEW];
    struct cpusample s[2];                     // this snapshot and the one before
    int cur;                                   // which of s is the latest
    int usage, hist[HIST], nhist;
    int ncpu, chist[CPU_SHOW * HIST];          // several CPUs: each one's load, HIST apiece
    int mhist[HIST], nmhist;                   // the heap's use, percent, each sample
    int sampled;
    int uptime0;
    // Network: NETCTL 0's words as last read (nethas: the kernel answered),
    // the card's bytes in and out then and when, the rates since, their
    // history; the sockets (NETCTL 3's, read while the tab shows) and the
    // list's top row
    long net[NI_WORDS];
    int nethas;
    int nrxb, ntxb, nms, rxps, txps;
    int nrhist[HIST], nthist[HIST], nnhist;
    int nsock, stop;
    long socks[MAXSOCK * NS_WORDS];
};

static struct tasks *S(struct win *w) { return (struct tasks *)w->st; }
static char buf[160];
static char *tabs[NTABS];
static int pct[CPU_MAXT];

static int row(struct tasks *t, int id, char *name, int privs, int state, int sys, int cpu, int ival, long long time, int mem) {
    int k;
    k = t->n;
    t->id[k] = id; t->privs[k] = privs; t->state[k] = state; t->sys[k] = sys; t->cpu[k] = cpu;
    t->on[k] = 0 - 1;
    t->ival[k] = ival;
    t->mem[k] = mem;
    t->time[k] = time;
    ui_cpy(t->name + k * NAMEW, name);
    t->name[k * NAMEW + NAMEW - 1] = 0;
    ++t->n;
    return k;
}

// /proc/meminfo's value for NAME in BUF ("name value" lines), 0 if it has none
static char membuf[768];
static int meminfo(char *name) {
    char *p;
    int i, v;
    p = membuf;
    while (*p) {
        i = 0;
        while (name[i] && p[i] == name[i]) ++i;
        if (!name[i] && p[i] == ' ') {
            p = p + i + 1;
            v = 0;
            while (*p >= '0' && *p <= '9') { v = v * 10 + *p - '0'; ++p; }
            return v;
        }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}

// What the Load tab shows of swap, only when it is showing: reading the file makes
// the kernel walk every RAM file. The rates are over the time since the last look;
// a long time since (the tab was not showing) is no measure of now.
static void swap_sample(struct tasks *t) {
    int fd, n, got, now, in, out;
    if ((fd = uopen("/proc/meminfo", O_RD)) < 0) return;
    got = 0;
    while (got < 767 && (n = uread(fd, membuf + got, 767 - got)) > 0) got = got + n;
    uclose(fd);
    membuf[got] = 0;
    t->largest = meminfo("largest");
    t->swap = meminfo("swap");
    t->swapfree = meminfo("swapfree");
    t->held = meminfo("held");
    in = meminfo("swapins");
    out = meminfo("swapouts");
    now = __time();
    if (t->swms && now - t->swms > 0 && now - t->swms < 5000) {
        t->pgin = (in - t->swin) * 1000 / (now - t->swms);
        t->pgout = (out - t->swout) * 1000 / (now - t->swms);
    } else { t->pgin = 0; t->pgout = 0; }
    t->swin = in;
    t->swout = out;
    t->swms = now;
}

static void sample(struct tasks *t) {
    struct cpusample *a, *b;
    struct cpustat_task *r;
    int k, sys, nsys, kival, tmem, ip, iv, c;
    long long ktime, it;

    a = &t->s[t->cur];
    b = &t->s[1 - t->cur];
    cpu_sample(b);
    if (t->sampled) t->usage = cpu_shares(a, b, pct, &sys);
    else { k = 0; while (k < CPU_MAXT) { pct[k] = 0; ++k; } sys = 0; t->usage = 0; }
    t->ncpu = b->h.ncpu;

    // the idle task and System first, as NT lists them; System's time is
    // all the kernel has spent on everyone, the reaped included
    t->n = 0;
    // Interval, as top has it: what each row ran in the last sample, in
    // thousands of cycles -- the idle task's own cycles (not its naps),
    // the kernel's for System, a task's own for a task. Several CPUs'
    // idle tasks are one row.
    ip = 0; iv = 0; it = 0;
    k = 0;
    while (k < b->h.ntasks) {
        if (cpu_isidle(b, b->t[k].id)) {
            r = &b->t[k];
            ip = ip + pct[k];
            if (t->sampled) iv = iv + cpu_kdelta(a, b, k, 0) + cpu_kdelta(a, b, k, 1);
            it = it + r->user + r->kernel;
        }
        ++k;
    }
    k = cpu_find(b, b->h.idle);
    if (k >= 0) row(t, b->h.idle, "idle", 0, b->t[k].state, b->t[k].nsyscalls, ip, iv, it, 0 - 1);
    t->heap = b->h.heap;
    t->heapused = b->h.heapused;
    tmem = 0;
    k = 0;
    while (k < b->h.ntasks) { tmem = tmem + b->t[k].mem; ++k; }
    ktime = b->h.gone_kernel;
    nsys = 0;
    kival = 0;
    k = 0;
    while (k < b->h.ntasks) {
        if (!cpu_isidle(b, b->t[k].id)) {
            ktime = ktime + b->t[k].kernel;
            nsys = nsys + b->t[k].nsyscalls;
            if (t->sampled) kival = kival + cpu_kdelta(a, b, k, 1);
        }
        ++k;
    }
    // System holds what no task does, where the heap's use is known
    row(t, -1, "System", 0, TS_RUNNING, nsys, sys, kival, ktime,
        t->heapused > tmem ? t->heapused - tmem : 0 - 1);
    k = 0;
    while (k < b->h.ntasks) {
        r = &b->t[k];
        if (!cpu_isidle(b, r->id)) {
            c = row(t, r->id, r->name, r->privs, r->state, r->nsyscalls, pct[k], t->sampled ? cpu_kdelta(a, b, k, 0) : 0, r->user, r->mem);
            t->on[c] = r->cpu;
        }
        ++k;
    }
    t->cur = 1 - t->cur;
    if (t->sampled) {
        // each CPU's history moves with the machine's, a sample at a time
        c = 0;
        while (c < t->ncpu && c < CPU_SHOW) {
            ip = cpu_load(a, b, c);
            if (t->nhist < HIST) t->chist[c * HIST + t->nhist] = ip;
            else {
                k = 0;
                while (k < HIST - 1) { t->chist[c * HIST + k] = t->chist[c * HIST + k + 1]; ++k; }
                t->chist[c * HIST + HIST - 1] = ip;
            }
            ++c;
        }
        if (t->nhist < HIST) { t->hist[t->nhist] = t->usage; ++t->nhist; }
        else { k = 0; while (k < HIST - 1) { t->hist[k] = t->hist[k + 1]; ++k; } t->hist[HIST - 1] = t->usage; }
    }
    if (t->heap > 0) {
        k = (int)(((long long)t->heapused * 100) / t->heap);
        if (t->nmhist < HIST) { t->mhist[t->nmhist] = k; ++t->nmhist; }
        else { sys = 0; while (sys < HIST - 1) { t->mhist[sys] = t->mhist[sys + 1]; ++sys; } t->mhist[HIST - 1] = k; }
    }
    t->sampled = 1;
    if (t->tab == 2) swap_sample(t);
    if (t->sel >= t->n) t->sel = t->n - 1;
}

// The sockets, only while Network shows: NETCTL 3, as netstat reads them
static void net_socks(struct tasks *t) {
    t->nsock = t->nethas ? unetsocks(t->socks, MAXSOCK * NS_WORDS) : 0;
    if (t->nsock < 0) t->nsock = 0;
}

// The card's counts and the bytes a second since the last look, each second
// the window is open (minimised too, as the CPU's, so the history has no
// gap). A long time since is no measure of now; the counts are 32 bits and
// may wrap, which the difference survives.
static void net_sample(struct tasks *t) {
    int now, rx, tx, k;
    if (unetinfo(t->net) < NI_WORDS) { t->nethas = 0; t->nsock = 0; return; }
    t->nethas = 1;
    now = __time();
    rx = t->net[NI_RXB] & NET_ALL;
    tx = t->net[NI_TXB] & NET_ALL;
    if (t->nms && now - t->nms > 0 && now - t->nms < 5000) {
        t->rxps = (int)((long long)((rx - t->nrxb) & NET_ALL) * 1000 / (now - t->nms));
        t->txps = (int)((long long)((tx - t->ntxb) & NET_ALL) * 1000 / (now - t->nms));
        if (t->nnhist < HIST) { t->nrhist[t->nnhist] = t->rxps; t->nthist[t->nnhist] = t->txps; ++t->nnhist; }
        else {
            k = 0;
            while (k < HIST - 1) { t->nrhist[k] = t->nrhist[k + 1]; t->nthist[k] = t->nthist[k + 1]; ++k; }
            t->nrhist[HIST - 1] = t->rxps; t->nthist[HIST - 1] = t->txps;
        }
    } else { t->rxps = 0; t->txps = 0; }
    t->nrxb = rx;
    t->ntxb = tx;
    t->nms = now;
    if (t->tab == T_NET) net_socks(t);
}

int tasks_open() {
    int i, k;
    long info[TASKINFO_WORDS];
    struct win *w;
    // one System Monitor at a time: another request brings it forward
    w = win_first();
    while (w) { if (w->used && w->kind == K_TASKS) { win_raise(w->id); return w->id; } w = w->next; }
    // room for Memory; and on several CPUs, for the CPU column
    i = win_open(K_TASKS, "System Monitor", utaskinfo(0, info) && info[TI_NCPU] > 1 ? 600 : 570, 440, sizeof(struct tasks));
    if (i < 0) return i;
    w = win_get(i);
    S(w)->tab = 1;
    S(w)->uptime0 = __time();
    sample(S(w));
    net_sample(S(w));
    mark_dirty();
    return i;
}

int tasks_open_perf() {
    int i;
    i = tasks_open();
    if (i >= 0) S(win_get(i))->tab = 2;
    return i;
}

// The sample is taken minimised too, so the history has no gap when the
// window comes back; but a minimised window shows nothing, and redrawing
// the whole scene every second for it was most of what an idle desktop
// cost (docs/c4ix-cpu.md, step 11).
void tasks_tick(struct win *w) {
    sample(S(w));
    net_sample(S(w));
    mark_win_dirty(w);   // its own window, and nothing for a minimised one
}

// The taskbar's CPU meter: the same sample as the Performance tab, kept
// apart from any System Monitor window, so the two agree and neither
// disturbs the other's deltas.
static struct tasks *bar;
int tasks_cpu_usage() {
    if (!bar) { bar = (struct tasks *)ualloc(sizeof(struct tasks)); memset(bar, 0, sizeof(struct tasks)); }
    sample(bar);
    return bar->usage;
}

static char *state_name(int s) {
    if (s == TS_READY) return "Ready";
    if (s == TS_RUNNING) return "Running";
    if (s == TS_ZOMBIE) return "Exited";
    if (s == TS_WAITING) return "Waiting";
    if (s == TS_BLOCKED) return "Blocked";
    if (s == TS_SLEEPING) return "Sleeping";
    if (s == TS_VFORK) return "Vforked";
    return "?";
}

// ---- drawing ----------------------------------------------------------------------

static int widths[9];
static char *labels[9];

// bytes as the Memory column shows them: "348 K", or "12.4 M"
static void kbytes(char *out, int b) {
    int k, n;
    k = (b + 1023) / 1024;
    if (k < 10000) { ui_num_commas(out, k); ui_cat(out, " K"); return; }
    ui_num_commas(out, k / 1024);
    n = ui_len(out);
    out[n] = '.'; out[n + 1] = '0' + ((k % 1024) * 10) / 1024; out[n + 2] = ' '; out[n + 3] = 'M'; out[n + 4] = 0;
}
// megabytes to one place, for the totals: "16.6"
static void mbytes(char *out, int b) {
    int n, tenths;
    tenths = (int)(((long long)b * 10 + 524288) / 1048576);
    ui_num_commas(out, tenths / 10);
    n = ui_len(out);
    out[n] = '.'; out[n + 1] = '0' + tenths % 10; out[n + 2] = 0;
}

// thousands of cycles, as Interval shows them: "850k", or "12.3M"
static void kcycles(char *out, int kc) {
    int n;
    if (kc < 1000) { ui_num(out, kc); ui_cat(out, "k"); return; }
    ui_num_commas(out, kc / 1000);
    n = ui_len(out);
    out[n] = '.'; out[n + 1] = '0' + (kc % 1000) / 100; out[n + 2] = 'M'; out[n + 3] = 0;
}

static void list_box(int x, int y, int w, int h) {
    d_rect(x, y, w, h, C_WHITE);
    d_bevel(x, y, w, h, B_SUNKEN);
}

static void draw_apps(struct win *me, struct tasks *t, int ox, int oy, int cw, int ch) {
    int k, y, n;
    struct win *w;
    list_box(ox + 8, oy + PAGE_Y + 10, cw - 16, ch - PAGE_Y - 60);
    widths[0] = cw - 20 - 90; widths[1] = 90;
    labels[0] = "Task"; labels[1] = "Status";
    ui_header(ox + 10, oy + PAGE_Y + 12, widths, labels, 2);
    y = oy + PAGE_Y + 32;
    n = 0;
    w = win_first();
    while (w) {
        if (w->used && w->kind != K_MSG && w->kind != K_INPUT) {
            if (n == t->asel) d_rect(ox + 12, y - 1, cw - 26, ROW_H, C_SEL);
            d_icon(w->kind, ox + 14, y - 1);
            d_text(ox + 34, y + 1, n == t->asel ? C_WHITE : C_DARK, F_SANS, w->title);
            d_text(ox + 14 + widths[0], y + 1, n == t->asel ? C_WHITE : C_DARK, F_SANS, "Running");
            y = y + ROW_H + 2;
            ++n;
        }
        w = w->next;
    }
    ui_button(ox + cw - 300, oy + ch - 40, 90, 24, "Close", 0, 0);
    ui_button(ox + cw - 202, oy + ch - 40, 90, 24, "Show", 0, 0);
    ui_button(ox + cw - 104, oy + ch - 40, 90, 24, "Run...", 0, 0);
}

// The Tasks columns. On several CPUs one more, after PID: the CPU running
// each task (docs/c4ix-smp.md S4), and the share becomes "CPU %" beside it.
static void draw_procs(struct tasks *t, int ox, int oy, int cw, int ch) {
    int k, y, x, rows, fg, smp, c;
    list_box(ox + 8, oy + PAGE_Y + 10, cw - 16, ch - PAGE_Y - 60);
    smp = t->ncpu > 1;
    c = 0;
    widths[c] = smp ? 110 : 120; labels[c++] = "Name";
    widths[c] = 40; labels[c++] = "PID";
    if (smp) { widths[c] = 30; labels[c++] = "CPU"; }
    widths[c] = smp ? 40 : 36; labels[c++] = smp ? "CPU %" : "CPU";
    widths[c] = 66; labels[c++] = "Interval";
    widths[c] = 74; labels[c++] = "CPU Time";
    widths[c] = 70; labels[c++] = "Memory";
    widths[c] = 60; labels[c++] = "Syscalls";
    widths[c] = cw - 20 - (smp ? 490 : 466); labels[c++] = "State";
    ui_header(ox + 10, oy + PAGE_Y + 12, widths, labels, c);
    rows = (ch - PAGE_Y - 60 - 26) / ROW_H;
    if (t->sel < t->top) t->top = t->sel;
    if (t->sel >= t->top + rows) t->top = t->sel - rows + 1;
    y = oy + PAGE_Y + 32;
    k = t->top;
    while (k < t->n && k < t->top + rows) {
        fg = k == t->sel ? C_WHITE : C_DARK;
        if (k == t->sel) d_rect(ox + 12, y - 1, cw - 26, ROW_H, C_SEL);
        x = ox + 14;
        c = 0;
        d_text(x, y + 1, fg, F_SANS, t->name + k * NAMEW); x = x + widths[c++];
        buf[0] = 0; if (t->id[k] >= 0) ui_num(buf, t->id[k]);   // System has no PID
        d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        if (smp) {
            buf[0] = 0; if (t->on[k] >= 0) ui_num(buf, t->on[k]);   // running nowhere: blank
            d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        }
        ui_num(buf, t->cpu[k]); if (ui_len(buf) < 2) { buf[1] = buf[0]; buf[0] = '0'; buf[2] = 0; }
        d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        kcycles(buf, t->ival[k]);
        d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        // CPU time: thousands of cycles, or millions once they pass a billion
        if (t->time[k] >= 1000000000) { ui_num_commas(buf, (int)(t->time[k] / 1000000)); ui_cat(buf, "M"); }
        else { ui_num_commas(buf, (int)(t->time[k] / 1000)); ui_cat(buf, "k"); }
        d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        buf[0] = 0; if (t->mem[k] >= 0) kbytes(buf, t->mem[k]);
        d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        ui_num_commas(buf, t->sys[k]); d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, fg, F_SANS, buf); x = x + widths[c++];
        d_text(x + 4, y + 1, fg, F_SANS, state_name(t->state[k]));
        y = y + ROW_H;
        ++k;
    }
    ui_scrollbar(ox + cw - 26, oy + PAGE_Y + 30, ch - PAGE_Y - 82, t->n, rows, t->top);
    ui_button(ox + cw - 104, oy + ch - 40, 90, 24, "Kill", 0, 0);
}

// NT's gauge: green bars on black, lit from the bottom up to the usage.
static void gauge(int x, int y, int w, int h, int pct) {
    int k, n, lit, by;
    d_rect(x, y, w, h, 0x000000);
    n = (h - 22) / 3;
    lit = (n * pct + 50) / 100;
    k = 0;
    while (k < n) {
        by = y + h - 20 - k * 3;
        d_rect(x + 8, by, w / 2 - 10, 2, k < lit ? C_GREEN : 0x004000);
        d_rect(x + w / 2 + 2, by, w / 2 - 10, 2, k < lit ? C_GREEN : 0x004000);
        ++k;
    }
    ui_num(buf, pct); ui_cat(buf, " %");
    d_text(x + w / 2 - ui_len(buf) * 3, y + h - 15, C_GREEN, F_SANS, buf);
}

// a graph's black ground and green grid
static void grid(int nhist, int x, int y, int w, int h) {
    int k, gx;
    d_rect(x, y, w, h, 0x000000);
    k = 1;
    while (k < 5) { d_rect(x, y + (h * k) / 5, w, 1, 0x006000); ++k; }
    gx = (nhist * 12) % 12;
    k = w - 1 - gx;
    while (k > 0) { d_rect(x + k, y, 1, h, 0x006000); k = k - 12; }
}

// a minute of percentages, newest at the right: CPU use, or memory's
static void graph(int *hist, int nhist, int x, int y, int w, int h) {
    int k, px, py, qx, qy;
    grid(nhist, x, y, w, h);
    if (nhist < 2) return;
    k = 1;
    while (k < nhist) {
        px = x + w - 1 - (nhist - k) * (w - 2) / (HIST - 1);
        qx = x + w - 1 - (nhist - 1 - k) * (w - 2) / (HIST - 1);
        py = y + h - 2 - (hist[k - 1] * (h - 4)) / 100;
        qy = y + h - 2 - (hist[k] * (h - 4)) / 100;
        d_line(px, py, qx, qy, C_GREEN);
        ++k;
    }
}

// The heap: a bar of what is in use, and the figures. A host that does
// not say how big its heap is (native c4m) gets "not known".
static void memory(struct tasks *t, int x, int y, int w, int h) {
    int fill;
    ui_group(x, y, w, h, "Memory");
    if (t->heap <= 0) { d_text(x + 12, y + 20, C_DARK, F_SANS, "not known on this host"); return; }
    d_rect(x + 12, y + 20, w - 24, 12, 0x000000);
    fill = (int)(((long long)(w - 26) * t->heapused) / t->heap);
    d_rect(x + 13, y + 21, fill, 10, C_GREEN);
    d_text(x + 12, y + 40, C_DARK, F_SANS, "In use (MB)");
    mbytes(buf, t->heapused); d_text(x + w - 16 - ui_len(buf) * 6, y + 40, C_DARK, F_SANS, buf);
    d_text(x + 12, y + 56, C_DARK, F_SANS, "Free (MB)");
    mbytes(buf, t->heap - t->heapused); d_text(x + w - 16 - ui_len(buf) * 6, y + 56, C_DARK, F_SANS, buf);
    d_text(x + 12, y + 72, C_DARK, F_SANS, "Total (MB)");
    mbytes(buf, t->heap); d_text(x + w - 16 - ui_len(buf) * 6, y + 72, C_DARK, F_SANS, buf);
    // free memory in pieces shows here: less than Free is all that can be had at once
    d_text(x + 12, y + 88, C_DARK, F_SANS, "Largest free (MB)");
    mbytes(buf, t->largest * 1024); d_text(x + w - 16 - ui_len(buf) * 6, y + 88, C_DARK, F_SANS, buf);
}

// A figure in a group's row, at its right
static void figure(int x, int y, int w, char *label, int v) {
    d_text(x + 12, y, C_DARK, F_SANS, label);
    ui_num_commas(buf, v);
    d_text(x + w - 16 - ui_len(buf) * 6, y, C_DARK, F_SANS, buf);
}

// Swap: a bar of what is on it, and how fast pages are going: a machine with more
// programs than memory says so here. A host with no swap (no MMU) says how to get
// it, in lines that fit the box's 25 or so characters.
static void swapbox(struct tasks *t, int x, int y, int w, int h) {
    int used, fill;
    ui_group(x, y, w, h, "Swap");
    if (t->swap <= 0 && (__c4_info() & 0x80000)) {
        // the MMU on, and no disk for swap: c4pc's c4si -s, or a
        // hypervisor guest's swap image (vm mkswap)
        d_text(x + 12, y + 20, C_DARK, F_SANS, "No swap: this machine");
        d_text(x + 12, y + 36, C_DARK, F_SANS, "has no swap disk.");
        d_text(x + 12, y + 56, C_DARK, F_SANS, "(c4si -s; a VM's:");
        d_text(x + 12, y + 72, C_DARK, F_SANS, "vm mkswap NAME MB)");
        return;
    }
    if (t->swap <= 0) {
        d_text(x + 12, y + 20, C_DARK, F_SANS, "Enable MMU in");
        d_text(x + 12, y + 36, C_DARK, F_SANS, "Configuration for swap.");
        d_text(x + 12, y + 56, C_DARK, F_SANS, "Slight performance");
        d_text(x + 12, y + 72, C_DARK, F_SANS, "penalty in games.");
        return;
    }
    used = t->swap - t->swapfree;
    d_rect(x + 12, y + 20, w - 24, 12, 0x000000);
    fill = (int)(((long long)(w - 26) * used) / t->swap);
    d_rect(x + 13, y + 21, fill, 10, C_GREEN);
    d_text(x + 12, y + 40, C_DARK, F_SANS, "On swap (MB)");
    mbytes(buf, used * 1024); d_text(x + w - 16 - ui_len(buf) * 6, y + 40, C_DARK, F_SANS, buf);
    figure(x, y + 56, w, "Pages in /s", t->pgin);
    figure(x, y + 72, w, "Pages out /s", t->pgout);
    figure(x, y + 88, w, "Tasks held", t->held);
}

static void draw_perf(struct tasks *t, int ox, int oy, int cw, int ch) {
    int gw, secs, k, n, hw, hx;
    struct win *w;
    gw = 90;
    ui_group(ox + 8, oy + PAGE_Y + 8, gw + 16, 130, "CPU Usage");
    gauge(ox + 16, oy + PAGE_Y + 24, gw, 106, t->usage);
    // one history for the machine, or one for each CPU, side by side
    n = t->ncpu > CPU_SHOW ? CPU_SHOW : t->ncpu;
    if (n > 1) {
        ui_num(buf, t->ncpu); ui_cat(buf, " CPUs: Usage History");
        ui_group(ox + gw + 34, oy + PAGE_Y + 8, cw - gw - 42, 130, buf);
        hw = (cw - gw - 58 - (n - 1) * 6) / n;
        k = 0;
        while (k < n) {
            hx = ox + gw + 42 + k * (hw + 6);
            graph(t->chist + k * HIST, t->nhist, hx, oy + PAGE_Y + 24, hw, 106);
            ++k;
        }
    } else {
        ui_group(ox + gw + 34, oy + PAGE_Y + 8, cw - gw - 42, 130, "CPU Usage History");
        graph(t->hist, t->nhist, ox + gw + 42, oy + PAGE_Y + 24, cw - gw - 58, 106);
    }
    // Totals, Memory and Swap, side by side
    gw = (cw - 32) / 3;
    ui_group(ox + 8, oy + PAGE_Y + 150, gw, 106, "Totals");
    figure(ox + 8, oy + PAGE_Y + 170, gw, "Tasks", t->n);
    secs = 0; w = win_first(); while (w) { if (w->used) ++secs; w = w->next; }
    figure(ox + 8, oy + PAGE_Y + 188, gw, "Open windows", secs);
    figure(ox + 8, oy + PAGE_Y + 206, gw, "Up for (seconds)", (__time() - t->uptime0) / 1000);
    memory(t, ox + 16 + gw, oy + PAGE_Y + 150, gw, 106);
    swapbox(t, ox + 24 + 2 * gw, oy + PAGE_Y + 150, gw, 106);
    // the page ends at ch: what is under the totals, if there is room
    if (t->heap > 0 && ch - PAGE_Y > 336) {
        ui_group(ox + 8, oy + PAGE_Y + 266, cw - 16, ch - PAGE_Y - 274, "Memory Usage History");
        graph(t->mhist, t->nmhist, ox + 16, oy + PAGE_Y + 282, cw - 32, ch - PAGE_Y - 298);
    }
}

// ---- Network ------------------------------------------------------------------------

enum { C_RX = 0xffff00, C_TX = 0xff4040 };      // received yellow, sent red, as NT drew them

static char *tcp_state(int s) {
    if (s == 0) return "CLOSED";
    if (s == 1) return "LISTEN";
    if (s == 2) return "SYN_SENT";
    if (s == 3) return "SYN_RECV";
    if (s == 4) return "ESTABLISHED";
    if (s == 5) return "FIN_WAIT1";
    if (s == 6) return "FIN_WAIT2";
    if (s == 7) return "CLOSE_WAIT";
    if (s == 8) return "CLOSING";
    if (s == 9) return "LAST_ACK";
    if (s == 10) return "TIME_WAIT";
    return "";
}

// bytes a second: "512 B/s", "12.4 KB/s", "1.2 MB/s" ("2 KB/s", not "2.0")
static void rate(char *out, int b) {
    int n, d;
    if (b < 1024) { ui_num(out, b); ui_cat(out, " B/s"); return; }
    d = b < 1048576 ? (int)(((long long)b * 10) / 1024) : (int)(((long long)b * 10) / 1048576);
    ui_num_commas(out, d / 10);
    if (d % 10) { n = ui_len(out); out[n] = '.'; out[n + 1] = '0' + d % 10; out[n + 2] = 0; }
    ui_cat(out, b < 1048576 ? " KB/s" : " MB/s");
}

// the graph's top over the minute's largest: 1, 2, 5, 10, ... 500 KB/s,
// then 1, 2, 5, ... 1000 MB/s
static int net_scale(struct tasks *t) {
    int k, top, s, m, e, unit;
    top = 0;
    k = 0;
    while (k < t->nnhist) {
        if (t->nrhist[k] > top) top = t->nrhist[k];
        if (t->nthist[k] > top) top = t->nthist[k];
        ++k;
    }
    unit = 1024; e = 1; m = 1;
    while (1) {
        s = m * e * unit;
        if (s >= top || (unit == 1048576 && e == 1000)) return s;
        if (m == 1) m = 2;
        else if (m == 2) m = 5;
        else {
            m = 1; e = e * 10;
            if (e == 1000 && unit == 1024) { e = 1; unit = 1048576; }
        }
    }
    return s;
}

// V's height in a graph of H scaled to TOP (what is over it, at the top)
static int net_y(int v, int y, int h, int top) {
    if (v > top) v = top;
    return y + h - 2 - (int)(((long long)v * (h - 4)) / top);
}

// a minute of bytes a second, received and sent, newest at the right: the
// CPU's graph with two lines, scaled to TOP
static void net_graph(struct tasks *t, int x, int y, int w, int h, int top) {
    int k, px, qx;
    grid(t->nnhist, x, y, w, h);
    if (t->nnhist < 2) return;
    k = 1;
    while (k < t->nnhist) {
        px = x + w - 1 - (t->nnhist - k) * (w - 2) / (HIST - 1);
        qx = x + w - 1 - (t->nnhist - 1 - k) * (w - 2) / (HIST - 1);
        d_line(px, net_y(t->nthist[k - 1], y, h, top), qx, net_y(t->nthist[k], y, h, top), C_TX);
        d_line(px, net_y(t->nrhist[k - 1], y, h, top), qx, net_y(t->nrhist[k], y, h, top), C_RX);
        ++k;
    }
}

// a row of the card's box: the label, and its value at the right
static void netrow(int x, int y, int w, char *label, char *v) {
    d_text(x + 12, y, C_DARK, F_SANS, label);
    d_text(x + w - 16 - ui_len(v) * 6, y, C_DARK, F_SANS, v);
}

// "a.b.c.d:port" (or "*:port", "*:*"), as netstat has it
static char *endpoint(int ip, int port, char *out) {
    char p[12];
    if (ip) uipstr(ip, out); else ui_cpy(out, "*");
    ui_cat(out, ":");
    if (port) ui_num(p, port); else ui_cpy(p, "*");
    ui_cat(out, p);
    return out;
}

// the socket rows Network has room for, in a page of CH (the list from PAGE_Y + 222)
static int sock_rows(int ch) { return (ch - PAGE_Y - 254) / ROW_H; }

// The card (where it is, its addresses), its counts, the history, and the
// sockets below
static void draw_net(struct tasks *t, int ox, int oy, int cw, int ch) {
    int gw, x, y, k, top, rows, c, me, lip;
    int *v, *s;
    char a[24], b[24];
    char *hex;
    v = t->net;
    gw = (cw - 24) / 2;
    x = ox + 8; y = oy + PAGE_Y + 8;
    ui_group(x, y, gw, 118, "Card");
    if (!t->nethas) {
        d_text(x + 12, y + 20, C_DARK, F_SANS, "This kernel has no network.");
    } else if (!v[NI_UP]) {
        // as ifconfig says: c4pc's hypervisor gives each machine one; the page, ?net=N
        d_text(x + 12, y + 20, C_DARK, F_BOLD, "No network card");
        d_text(x + 12, y + 38, C_DARK, F_SANS, "Loopback (127.0.0.1) only.");
        d_text(x + 12, y + 56, C_DARK, F_SANS, "c4pc's hypervisor gives each");
        d_text(x + 12, y + 72, C_DARK, F_SANS, "machine one; the page, ?net=N.");
    } else {
        // where on the switch (docs/c4pc-network.md): a bridged port's MAC
        // is locally administered, 06:..., and inside the router is 10.4.0.254
        if ((v[NI_MAC] & 255) == 6) ui_cpy(buf, "Bridged onto the PC's LAN");
        else if ((v[NI_GW] & NET_ALL) == 168034558) ui_cpy(buf, "Behind the router (NAT)");
        else ui_cpy(buf, "On the machines' switch");
        d_text(x + 12, y + 20, C_DARK, F_BOLD, buf);
        netrow(x, y + 38, gw, "Address", uipstr(v[NI_IP], a));
        k = 0; while (k < 32 && (v[NI_MASK] >> (31 - k)) & 1) ++k;
        uipstr(v[NI_MASK], a); ui_cat(a, " (/"); ui_num(b, k); ui_cat(a, b); ui_cat(a, ")");
        netrow(x, y + 54, gw, "Mask", a);
        netrow(x, y + 70, gw, "Gateway", v[NI_GW] ? uipstr(v[NI_GW], a) : "none");
        netrow(x, y + 86, gw, "DNS", v[NI_DNS] ? uipstr(v[NI_DNS], a) : "none");
        buf[0] = 0;
        hex = "0123456789abcdef";
        k = 0;
        while (k < 6) {
            a[0] = hex[(v[NI_MAC + k] >> 4) & 15]; a[1] = hex[v[NI_MAC + k] & 15];
            a[2] = k < 5 ? ':' : 0; a[3] = 0;
            ui_cat(buf, a);
            ++k;
        }
        netrow(x, y + 102, gw, "MAC", buf);
    }
    x = ox + 16 + gw;
    ui_group(x, y, gw, 118, "Traffic");
    if (t->nethas) {
        figure(x, y + 22, gw, "Received packets", v[NI_RX]);
        figure(x, y + 38, gw, "Received bytes", v[NI_RXB]);
        figure(x, y + 54, gw, "Sent packets", v[NI_TX]);
        figure(x, y + 70, gw, "Sent bytes", v[NI_TXB]);
        figure(x, y + 86, gw, "Dropped", v[NI_DROP]);
        figure(x, y + 102, gw, "Loopback packets", v[NI_LO]);
    }
    // the history: the rates now, in the graph's colours, and its scale
    y = oy + PAGE_Y + 134;
    ui_group(ox + 8, y, cw - 16, 82, "Network Usage History");
    top = net_scale(t);
    net_graph(t, ox + 16, y + 16, cw - 32, 58, top);
    ui_cpy(buf, "Received "); rate(buf + ui_len(buf), t->rxps);
    d_text(ox + 20, y + 19, C_RX, F_SANS, buf);
    ui_cpy(buf, "Sent "); rate(buf + ui_len(buf), t->txps);
    d_text(ox + 150, y + 19, C_TX, F_SANS, buf);
    ui_cpy(buf, "scale "); rate(buf + ui_len(buf), top);
    d_text(ox + cw - 20 - ui_len(buf) * 6, y + 19, C_GREEN, F_SANS, buf);
    // the sockets, as netstat lists them
    y = oy + PAGE_Y + 222;
    list_box(ox + 8, y, cw - 16, ch - PAGE_Y - 230);
    c = 0;
    widths[c] = 44; labels[c++] = "Proto";
    widths[c] = 140; labels[c++] = "Local Address";
    widths[c] = 140; labels[c++] = "Foreign Address";
    widths[c] = 54; labels[c++] = "Recv-Q";
    widths[c] = 54; labels[c++] = "Send-Q";
    widths[c] = cw - 20 - 432; labels[c++] = "State";
    ui_header(ox + 10, y + 2, widths, labels, c);
    rows = sock_rows(ch);
    if (t->stop > t->nsock - rows) t->stop = t->nsock - rows;
    if (t->stop < 0) t->stop = 0;
    me = t->nethas && v[NI_UP] ? v[NI_IP] : 0;
    y = y + 22;
    if (!t->nsock) d_text(ox + 14, y + 1, C_DARK, F_SANS, "No sockets open.");
    k = t->stop;
    while (k < t->nsock && k < t->stop + rows) {
        s = t->socks + k * NS_WORDS;
        x = ox + 14;
        c = 0;
        d_text(x, y + 1, C_DARK, F_SANS, s[NS_KIND] == SOCK_TCP ? "tcp" : s[NS_KIND] == SOCK_UDP ? "udp" : "icmp"); x = x + widths[c++];
        // a connection's own end is the card's address, or loopback's when
        // its peer is on loopback; a listener's and a datagram socket's, the
        // address it was bound to (127.0.0.1: ssh -R's), or any
        lip = s[NS_LIP] & NET_ALL;
        if (s[NS_KIND] == SOCK_TCP && s[NS_STATE] != TS_LISTEN && s[NS_STATE] != TS_CLOSED)
            lip = ((s[NS_RIP] >> 24) & 255) == 127 ? 2130706433 : me;
        endpoint(lip, s[NS_PORT], a);
        d_text(x, y + 1, C_DARK, F_SANS, a); x = x + widths[c++];
        endpoint(s[NS_RIP] & NET_ALL, s[NS_RPORT], a);
        d_text(x, y + 1, C_DARK, F_SANS, a); x = x + widths[c++];
        ui_num_commas(buf, s[NS_IN]); d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, C_DARK, F_SANS, buf); x = x + widths[c++];
        ui_num_commas(buf, s[NS_OUT]); d_text(x + widths[c] - 8 - ui_len(buf) * 6, y + 1, C_DARK, F_SANS, buf); x = x + widths[c++];
        ui_cpy(buf, s[NS_KIND] == SOCK_TCP ? tcp_state(s[NS_STATE]) : "");
        if (s[NS_ORPHAN]) ui_cat(buf, " (closed)");
        d_text(x + 4, y + 1, C_DARK, F_SANS, buf);
        y = y + ROW_H;
        ++k;
    }
    ui_scrollbar(ox + cw - 26, oy + PAGE_Y + 242, ch - PAGE_Y - 252, t->nsock, rows, t->stop);
}

void tasks_draw(struct win *w, int ox, int oy, int cw, int ch, int focused) {
    struct tasks *t;
    t = S(w);
    tabs[0] = "Programs"; tabs[1] = "Tasks"; tabs[2] = "Load"; tabs[3] = "Network";
    d_rect(ox, oy, cw, ch, C_FACE);
    // the page, then the tabs over its top edge
    d_bevel(ox + 4, oy + PAGE_Y, cw - 8, ch - PAGE_Y - 26, B_RAISED);
    ui_tabs(ox + 8, oy + TAB_Y, tabs, NTABS, t->tab);
    if (t->tab == 0) draw_apps(w, t, ox, oy, cw, ch - 26);
    else if (t->tab == 1) draw_procs(t, ox, oy, cw, ch - 26);
    else if (t->tab == 2) draw_perf(t, ox, oy, cw, ch - 26);
    else draw_net(t, ox, oy, cw, ch - 26);
    d_bevel(ox + 2, oy + ch - 22, 120, 20, B_SUNKEN);
    d_bevel(ox + 124, oy + ch - 22, cw - 126, 20, B_SUNKEN);
    ui_cpy(buf, "Processes: "); ui_num(buf + ui_len(buf), t->n);
    d_text(ox + 8, oy + ch - 18, C_DARK, F_SANS, buf);
    ui_cpy(buf, "CPU Usage: "); ui_num(buf + ui_len(buf), t->usage); ui_cat(buf, "%");
    d_text(ox + 130, oy + ch - 18, C_DARK, F_SANS, buf);
    if (t->heap > 0) {
        ui_cpy(buf, "Memory: "); mbytes(buf + ui_len(buf), t->heapused);
        ui_cat(buf, " MB of "); mbytes(buf + ui_len(buf), t->heap); ui_cat(buf, " MB");
        d_text(ox + 250, oy + ch - 18, C_DARK, F_SANS, buf);
    }
}

// ---- input --------------------------------------------------------------------------

// The n'th application window's number, or -1.
static int app_window(int n) {
    int i;
    struct win *w;
    i = 0; w = win_first();
    while (w) {
        if (w->used && w->kind != K_MSG && w->kind != K_INPUT) { if (i == n) return w->id; ++i; }
        w = w->next;
    }
    return 0 - 1;
}

static void end_process(struct win *w) {
    struct tasks *t;
    t = S(w);
    if (t->sel < 0 || t->sel >= t->n) return;
    if (t->privs[t->sel] == 0) {
        msgbox(w, "Cannot Kill", "This is a kernel task; ending it would stop the machine.", 0, A_NONE);
        return;
    }
    ui_cpy(buf, "Kill task ");
    ui_cat(buf, t->name + t->sel * NAMEW);
    ui_cat(buf, "? Unsaved work in it will be lost.");
    msgbox(w, "System Monitor", buf, 1, A_ENDPROC);
}

void tasks_mouse(struct win *w, int ev, int x, int y, int cw, int ch) {
    struct tasks *t;
    int k, rows, r;
    t = S(w);
    ch = ch - 26;
    if (ev == E_WHEEL && t->tab == 1) {
        t->sel = t->sel + y; if (t->sel < 0) t->sel = 0; if (t->sel >= t->n) t->sel = t->n - 1;
        return;
    }
    // Network's sockets scroll (the drawing keeps the top in range)
    if (ev == E_WHEEL && t->tab == T_NET) { t->stop = t->stop + y; if (t->stop < 0) t->stop = 0; return; }
    if (ev == E_MOVE && t->tab == T_NET) {
        r = ui_scroll_drag(cw - 26, PAGE_Y + 242, y);
        if (r >= 0) t->stop = r;
        return;
    }
    rows = (ch - PAGE_Y - 60 - 26) / ROW_H;
    if (ev == E_MOVE && t->tab == 1) {
        r = ui_scroll_drag(cw - 26, PAGE_Y + 30, y);
        if (r >= 0) t->top = r;
        if (r >= 0 && t->sel < t->top) t->sel = t->top;
        if (r >= 0 && t->sel >= t->top + rows) t->sel = t->top + rows - 1;
        return;
    }
    if (ev != E_DOWN && ev != E_DBL) return;
    k = ui_tab_hit(x, y, 8, TAB_Y, tabs, NTABS);
    if (k >= 0) { t->tab = k; if (k == T_NET) net_socks(t); return; }
    if (t->tab == T_NET) {
        r = ui_scroll_click(x, y, cw - 26, PAGE_Y + 242, ch - PAGE_Y - 252, t->nsock, sock_rows(ch), t->stop);
        if (r >= 0) t->stop = r;
        return;
    }
    if (t->tab == 0) {
        if (ui_hit(x, y, 12, PAGE_Y + 30, cw - 26, ch - PAGE_Y - 80)) {
            t->asel = (y - PAGE_Y - 31) / (ROW_H + 2);
            if (ev == E_DBL && (k = app_window(t->asel)) >= 0) win_raise(k);
        } else if (ui_hit(x, y, cw - 300, ch - 40, 90, 24)) {
            if ((k = app_window(t->asel)) >= 0 && k != win_index(w)) win_close(k);
        } else if (ui_hit(x, y, cw - 202, ch - 40, 90, 24)) {
            if ((k = app_window(t->asel)) >= 0) win_raise(k);
        } else if (ui_hit(x, y, cw - 104, ch - 40, 90, 24))
            inputbox(0, "Run", "Program to run:", "", A_RUN);
    } else if (t->tab == 1) {
        rows = (ch - PAGE_Y - 60 - 26) / ROW_H;
        r = ui_scroll_click(x, y, cw - 26, PAGE_Y + 30, ch - PAGE_Y - 82, t->n, rows, t->top);
        // the selection comes along, or the redraw would scroll back to it
        if (r >= 0) {
            t->top = r;
            if (t->sel < t->top) t->sel = t->top;
            if (t->sel >= t->top + rows) t->sel = t->top + rows - 1;
            return;
        }
        if (ui_hit(x, y, 12, PAGE_Y + 31, cw - 40, rows * ROW_H)) {
            r = t->top + (y - PAGE_Y - 31) / ROW_H;
            if (r < t->n) t->sel = r;
        } else if (ui_hit(x, y, cw - 104, ch - 40, 90, 24)) end_process(w);
    }
}

void tasks_key(struct win *w, int code, int ch, int mods) {
    struct tasks *t;
    t = S(w);
    if (code == KEY_TAB && (mods & M_CTRL)) { t->tab = (t->tab + 1) % NTABS; if (t->tab == T_NET) net_socks(t); return; }
    if (t->tab == T_NET) {
        if (code == KEY_UP && t->stop > 0) --t->stop;
        else if (code == KEY_DOWN) ++t->stop;
    } else if (t->tab == 1) {
        if (code == KEY_UP && t->sel > 0) --t->sel;
        else if (code == KEY_DOWN && t->sel < t->n - 1) ++t->sel;
        else if (code == KEY_DEL) end_process(w);
    } else if (t->tab == 0) {
        if (code == KEY_UP && t->asel > 0) --t->asel;
        else if (code == KEY_DOWN && app_window(t->asel + 1) >= 0) ++t->asel;
    }
}

void tasks_answer(struct win *w, int action, int yes) {
    struct tasks *t;
    t = S(w);
    if (action != A_ENDPROC || !yes || t->sel < 0 || t->sel >= t->n) return;
    // interrupt whatever it is running first, then end it
    uintr(t->id[t->sel]);
    ukill(t->id[t->sel], SIGTERM);
    sample(t);
    mark_dirty();
}
