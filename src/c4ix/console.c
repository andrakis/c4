//
// C4IX console: kputc, kputs, kprintf, klog, the kernel log, and
// console input.
//
// All kernel output funnels through kputc, which uses only the PUTC
// opcode -- implemented by c4m and plain c4 alike. A task's output
// (con_write_task) goes a run of bytes at a time through the host's
// printf("%s"), as one PRTF; nothing else in C4IX calls it. Userland
// printf is a library over write(fd), and this is the kernel-side sink.
//
// Input does not go through fd 0. A read on fd 0 blocks the HOST,
// which means it blocks the whole virtual machine: every task stops
// while one of them waits for a keystroke, no signal is noticed, and
// the scheduler cannot run. Instead the kernel opens a second
// descriptor on the same terminal with O_NONBLOCK, and a read that
// finds nothing simply says so. c4sh does this too, and it works on
// both hosts -- measured on a delayed pipe, native c4m spun two
// million times without blocking, and the c4-hosted chain spun a
// quarter million before the data arrived.
//

#include "c4ix.h"

// Flag values as the host sees them. O_NONBLOCK is 0x800 on Linux;
// this is the same pair of constants c4sh defines for itself,
// because neither compiler has a header to get them from.
enum { CON_O_RDONLY = 0, CON_O_NONBLOCK = 0x800 };

enum { CON_BUF = 256 };

// Polling costs a host read() every time it is asked, and the
// scheduler asks -- once per blocked reader, at every scheduling
// decision. A compute-bound task traps thousands of times a second,
// so an ungated poll turns one shell sitting at a prompt into
// thousands of host syscalls a second, waiting on input that arrives
// at human speed. The gate allows at most one host read per
// CON_POLL_CYCLES of virtual time. Buffered bytes are always served
// first, so nothing already read is ever held back, and the worst
// case a reader can see is half a millisecond of extra latency.
enum { CON_POLL_CYCLES = 100000 };

static int  con_fd;             // the non-blocking descriptor, -1 = none
static char con_buf[CON_BUF];   // bytes read but not yet consumed
static int  con_len;
static int  con_pos;
static int  con_eof;
// The cycle count of the last host read, each CPU's: the counters are each
// CPU's own, and words that wrap. One gate stamped by the shell's CPU held
// CPU 0's looks shut until CPU 0's count had passed it -- up to half the
// word, 12 s at 175 MHz -- and the shell's input waited unseen while CPU 0
// ran vm mkdisk (VM 0 on two CPUs under c4pc's hypervisor)
static int  con_gate[CPU_MAX];
static void con_open() { int k; k = 0; while (k < CPU_MAX) { con_gate[k] = 0; ++k; } }
// While a task has the keys raw (below), the host's /dev/tty plus one, and
// reads come from it: the host still holds /dev/stdin's bytes back until
// Enter, whatever else is open. 0 while cooked.
static int  con_rawfd;
// A terminal's line discipline, for when the kernel edits the line: lines
// not echoed (ESC _ T n ESC \, termios's ICANON without ECHO: passwd's
// password). The host is asked for its raw keys, as for top, since what
// it does with a line is echo it, and they are made into lines here
// that nobody sees typed: Backspace takes a character back, Ctrl-U the
// line, Enter (CR, LF, or CR LF as one) ends it. What was read and not
// yet taken stays in `in`, and goes out as it is (a line at a time,
// cooked) once the program has the echo back: keys typed ahead are kept.
// One per terminal -- the console's is con_ld; a pty would have its own.
struct ttyld {
    int  on;                    // lines are edited here, not echoed
    int  cr;                    // the last key was CR: a LF straight after it is the same Enter
    char in[CON_BUF];           // the host's keys, read and not yet taken
    int  inpos, inlen;
    char line[CON_BUF];         // the line being typed
    int  nline;
};
static struct ttyld con_ld;
// /var/log/kernel (below): the file, what waits for it, and whether tasks'
// output is still logged -- declared up here, ahead of con_init
enum { CON_PRE = 2048, CON_LOG_MAX = 262144 };
static struct vnode *con_log;
static int  con_lost;           // bytes /var/log/kernel had no memory for, since it last had
static char con_pre[CON_PRE];
static int  con_npre;
static int  con_booting;

// Called once at boot. If the reopen fails -- no /dev/stdin, or a
// host that will not give us one -- con_fd stays -1 and everything
// below falls back to a blocking read on fd 0, which is what C4IX
// did before. Losing responsiveness is better than losing input.
void con_init() {
    con_booting = 1;
    con_fd = open("/dev/stdin", CON_O_RDONLY | CON_O_NONBLOCK);
    con_len = 0;
    con_pos = 0;
    con_eof = 0;
    con_open();
    if (con_fd >= 0)
        klog("console: the host's terminal, read without blocking (fd %d), polled every %d cycles\n",
            con_fd, CON_POLL_CYCLES);
    else klog("console: the host's terminal, read on fd 0, which stops the machine while it waits\n");
}

// Booting: until init starts the shell (con_booted)
int con_is_booting() { return con_booting; }

// Open the gate. Virtual cycles are the right clock while tasks are
// running and exactly the wrong one when the machine is asleep -- the
// counter stops during the idle nap, so a purely cycle-based gate
// would never reopen and a prompt with nothing else running would
// never see a keystroke. The idle loop calls this after each nap.
void con_wake() {
    con_open();
}

// The keys L has read and not handed on, into OUT (CON_BUF): while it
// edits, the next whole line, if one has been typed; otherwise what is
// there as it is -- a line at a time, unless RAW. Returns its length, 0
// for nothing yet.
static int ld_take(struct ttyld *l, char *out, int raw) {
    int c, n;
    if (!l->on) {
        n = 0;
        while (l->inpos < l->inlen) {
            c = l->in[l->inpos];
            ++l->inpos;
            if (c == 10 && l->cr) { l->cr = 0; continue; }   // the Enter that ended the last line
            l->cr = 0;
            out[n] = c;
            ++n;
            if (c == 10 && !raw) return n;
        }
        return n;
    }
    while (l->inpos < l->inlen) {
        c = l->in[l->inpos] & 255;
        ++l->inpos;
        if (c == 10 && l->cr) { l->cr = 0; continue; }
        l->cr = c == 13;
        if (c == 13 || c == 10) {
            n = 0;
            while (n < l->nline) { out[n] = l->line[n]; ++n; }
            out[n] = 10;
            l->nline = 0;
            return n + 1;
        }
        if (c == 8 || c == 127) { if (l->nline) --l->nline; }
        else if (c == 21 || c == 3) l->nline = 0;   // Ctrl-U; a Ctrl-C the host passed on
        // Ctrl-D is the host's (its end of input): not a key of the line
        else if (c != 4 && l->nline < CON_BUF - 1) { l->line[l->nline] = c; ++l->nline; }
    }
    return 0;
}

// The line discipline on or off. Off, a line half typed is dropped: it
// was typed unseen, for the program that asked, and is no command. A CR
// that ended the last line is kept in mind: its LF, read with it, is the
// same Enter, whatever the program asks for meanwhile (passwd turns the
// echo on and off again between its two questions).
static void ld_set(struct ttyld *l, int on) {
    if (l->on && !on) l->nline = 0;
    l->on = on;
}

// 1 if a console read can be answered without stopping the machine.
// End of file counts: a read there returns 0 immediately.
//
// Polling has to do the reading, because a non-blocking read is the
// only way to ask "is there anything?" and it consumes what it finds.
// So what it finds is buffered here and con_read serves from that.
int con_poll() {
    int n, now;

    if (con_pos < con_len) return 1;
    if (con_eof) return 1;
    if (con_fd < 0) return 1;      // blocking fallback: pretend, then block
    if ((n = ld_take(&con_ld, con_buf, con_rawfd != 0))) { con_pos = 0; con_len = n; return 1; }

    now = __c4_cycles();
    if (con_gate[cpu_self->id] && now - con_gate[cpu_self->id] < CON_POLL_CYCLES) return 0;
    con_gate[cpu_self->id] = now ? now : 1;      // 0 means "open", so never store it

    con_pos = 0;
    con_len = 0;
    if (con_ld.on) {
        n = read(con_rawfd - 1, con_ld.in, CON_BUF);
        if (n <= 0) n = read(con_fd, con_ld.in, CON_BUF);   // the console's own input, if not on the raw fd
        if (n > 0) {
            con_ld.inpos = 0;
            con_ld.inlen = n;
            if ((n = ld_take(&con_ld, con_buf, 1))) { con_len = n; return 1; }
            return 0;
        }
        if (n == 0) {                  // the end of input: the line so far, then the end
            con_eof = 1;
            n = 0;
            while (n < con_ld.nline) { con_buf[n] = con_ld.line[n]; ++n; }
            con_ld.nline = 0;
            con_len = n;
            return 1;
        }
        return 0;
    }
    n = con_rawfd ? read(con_rawfd - 1, con_buf, CON_BUF) : -1;
    if (n <= 0) n = read(con_fd, con_buf, CON_BUF);   // fall back to the console's own fd (c4pc-host, piped stdin)
    if (n > 0) { con_len = n; return 1; }
    if (n == 0) { con_eof = 1; return 1; }
    return 0;                      // nothing there yet
}

int con_read(char *buf, int len) {
    int n, i;

    if (con_fd < 0) return read(0, buf, len);
    if (con_pos >= con_len) {
        if (con_eof) return 0;
        if (!con_poll()) return 0;
        if (con_pos >= con_len) return 0;
    }
    n = con_len - con_pos;
    if (n > len) n = len;
    i = 0;
    while (i < n) { buf[i] = con_buf[con_pos + i]; ++i; }
    con_pos = con_pos + n;
    return n;
}

// /var/log/kernel: what the console said. The kernel's own lines always;
// the tasks' only while booting (until init starts the shell), or top's
// redraws would fill it within minutes. Lines from before the VFS exists
// wait in con_pre. It stops at CON_LOG_MAX: a log, not a ring.

//
// The file grows as it is written, and under memory pressure a grow can
// fail: a byte with no room is counted, and the next line that has room
// starts by saying how many went missing, so a gap is never silent. (Its
// lines are all in dmesg's ring too, which never needs memory.)
static char *con_lostmsg = "[/var/log/kernel: no memory to grow, bytes lost here (dmesg has them): ";

static void con_logc(int c) {
    char d[12];
    int k, n;
    if (!con_log) {
        if (con_npre < CON_PRE) { con_pre[con_npre] = c; ++con_npre; }
        return;
    }
    if (con_lost && con_log->size < CON_LOG_MAX && (!con_log->size || con_log->data[con_log->size - 1] == '\n')) {
        n = con_lost;
        con_lost = 0;
        k = 0;
        while (con_lostmsg[k]) { if (!vfs_logc(con_log, con_lostmsg[k], CON_LOG_MAX)) ++con_lost; ++k; }
        k = 0;
        if (!n) { d[0] = '0'; k = 1; }
        while (n) { d[k] = '0' + n % 10; n = n / 10; ++k; }
        while (k) { --k; if (!vfs_logc(con_log, d[k], CON_LOG_MAX)) ++con_lost; }
        if (!vfs_logc(con_log, ']', CON_LOG_MAX)) ++con_lost;
        if (!vfs_logc(con_log, '\n', CON_LOG_MAX)) ++con_lost;
    }
    if (!vfs_logc(con_log, c, CON_LOG_MAX) && con_log->size < CON_LOG_MAX) ++con_lost;
}

// ---- the kernel log (dmesg, /proc/kmsg) ----
//
// Every line the kernel says -- kprintf's, kputs', klog's -- goes into a
// ring of KLOG_BYTES with the time it was said, Linux's way:
//
//     [    0.012345] sl4b: cache 'task', 376-byte objects, 16 a slab
//
// Once the ring is full the oldest lines go. A task's own output does
// not come here (that is /var/log/kernel's, while booting). klog's lines go
// only here, unless the kernel was booted with -v; kprintf's go to the
// console as well, as they always did.
//
// The stamp is the machine's clock, seconds and microseconds since the
// kernel first looked: TIME's milliseconds, and the cycles since the
// last millisecond began for the rest, at the rate klog_calibrate
// measured. Before that, and on a host whose clock does not move, the
// microseconds are the millisecond's.
enum { KLOG_BYTES = 65536 };
static char klog_ring[KLOG_BYTES];
static int  klog_n;            // bytes ever written: the ring holds the last KLOG_BYTES
static int  klog_mid;          // inside a line: the next byte gets no stamp
int  klog_verbose;             // -v: klog's lines on the console too
int  klog_boot;                // ... and until the boot is done (boot.c: libjs, not -q; con_booted clears it)
int  klog_cpms;                // cycles in a millisecond of the machine's clock, once measured
static int klog_t0, klog_started;   // __time() at the first stamp
static int klog_ms, klog_cyc;  // the last millisecond seen, and the cycle count then
static int kout_con = 1;       // where con_out sends a byte: the console too (klog clears it)

static void klog_put(int c) {
    klog_ring[klog_n & (KLOG_BYTES - 1)] = c;
    ++klog_n;
}

// "[SSSSS.UUUUUU] ", the digits of v in width w, zeros if z
static void klog_num(int v, int w, int z) {
    char d[12];
    int n;
    n = 0;
    d[n] = '0' + v % 10; ++n; v = v / 10;
    while (v) { d[n] = '0' + v % 10; ++n; v = v / 10; }
    while (n < w) { d[n] = z ? '0' : ' '; ++n; }
    while (n) { --n; klog_put(d[n]); }
}

static void klog_stamp() {
    int ms, cyc, d, us;
    ms = __time();
    cyc = __c4_cycles();
    if (!klog_started) { klog_started = 1; klog_t0 = ms; }
    if (ms != klog_ms) { klog_ms = ms; klog_cyc = cyc; }
    us = 0;
    if (klog_cpms > 0) {
        d = cyc - klog_cyc;
        if (d > klog_cpms) d = klog_cpms;
        if (d > 0) us = d * 1000 / klog_cpms;
        if (us > 999) us = 999;
    }
    ms = ms - klog_t0;
    if (ms < 0) ms = 0;
    klog_put('[');
    klog_num(ms / 1000, 5, 0);
    klog_put('.');
    klog_num(ms % 1000 * 1000 + us, 6, 1);
    klog_put(']');
    klog_put(' ');
}

static void klog_c(int c) {
    if (!klog_mid) { klog_stamp(); klog_mid = 1; }
    klog_put(c);
    if (c == '\n') klog_mid = 0;
}

// The rate the stamps need, and the cpu line's MHz: the cycles in a
// millisecond of the machine's clock. This is the boot's measure, of a
// loop before the cycle interrupt is set; programs run slower, and
// sched.c sched_learn takes the rate from what the CPUs run once they
// have been busy for a while.
//
// A read of the clock is not free, and on some hosts it is dear: TIME
// ends the engine's run (c4pc's loop then polls its devices), and the
// clock itself is a VM exit in VirtualBox (rdtsc) and VMware (its
// backdoor). Timed from reads alone, a millisecond held a few dozen of
// them: VirtualBox calibrated to 163 cycles a ms (0.16 MHz) and VMware to
// 3739, against ~214,000 in QEMU (plan-fastdisk 7, 2026-12-24). So each
// window here burns cycles in chunks, a read after each, and the reads'
// share is taken out: windows of reads alone first (KLOG_CAL_TIGHT of
// them, each long enough for KLOG_CAL_READS reads; the fastest kept) say
// what a read costs, in time and in cycles, and a window of N reads, C
// cycles and T ms is then (C - N reads' cycles) / (T - N reads' time).
// Every window starts and ends at a tick: its last chunk is followed by
// reads alone until the clock moves.
//
// While the host takes the CPU away (c4pc's disk and network threads, on
// a one-core Pi) the cycles stop but the clock goes on, so a window can
// only come out slow: the fastest is kept. Short windows (KLOG_CAL_MINW
// ms of chunks where reads are cheap, up to KLOG_CAL_MAXW where they are
// not): on a core shared with two busy programs, some 1 ms windows still
// fall wholly in c4pc's turn (helios, 2026-12-14). At least KLOG_CAL_MIN windows, then
// more until the three fastest agree to 1/32, or KLOG_CAL_GIVE ms of the
// clock have gone. Gives up (0) if the clock does not move in a hundred
// million cycles.
enum { KLOG_CAL_MIN = 16, KLOG_CAL_GIVE = 1000, KLOG_CAL_TIGHT = 8, KLOG_CAL_READS = 64, KLOG_CAL_MINW = 4, KLOG_CAL_MAXW = 32 };
int klog_cal_windows;          // the windows klog_calibrate measured
int klog_cal_steady;           // ... and whether its three fastest agreed
int klog_cal_read_ns;          // ... and what a read of the clock cost, in ns
static int klog_w_end, klog_w_c1, klog_w_ms, klog_w_cyc, klog_w_n;

// A window from tick T, read at cycle C0: W ms of chunks of BURN cycles
// with a read after each (0: reads alone), then reads alone until the
// clock moves on. Its last tick and the cycle it was read at, its ms,
// cycles and reads in klog_w_*; 0 if the clock stopped. A window starts
// where the last ended, at its last read: the sums between (long long
// divides, by hand at 32 bits) are in its cycles, as their time is in its
// ms (left out, they made libjs's 200 MHz 199.2).
static int klog_window(int t, int c0, int w, int burn) {
    int b0, now, last, n;
    now = t;
    n = 0;
    while (now - t < w) {
        if (burn > 0) {
            b0 = __c4_cycles();
            while (__c4_cycles() - b0 < burn) ;
        }
        now = __time();
        ++n;
        if (__c4_cycles() - c0 > 100000000) return 0;
    }
    if (burn > 0) {
        last = now;
        while (now == last) {
            now = __time();
            ++n;
            if (__c4_cycles() - c0 > 100000000) return 0;
        }
    }
    klog_w_c1 = __c4_cycles();
    klog_w_cyc = klog_w_c1 - c0;
    klog_w_end = now;
    klog_w_ms = now - t;
    klog_w_n = n;
    return 1;
}

int klog_calibrate() {
    int t, t0, now, w, i, r, best, second, third;
    long long tn, tk, tt, est, a, b;    // the fastest window of reads alone: its reads, cycles, ms
    klog_cal_windows = 0;
    klog_cal_steady = 0;
    klog_cal_read_ns = 0;
    t = __time();
    if (!klog_window(t, __c4_cycles(), 1, 0)) return 0;
    now = klog_w_end;
    t0 = now;
    // the reads alone: windows long enough to hold KLOG_CAL_READS
    w = 1;
    tn = 0;
    tk = 0;
    tt = 0;
    i = 0;
    while (i < KLOG_CAL_TIGHT) {
        if (!klog_window(now, klog_w_c1, w, 0)) return 0;
        now = klog_w_end;
        if (klog_w_n < KLOG_CAL_READS && w < KLOG_CAL_MAXW) {
            w = w * (KLOG_CAL_READS / klog_w_n + 1);
            if (w > KLOG_CAL_MAXW) w = KLOG_CAL_MAXW;
            continue;
        }
        if (!tn || (long long)klog_w_ms * tn < tt * klog_w_n) {
            tn = klog_w_n;
            tk = klog_w_cyc;
            tt = klog_w_ms;
        }
        ++i;
    }
    // windows of chunks: long enough that the reads' time is ~1/128 of
    // one, and KLOG_CAL_MINW ms at least, so that the reads alone at its
    // end are a fifth of it at most; chunks of 16 reads' time (a quarter
    // of the window at most)
    w = (int)((128 * tt + tn - 1) / tn);
    if (w > KLOG_CAL_MAXW) w = KLOG_CAL_MAXW;
    if (w < KLOG_CAL_MINW) w = KLOG_CAL_MINW;
    est = tk / tt;                      // the reads' own rate: below the true one
    if (est < 1) est = 1;
    best = 0;
    second = 0;
    third = 0;
    while (now - t0 < KLOG_CAL_GIVE * 4 && (klog_cal_windows < KLOG_CAL_MIN || (!klog_cal_steady && now - t0 < KLOG_CAL_GIVE))) {
        a = est * 16 * tt / tn;
        b = est * w / 4;
        if (a > b) a = b;
        if (a < 64) a = 64;
        if (a > 50000000) a = 50000000;
        if (!klog_window(now, klog_w_c1, w, (int)a)) break;   // the clock stopped: what was measured stands
        now = klog_w_end;
        a = (long long)klog_w_cyc * tn - (long long)klog_w_n * tk;
        b = (long long)klog_w_ms * tn - (long long)klog_w_n * tt;
        // mostly reads (the chunks still too short for the true rate): too
        // uncertain to keep, and the chunks grow
        if (a <= 0 || b * 4 < (long long)klog_w_ms * tn) {
            est = est * 4;
            if (est > 1000000000) est = 1000000000;
            continue;
        }
        r = (int)(a / b);
        est = r;
        if (r > best) { third = second; second = best; best = r; }
        else if (r > second) { third = second; second = r; }
        else if (r > third) third = r;
        ++klog_cal_windows;
        klog_cal_steady = third > 0 && best - third <= best / 32;
    }
    if (best > 0 && tt * best > tk) klog_cal_read_ns = (int)((tt * best - tk) * 1000000 / ((long long)best * tn));
    klog_cpms = best;
    return best;
}

// The log as it stands, oldest line first, into DST (KLOG_BYTES at least);
// its length. A line the ring has partly lost is left out.
int klog_copy(char *dst) {
    int n, start, k;
    sched_lock();
    n = klog_n;
    start = 0;
    if (n > KLOG_BYTES) {
        start = n - KLOG_BYTES;
        n = KLOG_BYTES;
        while (n && klog_ring[start & (KLOG_BYTES - 1)] != '\n') { ++start; --n; }
        if (n) { ++start; --n; }
    }
    k = KLOG_BYTES - (start & (KLOG_BYTES - 1));
    if (k > n) k = n;
    memcpy(dst, klog_ring + (start & (KLOG_BYTES - 1)), k);
    if (n > k) memcpy(dst + k, klog_ring, n - k);
    sched_unlock();
    return n;
}

static int con_out(int c) {
    if (kout_con) {
        putchar(c);
        con_logc(c);
    }
    klog_c(c);
    return c;
}

// The VFS is up: make /var/log/kernel and put what was said so far in it.
void con_logopen() {
    int i;
    if (!(con_log = vfs_klog())) return;
    i = 0;
    while (i < con_npre) { vfs_logc(con_log, con_pre[i], CON_LOG_MAX); ++i; }
    con_npre = 0;
}

// Boot is over: tasks' output is no longer logged.
void con_booted() { con_booting = 0; klog_boot = 0; }

// A task's bytes to the console (vfs_write): up to CON_RUN at a time as
// one host printf("%s"), where putchar is one host call a byte. Under
// libjs's parallel CPUs a host call another CPU makes is a request to
// CPU 0, made holding the kernel lock: top on CPU 1 drew its screen a
// byte a request, and a game on CPU 0, which needs the lock for every
// syscall, stalled once a second. A NUL, which would end the string,
// goes by putchar.
//
// Raw keys. A full-screen program (top) wants each key as it is typed and
// not echoed, as from a tty in raw mode. It asks with ESC _ T r ESC \, and
// ESC _ T c ESC \ gives the line back -- what the desktop's Terminal reads
// from its pipe too (term.c). Here they are taken out of what the task
// wrote, and while raw the host's /dev/tty is held open: an open raw
// keyboard is what has the host (libjs, c4bb) stop echoing and editing a
// line, and send the arrows and function keys as their escape sequences.
// Ctrl-C stays an interrupt. The task that asked gives it back when it
// dies (task_zombify), so a program stopped by Ctrl-C leaves the console
// as it found it.
//
// Lines not echoed: ESC _ T n ESC \ (libc's tcsetattr, for ICANON without
// ECHO: Busybox's passwd asking for a password). The keys are raw at the
// host as for top, and con_ld makes them into lines (above); ESC _ T c
// ESC \, or the task dying, gives the echo back.
//
// A line editor's keys: ESC _ T e ESC \ (sh.c's ed_line, at the console's
// prompt). Raw as for top, but a Ctrl-C typed at it, which the host makes
// the machine's interrupt whatever is open, comes back as a key (3) for
// the line it is editing (con_intr_key, from sched_interrupt): the shell
// waiting there has no job in front of it to stop. SYS_TTY's TTY_CONRAW
// says whether the host gave the raw keys at all -- where it did not, the
// shell reads the host's lines as before.
//
// Raw keys with no interrupt: ESC _ T k ESC \ (libc's tcsetattr, ISIG off as
// well as ICANON: vi, and nano, whose Ctrl-C cancels a question). Its
// Ctrl-C is a key too, whether the program is waiting for one or not.
enum { CON_RUN = 256 };
static char con_run[CON_RUN + 1];
static int  con_nrun;
static int  con_rawown;         // the task that asked for it
static int  con_keyc;           // ... with ESC _ T e: its Ctrl-C is a key (1); with k, always (2)
static int  con_tst, con_tmode; // how much of ESC _ T mode ESC \ has come

static void con_flush() {
    if (con_nrun) { con_run[con_nrun] = 0; printf("%s", con_run); con_nrun = 0; }
}

static void con_emit(int c) {
    if (!c) { con_flush(); putchar(0); return; }
    con_run[con_nrun] = c;
    ++con_nrun;
    if (con_nrun == CON_RUN) con_flush();
}

static void con_raw(int on) {
    struct task *t;
    int h;
    if (on && !con_rawfd && (h = open("/dev/tty", CON_O_RDONLY | CON_O_NONBLOCK)) >= 0) con_rawfd = h + 1;
    if (!on && con_rawfd) { close(con_rawfd - 1); con_rawfd = 0; }
    if (!on) { ld_set(&con_ld, 0); con_keyc = 0; }
    if (on && (t = sched_current())) con_rawown = t->id;
}

void con_task_gone(int id) { if (con_rawfd && id == con_rawown) con_raw(0); }

// The console's Ctrl-C, while task ID waits at it (READING) with ESC _ T e's
// keys, or has k's: a 3 after what is read and not yet taken, which con_poll
// then has for the reader. 1 if so; 0 and it is the interrupt it always was.
int con_intr_key(int id, int reading) {
    if (!con_keyc || !con_rawfd || id != con_rawown) return 0;
    if (con_keyc == 1 && !reading) return 0;
    if (con_pos >= con_len) { con_pos = 0; con_len = 0; }
    if (con_len < CON_BUF) { con_buf[con_len] = 3; ++con_len; }
    return 1;
}

// The console's Ctrl-C at a job, shown as an ssh login's pty shows it: ^C,
// and a new line for what comes next. Only the new line while a program
// has the raw keys (top) or the echo off (passwd), as from a pty without
// ECHO, and on native c4m, whose own terminal has echoed the ^C already
// (libjs and c4pc, C4IX_I_C4MJS, take the key and echo nothing for it).
// The console's alone: what was interrupted is in the kernel log.
void con_intr_echo() {
    if (!con_rawfd && host_has(C4IX_I_C4MJS)) { con_emit('^'); con_emit('C'); }
    con_emit('\n');
    con_flush();
}

// One byte of a task's, through the ESC _ T mode ESC \ reader: what turns
// out not to be one goes out as it came.
static void con_tbyte(int c) {
    if (con_tst == 0 && c == 27) { con_tst = 1; return; }
    if (con_tst == 1 && c == '_') { con_tst = 2; return; }
    if (con_tst == 2 && c == 'T') { con_tst = 3; return; }
    if (con_tst == 3) { con_tmode = c; con_tst = 4; return; }
    if (con_tst == 4 && c == 27) { con_tst = 5; return; }
    if (con_tst == 5 && c == '\\') {
        con_tst = 0;
        if (con_tmode == 'r' || con_tmode == 'n' || con_tmode == 'e' || con_tmode == 'k') {
            con_raw(1);
            ld_set(&con_ld, con_tmode == 'n' && con_rawfd);
            con_keyc = !con_rawfd ? 0 : con_tmode == 'e' ? 1 : con_tmode == 'k' ? 2 : 0;
        }
        if (con_tmode == 'c') con_raw(0);
        return;
    }
    if (con_tst >= 1) con_emit(27);
    if (con_tst >= 2) con_emit('_');
    if (con_tst >= 3) con_emit('T');
    if (con_tst >= 4) con_emit(con_tmode);
    if (con_tst == 5) con_emit(27);
    if (con_tst && c == 27) { con_tst = 1; return; }
    con_tst = 0;
    con_emit(c);
}

void con_write_task(char *buf, int len) {
    int i;

    i = 0;
    while (i < len) { con_tbyte(buf[i] & 255); ++i; }
    con_flush();
    if (con_booting) { i = 0; while (i < len) { con_logc(buf[i]); ++i; } }
}

int kputc(int c) {
    con_out(c);
    return c;
}

int kputs(char *s) {
    int n;
    n = 0;
    if (!s) s = "(null)";
    while (*s) { con_out(*s); ++s; ++n; }
    return n;
}

// Digits of v in base: decimal signed, with a minus sign; base 0 is
// decimal unsigned, as printf's %u; hex unsigned,
// as printf's %x (the shift's top nibble masked, as kputptr does, so a
// word above 0x80000000 is its digits, not a minus sign). WIDTH pads to
// that many characters: with zeros after the sign when ZERO, with spaces
// on the right when LEFT, else spaces on the left. Returns the character
// count. (Most-negative int wraps on negation; kernel prints don't go
// there.)
static int kputnum(int v, int base, int width, int zero, int left) {
    char buf[24];
    char *digits;
    int i, n, neg, mask;

    digits = "0123456789abcdef";
    i = 0;
    neg = 0;
    if (base == 16) {
        mask = ~(15 << (sizeof(int) * 8 - 4));
        if (v == 0) { buf[i] = '0'; ++i; }
        while (v) { buf[i] = digits[v & 15]; ++i; v = (v >> 4) & mask; }
    } else {
        // %u of a word with its top bit set: its last digit and the
        // rest, with no unsigned type. (v >> 1, top bit cleared) / 5
        // is the word's unsigned value / 10, which is positive, and
        // v - q * 10 wraps back to the digit.
        if (base == 0) {
            base = 10;
            if (v < 0) {
                mask = (v >> 1) & ~(1 << (sizeof(int) * 8 - 1));
                buf[i] = digits[v - (mask / 5) * 10]; ++i;
                v = mask / 5;
            }
        } else if (v < 0) { neg = 1; v = -v; }
        if (v == 0) { buf[i] = '0'; ++i; }
        while (v) {
            buf[i] = digits[v % base]; ++i;
            v = v / base;
        }
    }
    n = i + neg;
    if (!left && !zero) while (n < width) { con_out(' '); ++n; }
    if (neg) con_out('-');
    if (!left && zero) while (n < width) { con_out('0'); ++n; }
    while (i) { --i; con_out(buf[i]); }
    if (left) while (n < width) { con_out(' '); ++n; }
    return n;
}

// s, padded to WIDTH with spaces, on the right when LEFT
static int kputpad(char *s, int width, int left) {
    int n, len;
    len = 0;
    while (s[len]) ++len;
    n = len;
    if (!left) while (n < width) { con_out(' '); ++n; }
    kputs(s);
    if (left) while (n < width) { con_out(' '); ++n; }
    return n;
}

// A pointer, as glibc's %p prints it and c4m's PRTF with it: 0x and
// its hex digits, unsigned, or (nil). The shift's top nibble is masked
// off so a pointer above 0x80000000 does not sign-extend forever.
static int kputptr(int v) {
    char buf[24];
    char *digits;
    int i, n, mask;

    if (!v) return kputs("(nil)");
    digits = "0123456789abcdef";
    mask = ~(15 << (sizeof(int) * 8 - 4));
    i = 0;
    while (v) { buf[i] = digits[v & 15]; ++i; v = (v >> 4) & mask; }
    con_out('0'); con_out('x');
    n = i + 2;
    while (i) { --i; con_out(buf[i]); }
    return n;
}

// %d %u %x %p %s %c %%, with printf's width and its 0 and - flags on
// %d, %u, %x and %s: "0x%08x" is eight hex digits, zeros first; "%-12s" a name
// in twelve columns. Anything else prints verbatim. Returns characters
// written, printf-style.
//
// va_end must see ap exactly where va_start left it -- it re-reads
// the count slot from there to pop the va area. So the format loop
// walks a copy and ap itself never moves.
//
// The body runs under sched_lock: a line is atomic against
// preemption, so no cycle interrupt can interleave two tasks' lines.
static int kformat(char *fmt, int *walk) {
    int n, c, width, zero, left;

    n = 0;
    while (*fmt) {
        c = *fmt; ++fmt;
        if (c != '%') { con_out(c); ++n; }
        else if (*fmt == 0) { con_out('%'); ++n; }
        else {
            // flags and a width: %08x, %-12s
            zero = 0; left = 0; width = 0;
            while (*fmt == '0' || *fmt == '-') { if (*fmt == '0') zero = 1; else left = 1; ++fmt; }
            while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); ++fmt; }
            if (left) zero = 0;
            c = *fmt;
            if (c) ++fmt;
            if (c == 'd')      n = n + kputnum(va_arg(walk, int), 10, width, zero, left);
            else if (c == 'u') n = n + kputnum(va_arg(walk, int), 0, width, zero, left);
            else if (c == 'x') n = n + kputnum(va_arg(walk, int), 16, width, zero, left);
            else if (c == 'p') n = n + kputptr(va_arg(walk, int));
            else if (c == 's') n = n + kputpad(va_arg(walk, char *), width, left);
            else if (c == 'c') { con_out(va_arg(walk, int)); ++n; }
            else if (c == '%') { con_out('%'); ++n; }
            else if (c) { con_out('%'); con_out(c); n = n + 2; }
            else { con_out('%'); ++n; }
        }
    }
    return n;
}

int kprintf(char *fmt, ...) {
    va_list ap;    // one declarator per line: va_list is `int *`, so
    va_list walk;  // `va_list a, b` would make b a plain int
    int n;

    sched_lock();
    va_start(ap, fmt);
    walk = ap;
    n = kformat(fmt, walk);
    va_end(ap);
    sched_unlock();
    return n;
}

// kprintf's, into the kernel log only: on the console as well with -v
int klog(char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;

    sched_lock();
    va_start(ap, fmt);
    walk = ap;
    kout_con = klog_verbose || klog_boot;
    n = kformat(fmt, walk);
    kout_con = 1;
    va_end(ap);
    sched_unlock();
    return n;
}

// ---- terminals: pseudo-terminals and their line discipline ----
//
// (docs/c4ix-ssh.md, "Pseudo-terminals".) A pair is a master, which a
// program such as an SSH server holds, and a slave, /dev/pts/N, which a
// shell has as its terminal. What the master writes is the keyboard: it
// goes through the line discipline (tty_in) into the slave's input. What
// the slave writes is the screen: it goes through the output processing
// (tty_out) to the master. Unix98's names: /dev/ptmx opened makes a pair,
// and the master's fd is what open returns; the slave is locked until
// unlockpt (TTY_LOCK), as Linux has it.
//
// Each side's bytes wait in its vnode, as a pipe's do: the master's
// vnode (VN_PTM) holds what the master is to read, /dev/pts/N's
// (VN_PTS) what the slave is to read. A reader blocked there is on the
// vnode's own list (task_state) and woken by tty_wake, unless its read
// has a deadline (VTIME), when the scheduler looks at it each ms.
//
// The discipline is one copy, written for any terminal: a struct tty
// holds the termios words (TW_*, Linux's bits) and the line being typed.
// The console keeps its own (con_ld, above) for now.
//
//   ICANON  lines: VERASE takes a character back, VWERASE a word, VKILL
//           the line, VEOF ends it without a newline (at its start, the
//           reader's end of file), VLNEXT takes the next key as it is.
//           A read takes one line at most.
//   raw     bytes as they come, a read waiting for VMIN of them; VTIME,
//           tenths of a second, as POSIX says (a deadline with VMIN 0,
//           the gap between bytes otherwise)
//   ECHO    the keys back to the master: ECHOCTL as ^X, ECHOE's and
//           ECHOKE's erasing, ECHONL
//   ICRNL, INLCR, IGNCR on the way in; OPOST with ONLCR, OCRNL on the way out
//   ISIG    VINTR, VQUIT and VSUSP signal the foreground group (tty_isig)
//
// Programs that write ESC _ T r, c or n ESC \ to their terminal (top), as
// they would to the console, have the slave raw, lines, or lines without
// echo, as console.c does; the escape does not reach the master. The task
// that asked gives the mode back when it dies (tty_task_gone).
//
// Sessions (sys.c's SYS_TTY): a task's session and group are its sid and
// pgid, its parent's to start with (0: none, and its group is itself). A
// session leader (setsid) that opens a slave without O_NOCTTY, or asks
// with TIOCSCTTY, has it as its controlling terminal; /dev/tty is that
// slave then. The terminal has one foreground group (tcsetpgrp), which
// its keys signal. Until shells do job control (milestone J), a session
// leader without a handler is spared its terminal's VINTR, VQUIT and
// VSUSP: a shell running a job in its own group, on its own terminal,
// is not ended by the Ctrl-C meant for the job.
//
// Hang-up: the master's last close sends SIGHUP to the session, and the
// slave reads end of file (and writes fail); the slave's last close
// gives the master end of file.
enum { TTY_MAX = 32, TTY_CANON = 255, TTY_LINES = 64, TTY_QMAX = 65536 };
enum { T_ISTRIP = 32, T_INLCR = 64, T_IGNCR = 128, T_ICRNL = 256, T_IXON = 1024,
       T_OPOST = 1, T_ONLCR = 4, T_OCRNL = 8,
       T_CS8 = 48, T_CREAD = 128, T_B38400 = 15,
       T_ISIG = 1, T_ICANON = 2, T_ECHO = 8, T_ECHOE = 16, T_ECHOK = 32, T_ECHONL = 64, T_NOFLSH = 128,
       T_ECHOCTL = 512, T_ECHOKE = 2048, T_IEXTEN = 32768 };
enum { V_INTR = 0, V_QUIT = 1, V_ERASE = 2, V_KILL = 3, V_EOF = 4, V_TIME = 5, V_MIN = 6,
       V_SUSP = 10, V_EOL = 11, V_WERASE = 14, V_LNEXT = 15, V_EOL2 = 16 };
enum { TTY_SIGHUP = 1, TTY_SIGINT = 2, TTY_SIGQUIT = 3, TTY_SIGTSTP = 20, TTY_SIGWINCH = 28 };

struct tty {
    int n;                      // /dev/pts/N
    int locked;                 // the slave refused until unlockpt
    struct vnode *m;            // the master's vnode (0 once it is closed); its bytes, the master's to read
    struct vnode *s;            // /dev/pts/N's; its bytes, the slave's to read
    int sever;                  // the slave has been opened
    int hup;                    // the master is gone
    int tw[TW_WORDS];           // termios (TW_*)
    int rows, cols;             // its size, 0 if never set
    int sid;                    // the session it controls, 0 none
    int pgrp;                   // its foreground group
    char line[TTY_CANON + 1];   // ICANON: the line being typed
    int nline;
    int lines[TTY_LINES];       // ... and those typed, in s: each's length, 0 for VEOF at a line's start
    int nlines;
    int lnext;                  // VLNEXT came: the next key as it is
    int lastin;                 // when s last had bytes put in (the machine's ms): VTIME between bytes
    int rdl, rdlt;              // a read's VTIME deadline (VMIN 0), and its task
    int tst, tmode, town;       // the slave's ESC _ T mode ESC \ so far, and the task whose mode it is
    // In use by a write or a close that signals (tty_write, tty_closed): a
    // task signalled may be the caller, whose death closes its descriptors,
    // this pair's among them -- its end waits for the caller (dead)
    int busy, dead;
};
static struct tty *ttys[TTY_MAX];
static void tty_free(struct tty *p);

// a task's group: its own id where it has none
#define TTY_PG(t) ((t)->pgid ? (t)->pgid : (t)->id)

static struct tty *tty_of(struct vnode *vn) {
    struct tty *p;
    if (!vn || (vn->type != VN_PTM && vn->type != VN_PTS) || vn->host < 0 || vn->host >= TTY_MAX) return 0;
    p = ttys[vn->host];
    if (!p || (p->m != vn && p->s != vn)) return 0;
    return p;
}

// ---- a side's bytes, in its vnode as a pipe's ----

static int tq_avail(struct vnode *vn) { return vn ? vn->size - vn->rpos : 0; }

static int tq_put(struct vnode *vn, char *b, int n) {
    char *nd;
    int live, cap;
    if (!vn || n <= 0) return 0;
    if (vn->rpos && vn->rpos == vn->size) { vn->rpos = 0; vn->size = 0; }
    if (vn->size + n > vn->cap) {
        live = vn->size - vn->rpos;
        cap = vn->cap ? vn->cap : 256;
        while (cap < live + n) cap = cap * 2;
        if (!(nd = vfs_malloc(cap))) return 0;
        if (live) memcpy(nd, vn->data + vn->rpos, live);
        if (vn->data) free(vn->data);
        vn->data = nd;
        vn->cap = cap;
        vn->rpos = 0;
        vn->size = live;
    }
    memcpy(vn->data + vn->size, b, n);
    vn->size = vn->size + n;
    return n;
}

static int tq_take(struct vnode *vn, char *b, int n) {
    int k;
    k = tq_avail(vn);
    if (k > n) k = n;
    if (k <= 0) return 0;
    memcpy(b, vn->data + vn->rpos, k);
    vn->rpos = vn->rpos + k;
    if (vn->rpos == vn->size) { vn->rpos = 0; vn->size = 0; }
    return k;
}

static void tq_drop(struct vnode *vn) { if (vn) { vn->rpos = 0; vn->size = 0; } }

// Readers of either side look again
static void tty_wake(struct tty *p) {
    sched_wake = 1;
    if (p->m) sched_pipewake(p->m);
    sched_pipewake(p->s);
}

// ---- out: the slave's bytes, and the echo, to the master ----

static void tty_out(struct tty *p, int c) {
    char b[2];
    int o;
    if (!p->m) return;
    o = p->tw[TW_OFLAG];
    if ((o & T_OPOST) && c == 10 && (o & T_ONLCR)) { b[0] = 13; b[1] = 10; tq_put(p->m, b, 2); return; }
    if ((o & T_OPOST) && c == 13 && (o & T_OCRNL)) c = 10;
    b[0] = c;
    tq_put(p->m, b, 1);
}

// how many columns C's echo took: ^X for a control character with ECHOCTL
static int tty_ecols(struct tty *p, int c) {
    if ((p->tw[TW_LFLAG] & T_ECHOCTL) && ((c < 32 && c != 9 && c != 10) || c == 127)) return 2;
    return 1;
}

static void tty_echo(struct tty *p, int c) {
    int l;
    l = p->tw[TW_LFLAG];
    if (!(l & T_ECHO)) {
        if (c == 10 && (l & T_ECHONL) && (l & T_ICANON)) tty_out(p, 10);
        return;
    }
    if (tty_ecols(p, c) == 2) { tty_out(p, '^'); tty_out(p, c == 127 ? '?' : c + 64); return; }
    tty_out(p, c);
}

// one character of the line typed taken back from the screen
static void tty_unecho(struct tty *p, int c) {
    int k;
    if (!(p->tw[TW_LFLAG] & T_ECHO)) return;
    if (!(p->tw[TW_LFLAG] & T_ECHOE)) { tty_echo(p, p->tw[TW_CC + V_ERASE]); return; }
    k = tty_ecols(p, c);
    while (k) { tty_out(p, 8); tty_out(p, ' '); tty_out(p, 8); --k; }
}

// ---- in: the master's bytes, the keys ----

// the line typed so far, into s, as a line of its own (LEN 0: an end of file)
static void tty_pushline(struct tty *p) {
    if (p->nlines < TTY_LINES) {
        tq_put(p->s, p->line, p->nline);
        p->lines[p->nlines] = p->nline;
        ++p->nlines;
        p->lastin = __time();
    }
    p->nline = 0;
}

// what s and the line hold, dropped (a signal's key, TCIFLUSH)
static void tty_flushin(struct tty *p) {
    tq_drop(p->s);
    p->nlines = 0;
    p->nline = 0;
    p->lnext = 0;
}

// The tasks of group G, each a signal (0: only counted): SPARE leaves a
// session leader with no handler for it out (the shell, above). How many had it.
// FROM, kill(2)'s caller, reaches only the ones it may signal (U3), and gets
// -1 where there were some and it may signal none; 0, the terminal's own keys.
static int tty_siggroup2(int g, int sig, int spare, struct task *from) {
    struct task *t;
    int n, no;
    if (g <= 0) return 0;
    n = 0; no = 0;
    t = task_head;
    while (t) {
        if (t->state != TS_ZOMBIE && t->privs == PRIV_USER && !(t->tflags & TF_THREAD) && TTY_PG(t) == g
            && !(spare && t->sid == t->id && !ck_has_handler(t, sig))) {
            if (from && !task_maysig(from, t, sig)) no = 1;
            else {
                if (sig) ck_kill(t->id, sig);
                ++n;
            }
        }
        t = t->next;
    }
    return n ? n : 0 - no;
}
static int tty_siggroup(int g, int sig, int spare) { return tty_siggroup2(g, sig, spare, 0); }

// kill(-G, SIG) by the running task: 0, -3 (ESRCH) if there is no such group
// (SIG 0: only that), -1 (EPERM) if none of it is the task's to signal, -22
int tty_killpg(int g, int sig) {
    int n;
    if (g <= 0 || sig < 0 || sig >= CK_SIG_MAX) return 0 - 22;
    n = tty_siggroup2(g, sig, 0, sched_current());
    return n > 0 ? 0 : n ? 0 - 1 : 0 - 3;
}
// does group G have a task of T's session in it. Anyone but root may only
// join such a group, or put it in front of his terminal, as POSIX has it
// (U3): with any other, his ^C would be a signal to somebody else's tasks
static int tty_groupof(struct task *t, int g) {
    struct task *c;
    c = task_head;
    while (c) {
        if (c->privs == PRIV_USER && c->sid == t->sid && TTY_PG(c) == g) return 1;
        c = c->next;
    }
    return 0;
}

// VINTR, VQUIT, VSUSP: the line and what was typed ahead dropped (not
// with NOFLSH), the key echoed, the foreground group signalled
static void tty_isig(struct tty *p, int c, int sig) {
    if (!(p->tw[TW_LFLAG] & T_NOFLSH)) tty_flushin(p);
    tty_echo(p, c);
    tty_siggroup(p->pgrp, sig, 1);
}

static int tty_cc(struct tty *p, int k, int c) {
    int v;
    v = p->tw[TW_CC + k] & 255;
    return v && v == c;
}

// one key from the master, through the discipline
static void tty_in(struct tty *p, int c) {
    char b[1];
    int l, i, lit;
    l = p->tw[TW_LFLAG];
    i = p->tw[TW_IFLAG];
    c = c & 255;
    lit = p->lnext;
    p->lnext = 0;
    if (i & T_ISTRIP) c = c & 127;
    if (!lit) {
        if (c == 13) {
            if (i & T_IGNCR) return;
            if (i & T_ICRNL) c = 10;
        } else if (c == 10 && (i & T_INLCR)) c = 13;
        if (l & T_ISIG) {
            if (tty_cc(p, V_INTR, c)) { tty_isig(p, c, TTY_SIGINT); return; }
            if (tty_cc(p, V_QUIT, c)) { tty_isig(p, c, TTY_SIGQUIT); return; }
            if (tty_cc(p, V_SUSP, c)) { tty_isig(p, c, TTY_SIGTSTP); return; }
        }
    }
    if (!(l & T_ICANON)) {
        if (tq_avail(p->s) < TTY_QMAX) {
            b[0] = c;
            tq_put(p->s, b, 1);
            p->lastin = __time();
        }
        tty_echo(p, c);
        return;
    }
    if (!lit) {
        if (tty_cc(p, V_ERASE, c)) {
            if (p->nline) { --p->nline; tty_unecho(p, p->line[p->nline] & 255); }
            return;
        }
        if ((l & T_IEXTEN) && tty_cc(p, V_WERASE, c)) {
            while (p->nline && p->line[p->nline - 1] == ' ') { --p->nline; tty_unecho(p, ' '); }
            while (p->nline && p->line[p->nline - 1] != ' ') { --p->nline; tty_unecho(p, p->line[p->nline] & 255); }
            return;
        }
        if (tty_cc(p, V_KILL, c)) {
            if ((l & T_ECHOKE) && (l & T_ECHOE)) {
                while (p->nline) { --p->nline; tty_unecho(p, p->line[p->nline] & 255); }
            } else {
                p->nline = 0;
                tty_echo(p, c);
                if (l & T_ECHOK) tty_echo(p, 10);
            }
            p->nline = 0;
            return;
        }
        if ((l & T_IEXTEN) && tty_cc(p, V_LNEXT, c)) { p->lnext = 1; return; }
        if (tty_cc(p, V_EOF, c)) { tty_pushline(p); return; }
        if (c == 10 || tty_cc(p, V_EOL, c) || tty_cc(p, V_EOL2, c)) {
            p->line[p->nline] = c;
            ++p->nline;
            tty_echo(p, c);
            tty_pushline(p);
            return;
        }
    }
    // the line's last place is kept for its newline
    if (p->nline < TTY_CANON - 1) {
        p->line[p->nline] = c;
        ++p->nline;
        tty_echo(p, c);
    }
}

// ICANON on or off: lines typed become bytes, or bytes a line
static void tty_canon(struct tty *p, int on) {
    int n;
    if (on) {
        n = tq_avail(p->s);
        p->nlines = 0;
        if (n) { p->lines[0] = n; p->nlines = 1; }
    } else {
        if (p->nline) { tq_put(p->s, p->line, p->nline); p->nline = 0; p->lastin = __time(); }
        p->nlines = 0;
    }
}

static void tty_setlflag(struct tty *p, int l) {
    int was;
    was = p->tw[TW_LFLAG] & T_ICANON;
    p->tw[TW_LFLAG] = l;
    if (was != (l & T_ICANON)) tty_canon(p, (l & T_ICANON) != 0);
}

// ---- the slave's writes: ESC _ T mode ESC \ read as console.c does ----

static void tty_mode(struct tty *p, int mode) {
    struct task *t;
    int l;
    l = p->tw[TW_LFLAG];
    if (mode == 'r') l = l & ~(T_ICANON | T_ECHO);
    else if (mode == 'k') l = l & ~(T_ICANON | T_ECHO | T_ISIG);
    else if (mode == 'c') l = l | T_ICANON | T_ECHO | T_ISIG;
    else if (mode == 'n') l = (l | T_ICANON) & ~T_ECHO;
    else return;
    tty_setlflag(p, l);
    p->town = (mode != 'c' && (t = sched_current())) ? t->id : 0;
}

static void tty_obyte(struct tty *p, int c) {
    if (p->tst == 0 && c == 27) { p->tst = 1; return; }
    if (p->tst == 1 && c == '_') { p->tst = 2; return; }
    if (p->tst == 2 && c == 'T') { p->tst = 3; return; }
    if (p->tst == 3) { p->tmode = c; p->tst = 4; return; }
    if (p->tst == 4 && c == 27) { p->tst = 5; return; }
    if (p->tst == 5 && c == '\\') { p->tst = 0; tty_mode(p, p->tmode); return; }
    if (p->tst >= 1) tty_out(p, 27);
    if (p->tst >= 2) tty_out(p, '_');
    if (p->tst >= 3) tty_out(p, 'T');
    if (p->tst >= 4) tty_out(p, p->tmode);
    if (p->tst == 5) tty_out(p, 27);
    if (p->tst && c == 27) { p->tst = 1; return; }
    p->tst = 0;
    tty_out(p, c);
}

// vfs_write on either side: the slave's bytes out, the master's in. -1
// once the master is gone (Linux's EIO)
int tty_write(struct vnode *vn, char *buf, int len) {
    struct tty *p;
    int i, k, o;
    if (!(p = tty_of(vn))) return -1;
    i = 0;
    ++p->busy;
    if (vn == p->s) {
        if (p->hup || !p->m) { --p->busy; return -1; }
        o = p->tw[TW_OFLAG];
        while (i < len) {
            // a run with nothing to change goes as it is
            k = i;
            while (k < len && !p->tst && buf[k] != 27 && !((o & T_OPOST) && (buf[k] == 10 || buf[k] == 13))) ++k;
            if (k > i) { tq_put(p->m, buf + i, k - i); i = k; continue; }
            tty_obyte(p, buf[i] & 255);
            ++i;
        }
    } else {
        while (i < len) { tty_in(p, buf[i]); ++i; }
    }
    tty_wake(p);
    --p->busy;
    if (p->dead) tty_free(p);
    return len;
}

// ---- reads ----

// 1 if a read of VN would not wait, POS a VTIME deadline (0 none)
int tty_readable(struct vnode *vn, int pos) {
    struct tty *p;
    int vmin, vtime, n;
    if (!(p = tty_of(vn))) return 1;
    if (vn == p->m) return tq_avail(p->m) > 0 || (p->sever && p->s->refs <= 0);
    if (p->hup) return 1;
    if (p->tw[TW_LFLAG] & T_ICANON) return p->nlines > 0;
    n = tq_avail(p->s);
    vmin = p->tw[TW_CC + V_MIN] & 255;
    vtime = p->tw[TW_CC + V_TIME] & 255;
    if (!vtime) return n >= vmin;
    if (!vmin) return n > 0 || (pos && __time() - pos >= 0);
    return n >= vmin || (n > 0 && __time() - (p->lastin + vtime * 100) >= 0);
}

// vfs_read on either side, once it would not wait: a line at most, when ICANON
int tty_take(struct vnode *vn, char *buf, int len) {
    struct tty *p;
    int k, j;
    if (!(p = tty_of(vn))) return 0;
    if (vn == p->m) k = tq_take(p->m, buf, len);
    else if (p->tw[TW_LFLAG] & T_ICANON) {
        if (!p->nlines) return 0;
        k = p->lines[0];
        if (k > len) k = len;
        if (k) k = tq_take(p->s, buf, k);
        p->lines[0] = p->lines[0] - k;
        if (!p->lines[0]) {
            --p->nlines;
            j = 0;
            while (j < p->nlines) { p->lines[j] = p->lines[j + 1]; ++j; }
        }
    } else k = tq_take(p->s, buf, len);
    if (k) tty_wake(p);
    return k;
}

// SYS_READ on a terminal: waits as a pipe's reader waits, until there is
// a line, or VMIN bytes, or VTIME has passed; O_NONBLOCK has what there is
int tty_sysread(struct task *t, int fd, char *buf, int len) {
    struct file *f;
    struct tty *p;
    struct vnode *vn;
    int pos, vmin, vtime, raw;
    while (1) {
        if (!(f = fd_get(t, fd))) return -1;
        vn = f->vn;
        if (!(p = tty_of(vn))) return -1;
        pos = 0;
        raw = vn == p->s && !(p->tw[TW_LFLAG] & T_ICANON) && !p->hup;
        if (raw) {
            vmin = p->tw[TW_CC + V_MIN] & 255;
            vtime = p->tw[TW_CC + V_TIME] & 255;
            if (vtime && !vmin) {
                if (!p->rdl || p->rdlt != t->id) { p->rdl = (__time() + vtime * 100) | 1; p->rdlt = t->id; }
                pos = p->rdl;
            } else if (vtime && tq_avail(p->s) > 0) pos = (p->lastin + vtime * 100) | 1;
        }
        if (tty_readable(vn, pos)) { p->rdl = 0; return vfs_read(f, buf, len); }
        if (f->flags & C4IX_O_NONBLOCK) {
            if (raw && tq_avail(p->s) > 0) return vfs_read(f, buf, len);
            return -1;
        }
        if (sys_block(vn, pos)) return 0;          // trap path: restarting
    }
    return -1;
}

// room for a write: what its reader has not taken is under TTY_QMAX
int tty_room(struct vnode *vn) {
    struct tty *p;
    if (!(p = tty_of(vn))) return 1;
    if (vn == p->s) return !p->m || tq_avail(p->m) < TTY_QMAX;
    return tq_avail(p->s) < TTY_QMAX;
}

// poll's POLL_IN on the slave, as Linux's n_tty_poll answers it: a line
// when ICANON; else VMIN bytes when VTIME is 0 and VMIN is not, otherwise
// one byte. Not tty_readable's "a read would not wait": with VMIN and
// VTIME 0 a read never waits, but a program that asks for keys that way
// (btop, as upstream does) waits for them in poll, and spun when poll
// said a key was there at once.
static int tty_pollin(struct tty *p) {
    int vmin, vtime;
    if (p->tw[TW_LFLAG] & T_ICANON) return p->nlines > 0;
    vmin = p->tw[TW_CC + V_MIN] & 255;
    vtime = p->tw[TW_CC + V_TIME] & 255;
    return tq_avail(p->s) >= (!vtime && vmin ? vmin : 1);
}

int tty_pollev(struct file *f) {
    struct tty *p;
    struct vnode *vn;
    int r;
    vn = f->vn;
    if (!(p = tty_of(vn))) return POLL_HUP;
    r = 0;
    if (vn == p->m) {
        if (tq_avail(p->m) > 0) r = POLL_IN;
        if (tty_room(vn)) r = r | POLL_OUT;
        if (p->sever && p->s->refs <= 0) r = r | POLL_HUP;
        return r;
    }
    if (p->hup) return POLL_IN | POLL_HUP;
    if (tty_pollin(p)) r = POLL_IN;
    if (tty_room(vn)) r = r | POLL_OUT;
    return r;
}

// SYS_AVAIL: bytes to read now, 0 none yet, -1 at the end
int tty_avail(struct vnode *vn) {
    struct tty *p;
    if (!(p = tty_of(vn))) return -1;
    if (vn == p->m) return tq_avail(p->m) > 0 ? tq_avail(p->m) : (p->sever && p->s->refs <= 0 ? 0 - 1 : 0);
    if (p->tw[TW_LFLAG] & T_ICANON) return p->nlines ? p->lines[0] : (p->hup ? 0 - 1 : 0);
    return tq_avail(p->s) ? tq_avail(p->s) : (p->hup ? 0 - 1 : 0);
}

// ---- making and ending pairs ----

static void tty_defaults(struct tty *p) {
    int k;
    k = 0;
    while (k < TW_WORDS) { p->tw[k] = 0; ++k; }
    p->tw[TW_IFLAG] = T_ICRNL | T_IXON;
    p->tw[TW_OFLAG] = T_OPOST | T_ONLCR;
    p->tw[TW_CFLAG] = T_CS8 | T_CREAD | T_B38400;
    p->tw[TW_LFLAG] = T_ISIG | T_ICANON | T_ECHO | T_ECHOE | T_ECHOK | T_ECHOCTL | T_ECHOKE | T_IEXTEN;
    p->tw[TW_ISPEED] = T_B38400;
    p->tw[TW_OSPEED] = T_B38400;
    p->tw[TW_CC + V_INTR] = 3;
    p->tw[TW_CC + V_QUIT] = 28;
    p->tw[TW_CC + V_ERASE] = 127;
    p->tw[TW_CC + V_KILL] = 21;
    p->tw[TW_CC + V_EOF] = 4;
    p->tw[TW_CC + V_MIN] = 1;
    p->tw[TW_CC + V_SUSP] = 26;
    p->tw[TW_CC + V_WERASE] = 23;
    p->tw[TW_CC + V_LNEXT] = 22;
    p->tw[TW_CC + 8] = 17;          // VSTART, VSTOP, VREPRINT, VDISCARD: said, not acted on
    p->tw[TW_CC + 9] = 19;
    p->tw[TW_CC + 12] = 18;
    p->tw[TW_CC + 13] = 15;
}

static void tty_free(struct tty *p) {
    struct vnode *s;
    if (p->busy) { p->dead = 1; return; }
    s = p->s;
    s->mode = 384 | 4096;       // 0600, root's: nobody's terminal now
    s->uid = 0;
    s->gid = 0;
    if (s->data) free(s->data);
    s->data = 0;
    s->cap = 0;
    s->size = 0;
    s->rpos = 0;
    ttys[p->n] = 0;
    free((char *)p);
}

// /dev/ptmx opened: a pair, and the master's fd (FLAGS: its O_NONBLOCK). -1 none left
int tty_openpt(struct task *t, int flags) {
    struct tty *p;
    struct vnode *s, *m;
    char path[16];
    int n, k, fd;
    sched_lock();
    n = 0;
    while (n < TTY_MAX && ttys[n]) ++n;
    if (n == TTY_MAX) { sched_unlock(); return -1; }
    // /dev/pts/N: made the first time N is used, and kept
    memcpy(path, "/dev/pts/", 9);
    k = 9;
    if (n >= 10) { path[k] = '0' + n / 10; ++k; }
    path[k] = '0' + n % 10;
    path[k + 1] = 0;
    // (the kernel's, whoever opened /dev/ptmx: /dev/pts is root's, 0755)
    vfs_kernel = 1;
    if (!(s = vfs_lookup(path))) {
        if (!(s = vfs_ramfile(path))) { vfs_kernel = 0; sched_unlock(); return -1; }
        s->type = VN_PTS;
        s->host = n;
    }
    vfs_kernel = 0;
    if (s->type != VN_PTS || s->refs > 0 || !(p = (struct tty *)malloc(sizeof(struct tty)))) { sched_unlock(); return -1; }
    if (!(m = vfs_pipe())) { free((char *)p); sched_unlock(); return -1; }
    memset((char *)p, 0, sizeof(struct tty));
    m->type = VN_PTM;
    // the slave is whoever's opened it, as Linux's devpts has it: 0620, its
    // group tty (5, /etc/group's), which nobody is in. /dev/tty and what has
    // it open already are other ways to it (sys.c)
    s->mode = 400 | 4096;
    s->uid = t ? CRED(t)->ruid : 0;
    s->gid = 5;
    m->host = n;
    p->n = n;
    p->locked = 1;
    p->m = m;
    p->s = s;
    tty_defaults(p);
    tq_drop(s);
    ttys[n] = p;
    if ((fd = fd_open_vnode(t, m, C4IX_O_RDWR | (flags & C4IX_O_NONBLOCK))) < 0) {
        // fd_open_vnode let go of the master's vnode: the pair goes with it
        if (ttys[n] == p) { ttys[n] = 0; free((char *)p); }
        sched_unlock();
        return -1;
    }
    sched_unlock();
    return fd;
}

// the terminal session T controls, or 0
static struct tty *tty_ctty(struct task *t) {
    int n;
    if (!t || !t->sid) return 0;
    n = 0;
    while (n < TTY_MAX) {
        if (ttys[n] && ttys[n]->sid == t->sid && !ttys[n]->hup) return ttys[n];
        ++n;
    }
    return 0;
}

// /dev/tty: the caller's controlling terminal's slave, or 0
struct vnode *tty_cttyvn(struct task *t) {
    struct tty *p;
    return (p = tty_ctty(t)) ? p->s : 0;
}

// /dev/pts/N opened: locked or hung up, -1. A session leader with no
// terminal, opening one no session has, without O_NOCTTY, takes it as its own
int tty_openslave(struct task *t, struct vnode *vn, int flags) {
    struct tty *p;
    int fd;
    sched_lock();
    if (!(p = tty_of(vn)) || p->locked || p->hup) { sched_unlock(); return -1; }
    if ((fd = fd_open_vnode(t, vn, flags & ~(C4IX_O_NOCTTY | C4IX_O_CREAT | C4IX_O_TRUNC | C4IX_O_EXCL))) >= 0) {
        p->sever = 1;
        if (!(flags & C4IX_O_NOCTTY) && t->sid == t->id && !p->sid && !tty_ctty(t)) {
            p->sid = t->sid;
            p->pgrp = TTY_PG(t);
        }
    }
    sched_unlock();
    return fd;
}

// The last description of a side closed (vn_release): the slave's, and the
// master reads its end; the master's, and the session is hung up
void tty_closed(struct vnode *vn) {
    struct tty *p;
    int sid;
    if (!(p = tty_of(vn))) return;
    if (vn == p->m) {
        p->m = 0;
        p->hup = 1;
        sid = p->sid;
        p->sid = 0;
        p->pgrp = 0;
        ++p->busy;
        if (sid) tty_sigsession(sid, TTY_SIGHUP);
        tty_wake(p);
        --p->busy;
        if (p->dead || p->s->refs <= 0) tty_free(p);
        return;
    }
    if (p->hup) { tty_free(p); return; }
    tty_wake(p);
}

// SIG to session SID's tasks
int tty_sigsession(int sid, int sig) {
    struct task *t;
    int n;
    n = 0;
    t = task_head;
    while (t) {
        if (t->sid == sid && t->state != TS_ZOMBIE && t->privs == PRIV_USER && !(t->tflags & TF_THREAD)) {
            ck_kill(t->id, sig);
            ++n;
        }
        t = t->next;
    }
    return n;
}

// Task T is dying (task_zombify): the mode it asked for with ESC _ T goes
// back; and a session leader's terminal is no longer its session's, its
// foreground group hung up
void tty_task_gone(struct task *t) {
    struct tty *p;
    int n, g;
    n = 0;
    while (n < TTY_MAX) {
        if ((p = ttys[n])) {
            if (p->town == t->id) { tty_mode(p, 'c'); p->town = 0; tty_wake(p); }
            if (t->sid == t->id && p->sid == t->id) {
                g = p->pgrp;
                p->sid = 0;
                p->pgrp = 0;
                if (g != TTY_PG(t)) tty_siggroup(g, TTY_SIGHUP, 0);
                tty_wake(p);
            }
        }
        ++n;
    }
}

// ---- SYS_TTY: termios, sizes, sessions (c4ix.h TTY_*) ----

int tty_sys(struct task *t, int op, int a, int b) {
    struct file *f;
    struct tty *p;
    struct task *c;
    int *w;
    int k, g;
    if (!t) return -1;
    // the session calls, which take no fd
    if (op == TTY_SETSID) {
        if (t->pgid == t->id || t->sid == t->id) return -1;
        t->sid = t->id;
        t->pgid = t->id;
        return t->id;
    }
    if (op == TTY_SETPGID) {
        c = a ? task_get(a) : t;
        if (!c || c->state == TS_ZOMBIE || (c != t && c->parent != t->id)) return -1;
        if (c->sid == c->id || c->sid != t->sid) return -1;
        if (b && b != c->id && !task_isroot(t) && !tty_groupof(t, b)) return -1;
        c->pgid = b ? b : c->id;
        return 0;
    }
    if (op == TTY_PGID || op == TTY_SID) {
        c = a ? task_get(a) : t;
        if (!c) return -1;
        if (op == TTY_PGID) return TTY_PG(c);
        return c->sid ? c->sid : c->id;
    }
    if (!(f = fd_get(t, a))) return -1;
    p = tty_of(f->vn);
    if (op == TTY_ISTTY) return !p ? 0 : (f->vn == p->s ? 1 : 2);
    if (op == TTY_CONRAW) return f->vn->type == VN_CONSOLE ? con_rawfd != 0 : -1;
    if (!p) return -1;
    switch (op) {
    case TTY_GETATTR:
        w = (int *)b;
        k = 0;
        while (k < TW_WORDS) { w[k] = p->tw[k]; ++k; }
        return 0;
    case TTY_SETATTR:
        w = (int *)b;
        k = 0;
        while (k < TW_WORDS) { if (k != TW_LFLAG) p->tw[k] = w[k]; ++k; }
        tty_setlflag(p, w[TW_LFLAG]);
        p->rdl = 0;
        tty_wake(p);
        return 0;
    case TTY_FLUSH:
        // TCIFLUSH 0, TCOFLUSH 1, TCIOFLUSH 2: the keys not yet read, what the master has not
        if (b == 0 || b == 2) tty_flushin(p);
        if ((b == 1 || b == 2) && p->m) tq_drop(p->m);
        tty_wake(p);
        return 0;
    case TTY_GETWINSZ: return (p->rows << 16) | (p->cols & 65535);
    case TTY_SETWINSZ:
        k = (p->rows << 16) | (p->cols & 65535);
        p->rows = (b >> 16) & 65535;
        p->cols = b & 65535;
        if (k != b) tty_siggroup(p->pgrp, TTY_SIGWINCH, 0);
        return 0;
    case TTY_PTN:  return p->n;
    case TTY_LOCK:
        if (f->vn != p->m) return -1;
        p->locked = b != 0;
        return 0;
    case TTY_SCTTY:
        // a session leader with no terminal takes this one, if no session has it
        if (t->sid != t->id || tty_ctty(t) || (p->sid && p->sid != t->sid) || p->hup) return -1;
        p->sid = t->sid;
        p->pgrp = TTY_PG(t);
        return 0;
    case TTY_NOTTY:
        if (!t->sid || p->sid != t->sid) return -1;
        if (t->sid == t->id) {
            g = p->pgrp;
            p->sid = 0;
            p->pgrp = 0;
            tty_siggroup(g, TTY_SIGHUP, 1);
        }
        return 0;
    case TTY_GETPGRP:
        if (f->vn == p->s && (!t->sid || p->sid != t->sid)) return -1;
        return p->pgrp;
    case TTY_SETPGRP:
        if (!t->sid || p->sid != t->sid || b <= 0) return -1;
        if (!task_isroot(t) && !tty_groupof(t, b)) return -1;
        p->pgrp = b;
        return 0;
    case TTY_GETSID:   return p->sid ? p->sid : -1;
    }
    return -1;
}
