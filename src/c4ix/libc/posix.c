// libc: the rest of POSIX that Busybox's network applets call (M7d,
// docs/busybox-port.md 2.2) -- signals with handlers, alarm and
// setitimer, kill and raise; termios over the console's raw mode;
// execvp, and the session, identity and file calls C4IX answers simply;
// realpath, mkstemp and readlink; readv and writev; statvfs; nanosleep and strftime; syslog, on
// standard error; and setjmp and longjmp. Users and groups are users.c's.

#include "sys.h"
#include "libc.h"
#include <signal.h>
#include <termios.h>
#include <setjmp.h>
#include <sys/time.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <net/if.h>
#include <pwd.h>
#include <grp.h>
#include <syslog.h>
#include <sys/resource.h>
#include <sys/times.h>
#include <sys/utsname.h>
#include <netdb.h>
#include <sys/ioctl.h>
#include <pty.h>
#include <utime.h>
#include <sys/file.h>
#include <sys/sysinfo.h>
#include <sys/uio.h>
#include <sys/select.h>
#include <sys/statvfs.h>
#include "mntent.h"

// c4ix.h's numbers
enum { KS_YIELD = 205, KS_TASKINFO = 214, KS_KILL = 219, KS_CHMOD = 253, KS_ALARM = 271, KS_READLINK = 272, KS_SYNC = 252, KS_NOCLDWAIT = 274, KS_FCHDIR = 275, KS_CHROOT = 276, KS_SIGIGN = 310 };

long __libc_sigh(int sig, long h);   // opcodes.c: the kernel's handler for SIG

// ---- signals ----
//
// The kernel runs a handler as C4KE's are run (c4ke.c, ck_signal_deliver):
// on the task's own stack, as a call of eight words, after which the
// interrupted instruction runs again -- a call that was waiting waits
// again, as SA_RESTART has it. One trampoline is every signal's handler
// there, and it calls the program's. Blocking is the library's: a signal
// that comes while blocked waits in sig_pend until sigprocmask lets it
// through, and runs then.
static long sig_handler[NSIG];       // the program's: SIG_DFL 0, SIG_IGN 1, or a function
static int sig_flags[NSIG];          // its sa_flags (SA_RESETHAND)
static int sig_asked[NSIG];          // the kernel asked whether it came ignored (exec, spawn)
static unsigned int sig_blocked[2];
static unsigned int sig_pend[2];
static int sig_count;                // handlers run so far: sigsuspend waits for it to move

#define SIG_HAS(set, s) ((set)[((s) - 1) >> 5] & (1 << (((s) - 1) & 31)))

static void sig_run(int sig) {
    long h;
    h = sig_handler[sig];
    if (sig_flags[sig] & SA_RESETHAND) { sig_handler[sig] = 0; __libc_sigh(sig, 0); }
    ++sig_count;
    if (h > 1) h(sig);
}

// A read a handler without SA_RESTART cut short (sig_tramp): its errno is
// EINTR, which read takes from __libc_io_errno (net.c), through this. A
// poll (or select) a handler cut short, SA_RESTART or not, as POSIX has it:
// poll and select take it (net.c, poll_cut).
enum { SIG_SYS_READ = 201, SIG_SYS_POLL = 267, SIG_SYS_WAITPID = 234 };   // c4ix.h's SYS_READ, SYS_POLL, SYS_WAITPID
static long sig_opcd;                // OPCD, the opcode a syscall is
static int sig_eintr;
int __libc_eintr() { int e; e = sig_eintr; sig_eintr = 0; return e; }

// What the kernel calls: the frame it builds (c4ke.c). TLEV takes the
// task's registers back from it when this returns, so what is written to
// A and PC here is where the task goes on.
//
// A task waiting in a read is at the read's OPCD, which the kernel
// rewound to run again when it wakes (sched.c, sys_restart), with the
// syscall's number at *SP. That is SA_RESTART. Without it, as sigaction
// gives a handler unless asked (Busybox's bb_ask_noecho: Ctrl-C at
// passwd's prompt), the read ends instead: past the OPCD, -1 in A, and
// EINTR for read to find. Only reads, and polls: what a person waits in;
// and waitpid, which perl's system() waits in for its child while an
// alarm's handler dies out of it (perl's handlers have no SA_RESTART:
// t/op/alarm.t). A poll ends so whenever a handler ran: neatvi's SIGWINCH
// handler puts a redraw in its own input, and waits for its poll to end.
static void sig_tramp(int interval, int type, int sig, int mode, long a, long *bp, long *sp, long *pc) {
    int restart, handled;
    if (sig < 1 || sig >= NSIG) return;
    if (SIG_HAS(sig_blocked, sig)) { sig_pend[(sig - 1) >> 5] = sig_pend[(sig - 1) >> 5] | (1 << ((sig - 1) & 31)); return; }
    handled = sig_handler[sig] > 1;
    restart = (sig_flags[sig] & SA_RESTART) || !handled;
    sig_run(sig);
    if (!handled || !pc || !sp) return;
    if (!sig_opcd) sig_opcd = __opcode("OPCD");
    if (*pc == sig_opcd && (*sp == SIG_SYS_POLL || (!restart && (*sp == SIG_SYS_READ || *sp == SIG_SYS_WAITPID)))) {
        pc = pc + 1;
        a = 0 - 1;
        sig_eintr = 1;
    }
}

// the blocked ones that came, now let through
static void sig_unpend() {
    int s;
    s = 1;
    while (s < NSIG) {
        if (SIG_HAS(sig_pend, s) && !SIG_HAS(sig_blocked, s)) {
            sig_pend[(s - 1) >> 5] = sig_pend[(s - 1) >> 5] & ~(1 << ((s - 1) & 31));
            sig_run(s);
        }
        ++s;
    }
}

int sigemptyset(sigset_t *s) { s->__bits[0] = 0; s->__bits[1] = 0; return 0; }
int sigfillset(sigset_t *s) { s->__bits[0] = ~0; s->__bits[1] = ~0; return 0; }
int sigaddset(sigset_t *s, int sig) {
    if (sig < 1 || sig >= NSIG) { errno = EINVAL; return -1; }
    s->__bits[(sig - 1) >> 5] = s->__bits[(sig - 1) >> 5] | (1 << ((sig - 1) & 31));
    return 0;
}
int sigdelset(sigset_t *s, int sig) {
    if (sig < 1 || sig >= NSIG) { errno = EINVAL; return -1; }
    s->__bits[(sig - 1) >> 5] = s->__bits[(sig - 1) >> 5] & ~(1 << ((sig - 1) & 31));
    return 0;
}
int sigismember(sigset_t *s, int sig) {
    if (sig < 1 || sig >= NSIG) { errno = EINVAL; return -1; }
    return SIG_HAS(s->__bits, sig) ? 1 : 0;
}
int sigisemptyset(sigset_t *s) { return !s->__bits[0] && !s->__bits[1]; }

int sigaction(int sig, struct sigaction *act, struct sigaction *old) {
    long h, oh; int of; long k;
    if (sig < 1 || sig >= NSIG || (act && (sig == SIGKILL || sig == SIGSTOP))) { errno = EINVAL; return -1; }
    oh = sig_handler[sig];
    of = sig_flags[sig];
    // A signal ignored when this program started (its spawner's or the
    // image before execve's SIG_IGN) is SIG_IGN until changed: the kernel
    // knows (SYS_SIGIGN). Asked once, by the call that sets a handler
    // (its old one is 1 then), or by a query
    if (!sig_asked[sig] && !act && old && sig != SIGKILL && sig != SIGSTOP) {
        if (__c4ix_sys(KS_SIGIGN, sig, -1, 0) == 1) { oh = (long)SIG_IGN; sig_handler[sig] = oh; }
        sig_asked[sig] = 1;
    }
    if (act) {
        h = (long)act->sa_handler;
        sig_handler[sig] = h;
        sig_flags[sig] = act->sa_flags;
        // SIG_DFL is the kernel's own: SIGINT, SIGTERM and SIGKILL end the
        // task, the rest do nothing. SIG_IGN and a handler are the
        // trampoline's, which knows which; SIG_IGN is the kernel's mark
        // too (SYS_SIGIGN), which drops the signal as it is sent and
        // stays across execve and spawn. Setting the handler ends the mark
        k = __libc_sigh(sig, h ? (long)&sig_tramp : 0);
        if (!sig_asked[sig] && k == 1) oh = (long)SIG_IGN;
        sig_asked[sig] = 1;
        if (h == (long)SIG_IGN) __c4ix_sys(KS_SIGIGN, sig, 1, 0);
        // SIGCHLD ignored, or SA_NOCLDWAIT: the kernel releases a child
        // that ends, no zombie left (POSIX), which only it can do
        if (sig == SIGCHLD) __c4ix_sys(KS_NOCLDWAIT, h == (long)SIG_IGN || (act->sa_flags & SA_NOCLDWAIT) != 0, 0, 0);
    }
    if (old) {
        old->sa_handler = (sighandler_t)oh;
        old->sa_flags = of;
        sigemptyset(&old->sa_mask);
    }
    return 0;
}

sighandler_t signal(int sig, sighandler_t h) {
    struct sigaction sa, old;
    sa.sa_handler = h;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    if (sigaction(sig, &sa, &old) < 0) return SIG_ERR;
    return old.sa_handler;
}

int sigprocmask(int how, sigset_t *set, sigset_t *old) {
    int i;
    if (old) { old->__bits[0] = sig_blocked[0]; old->__bits[1] = sig_blocked[1]; }
    if (!set) return 0;
    if (how != SIG_BLOCK && how != SIG_UNBLOCK && how != SIG_SETMASK) { errno = EINVAL; return -1; }
    i = 0;
    while (i < 2) {
        if (how == SIG_BLOCK) sig_blocked[i] = sig_blocked[i] | set->__bits[i];
        else if (how == SIG_UNBLOCK) sig_blocked[i] = sig_blocked[i] & ~set->__bits[i];
        else sig_blocked[i] = set->__bits[i];
        ++i;
    }
    // SIGKILL and SIGSTOP cannot be blocked
    sig_blocked[0] = sig_blocked[0] & ~((1 << (SIGKILL - 1)) | (1 << (SIGSTOP - 1)));
    sig_unpend();
    return 0;
}
int pthread_sigmask(int how, sigset_t *set, sigset_t *old) {
    if (sigprocmask(how, set, old) < 0) return errno;
    return 0;
}

// ---- sysinfo ----
//
// Linux's sysinfo(2), from /proc (vfs.c): /proc/uptime's seconds,
// /proc/loadavg's three loads (as fractions of 1 << SI_LOAD_SHIFT) and its
// count of tasks, /proc/meminfo's heap, use and swap, in KB (mem_unit
// 1024). Busybox's uptime asks it. 0, or -1 if /proc/uptime cannot be read.
static int si_read(char *path, char *buf, int n) {
    int fd, k;
    if ((fd = open(path, O_RDONLY)) < 0) return 0 - 1;
    k = read(fd, buf, n - 1);
    close(fd);
    if (k < 0) k = 0;
    buf[k] = 0;
    return k;
}
// the number at *P, its fraction in units of 1 << 16 if SCALE; P past it
static unsigned long si_num(char **pp, int scale) {
    char *p;
    unsigned long v, f, d;
    p = *pp;
    while (*p == ' ' || *p == '\t' || *p == '\n') ++p;
    v = 0;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); ++p; }
    f = 0; d = 1;
    if (*p == '.') { ++p; while (*p >= '0' && *p <= '9') { if (d < 100000) { f = f * 10 + (*p - '0'); d = d * 10; } ++p; } }
    *pp = p;
    if (scale) return (v << SI_LOAD_SHIFT) + (f << SI_LOAD_SHIFT) / d;
    return v;
}
// meminfo's value for KEY, 0 if none
static unsigned long si_key(char *b, char *key) {
    char *p, *q;
    int n;
    n = strlen(key);
    p = b;
    while (*p) {
        if (!strncmp(p, key, n) && p[n] == ' ') { q = p + n; return si_num(&q, 0); }
        while (*p && *p != '\n') ++p;
        if (*p) ++p;
    }
    return 0;
}
int sysinfo(struct sysinfo *info) {
    char b[1024];
    char *p;
    int k;
    memset(info, 0, sizeof(struct sysinfo));
    if (si_read("/proc/uptime", b, sizeof(b)) < 0) { errno = ENOSYS; return -1; }
    p = b;
    info->uptime = (long)si_num(&p, 0);
    if (si_read("/proc/loadavg", b, sizeof(b)) > 0) {
        p = b;
        k = 0;
        while (k < 3) { info->loads[k] = si_num(&p, 1); ++k; }
        while (*p == ' ') ++p;
        while (*p && *p != '/') ++p;
        if (*p == '/') { ++p; info->procs = (unsigned short)si_num(&p, 0); }
    }
    if (si_read("/proc/meminfo", b, sizeof(b)) > 0) {
        info->totalram = si_key(b, "heap");
        info->freeram = info->totalram - si_key(b, "used");
        info->totalswap = si_key(b, "swap");
        info->freeswap = si_key(b, "swapfree");
    }
    info->mem_unit = 1024;
    return 0;
}

// ---- getpass ----
//
// A password typed unseen: PROMPT on stderr, then a line read from fd 0
// with ECHO off and ICANON kept (the terminal's lines not echoed, termios
// below), the echo back after it, and a newline for the Enter nobody saw.
// At most 127 characters are kept, without the newline, in a buffer the
// next call reuses. 0 at end of input, or when a signal cut the read
// short (a SIGINT handler without SA_RESTART), with nothing typed.
char *getpass(char *prompt) {
    static char pw[128];
    struct termios old, t;
    int n, r, tty;
    char c;
    tty = tcgetattr(0, &old) == 0;
    write(2, prompt, strlen(prompt));
    if (tty) {
        memcpy((char *)&t, (char *)&old, sizeof(struct termios));
        t.c_lflag = t.c_lflag & ~(ECHO | ECHOE | ECHOK | ECHONL);
        tcsetattr(0, TCSAFLUSH, &t);
    }
    n = 0;
    while ((r = read(0, &c, 1)) == 1 && c != 10 && c != 13) {
        if (n < 127) { pw[n] = c; ++n; }
    }
    pw[n] = 0;
    if (tty) { tcsetattr(0, TCSAFLUSH, &old); write(2, "\n", 1); }
    if (r <= 0 && !n) return 0;
    return pw;
}

// Until a handler has run. The kernel runs it in a sleep, and may then
// sleep the rest; so the sleeps are short ones.
int pause() {
    int n;
    n = sig_count;
    while (sig_count == n) umsleep(10);
    errno = EINTR;
    return -1;
}
int sigpending(sigset_t *set) { set->__bits[0] = sig_pend[0]; set->__bits[1] = sig_pend[1]; return 0; }
// One of SET's signals, blocked as POSIX has the caller do: it waits in
// sig_pend, and is taken from there, its handler not run (L7: psql's
// \watch, libpq's SIGPIPE). The lowest waiting, taken by compare-and-swap,
// as the trampoline may add another meanwhile; short sleeps until one is.
int sigwait(sigset_t *set, int *sig) {
    int w, b, old;
    if (!set || !sig) return EINVAL;
    for (;;) {
        w = 0;
        while (w < 2) {
            old = sig_pend[w];
            b = 0;
            while (b < 32 && !((old & set->__bits[w]) & (1 << b))) ++b;
            if (b < 32) {
                if (__c4_cas((int) &sig_pend[w], old, old & ~(1 << b)) == old) { *sig = w * 32 + b + 1; return 0; }
                continue;
            }
            ++w;
        }
        umsleep(10);
    }
}
int sigsuspend(sigset_t *mask) {
    sigset_t old;
    int n;
    n = sig_count;
    sigprocmask(SIG_SETMASK, mask, &old);
    while (sig_count == n) umsleep(10);
    sigprocmask(SIG_SETMASK, &old, 0);
    errno = EINTR;
    return -1;
}

// A signal that MASK lets in, waiting since it was blocked, has its handler run
// as the mask is set: that is the interruption (EINTR), and nothing is waited for
int pselect(int n, fd_set *rd, fd_set *wr, fd_set *ex, struct timespec *ts, sigset_t *mask) {
    struct timeval tv;
    sigset_t old;
    int r, e;
    if (ts) { tv.tv_sec = ts->tv_sec; tv.tv_usec = (ts->tv_nsec + 999) / 1000; }
    if (!mask) return select(n, rd, wr, ex, ts ? &tv : 0);
    __libc_eintr();
    sigprocmask(SIG_SETMASK, mask, &old);
    if (__libc_eintr()) { r = -1; e = EINTR; }
    else { r = select(n, rd, wr, ex, ts ? &tv : 0); e = errno; }
    sigprocmask(SIG_SETMASK, &old, 0);
    if (r < 0) errno = e;
    return r;
}

int killpg(int pg, int sig) {
    if (pg < 0) { errno = EINVAL; return -1; }
    return kill(-pg, sig);
}
int kill(int pid, int sig) {
    int r;
    if (sig < 0 || sig >= NSIG) { errno = EINVAL; return -1; }
    // the kernel's errno: ESRCH, or EPERM for a task not ours (plan-users' U3)
    if ((r = __c4ix_sys(KS_KILL, pid, sig, 0)) < 0) { errno = 0 - r; return -1; }
    return 0;
}
int raise(int sig) { return kill(getpid(), sig); }

// The parent's id, from the task list. A task whose parent has ended (gone,
// or a zombie: it has exited) is the kernel's, task 1, which reaps it
// (task_reap_orphans), as a Unix orphan is init's: 1, as POSIX has it
// (perl's t/op/getppid.t); so too one started with none (init's, -1)
enum { TI_ZOMBIE = 3 };              // c4ix.h's TS_ZOMBIE, a record's out[2]
int getppid() {
    long out[64];
    int i, me, p, alive;
    me = getpid();
    p = 0 - 1;
    i = 0;
    while (__c4ix_sys(KS_TASKINFO, i, (long)out, 0) > 0) {
        if (out[0] == me) { p = (int)out[1]; break; }
        ++i;
    }
    if (p <= 0) return p == 0 ? 0 : 1;
    alive = 0;
    i = 0;
    while (__c4ix_sys(KS_TASKINFO, i, (long)out, 0) > 0) {
        if (out[0] == p) { alive = out[2] != TI_ZOMBIE; break; }
        ++i;
    }
    return alive ? p : 1;
}

// ---- alarm and setitimer: the kernel's SYS_ALARM, in milliseconds ----

static int tv_ms(struct timeval *tv) {
    if (tv->tv_sec < 0 || tv->tv_usec < 0) return 0;
    return tv->tv_sec * 1000 + (tv->tv_usec + 999) / 1000;
}
static void ms_tv(int ms, struct timeval *tv) {
    tv->tv_sec = ms / 1000;
    tv->tv_usec = ms % 1000 * 1000;
}

unsigned int alarm(unsigned int s) {
    int left;
    left = __c4ix_sys(KS_ALARM, s * 1000, 0, 0);
    return (left + 999) / 1000;
}

int setitimer(int which, struct itimerval *nv, struct itimerval *ov) {
    long o[2];
    if (which != ITIMER_REAL) { errno = EINVAL; return -1; }
    __c4ix_sys(KS_ALARM, nv ? tv_ms(&nv->it_value) : -1, nv ? tv_ms(&nv->it_interval) : 0, (long)o);
    if (ov) { ms_tv(o[0], &ov->it_value); ms_tv(o[1], &ov->it_interval); }
    return 0;
}
int getitimer(int which, struct itimerval *cur) {
    long o[2];
    if (which != ITIMER_REAL) { errno = EINVAL; return -1; }
    __c4ix_sys(KS_ALARM, -1, 0, (long)o);
    ms_tv(o[0], &cur->it_value);
    ms_tv(o[1], &cur->it_interval);
    return 0;
}

int nanosleep(struct timespec *req, struct timespec *rem) {
    if (req->tv_sec < 0 || req->tv_nsec < 0 || req->tv_nsec > 999999999) { errno = EINVAL; return -1; }
    umsleep(req->tv_sec * 1000 + (req->tv_nsec + 999999) / 1000000);
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    return 0;
}

// The machine has no clock to set
// the date set (the kernel's SYS_CLOCK 2: date -s, sntp): CLOCK_REALTIME only
int clock_settime(clockid_t id, struct timespec *tp) {
    long ts[2];
    if ((id != CLOCK_REALTIME) || !tp || tp->tv_nsec < 0 || tp->tv_nsec > 999999999) { errno = EINVAL; return -1; }
    ts[0] = (long)tp->tv_sec; ts[1] = (long)tp->tv_nsec;
    if (__c4ix_sys(279, 2, (long)ts, 0) < 0) { errno = geteuid() ? EPERM : EINVAL; return -1; }   // root's (U3)
    return 0;
}
int settimeofday(struct timeval *tv, struct timezone *tz) {
    struct timespec ts;
    if (!tv) return 0;
    ts.tv_sec = tv->tv_sec; ts.tv_nsec = tv->tv_usec * 1000;
    return clock_settime(CLOCK_REALTIME, &ts);
}
int stime(time_t *t) {
    struct timespec ts;
    if (!t) { errno = EFAULT; return -1; }
    ts.tv_sec = *t; ts.tv_nsec = 0;
    return clock_settime(CLOCK_REALTIME, &ts);
}

// ---- terminals: pseudo-terminals, and the kernel's termios on them ----
//
// A pty's slave keeps its termios in the kernel (SYS_TTY, console.c's
// "terminals"; docs/c4ix-ssh.md): tcgetattr and tcsetattr read and set it
// there, as TCGETS and TCSETS, and its line discipline acts on it. The
// console and the desktop's Terminal keep theirs as before (above).
enum { KS_TTY = 281 };
enum { KT_ISTTY = 0, KT_GETATTR = 1, KT_SETATTR = 2, KT_GETWINSZ = 3, KT_SETWINSZ = 4, KT_PTN = 5,
       KT_LOCK = 6, KT_SCTTY = 7, KT_NOTTY = 8, KT_GETPGRP = 9, KT_SETPGRP = 10, KT_GETSID = 11,
       KT_FLUSH = 12, KT_SETSID = 13, KT_SETPGID = 14, KT_PGID = 15, KT_SID = 16, KT_WORDS = 38 };

// 1 a pty's slave, 2 its master, 0 neither (isatty asks, below)
int __libc_ptykind(int fd) { int r; r = __c4ix_sys(KS_TTY, KT_ISTTY, fd, 0); return r > 0 ? r : 0; }
#define pty_kind __libc_ptykind

// isatty: a terminal is what has a terminal's size (SYS_WINSZ's 0) -- the
// console, and a desktop Terminal's pipes, which it sizes before what runs
// there starts (term.c, start) -- or a pty's slave or master. A file,
// /dev/null, a socket, a shell's pipe: 0 and ENOTTY, as on Linux; EBADF
// where there is no fd. sh's test -t asks the same (sh.c). Every kernel
// since 2026-12-09 answers both calls.
enum { KS_WINSZ = 280 };
int isatty(int fd) {
    long st[ST_WORDS];
    if (fd >= 0 && (pty_kind(fd) > 0 || __c4ix_sys(KS_WINSZ, 0, fd, 0) >= 0)) return 1;
    errno = fd >= 0 && ufstat(fd, st, ST_WORDS) >= 0 ? ENOTTY : EBADF;
    return 0;
}

static void tw_put(long *w, struct termios *t) {
    int k;
    w[0] = t->c_iflag; w[1] = t->c_oflag; w[2] = t->c_cflag; w[3] = t->c_lflag;
    w[4] = t->c_ispeed; w[5] = t->c_ospeed;
    k = 0;
    while (k < NCCS) { w[6 + k] = t->c_cc[k]; ++k; }
}
static void tw_get(long *w, struct termios *t) {
    int k;
    t->c_iflag = w[0]; t->c_oflag = w[1]; t->c_cflag = w[2]; t->c_lflag = w[3];
    t->c_ispeed = w[4]; t->c_ospeed = w[5];
    t->c_line = 0;
    k = 0;
    while (k < NCCS) { t->c_cc[k] = w[6 + k]; ++k; }
}

static int pty_getattr(int fd, struct termios *t) {
    long w[KT_WORDS];
    if (__c4ix_sys(KS_TTY, KT_GETATTR, fd, (long)w) < 0) { errno = ENOTTY; return -1; }
    tw_get(w, t);
    return 0;
}
static int pty_setattr(int fd, int how, struct termios *t) {
    long w[KT_WORDS];
    tw_put(w, t);
    if (how == TCSAFLUSH) __c4ix_sys(KS_TTY, KT_FLUSH, fd, TCIFLUSH);
    if (__c4ix_sys(KS_TTY, KT_SETATTR, fd, (long)w) < 0) { errno = ENOTTY; return -1; }
    return 0;
}

// Unix98's: /dev/ptmx makes a pair; its slave is locked until unlockpt
int posix_openpt(int flags) { return open("/dev/ptmx", flags); }
int grantpt(int fd) {
    if (pty_kind(fd) != 2) { errno = EINVAL; return -1; }
    return 0;      // no users: the slave is root's already
}
int unlockpt(int fd) {
    if (pty_kind(fd) != 2 || __c4ix_sys(KS_TTY, KT_LOCK, fd, 0) < 0) { errno = EINVAL; return -1; }
    return 0;
}
int ptsname_r(int fd, char *buf, int n) {
    char t[24];
    int k;
    if (pty_kind(fd) != 2 || (k = __c4ix_sys(KS_TTY, KT_PTN, fd, 0)) < 0) return ENOTTY;
    sprintf(t, "/dev/pts/%d", k);
    if (strlen(t) + 1 > n) return ERANGE;
    strcpy(buf, t);
    return 0;
}
char *ptsname(int fd) {
    static char name[24];
    int e;
    if ((e = ptsname_r(fd, name, 24))) { errno = e; return 0; }
    return name;
}

// a pair, opened, its slave set as T and W say where they are given; NAME
// (if given) its slave's path
int openpty(int *am, int *as, char *name, struct termios *t, struct winsize *w) {
    char path[24];
    int m, s;
    if ((m = posix_openpt(O_RDWR | O_NOCTTY)) < 0) return -1;
    if (grantpt(m) < 0 || unlockpt(m) < 0 || ptsname_r(m, path, 24) || (s = open(path, O_RDWR | O_NOCTTY)) < 0) {
        close(m);
        errno = ENOENT;
        return -1;
    }
    if (t) pty_setattr(s, TCSANOW, t);
    if (w) ioctl(s, TIOCSWINSZ, w);
    if (name) strcpy(name, path);
    *am = m;
    *as = s;
    return 0;
}

// FD as the caller's terminal, in a session of its own: its standard input, output and error
int login_tty(int fd) {
    setsid();
    if (__c4ix_sys(KS_TTY, KT_SCTTY, fd, 0) < 0) { errno = ENOTTY; return -1; }
    dup2(fd, 0);
    dup2(fd, 1);
    dup2(fd, 2);
    if (fd > 2) close(fd);
    return 0;
}

// fork, the child on a new pair's slave (fork wants the MMU)
int forkpty(int *am, char *name, struct termios *t, struct winsize *w) {
    int m, s, pid;
    if (openpty(&m, &s, name, t, w) < 0) return -1;
    if ((pid = fork()) < 0) { close(m); close(s); return -1; }
    if (pid == 0) {
        close(m);
        if (login_tty(s) < 0) _exit(1);
        return 0;
    }
    close(s);
    *am = m;
    return pid;
}

int tcgetpgrp(int fd) {
    int r;
    if ((r = __c4ix_sys(KS_TTY, KT_GETPGRP, fd, 0)) < 0) { errno = ENOTTY; return -1; }
    return r;
}
int tcsetpgrp(int fd, int pg) {
    if (__c4ix_sys(KS_TTY, KT_SETPGRP, fd, pg) < 0) { errno = pty_kind(fd) ? EPERM : ENOTTY; return -1; }
    return 0;
}
int tcgetsid(int fd) {
    int r;
    if ((r = __c4ix_sys(KS_TTY, KT_GETSID, fd, 0)) < 0) { errno = ENOTTY; return -1; }
    return r;
}

// ioctl's terminal requests on a pty (net.c's ioctl asks here first): -2
// where FD is no pty, or REQ none of these
int __libc_tty_ioctl(int fd, int req, int *arg) {
    struct winsize *ws;
    int r;
    if (!pty_kind(fd)) return 0 - 2;
    if (req == TCGETS) return pty_getattr(fd, (struct termios *)arg);
    if (req == TCSETS) return pty_setattr(fd, TCSANOW, (struct termios *)arg);
    if (req == TCSETSW) return pty_setattr(fd, TCSADRAIN, (struct termios *)arg);
    if (req == TCSETSF) return pty_setattr(fd, TCSAFLUSH, (struct termios *)arg);
    if (req == TCFLSH) return tcflush(fd, (int)arg);
    if (req == TIOCGWINSZ) {
        r = __c4ix_sys(KS_TTY, KT_GETWINSZ, fd, 0);
        ws = (struct winsize *)arg;
        ws->ws_row = (r >> 16) & 65535;
        ws->ws_col = r & 65535;
        ws->ws_xpixel = 0;
        ws->ws_ypixel = 0;
        return 0;
    }
    if (req == TIOCSWINSZ) {
        ws = (struct winsize *)arg;
        __c4ix_sys(KS_TTY, KT_SETWINSZ, fd, ((ws->ws_row & 65535) << 16) | (ws->ws_col & 65535));
        return 0;
    }
    if (req == TIOCSCTTY) {
        if (__c4ix_sys(KS_TTY, KT_SCTTY, fd, 0) < 0) { errno = EPERM; return -1; }
        return 0;
    }
    if (req == TIOCNOTTY) {
        if (__c4ix_sys(KS_TTY, KT_NOTTY, fd, 0) < 0) { errno = ENOTTY; return -1; }
        return 0;
    }
    if (req == TIOCGPGRP) {
        if ((r = tcgetpgrp(fd)) < 0) return -1;
        *arg = r;
        return 0;
    }
    if (req == TIOCSPGRP) return tcsetpgrp(fd, *arg);
    if (req == TIOCGSID) {
        if ((r = tcgetsid(fd)) < 0) return -1;
        *arg = r;
        return 0;
    }
    if (req == TIOCGPTN) {
        if (pty_kind(fd) != 2) { errno = ENOTTY; return -1; }
        *arg = __c4ix_sys(KS_TTY, KT_PTN, fd, 0);
        return 0;
    }
    if (req == TIOCSPTLCK) {
        if (pty_kind(fd) != 2) { errno = ENOTTY; return -1; }
        __c4ix_sys(KS_TTY, KT_LOCK, fd, *arg != 0);
        return 0;
    }
    return 0 - 2;
}

// ---- termios: the console's raw mode ----
//
// (A pty's termios is the kernel's, above: these ask there first.)
//
// The console has three modes: lines, edited and echoed (c); lines,
// edited and not echoed (n: a password); and raw keys, not echoed (r), with
// Ctrl-C a key like any other and not an interrupt (k: ISIG off). A
// program asks for one by writing ESC _ T mode ESC \ to it (console.c,
// and the desktop's Terminal), as top does. ICANON and ECHO say which:
// without ICANON, r, or k without ISIG too; with it and without ECHO, n. The terminal keeps its
// mode, and gives it back to c when the program that asked ends. The rest
// of what tcsetattr is given is kept, so tcgetattr says it back, and does
// nothing.
static struct termios tio;
static int tio_made;

static void tio_init() {
    if (tio_made) return;
    tio_made = 1;
    tio.c_iflag = ICRNL | IXON;
    tio.c_oflag = OPOST | ONLCR;
    tio.c_cflag = CS8 | CREAD | B38400;
    tio.c_lflag = ISIG | ICANON | ECHO | ECHOE | ECHOK | IEXTEN;
    tio.c_cc[VINTR] = 3;
    tio.c_cc[VQUIT] = 28;
    tio.c_cc[VERASE] = 127;
    tio.c_cc[VKILL] = 21;
    tio.c_cc[VEOF] = 4;
    tio.c_cc[VMIN] = 1;
    tio.c_cc[VTIME] = 0;
    tio.c_ispeed = B38400;
    tio.c_ospeed = B38400;
}

int tcgetattr(int fd, struct termios *t) {
    if (pty_kind(fd)) return pty_getattr(fd, t);
    if (!isatty(fd)) { errno = ENOTTY; return -1; }
    tio_init();
    memcpy((char *)t, (char *)&tio, sizeof(struct termios));
    return 0;
}

// What the console or a Terminal gave a program that has its keys raw, as
// c_iflag says: ICRNL (Enter, which comes as CR, as an xterm sends it, is
// NL), INLCR and IGNCR. Lines (ICANON) come as the terminal made them, with
// NL; a pty's input is the kernel's. neatvi keeps ICRNL and waits for NL.
int __libc_tty_in(int fd, char *buf, int n) {
    int i, k, c;
    if (!tio_made || (tio.c_lflag & ICANON) || !(tio.c_iflag & (ICRNL | INLCR | IGNCR))) return n;
    if (fd < 0 || fd > 2 || pty_kind(fd)) return n;
    k = 0;
    for (i = 0; i < n; i++) {
        c = buf[i] & 255;
        if (c == 13) {
            if (tio.c_iflag & IGNCR) continue;
            if (tio.c_iflag & ICRNL) c = 10;
        } else if (c == 10 && (tio.c_iflag & INLCR)) c = 13;
        buf[k++] = c;
    }
    return k;
}

// c, n, r or k, for the c_lflag L
static int tio_mode(tcflag_t l) {
    if (!(l & ICANON)) return (l & ISIG) ? 'r' : 'k';
    return (l & ECHO) ? 'c' : 'n';
}

int tcsetattr(int fd, int how, struct termios *t) {
    char b[12];
    int was, n;
    if (pty_kind(fd)) return pty_setattr(fd, how, t);
    if (!isatty(fd)) { errno = ENOTTY; return -1; }
    tio_init();
    was = tio_mode(tio.c_lflag);
    memcpy((char *)&tio, (char *)t, sizeof(struct termios));
    if (was != tio_mode(tio.c_lflag)) {
        b[0] = 27; b[1] = '_'; b[2] = 'T'; b[3] = tio_mode(tio.c_lflag); b[4] = 27; b[5] = 92;
        n = 6;
        if (b[3] == 'k') {
            // r first: a kernel or Terminal from before k gives its raw keys, and passes k over
            memcpy(b + 6, b, 6);
            b[3] = 'r';
            n = 12;
        }
        // the console reads its modes from what is written to it, and the
        // desktop Terminal from its program's output: fd 0's to stdout, and
        // so another fd's that cannot be written (a dup of the Terminal's
        // keys, which less reads them from)
        if (!fd || write(fd, b, n) < 0) write(1, b, n);
    }
    return 0;
}

void cfmakeraw(struct termios *t) {
    t->c_iflag = t->c_iflag & ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    t->c_oflag = t->c_oflag & ~OPOST;
    t->c_lflag = t->c_lflag & ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t->c_cflag = (t->c_cflag & ~(CSIZE | PARENB)) | CS8;
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}
speed_t cfgetispeed(struct termios *t) { return t->c_ispeed; }
speed_t cfgetospeed(struct termios *t) { return t->c_ospeed; }
int cfsetispeed(struct termios *t, speed_t s) { t->c_ispeed = s; return 0; }
int cfsetospeed(struct termios *t, speed_t s) { t->c_ospeed = s; return 0; }
int tcflush(int fd, int q) {
    if (pty_kind(fd)) return __c4ix_sys(KS_TTY, KT_FLUSH, fd, q) < 0 ? -1 : 0;
    return isatty(fd) ? 0 : -1;
}
int tcdrain(int fd) { return isatty(fd) ? 0 : -1; }
int tcflow(int fd, int action) {
    if (action < TCOOFF || action > TCION) { errno = EINVAL; return -1; }
    return isatty(fd) ? 0 : -1;
}
int tcsendbreak(int fd, int duration) { return isatty(fd) ? 0 : -1; }
// ctermid: the controlling terminal by the name POSIX allows for it
char *ctermid(char *s) {
    static char b[L_ctermid];
    if (!s) s = b;
    strcpy(s, "/dev/tty");
    return s;
}

int ttyname_r(int fd, char *buf, int n) {
    char t[24];
    int k;
    // a pty's slave is /dev/pts/N, its master /dev/ptmx
    if ((k = pty_kind(fd))) {
        if (k == 2) strcpy(t, "/dev/ptmx");
        else sprintf(t, "/dev/pts/%d", __c4ix_sys(KS_TTY, KT_PTN, fd, 0));
        if (strlen(t) + 1 > n) return ERANGE;
        strcpy(buf, t);
        return 0;
    }
    if (!isatty(fd)) return ENOTTY;
    if (n < 9) return ERANGE;
    strcpy(buf, "/dev/tty");
    return 0;
}
char *ttyname(int fd) {
    static char name[16];
    int e;
    if ((e = ttyname_r(fd, name, 16))) { errno = e; return 0; }
    return name;
}

// ---- processes ----

// FILE along $PATH, as the shell finds it: EACCES, not ENOENT, where one
// was there that is not ours to run
int execvp(char *file, char **argv) {
    char path[PATH_MAX];
    char *p, *e;
    int n, no;
    no = ENOENT;
    if (strchr(file, '/')) return execv(file, argv);
    if (!(p = getenv("PATH"))) p = "/bin:/usr/bin";
    while (1) {
        e = strchrnul(p, ':');
        n = e - p;
        if (n + 2 + strlen(file) < PATH_MAX) {
            memcpy(path, p, n);
            if (n) { path[n] = '/'; ++n; }
            strcpy(path + n, file);
            execv(path, argv);       // back only if it failed
            if (errno == EACCES) no = EACCES;
        }
        if (!*e) break;
        p = e + 1;
    }
    errno = no;
    return -1;
}

// The arguments as a list, up to a 0 (nano, mc): made an argv here, on the
// stack, since a vfork child's memory is its parent's. execle's environment
// comes after the 0.
enum { EXECL_MAX = 256 };
static int execl_argv(char **argv, char *arg0, va_list *ap) {
    int n;
    argv[0] = arg0;
    n = 0;
    while (argv[n]) {
        ++n;
        if (n == EXECL_MAX) { errno = E2BIG; return -1; }
        argv[n] = va_arg(*ap, char *);
    }
    return n;
}
int execl(char *path, char *arg0, ...) {
    va_list ap;
    va_list walk;
    char *argv[EXECL_MAX];
    va_start(ap, arg0);
    walk = ap;
    if (execl_argv(argv, arg0, &walk) >= 0) execv(path, argv);
    va_end(ap);
    return -1;
}
int execlp(char *file, char *arg0, ...) {
    va_list ap;
    va_list walk;
    char *argv[EXECL_MAX];
    va_start(ap, arg0);
    walk = ap;
    if (execl_argv(argv, arg0, &walk) >= 0) execvp(file, argv);
    va_end(ap);
    return -1;
}
int execle(char *path, char *arg0, ...) {
    va_list ap;
    va_list walk;
    char *argv[EXECL_MAX];
    va_start(ap, arg0);
    walk = ap;
    if (execl_argv(argv, arg0, &walk) >= 0) execve(path, argv, va_arg(walk, char **));
    va_end(ap);
    return -1;
}

// Sessions and process groups are the kernel's (SYS_TTY, console.c's
// "terminals"): a task's are its parent's until setsid or setpgid, and
// one that never had one is its own group.
int setsid() {
    int r;
    if ((r = __c4ix_sys(KS_TTY, KT_SETSID, 0, 0)) < 0) { errno = EPERM; return -1; }
    return r;
}
int getsid(int pid) {
    int r;
    if ((r = __c4ix_sys(KS_TTY, KT_SID, pid, 0)) < 0) { errno = ESRCH; return -1; }
    return r;
}
int setpgid(int pid, int pg) {
    if (pid < 0 || pg < 0) { errno = EINVAL; return -1; }
    if (__c4ix_sys(KS_TTY, KT_SETPGID, pid, pg) < 0) { errno = EPERM; return -1; }
    return 0;
}
int getpgrp() { return __c4ix_sys(KS_TTY, KT_PGID, 0, 0); }
int getpgid(int pid) {
    int r;
    if ((r = __c4ix_sys(KS_TTY, KT_PGID, pid, 0)) < 0) { errno = ESRCH; return -1; }
    return r;
}
// Who the task is: the kernel's ids (SYS_CRED, plan-users.md U1), a
// child's its parent's. Root is an effective user id of 0.
enum { KS_CRED = 300, KC_ID = 0, KC_GET = 1, KC_SETRESUID = 2, KC_SETRESGID = 3, KC_GETGROUPS = 4,
       KC_SETGROUPS = 5, KC_SEAT = 6, KC_NGROUPS = 32 };
int getuid() { return __c4ix_sys(KS_CRED, KC_ID, 0, 0); }
int geteuid() { return __c4ix_sys(KS_CRED, KC_ID, 1, 0); }
int getgid() { return __c4ix_sys(KS_CRED, KC_ID, 3, 0); }
int getegid() { return __c4ix_sys(KS_CRED, KC_ID, 4, 0); }
// the MMU's page (c4ix.h MMU_PAGE), for what sizes buffers by it (Busybox's
// libbb, on an arch it knows no fixed page size for)
int getpagesize() { return 4096; }
int sched_yield() { __c4ix_sys(KS_YIELD, 0, 0, 0); return 0; }       // sched.h

// the login's name: $LOGNAME (login and sshd set it), else the user's
// own (users.c: root's, as everyone is)
char *getlogin() {
    char *s;
    struct passwd *pw;
    if ((s = getenv("LOGNAME")) && *s) return s;
    if ((pw = getpwuid(getuid()))) return pw->pw_name;
    errno = ENXIO;
    return 0;
}
// ... into BUF, of N bytes (Busybox's logname): 0, or the errno
int getlogin_r(char *buf, size_t n) {
    char *s;
    if (!(s = getlogin())) return errno;
    if (strlen(s) >= n) return ERANGE;
    strcpy(buf, s);
    return 0;
}

// ---- the system's limits ----
static long ncpus() {
    long out[64];
    // task slot 0 is there whenever this runs; its record says the machine's processors
    if (__c4ix_sys(KS_TASKINFO, 0, (long)out, 0) > 0 && out[21] > 0) return out[21];
    return 1;
}
// The processors a task may run on (sched.h; Busybox's nproc): all of the
// machine's, the first N bits of MASK, its other SIZE bytes 0. C4IX
// keeps no affinity a program sets. 0, or -1 (EINVAL: too small for them)
int sched_getaffinity(int pid, size_t size, void *mask) {
    unsigned char *m;
    long k, i;
    k = ncpus();
    if (size * 8 < k) { errno = EINVAL; return 0 - 1; }
    m = (unsigned char *)mask;
    memset(m, 0, size);
    i = 0;
    while (i < k) { m[i / 8] = m[i / 8] | (1 << (i % 8)); ++i; }
    return 0;
}
long sysconf(int name) {
    switch (name) {
    case _SC_ARG_MAX: return 131072;
    case _SC_CHILD_MAX: return -1;          // no limit but memory
    case _SC_CLK_TCK: return 100;
    case _SC_NGROUPS_MAX: return 32;
    case _SC_OPEN_MAX: return 64;           // the kernel's FD_MAX
    case _SC_STREAM_MAX: return 64;
    case _SC_VERSION: return 200809;
    case _SC_PAGESIZE: return 4096;
    case _SC_LINE_MAX: return 2048;
    case _SC_RE_DUP_MAX: return RE_DUP_MAX;
    case _SC_IOV_MAX: return IOV_MAX;
    case _SC_GETGR_R_SIZE_MAX: return 512;  // users.c's line
    case _SC_GETPW_R_SIZE_MAX: return 512;
    case _SC_LOGIN_NAME_MAX: return 256;
    case _SC_TTY_NAME_MAX: return 32;
    case _SC_NPROCESSORS_CONF: return ncpus();
    case _SC_NPROCESSORS_ONLN: return ncpus();
    case _SC_HOST_NAME_MAX: return 64;
    }
    errno = EINVAL;
    return -1;
}
size_t confstr(int name, char *buf, size_t len) {
    char *s = "/bin:/usr/bin";
    size_t n;
    if (name != _CS_PATH) { errno = EINVAL; return 0; }
    n = strlen(s) + 1;
    if (buf && len) {
        if (len > n) len = n;
        memcpy(buf, s, len - 1);
        buf[len - 1] = 0;
    }
    return n;
}
static long path_limit(int name) {
    switch (name) {
    case _PC_MAX_CANON: return 255;
    case _PC_MAX_INPUT: return 255;
    case _PC_NAME_MAX: return NAME_MAX;
    case _PC_PATH_MAX: return PATH_MAX;
    case _PC_PIPE_BUF: return 4096;
    case _PC_CHOWN_RESTRICTED: return 1;
    case _PC_NO_TRUNC: return 1;
    case _PC_VDISABLE: return 0;
    }
    errno = EINVAL;
    return -1;
}
long pathconf(char *path, int name) {
    struct stat st;
    if (stat(path, &st) < 0) { errno = ENOENT; return -1; }
    return path_limit(name);
}
long fpathconf(int fd, int name) {
    struct stat st;
    if (fstat(fd, &st) < 0) { errno = EBADF; return -1; }
    return path_limit(name);
}
// The ids changed (SYS_CRED): the kernel allows root (effective id 0) any,
// and anyone else only ids it already has as real, effective or saved
static int cred_fail(int r) {
    errno = r == 0 - 22 ? EINVAL : EPERM;
    return -1;
}
static int cred_set(int op, int r, int e, int s) {
    long w[3];
    int k;
    w[0] = r; w[1] = e; w[2] = s;
    if ((k = __c4ix_sys(KS_CRED, op, (long)w, 0)) < 0) return cred_fail(k);
    return 0;
}
static void cred_get(long *w) { __c4ix_sys(KS_CRED, KC_GET, (long)w, 0); }
int setresuid(uid_t r, uid_t e, uid_t s) { return cred_set(KC_SETRESUID, r, e, s); }
int setresgid(gid_t r, gid_t e, gid_t s) { return cred_set(KC_SETRESGID, r, e, s); }
// The seat (plan-users.md U7): whose the display, sound card and raw keys
// are.  getseat() reads it; setseat() sets it and is root only, as login
// does to the user it logs in on the console, and init does to root again
// when that session ends.
int getseat(void) { return __c4ix_sys(KS_CRED, KC_SEAT, 0 - 1, 0); }
int setseat(int uid) {
    int k = __c4ix_sys(KS_CRED, KC_SEAT, uid, 0);
    return k < 0 ? cred_fail(k) : 0;
}
int getresuid(uid_t *r, uid_t *e, uid_t *s) {
    long w[6];
    cred_get(w);
    *r = w[0]; *e = w[1]; *s = w[2];
    return 0;
}
int getresgid(gid_t *r, gid_t *e, gid_t *s) {
    long w[6];
    cred_get(w);
    *r = w[3]; *e = w[4]; *s = w[5];
    return 0;
}
// POSIX's setuid: root sets all three; anyone else the effective id, to its
// real or saved one. setgid the same, root being the effective user id 0
static int set_id(int op, int id) {
    long w[6];
    if (id < 0) { errno = EINVAL; return -1; }
    cred_get(w);
    if (w[1] == 0) return cred_set(op, id, id, id);
    return cred_set(op, 0 - 1, id, 0 - 1);
}
int setuid(uid_t id) { return set_id(KC_SETRESUID, id); }
int setgid(gid_t id) { return set_id(KC_SETRESGID, id); }
int seteuid(uid_t id) {
    if (id < 0) { errno = EINVAL; return -1; }
    return cred_set(KC_SETRESUID, 0 - 1, id, 0 - 1);
}
int setegid(gid_t id) {
    if (id < 0) { errno = EINVAL; return -1; }
    return cred_set(KC_SETRESGID, 0 - 1, id, 0 - 1);
}
// setreuid and setregid as Linux has them: anyone may set the real id to its
// real or effective one, and the effective to its real, effective or saved;
// a real id set, or an effective one other than the old real, is saved too
static int set_re(int op, int base, int r, int e) {
    long w[6];
    int s;
    cred_get(w);
    if (w[1] != 0) {
        if (r != 0 - 1 && r != w[base] && r != w[base + 1]) { errno = EPERM; return -1; }
        if (e != 0 - 1 && e != w[base] && e != w[base + 1] && e != w[base + 2]) { errno = EPERM; return -1; }
    }
    s = 0 - 1;
    if (r != 0 - 1 || (e != 0 - 1 && e != w[base])) s = e != 0 - 1 ? e : w[base + 1];
    return cred_set(op, r, e, s);
}
int setreuid(uid_t r, uid_t e) { return set_re(KC_SETRESUID, 0, r, e); }
int setregid(gid_t r, gid_t e) { return set_re(KC_SETRESGID, 3, r, e); }
// the supplementary groups: root's to set
#ifdef __c4_lp64__
// (LP64, plan-lp64: the kernel reads N words, copied from the caller's ints;
// past KC_NGROUPS it says EINVAL, as for any program)
int setgroups(int n, int *list) {
    long w[KC_NGROUPS]; int k;
    if (n < 0) { errno = EINVAL; return -1; }
    k = 0;
    while (k < n && k < KC_NGROUPS) { w[k] = list[k]; ++k; }
    if ((k = __c4ix_sys(KS_CRED, KC_SETGROUPS, (long)w, n)) < 0) return cred_fail(k);
    return 0;
}
#else
int setgroups(int n, int *list) {
    int k;
    if (n < 0) { errno = EINVAL; return -1; }
    if ((k = __c4ix_sys(KS_CRED, KC_SETGROUPS, (long)list, n)) < 0) return cred_fail(k);
    return 0;
}
#endif
// USER's groups from /etc/group, GROUP first (getgrouplist), the first
// KC_NGROUPS of them if there are more
int initgroups(char *user, int group) {
    gid_t g[KC_NGROUPS];
    int n;
    n = KC_NGROUPS;
    if (getgrouplist(user, group, g, &n) < 0 || n > KC_NGROUPS) n = KC_NGROUPS;
    return setgroups(n, g);
}

// PATH the task's "/" (SYS_CHROOT): for it and what it starts. Its working
// directory stays where it was, as chroot(2) leaves it. Root's (EPERM)
int chroot(char *path) {
    struct stat st;
    if (stat(path, &st) < 0) { errno = ENOENT; return -1; }
    if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
    if (__c4ix_sys(KS_CHROOT, (long)path, 0, 0) < 0) { errno = EPERM; return -1; }
    return 0;
}
// the directory open as FD the working one (SYS_FCHDIR)
int fchdir(int fd) {
    struct stat s;
    if (fstat(fd, &s) < 0) { errno = EBADF; return -1; }
    if (!S_ISDIR(s.st_mode)) { errno = ENOTDIR; return -1; }
    if (__c4ix_sys(KS_FCHDIR, fd, 0, 0) < 0) { errno = EACCES; return -1; }   // no x for the caller (U2)
    return 0;
}
// PATH made a symbolic link to TARGET, a path that need not be there (the
// kernel's SYS_SYMLINK): EEXIST, ENOENT, ENOTDIR, ENOSPC, EROFS ...
int __c4ix_slash(char *p);          // unix.c: PATH ends in '/' (a directory, or nothing)
int __c4ix_slash_new(char *path);   // ... for a name to make: EEXIST or ENOENT
int symlink(char *target, char *path) {
    int r;
    if (!target || !path || !path[0] || !target[0]) { errno = ENOENT; return -1; }
    if (__c4ix_slash(path)) return __c4ix_slash_new(path);
    if ((r = usymlink(target, path)) < 0) { errno = 0 - r; return -1; }
    return 0;
}
// ... DIRFD's: the working directory's, or any for an absolute PATH
static char *at_path(int dirfd, char *path, char *buf);
int symlinkat(char *target, int dirfd, char *path) {
    char buf[PATH_MAX];
    if (!(path = at_path(dirfd, path, buf))) return -1;
    return symlink(target, path);
}

// The directory FD is open on, as a DIR that has FD from now on (dirent.h,
// unix.c). Its name is the kernel's, through the working directory
// (fchdir there, getcwd, and back): libc's opendir reads by name
DIR *fdopendir(int fd) {
    struct stat s;
    char path[PATH_MAX];
    int here, ok;
    DIR *d;
    if (fstat(fd, &s) < 0) { errno = EBADF; return 0; }
    if (!S_ISDIR(s.st_mode)) { errno = ENOTDIR; return 0; }
    if ((here = open(".", O_RDONLY | O_DIRECTORY)) < 0) return 0;
    ok = fchdir(fd) == 0 && getcwd(path, PATH_MAX) != 0;
    fchdir(here);
    close(here);
    if (!ok || !(d = opendir(path))) return 0;
    d->fd = fd;
    return d;
}

// a symbolic link's target, N bytes at most and no 0 after (the kernel's
// SYS_READLINK, which says -errno: EINVAL for what is no link); and
// /proc/self/exe and /proc/N/exe, which read as links to the program
ssize_t readlinkat(int dirfd, char *path, char *buf, int n) {
    char pb[PATH_MAX];
    if (!(path = at_path(dirfd, path, pb))) return -1;
    return readlink(path, buf, n);
}
ssize_t readlink(char *path, char *buf, int n) {
    struct stat st;
    int k;
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    // "LINK/" is what the link names, which is no link: EINVAL for a
    // directory, ENOTDIR for anything else (Linux's)
    if (__c4ix_slash(path)) {
        if (stat(path, &st) < 0) return -1;
        errno = S_ISDIR(st.st_mode) ? EINVAL : ENOTDIR;
        return -1;
    }
    if (n <= 0) { errno = EINVAL; return -1; }
    if ((k = __c4ix_sys(KS_READLINK, (long)path, (long)buf, n)) >= 0) return k;
    errno = k < -1 ? 0 - k : ENOENT;
    return -1;
}

// PATH from the root, every symbolic link followed and every . and ..
// gone, as the kernel walks it (SYS_REALPATH): ENOENT, ENOTDIR, ELOOP,
// ENAMETOOLONG. OUT, or a new block just big enough.
char *realpath(char *path, char *out) {
    char res[PATH_MAX];
    int k;
    if (!path) { errno = EINVAL; return 0; }
    if (!path[0]) { errno = ENOENT; return 0; }
    if ((k = urealpath(path, res, PATH_MAX)) < 0) { errno = k == 0 - ERANGE ? ENAMETOOLONG : 0 - k; return 0; }
    if (!out && !(out = malloc(k + 1))) { errno = ENOMEM; return 0; }
    memcpy(out, res, k + 1);
    return out;
}

// TMPL's XXXXXX (before SUFFIXLEN bytes) made a name nobody has, and that
// file made and opened, with FLAGS too; or that directory made (DIR)
static int tmp_seq;
static int tmp_make(char *tmpl, int suffixlen, int flags, int dir) {
    char *x, *digits;
    unsigned int v;
    int n, i, tries, fd;
    n = strlen(tmpl);
    if (suffixlen < 0 || n < 6 + suffixlen || strncmp(tmpl + n - suffixlen - 6, "XXXXXX", 6)) { errno = EINVAL; return -1; }
    x = tmpl + n - suffixlen - 6;
    digits = "abcdefghijklmnopqrstuvwxyz0123456789";
    tries = 0;
    while (tries < 100) {
        ++tmp_seq;
        v = getpid() * 7919 + tmp_seq * 104729 + time(0);
        i = 0;
        while (i < 6) { x[i] = digits[v % 36]; v = v / 36; ++i; }
        if (dir) fd = mkdir(tmpl, 448);
        else fd = open(tmpl, O_RDWR | O_CREAT | O_EXCL | flags, 384);
        if (fd >= 0) return fd;
        ++tries;
    }
    errno = EEXIST;
    return -1;
}
int mkstemps(char *tmpl, int suffixlen) { return tmp_make(tmpl, suffixlen, 0, 0); }
int mkstemp(char *tmpl) { return tmp_make(tmpl, 0, 0, 0); }
int mkostemp(char *tmpl, int flags) { return tmp_make(tmpl, 0, flags & (O_APPEND | O_CLOEXEC | O_NONBLOCK), 0); }
char *mkdtemp(char *tmpl) { return tmp_make(tmpl, 0, 0, 1) < 0 ? 0 : tmpl; }
// mktemp: only the name, as mkstemp would pick it, of nothing there now
// (racy by its nature; Busybox's mktemp -u, configure scripts); on failure
// TMPL is "" (errno EINVAL or EEXIST)
char *mktemp(char *tmpl) {
    struct stat st;
    char *x, *digits;
    unsigned int v;
    int n, i, tries;
    n = strlen(tmpl);
    if (n < 6 || strcmp(tmpl + n - 6, "XXXXXX")) { errno = EINVAL; tmpl[0] = 0; return tmpl; }
    x = tmpl + n - 6;
    digits = "abcdefghijklmnopqrstuvwxyz0123456789";
    tries = 0;
    while (tries < 100) {
        ++tmp_seq;
        v = getpid() * 7919 + tmp_seq * 104729 + time(0);
        i = 0;
        while (i < 6) { x[i] = digits[v % 36]; v = v / 36; ++i; }
        if (lstat(tmpl, &st) < 0) return tmpl;
        ++tries;
    }
    errno = EEXIST;
    tmpl[0] = 0;
    return tmpl;
}

// popen: CMD's shell, by vfork (so without the MMU too), and its end of the
// pipe its stdin or stdout. Ours is closed at exec, so that a later one's
// child does not hold it open: pclose's wait would never end. One a FILE, in
// a list
struct pfile { struct pfile *next; FILE *f; int pid; };
static struct pfile *pfiles;
FILE *popen(char *cmd, char *mode) {
    struct pfile *p;
    char *av[4];
    int fds[2], w;
    if (!cmd || (mode[0] != 'r' && mode[0] != 'w')) { errno = EINVAL; return 0; }
    w = mode[0] == 'w';
    if (!(p = (struct pfile *)malloc(sizeof *p))) return 0;
    if (pipe(fds) < 0) { free((char *)p); return 0; }
    if (!(p->f = fdopen(fds[w], w ? "w" : "r"))) { close(fds[0]); close(fds[1]); free((char *)p); return 0; }
    fcntl(fds[w], F_SETFD, FD_CLOEXEC);
    av[0] = "sh"; av[1] = "-c"; av[2] = cmd; av[3] = 0;
    fflush(0);
    if (!(p->pid = vfork())) {
        if (fds[!w] != !w) { dup2(fds[!w], !w); close(fds[!w]); }
        else fcntl(!w, F_SETFD, 0);
        execv("/bin/sh", av);
        _exit(127);
    }
    close(fds[!w]);
    if (p->pid < 0) { w = errno; fclose(p->f); free((char *)p); errno = w; return 0; }
    p->next = pfiles;
    pfiles = p;
    return p->f;
}
int pclose(FILE *f) {
    struct pfile **q, *p;
    int st, r;
    q = &pfiles;
    while (*q && (*q)->f != f) q = &(*q)->next;
    if (!(p = *q)) { errno = ECHILD; return -1; }
    *q = p->next;
    fclose(f);
    while ((r = waitpid(p->pid, &st, 0)) < 0 && errno == EINTR) { }
    free((char *)p);
    return r < 0 ? -1 : st;
}

// system: CMD run by /bin/sh -c, by vfork as popen, and its wait status
// (127 for its exit when sh could not be run); system(0): 1 when there is a
// /bin/sh to run. While it waits, SIGINT and SIGQUIT are ignored here, as
// POSIX has it -- set only once vfork has returned, when the child has
// exec'd, since until then it shares the handlers' table (and the child
// keeps the caller's). make runs every command of a rule by it
int system(char *cmd) {
    struct sigaction ign, oint, oquit;
    char *av[4];
    int pid, st, r, e;
    if (!cmd) return access("/bin/sh", X_OK) == 0;
    av[0] = "sh"; av[1] = "-c"; av[2] = cmd; av[3] = 0;
    fflush(0);
    if (!(pid = vfork())) {
        execv("/bin/sh", av);
        _exit(127);
    }
    if (pid < 0) return -1;
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    ign.sa_flags = 0;
    sigaction(SIGINT, &ign, &oint);
    sigaction(SIGQUIT, &ign, &oquit);
    while ((r = waitpid(pid, &st, 0)) < 0 && errno == EINTR) { }
    e = errno;
    sigaction(SIGINT, &oint, 0);
    sigaction(SIGQUIT, &oquit, 0);
    errno = e;
    return r < 0 ? -1 : st;
}

// a signal's name, glibc's words
char *strsignal(int sig) {
    static char other[32];
    switch (sig) {
    case SIGHUP: return "Hangup";
    case SIGINT: return "Interrupt";
    case SIGQUIT: return "Quit";
    case SIGILL: return "Illegal instruction";
    case SIGTRAP: return "Trace/breakpoint trap";
    case SIGABRT: return "Aborted";
    case SIGBUS: return "Bus error";
    case SIGFPE: return "Floating point exception";
    case SIGKILL: return "Killed";
    case SIGUSR1: return "User defined signal 1";
    case SIGSEGV: return "Segmentation fault";
    case SIGUSR2: return "User defined signal 2";
    case SIGPIPE: return "Broken pipe";
    case SIGALRM: return "Alarm clock";
    case SIGTERM: return "Terminated";
    case SIGCHLD: return "Child exited";
    case SIGCONT: return "Continued";
    case SIGSTOP: return "Stopped (signal)";
    case SIGTSTP: return "Stopped";
    case SIGTTIN: return "Stopped (tty input)";
    case SIGTTOU: return "Stopped (tty output)";
    case SIGWINCH: return "Window changed";
    }
    sprintf(other, "Unknown signal %d", sig);
    return other;
}

// ---- mmap (the kernel's SYS_MMAN: src/c4ix/mmap.c) ----
//
// One call, an operation and a record: the map's address or -errno, and 0
// or -errno for the rest. A kernel without it says -1 for an unknown call:
// ENOMEM there, so callers take their other path as they did before it.
enum { KS_MMAN = 302, KM_MAP = 0, KM_UNMAP = 1, KM_PROTECT = 2, KM_SYNC = 3, KM_ADVISE = 4 };
static long mman(int op, long a, long n, long c, long d, long e, long f) {
    long w[6];
    long r;
    w[0] = a; w[1] = n; w[2] = c; w[3] = d; w[4] = e; w[5] = f;
    r = __c4ix_sys(KS_MMAN, op, (long)w, 0);
    if (r == -1) { errno = op == KM_MAP ? ENOMEM : EINVAL; return -1; }
    if (r < 0 && r > -4096) { errno = 0 - r; return -1; }
    return r;
}
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    long r;
    r = mman(KM_MAP, (long)addr, (long)len, prot, flags, fd, off);
    return r == -1 ? MAP_FAILED : (void *)r;
}
int munmap(void *addr, size_t len) { return mman(KM_UNMAP, (long)addr, (long)len, 0, 0, 0, 0) < 0 ? -1 : 0; }
int mprotect(void *addr, size_t len, int prot) { return mman(KM_PROTECT, (long)addr, (long)len, prot, 0, 0, 0) < 0 ? -1 : 0; }
int msync(void *addr, size_t len, int flags) { return mman(KM_SYNC, (long)addr, (long)len, flags, 0, 0, 0) < 0 ? -1 : 0; }
// shm_open's NAME made a path: EINVAL for none, or one with another '/'
static char *shm_path(char *name, char *buf) {
    char *s;
    if (!name || *name != '/' || !name[1] || strlen(name) > 200) return 0;
    s = name + 1;
    while (*s) { if (*s == '/') return 0; ++s; }
    strcpy(buf, "/tmp/.shm.");
    strcat(buf, name + 1);
    return buf;
}
int shm_open(char *name, int oflag, int mode) {
    char buf[220];
    if (!shm_path(name, buf)) { errno = EINVAL; return -1; }
    return open(buf, oflag | O_CLOEXEC, mode);
}
// ---- dlopen of modules linked into the program (dlfcn.h, L9) ----
#include <dlfcn.h>
enum { DL_LISTS = 8 };
static struct __c4ix_dlmod *dl_lists[DL_LISTS];
static int dl_nlists;
static char dl_err[200];
static int dl_haserr;
int __c4ix_dlregister(struct __c4ix_dlmod *mods) {
    if (!mods || dl_nlists >= DL_LISTS) { errno = EINVAL; return -1; }
    dl_lists[dl_nlists++] = mods;
    return 0;
}
static void *dl_fail(const char *what, const char *name) {
    snprintf(dl_err, sizeof dl_err, "%s: %s", name ? name : "(null)", what);
    dl_haserr = 1;
    return 0;
}
void *dlopen(const char *path, int mode) {
    const char *b, *e;
    int i, j, n;
    struct __c4ix_dlmod *m;
    if (!path) return dl_fail("the program itself: C4IX's dlopen finds only modules linked into it", "dlopen");
    b = strrchr(path, '/');
    b = b ? b + 1 : path;
    e = strchr(b, '.');
    n = e ? e - b : (int) strlen(b);
    for (i = 0; i < dl_nlists; i++)
        for (m = dl_lists[i]; m->name; m++)
            if ((int) strlen(m->name) == n && !strncmp(m->name, b, n)) return m;
    return dl_fail("no such module linked into this program (C4IX loads none at run time)", path);
}
void *dlsym(void *handle, const char *name) {
    struct __c4ix_dlmod *m;
    struct __c4ix_dlsym *s;
    m = (struct __c4ix_dlmod *) handle;
    if (!m) return dl_fail("no handle: C4IX's dlsym looks in a module dlopen gave", name);
    for (s = m->syms; s->name; s++) if (!strcmp(s->name, name)) return s->addr;
    snprintf(dl_err, sizeof dl_err, "%s: undefined symbol: %s", m->name, name);
    dl_haserr = 1;
    return 0;
}
int dlclose(void *handle) { return 0; }
char *dlerror(void) {
    if (!dl_haserr) return 0;
    dl_haserr = 0;
    return dl_err;
}

int shm_unlink(char *name) {
    char buf[220];
    if (!shm_path(name, buf)) { errno = EINVAL; return -1; }
    return unlink(buf);
}

// ---- System V shared memory (sys/shm.h, K2) ----
// A segment is /tmp/.sysvshm.ID, ID its key (an IPC_PRIVATE one a number of
// its own), mapped MAP_SHARED. IPC_RMID takes the key away at once, as
// Linux's: the file is unlinked, or, while mapped (C4IX keeps a mapped
// file's name), renamed out of the way and unlinked by this process's last
// shmdt of it, where that can be; a segment another process still maps
// stays in /tmp until it can go.
#include <sys/shm.h>
enum { SHM_SLOTS = 32, SHM_GONE = 8 };
static struct { char *addr; size_t len; int id; int refs; } shm_att[SHM_SLOTS];
static char shm_gone[SHM_GONE][48];
static int shm_npriv, shm_ngone;
static void sysv_path(char *buf, int id) { sprintf(buf, "/tmp/.sysvshm.%d", id); }
int shmget(key_t key, size_t size, int flag) {
    char p[48];
    struct stat st;
    int fd, ex, id, tries;
    tries = 0;
    for (;;) {
        if (key == IPC_PRIVATE) {
            id = (getpid() % 100000) * 1000 + (++shm_npriv % 1000) + 1;
            flag = flag | IPC_CREAT | IPC_EXCL;
        } else id = key;
        if (id <= 0) { errno = EINVAL; return -1; }
        sysv_path(p, id);
        ex = stat(p, &st) == 0;
        if (ex && key == IPC_PRIVATE && ++tries < 1000) continue;
        break;
    }
    if (ex && (flag & IPC_CREAT) && (flag & IPC_EXCL)) { errno = EEXIST; return -1; }
    if (!ex && !(flag & IPC_CREAT)) { errno = ENOENT; return -1; }
    if (ex) {
        if ((size_t) st.st_size < size) { errno = EINVAL; return -1; }
        return id;
    }
    if (size == 0) { errno = EINVAL; return -1; }
    if ((fd = open(p, O_RDWR | O_CREAT | O_EXCL, flag & 0777)) < 0) return -1;
    if (ftruncate(fd, size) < 0) { close(fd); unlink(p); return -1; }
    close(fd);
    return id;
}
void *shmat(int id, const void *addr, int flag) {
    char p[48];
    struct stat st;
    int fd, i;
    char *m, *a;
    a = (char *) addr;
    if (a && (flag & SHM_RND)) a = a - ((long) a % SHMLBA);
    // attached already: the same mapping, counted (C4IX gives a second
    // map of one file in a process pages of its own)
    if (!a)
        for (i = 0; i < SHM_SLOTS; i++)
            if (shm_att[i].addr && shm_att[i].id == id) { ++shm_att[i].refs; return shm_att[i].addr; }
    sysv_path(p, id);
    if ((fd = open(p, (flag & SHM_RDONLY) ? O_RDONLY : O_RDWR)) < 0) { errno = EINVAL; return (void *) -1; }
    if (fstat(fd, &st) < 0) { close(fd); return (void *) -1; }
    m = (char *) mmap(a, st.st_size, (flag & SHM_RDONLY) ? PROT_READ : PROT_READ | PROT_WRITE,
                      MAP_SHARED | (a ? MAP_FIXED : 0), fd, 0);
    close(fd);
    if (m == (char *) MAP_FAILED) return (void *) -1;
    for (i = 0; i < SHM_SLOTS; i++)
        if (!shm_att[i].addr) { shm_att[i].addr = m; shm_att[i].len = st.st_size; shm_att[i].id = id; shm_att[i].refs = 1; break; }
    return m;
}
int shmdt(const void *addr) {
    int i;
    for (i = 0; i < SHM_SLOTS; i++)
        if (shm_att[i].addr && shm_att[i].addr == (char *) addr) {
            if (--shm_att[i].refs > 0) return 0;
            munmap(shm_att[i].addr, shm_att[i].len);
            shm_att[i].addr = 0;
            // what IPC_RMID renamed, now perhaps mapped no more
            for (i = 0; i < shm_ngone; i++) if (shm_gone[i][0] && unlink(shm_gone[i]) == 0) shm_gone[i][0] = 0;
            return 0;
        }
    errno = EINVAL;
    return -1;
}
int shmctl(int id, int cmd, struct shmid_ds *buf) {
    char p[48];
    struct stat st;
    int i;
    sysv_path(p, id);
    if (stat(p, &st) < 0) { errno = EINVAL; return -1; }
    if (cmd == IPC_RMID) {
        if (unlink(p) == 0) return 0;
        i = shm_ngone < SHM_GONE ? shm_ngone++ : 0;
        sprintf(shm_gone[i], "/tmp/.sysvshm.%d.rm%d", id, getpid());
        return rename(p, shm_gone[i]);
    }
    if (cmd == IPC_STAT) {
        memset(buf, 0, sizeof(*buf));
        buf->shm_perm.__key = id;
        buf->shm_perm.uid = buf->shm_perm.cuid = st.st_uid;
        buf->shm_perm.gid = buf->shm_perm.cgid = st.st_gid;
        buf->shm_perm.mode = st.st_mode & 0777;
        buf->shm_segsz = st.st_size;
        return 0;
    }
    if (cmd == IPC_SET) return chmod(p, buf->shm_perm.mode & 0777);
    errno = EINVAL;
    return -1;
}
int madvise(void *addr, size_t len, int advice) { return mman(KM_ADVISE, (long)addr, (long)len, advice, 0, 0, 0) < 0 ? -1 : 0; }
// ... its error, not errno
int posix_madvise(void *addr, size_t len, int advice) { return madvise(addr, len, advice) < 0 ? errno : 0; }
int mlock(void *addr, size_t len) { return 0; }
int munlock(void *addr, size_t len) { return 0; }
int mlockall(int flags) { return 0; }
int munlockall() { return 0; }

// ---- memory and the rest, which C4IX does without ----

int mallopt(int param, int value) { return 1; }
int prctl(int option, ...) { return 0; }

// the network's interfaces (net.c): lo, and eth0 when there is a card
int if_nametoindex(char *name) {
    if (!strcmp(name, "lo")) return 1;
    if (!strcmp(name, "eth0")) return 2;
    errno = ENXIO;
    return 0;
}
char *if_indextoname(int i, char *name) {
    if (i == 1) return strcpy(name, "lo");
    if (i == 2) return strcpy(name, "eth0");
    errno = ENXIO;
    return 0;
}

// ---- setjmp and longjmp ----
//
// On the c4 VM, which has no opcode to set bp, by two LEVs (Quake's
// games/quake/source/qg-jmp.c, where it was first). A frame is bp[0] the
// caller's bp and bp[1] the return pc, and a lone parameter sits at bp+2.
// LEV is sp = bp, bp = *sp++, pc = *sp++, and leaves A alone, so two in a
// row can put every register back:
//   setjmp keeps its own frame's address and what is in it: where it
//   returns to, and the bp to return with;
//   longjmp writes those back into that frame, then points its own frame at
//   it, with an LEV for a return address. Its LEV loads bp with setjmp's
//   frame and goes to the other LEV, setjmp's own return: to the same pc
//   with the same bp and sp, and A the value given. The frames between are
//   left behind.
// long is the word at 32 and 64 bits, as intptr_t is (stdint.h).
// The frame that called setjmp must still be live, as C requires. Its
// locals changed since are as they were last stored: the VM keeps them all
// in memory. Only where C allows it (setjmp.h): the whole condition of an
// if, a while or a switch, or one side of a comparison with a constant. In
// `r = setjmp(b)` the VM has r's address on its stack across the call, and
// what ran since has written over it.
int __c4ix_setjmp(jmp_buf *b) {
    long *f, *w;
    f = (long *)&b - 2;
    w = (long *)b;
    w[0] = f[0];
    w[1] = f[1];
    w[2] = (long)f;
    return 0;
}

// nothing but ENT and an LEV: its LEV is the one longjmp returns through
static void sj_lev() { }

// its frame is below longjmp's, so writing setjmp's frame cannot overwrite it
static int sj_jump(jmp_buf *b, int v) {
    long *me, *f, *p, *w;
    me = (long *)&b - 3;
    p = (long *)&sj_lev;
    while (*p != 8) ++p;        // LEV
    w = (long *)b;
    w[3] = v;                   // for __c4ix_jmpval: c4lc's hoisted setjmp
    f = (long *)w[2];
    f[0] = w[0];
    f[1] = w[1];
    me[0] = (long)f;
    me[1] = (long)p;
    return v;
}

void __c4ix_longjmp(jmp_buf *b, int v) {
    sj_jump(b, v ? v : 1);
}

int __c4ix_jmpval(jmp_buf *b) {
    return (int)((long *)b)[3];
}

// sigsetjmp(b, SAVE) is this, then setjmp: with SAVE the signal mask is
// kept in words 5-6, word 4 marking it, for siglongjmp to put back
enum { SJ_MASKED = 0x534a4d4b };
void __c4ix_sjmask(jmp_buf *b, int save) {
    long *w;
    w = (long *)b;
    w[4] = 0;
    if (save && sigprocmask(SIG_BLOCK, 0, (sigset_t *)(w + 5)) == 0) w[4] = SJ_MASKED;
}

void __c4ix_siglongjmp(jmp_buf *b, int v) {
    long *w;
    w = (long *)b;
    if (w[4] == SJ_MASKED) sigprocmask(SIG_SETMASK, (sigset_t *)(w + 5), 0);
    sj_jump(b, v ? v : 1);
}

// ... and by their own names, which gcc's setjmp.h declares as functions:
// C++'s std::longjmp is one (plan-gccpkg G3), and gcc's SJLJ exceptions
// call setjmp by name. The same code, the same three words: setjmp is
// __c4ix_setjmp again, not a call to it, which would keep its own frame.
// libgcc's c4sjlj.S has the same pair, for a program with no libc.
#undef setjmp
#undef longjmp
int setjmp(jmp_buf *b) {
    long *f, *w;
    f = (long *)&b - 2;
    w = (long *)b;
    w[0] = f[0];
    w[1] = f[1];
    w[2] = (long)f;
    return 0;
}
void longjmp(jmp_buf *b, int v) {
    sj_jump(b, v ? v : 1);
}

// ---- time ----

struct tm *localtime_r(time_t *t, struct tm *out) { return gmtime_r(t, out); }
// the one time zone, UTC: what tzset would have set, set already
char *tzname[2] = { "UTC", "UTC" };
long timezone;
int daylight;
void tzset() { }

// the Ith of LIST's comma-separated words into BUF; LEN the first so many letters, 0 all
static char *nth_word(char *list, int i, char *buf, int len) {
    int k;
    while (i > 0 && *list) { if (*list == ',') --i; ++list; }
    k = 0;
    while (list[k] && list[k] != ',' && (!len || k < len)) { buf[k] = list[k]; ++k; }
    buf[k] = 0;
    return buf;
}

// T onto S at N, as much as fits in MAX (strftime's count goes on, to say it did not)
static int sf_put(char *s, int max, int n, char *t) {
    while (*t) { if (n < max) s[n] = *t; ++n; ++t; }
    return n;
}

static char *sf_days = "Sunday,Monday,Tuesday,Wednesday,Thursday,Friday,Saturday";
static char *sf_months = "January,February,March,April,May,June,July,August,September,October,November,December";

// The C locale's: %a %A %b %B %c %C %d %D %e %F %h %H %I %j %k %l %m %M
// %n %p %r %R %s %S %t %T %u %w %y %Y %z %Z %%. C4IX keeps no time zone:
// %z is +0000 and %Z UTC.
// ISO 8601's week, in *WEEK, and the year it is in: week 1 has the year's
// first Thursday, and Monday is a week's first day
static int iso_leap(int y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }
static int iso_week(struct tm *tm, int *week) {
    int y, d, w;
    y = tm->tm_year + 1900;
    d = tm->tm_yday;
    w = (d - (tm->tm_wday + 6) % 7 + 10) / 7;
    if (w == 0) {                       // the last week of the year before
        --y;
        d = d + 365 + iso_leap(y);
        w = (d - (tm->tm_wday + 6) % 7 + 10) / 7;
    } else if (w == 53 && d - (tm->tm_wday + 6) % 7 + 3 >= 365 + iso_leap(y)) { ++y; w = 1; }
    *week = w;
    return y;
}

int strftime(char *s, int max, char *fmt, struct tm *tm) {
    char t[64];
    int n, h;
    n = 0;
    while (*fmt) {
        if (*fmt != '%') { if (n < max) s[n] = *fmt; ++n; ++fmt; continue; }
        ++fmt;
        t[0] = 0;
        // another calendar's or digits (%Ey, %OB): C's locale has none
        if ((*fmt == 'E' || *fmt == 'O') && fmt[1]) ++fmt;
        switch (*fmt) {
        case 'a': nth_word(sf_days, tm->tm_wday, t, 3); break;
        case 'A': nth_word(sf_days, tm->tm_wday, t, 0); break;
        case 'b': case 'h': nth_word(sf_months, tm->tm_mon, t, 3); break;
        case 'B': nth_word(sf_months, tm->tm_mon, t, 0); break;
        case 'c': strftime(t, 64, "%a %b %e %H:%M:%S %Y", tm); break;
        case 'C': sprintf(t, "%d", (tm->tm_year + 1900) / 100); break;       // (as glibc: no zero before year 1000's)
        case 'd': sprintf(t, "%02d", tm->tm_mday); break;
        case 'D': strftime(t, 64, "%m/%d/%y", tm); break;
        case 'e': sprintf(t, "%2d", tm->tm_mday); break;
        case 'F': strftime(t, 64, "%Y-%m-%d", tm); break;
        case 'G': sprintf(t, "%d", iso_week(tm, &h)); break;
        case 'g': sprintf(t, "%02d", iso_week(tm, &h) % 100); break;
        case 'V': iso_week(tm, &h); sprintf(t, "%02d", h); break;
        case 'H': sprintf(t, "%02d", tm->tm_hour); break;
        case 'I': h = tm->tm_hour % 12; sprintf(t, "%02d", h ? h : 12); break;
        case 'j': sprintf(t, "%03d", tm->tm_yday + 1); break;
        case 'k': sprintf(t, "%2d", tm->tm_hour); break;
        case 'l': h = tm->tm_hour % 12; sprintf(t, "%2d", h ? h : 12); break;
        case 'm': sprintf(t, "%02d", tm->tm_mon + 1); break;
        case 'M': sprintf(t, "%02d", tm->tm_min); break;
        case 'n': strcpy(t, "\n"); break;
        case 'p': strcpy(t, tm->tm_hour < 12 ? "AM" : "PM"); break;
        case 'P': strcpy(t, tm->tm_hour < 12 ? "am" : "pm"); break;
        case 'r': strftime(t, 64, "%I:%M:%S %p", tm); break;
        case 'R': strftime(t, 64, "%H:%M", tm); break;
        case 's': sprintf(t, "%d", mktime(tm)); break;
        case 'S': sprintf(t, "%02d", tm->tm_sec); break;
        case 't': t[0] = 9; t[1] = 0; break;
        case 'T': strftime(t, 64, "%H:%M:%S", tm); break;
        case 'u': sprintf(t, "%d", tm->tm_wday ? tm->tm_wday : 7); break;
        case 'U': sprintf(t, "%02d", (tm->tm_yday + 7 - tm->tm_wday) / 7); break;
        case 'w': sprintf(t, "%d", tm->tm_wday); break;
        case 'W': sprintf(t, "%02d", (tm->tm_yday + 7 - (tm->tm_wday + 6) % 7) / 7); break;
        case 'x': strftime(t, 64, "%m/%d/%y", tm); break;
        case 'X': strftime(t, 64, "%H:%M:%S", tm); break;
        case 'y': sprintf(t, "%02d", (tm->tm_year + 1900) % 100); break;
        case 'Y': sprintf(t, "%d", tm->tm_year + 1900); break;
        case 'z': if (tm->tm_isdst >= 0) strcpy(t, "+0000"); break;     // (not known, below 0: glibc's is "" too)
        case 'Z': if (tm->tm_isdst >= 0) strcpy(t, "UTC"); break;
        case '%': strcpy(t, "%"); break;
        case 0: --fmt; break;
        default: t[0] = '%'; t[1] = *fmt; t[2] = 0; break;
        }
        n = sf_put(s, max, n, t);
        ++fmt;
    }
    if (n >= max) { if (max > 0) s[max - 1] = 0; return 0; }
    s[n] = 0;
    return n;
}

// ---- files: modes, owners, nodes, times ----
//
// A file's mode is the kernel's (vfs_chmod: ext2 keeps it, as RAM files
// do). There are no owners: chown succeeds on a file that is there and
// changes nothing. umask is kept for the programs that ask; nothing C4IX
// makes reads it. C4IX has no device nodes or fifos to make, and keeps no
// time a program may set: utimes accepts and leaves the mtime.
static mode_t file_umask = 18;       // 022

int chmod(char *path, mode_t mode) {
    struct stat st;
    int r;
    if ((r = __c4ix_sys(KS_CHMOD, (long)path, mode & 4095, 0)) >= 0) return 0;
    // EACCES: a directory on the way not searchable; EPERM: not its owner
    errno = r < -1 ? 0 - r : stat(path, &st) < 0 ? ENOENT : EPERM;
    return -1;
}
// the task's umask, the kernel's (SYS_UMASK, F3): inherited by what it
// starts, and taken off the mode of each file and directory it makes
mode_t umask(mode_t mask) {
    int old;
    if ((old = __c4ix_sys(288, mask & 511, 0, 0)) < 0) {
        old = file_umask;
        file_umask = mask & 511;
    }
    return old;
}
static int file_there(char *path) {
    struct stat st;
    if (stat(path, &st) < 0) { errno = ENOENT; return -1; }
    return 0;
}
// libc4ix's (F3), for posix.c alone: the bare machine has neither
int uchown(char *path, int uid, int gid, int flags);
int ufchmod(int fd, int mode);
// a file's owner and group (SYS_CHOWN, F3): kept, said by stat, and on a
// disk in its inode; -1 leaves one as it is. Nothing checks them yet
// (plan-users' U), so anyone may give a file to anyone
static int set_owner(char *path, int fd, int uid, int gid, int flags) {
    int r;
    r = uchown(path ? path : (char *)fd, uid, gid, path ? flags : 1);
    if (r < 0) { errno = 0 - r; return -1; }
    return 0;
}
int chown(char *path, uid_t uid, gid_t gid) {
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    return set_owner(path, 0, (int)uid, (int)gid, 0);
}
int lchown(char *path, uid_t uid, gid_t gid) {
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    return set_owner(path, 0, (int)uid, (int)gid, 2);
}
int fchown(int fd, uid_t uid, gid_t gid) { return set_owner(0, fd, (int)uid, (int)gid, 1); }
int fchownat(int dirfd, char *path, uid_t uid, gid_t gid, int flags) {
    char pb[PATH_MAX];
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    if (!(path = at_path(dirfd, path, pb))) return -1;
    return set_owner(path, 0, (int)uid, (int)gid, flags & AT_SYMLINK_NOFOLLOW ? 2 : 0);
}
// the disks' dirty files and blocks written (SYS_SYNC): all of them, for
// fsync and fdatasync too, whose descriptor is checked
void sync() { __c4ix_sys(KS_SYNC, 0, 0, 0); }
int fsync(int fd) {
    struct stat st;
    if (fstat(fd, &st) < 0) { errno = EBADF; return -1; }
    if (__c4ix_sys(KS_SYNC, 0, 0, 0) < 0) { errno = EIO; return -1; }
    return 0;
}
int fdatasync(int fd) { return fsync(fd); }
// FD's mode (SYS_CHMOD by fd, F3)
int fchmod(int fd, mode_t mode) {
    struct stat st;
    if (fstat(fd, &st) < 0) { errno = EBADF; return -1; }
    if (ufchmod(fd, mode & 4095) < 0) { errno = EPERM; return -1; }
    return 0;
}
// a FIFO (F6, the kernel's SYS_MKNOD): mknod makes one, and nothing else
// (/dev is the kernel's: EPERM); the umask is taken off MODE
int mkfifo(char *path, mode_t mode) {
    int r;
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    if (__c4ix_slash(path)) return __c4ix_slash_new(path);
    if ((r = __c4ix_sys(291, (long)path, 4096 | (mode & 4095), 0)) < 0) { errno = r == -1 ? EPERM : 0 - r; return -1; }
    return 0;
}
static char *at_path(int dirfd, char *path, char *buf);
int mkfifoat(int dirfd, char *path, mode_t mode) {
    char buf[PATH_MAX];
    if (!(path = at_path(dirfd, path, buf))) return -1;
    return mkfifo(path, mode);
}
int mknod(char *path, mode_t mode, dev_t dev) {
    if ((mode & S_IFMT) != S_IFIFO) { errno = EPERM; return -1; }
    return mkfifo(path, mode);
}
// ---- a file's times (the kernel's SYS_UTIME; docs/c4ix-files.md, F2) ----
//
// A time each for its access and its modification, given, now (TIMES 0, or
// UTIME_NOW), or left (UTIME_OMIT); its change time is now.
static int set_times(char *path, int fd, struct timespec *ts, int flags) {
    long tv[4]; int i, r;
    i = 0;
    while (i < 2) {
        if (!ts || ts[i].tv_nsec == UTIME_NOW) { tv[2 * i] = 0; tv[2 * i + 1] = 1; }
        else if (ts[i].tv_nsec == UTIME_OMIT) { tv[2 * i] = 0; tv[2 * i + 1] = 2; }
        else { tv[2 * i] = (long)ts[i].tv_sec; tv[2 * i + 1] = 0; }
        ++i;
    }
    if (path) r = uutime(path, tv, flags);
    else r = uutime((char *)fd, tv, 1);
    if (r < 0) { errno = 0 - r; return -1; }
    return 0;
}
// timevals as timespecs (microseconds are only ever whole seconds here)
static struct timespec *tv_ts(struct timeval *tv, struct timespec *ts) {
    if (!tv) return 0;
    ts[0].tv_sec = tv[0].tv_sec; ts[0].tv_nsec = 0;
    ts[1].tv_sec = tv[1].tv_sec; ts[1].tv_nsec = 0;
    return ts;
}
int utimes(char *path, struct timeval *tv) {
    struct timespec ts[2];
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    return set_times(path, 0, tv_ts(tv, ts), 0);
}
int lutimes(char *path, struct timeval *tv) {
    struct timespec ts[2];
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    return set_times(path, 0, tv_ts(tv, ts), 2);
}
int futimes(int fd, struct timeval *tv) {
    struct timespec ts[2];
    return set_times(0, fd, tv_ts(tv, ts), 1);
}
int utime(char *path, struct utimbuf *times) {
    struct timespec ts[2];
    if (!path || !path[0]) { errno = ENOENT; return -1; }
    if (!times) return set_times(path, 0, 0, 0);
    ts[0].tv_sec = times->actime; ts[0].tv_nsec = 0;
    ts[1].tv_sec = times->modtime; ts[1].tv_nsec = 0;
    return set_times(path, 0, ts, 0);
}
// a time's nanoseconds may be UTIME_NOW or UTIME_OMIT, else 0 to 999999999
static int times_ok(struct timespec *ts) {
    int i;
    i = 0;
    while (ts && i < 2) {
        if (ts[i].tv_nsec != UTIME_NOW && ts[i].tv_nsec != UTIME_OMIT &&
            (ts[i].tv_nsec < 0 || ts[i].tv_nsec > 999999999)) { errno = EINVAL; return 0; }
        ++i;
    }
    return 1;
}
int utimensat(int dirfd, char *path, struct timespec *times, int flags) {
    char pb[PATH_MAX];
    if (!times_ok(times) || (flags & ~AT_SYMLINK_NOFOLLOW)) { errno = EINVAL; return -1; }
    if (!path) { errno = EFAULT; return -1; }
    if (!path[0]) { errno = ENOENT; return -1; }
    if (!(path = at_path(dirfd, path, pb))) return -1;
    return set_times(path, 0, times, flags & AT_SYMLINK_NOFOLLOW ? 2 : 0);
}
int futimens(int fd, struct timespec *times) {
    if (!times_ok(times)) return -1;
    return set_times(0, fd, times, 1);
}
// sys/file.h's (F7): the whole file, shared or exclusive, owned by the open
// description; LOCK_NB says EWOULDBLOCK where it would wait (the kernel's)
int flock(int fd, int op) {
    int r;
    r = __c4ix_sys(269, fd, 100, op);
    if (r < 0) { errno = r == -1 ? EBADF : 0 - r; return -1; }
    return 0;
}
// lockf (F7): fcntl's record locks from the current position, LEN bytes
// (0: to the end); F_TEST asks
int lockf(int fd, int cmd, off_t len) {
    struct flock fl;
    fl.l_whence = SEEK_CUR; fl.l_start = 0; fl.l_len = len; fl.l_pid = 0;
    if (cmd == F_ULOCK) { fl.l_type = F_UNLCK; return fcntl(fd, F_SETLK, &fl); }
    if (cmd == F_TEST) {
        fl.l_type = F_WRLCK;
        if (fcntl(fd, F_GETLK, &fl) < 0) return -1;
        if (fl.l_type == F_UNLCK || fl.l_pid == getpid()) return 0;
        errno = EACCES;
        return -1;
    }
    fl.l_type = F_WRLCK;
    return fcntl(fd, cmd == F_LOCK ? F_SETLKW : F_SETLK, &fl);
}

// ---- syslog: a daemon's messages, on its standard error (syslog.h) ----
static char *log_ident;
static int log_opt;
static int log_mask = 0xff;
void openlog(char *ident, int option, int facility) { log_ident = ident; log_opt = option; }
void closelog() { log_ident = 0; log_opt = 0; }
int setlogmask(int mask) {
    int old;
    old = log_mask;
    if (mask) log_mask = mask;
    return old;
}
void vsyslog(int pri, char *fmt, va_list ap) {
    char buf[600];
    int n;
    if (!(log_mask & LOG_MASK(pri & LOG_PRIMASK))) return;
    n = 0;
    if (log_ident && (log_opt & LOG_PID)) n = snprintf(buf, 80, "%s[%d]: ", log_ident, getpid());
    else if (log_ident) n = snprintf(buf, 80, "%s: ", log_ident);
    if (n < 0) n = 0;
    if (n > 79) n = 79;
    vsnprintf(buf + n, sizeof(buf) - n - 1, fmt, ap);
    n = strlen(buf);
    if (!n || buf[n - 1] != 10) { buf[n] = 10; ++n; }
    write(2, buf, n);
}
void syslog(int pri, char *fmt, ...) {
    va_list ap;
    va_list walk;
    va_start(ap, fmt);
    walk = ap;
    vsyslog(pri, fmt, walk);
    va_end(ap);
}

// ---- groups, limits, times ----
#ifdef __c4_lp64__
// (LP64, plan-lp64: the kernel writes words, copied to the caller's ints;
// it has KC_NGROUPS at most)
int getgroups(int n, gid_t *list) {
    long w[KC_NGROUPS]; int k, i;
    if (n < 0) { errno = EINVAL; return -1; }
    if ((k = __c4ix_sys(KS_CRED, KC_GETGROUPS, (long)w, n > KC_NGROUPS ? KC_NGROUPS : n)) < 0) { errno = EINVAL; return -1; }
    i = 0;
    while (n > 0 && i < k) { list[i] = w[i]; ++i; }
    return k;
}
#else
int getgroups(int n, gid_t *list) {
    int k;
    if (n < 0) { errno = EINVAL; return -1; }
    if ((k = __c4ix_sys(KS_CRED, KC_GETGROUPS, (long)list, n)) < 0) { errno = EINVAL; return -1; }
    return k;
}
#endif
// RLIMIT_STACK (K9). A task's stack is fixed when it is made: the
// kernel's default (256 KB at 32 bits, 512 at 64) or what its parent asked
// for its spawns (SYS_STACK). setrlimit asks that for this task's spawns,
// and a vfork child's exec, as ash's `ulimit -s 4096` before a program;
// getrlimit answers it once asked, else the task's own stack, so a program
// sees the stack it was given (PostgreSQL's max_stack_depth check). The
// most is the kernel's, 16 MB. The other limits stay unlimited.
enum { KS_STACK = 228, KS_STACKMAX = 16777216 };
int getrlimit(int resource, struct rlimit *r) {
    long s;
    r->rlim_cur = RLIM_INFINITY;
    r->rlim_max = RLIM_INFINITY;
    if (resource == RLIMIT_STACK) {
        s = __c4ix_sys(KS_STACK, 0 - 2, 0, 0);
        if (s <= 0) s = __c4ix_sys(KS_STACK, 0 - 1, 0, 0);
        if (s > 0) { r->rlim_cur = s; r->rlim_max = KS_STACKMAX; }   // (a kernel before K9: unlimited)
    }
    return 0;
}
int setrlimit(int resource, struct rlimit *r) {
    unsigned long c;
    if (resource != RLIMIT_STACK) return 0;
    c = r->rlim_cur;
    if (c == RLIM_INFINITY || c > KS_STACKMAX) c = KS_STACKMAX;
    if (__c4ix_sys(KS_STACK, (int) c, 0, 0) < 0) { errno = EINVAL; return -1; }
    return 0;
}
int getrusage(int who, struct rusage *u) {
    struct tms t;
    long ut, st;
    if (who != RUSAGE_SELF && who != RUSAGE_CHILDREN) { errno = EINVAL; return -1; }
    memset(u, 0, sizeof(*u));
    times(&t);
    ut = who == RUSAGE_SELF ? t.tms_utime : t.tms_cutime;
    st = who == RUSAGE_SELF ? t.tms_stime : t.tms_cstime;
    u->ru_utime.tv_sec = ut / 100; u->ru_utime.tv_usec = ut % 100 * 10000;
    u->ru_stime.tv_sec = st / 100; u->ru_stime.tv_usec = st % 100 * 10000;
    return 0;
}
// the cycles in a machine ms, /proc/stat's cpms (sched.c), once the
// kernel has measured it; 0 before
static long tm_cpms;
static long tm_rate() {
    char buf[1024], *p;
    int fd, n;
    long v;
    if (tm_cpms > 0) return tm_cpms;
    if ((fd = open("/proc/stat", O_RDONLY)) < 0) return 0;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = 0;
    p = buf;
    while (*p && strncmp(p, "cpms ", 5)) { while (*p && *p != '\n') ++p; if (*p) ++p; }
    if (!*p) return 0;
    p = p + 5; v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (*p++ - '0');
    tm_cpms = v;
    return v;
}
// the caller's own times, in CLK_TCK's ticks, from its task's record
// (SYS_TASKINFO, as getppid finds it): its cycles, all as user time (the
// record has their sum). Its children's the kernel does not keep: 0.
static void tm_own(struct tms *t) {
    long out[64];
    long long c;
    long r;
    int i, me;
    if ((r = tm_rate()) <= 0) return;
    me = getpid();
    i = 0;
    while (__c4ix_sys(KS_TASKINFO, i, (long)out, 0) > 0) {
        if (out[0] == me) {
            c = (long long)out[7] * 1000000000 + out[6];
            t->tms_utime = (clock_t)(c / ((long long)r * (1000 / CLK_TCK)));
            return;
        }
        ++i;
    }
}
// the clock since boot, in CLK_TCK's hundredths, and the caller's own
// times (tm_own)
clock_t times(struct tms *t) {
    struct timeval tv;
    if (t) { t->tms_utime = 0; t->tms_stime = 0; t->tms_cutime = 0; t->tms_cstime = 0; tm_own(t); }
    gettimeofday(&tv, 0);
    return (tv.tv_sec % 20000000) * 100 + tv.tv_usec / 10000;   // (wrapping inside an int)
}

// ---- the calendar as text, and the system's names ----
static char *tm_days = "SunMonTueWedThuFriSat";
static char *tm_months = "JanFebMarAprMayJunJulAugSepOctNovDec";
char *asctime(struct tm *tm) {
    static char buf[32];
    snprintf(buf, 32, "%.3s %.3s%3d %02d:%02d:%02d %d\n", tm_days + 3 * (tm->tm_wday % 7), tm_months + 3 * (tm->tm_mon % 12),
             tm->tm_mday, tm->tm_hour, tm->tm_min, tm->tm_sec, 1900 + tm->tm_year);
    return buf;
}
char *ctime(time_t *t) { return asctime(localtime(t)); }

// The system's names. The release is the kernel's: /proc/version's
// version line (1.0.0), or, from a kernel without one, its release line
// ("1"); the version what its first line says after "C4IX version ",
// "1.0.0 (64-bit, 302 calls)", or C4IX.
// The machine is the C4 VM's word size, c4m32 or c4m64: C4IX's programs
// are the VM's on every host (x86 in c4pc, ARM on the Pi, a browser), so
// configure's config.guess says c4m32-unknown-c4ix or c4m64-unknown-c4ix
// (configure-investigation, step 4).
static int uname_line(char *b, char *key, char *out) {
    char *p;
    int n, k;
    n = strlen(key);
    p = b;
    while (*p) {
        if (!strncmp(p, key, n)) {
            k = 0;
            p = p + n;
            while (p[k] && p[k] != 10 && k < 64) { out[k] = p[k]; ++k; }
            out[k] = 0;
            return k > 0;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0;
}
int uname(struct utsname *u) {
    char b[512];
    int fd, n;
    memset((char *)u, 0, sizeof(struct utsname));
    strcpy(u->sysname, "C4IX");
    if (gethostname(u->nodename, 64) < 0) strcpy(u->nodename, "c4ix");
    strcpy(u->release, "1");
    strcpy(u->version, "C4IX");
    if ((fd = open("/proc/version", O_RDONLY)) >= 0) {
        n = read(fd, b, 511);
        close(fd);
        if (n > 0) {
            b[n] = 0;
            if (!uname_line(b, "version ", u->release)) uname_line(b, "release ", u->release);
            uname_line(b, "C4IX version ", u->version);
        }
    }
    strcpy(u->machine, sizeof(long) == 8 ? "c4m64" : "c4m32");
    return 0;
}

// ---- readv, writev (sys/uio.h) ----

static ssize_t iov_move(int fd, struct iovec *iov, int n, int out) {
    ssize_t total, k;
    int i;
    if (n < 0 || n > IOV_MAX) { errno = EINVAL; return -1; }
    total = 0;
    i = 0;
    while (i < n) {
        if (iov[i].iov_len) {
            k = out ? write(fd, (char *)iov[i].iov_base, iov[i].iov_len) : read(fd, (char *)iov[i].iov_base, iov[i].iov_len);
            if (k < 0) return total ? total : -1;
            total = total + k;
            if (k < iov[i].iov_len) return total;
        }
        ++i;
    }
    return total;
}
ssize_t readv(int fd, struct iovec *iov, int n) { return iov_move(fd, iov, n, 0); }
ssize_t writev(int fd, struct iovec *iov, int n) { return iov_move(fd, iov, n, 1); }

// ---- statvfs, fstatvfs (sys/statvfs.h; btop's B2, S7), getloadavg (B2) ----

enum { KS_STATFS = 251 };
// the RAM filesystem's: the kernel heap, /proc/meminfo's "heap" and "used" in KB
static int statvfs_ram(struct statvfs *b) {
    char mem[1024], *p;
    int heap, used, n, fd;
    memset((char *)b, 0, sizeof(struct statvfs));
    heap = used = -1;
    n = 0;
    if ((fd = open("/proc/meminfo", O_RDONLY)) >= 0) { n = read(fd, mem, 1023); close(fd); }
    if (n < 0) n = 0;
    mem[n] = 0;
    p = mem;
    while (*p) {
        if (!strncmp(p, "heap ", 5)) heap = atoi(p + 5);
        else if (!strncmp(p, "used ", 5)) used = atoi(p + 5);
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    if (heap < 0) { errno = ENOSYS; return -1; }
    if (used < 0 || used > heap) used = heap;
    b->f_bsize = b->f_frsize = 1024;
    b->f_blocks = heap;
    b->f_bfree = b->f_bavail = heap - used;
    b->f_namemax = 255;
    return 0;
}
int statvfs(char *path, struct statvfs *b) {
    struct stat st;
    long fs[8];
    if (!path || !b) { errno = EFAULT; return -1; }
    if (stat(path, &st) < 0) { errno = ENOENT; return -1; }
    if (__c4ix_sys(KS_STATFS, (long)path, (long)fs, 0) < 0) return statvfs_ram(b);
    memset((char *)b, 0, sizeof(struct statvfs));
    b->f_bsize = b->f_frsize = fs[0];
    b->f_blocks = (unsigned int)fs[1];
    b->f_bfree = b->f_bavail = (unsigned int)fs[2];
    b->f_files = (unsigned int)fs[3];
    b->f_ffree = b->f_favail = (unsigned int)fs[4];
    b->f_flag = fs[5] ? ST_RDONLY : 0;
    b->f_fsid = fs[6];
    b->f_namemax = 255;
    return 0;
}

// ---- the mounted filesystems (mntent.h) ----
// The root's line first, made up, when /proc/mounts has none: the RAM's
static int mnt_root;                // how far: 0, / to be looked for; 1, done
static int mnt_hasroot(FILE *f) {
    char line[PATH_MAX + 64], *p;
    int got;
    got = 0;
    while (!got && fgets(line, sizeof line, f)) got = (p = strchr(line, ' ')) && p[1] == '/' && p[2] == ' ';
    rewind(f);
    return got;
}
FILE *setmntent(char *file, char *mode) {
    mnt_root = strcmp(file, MOUNTED) != 0;
    return fopen(file, mode);
}
int endmntent(FILE *f) { if (f) fclose(f); return 1; }
struct mntent *getmntent(FILE *f) {
    static struct mntent m;
    static char line[PATH_MAX + 64];
    char *save;
    if (!mnt_root) {
        mnt_root = 1;
        if (!mnt_hasroot(f)) {
            m.mnt_fsname = "ram"; m.mnt_dir = "/"; m.mnt_type = "ramfs"; m.mnt_opts = "rw";
            m.mnt_freq = 0; m.mnt_passno = 0;
            return &m;
        }
    }
    while (fgets(line, sizeof line, f)) {
        if (!(m.mnt_fsname = strtok_r(line, " \t\n", &save)) || m.mnt_fsname[0] == '#') continue;
        if (!(m.mnt_dir = strtok_r(0, " \t\n", &save))) continue;
        if (!(m.mnt_type = strtok_r(0, " \t\n", &save))) m.mnt_type = "";
        if (!(m.mnt_opts = strtok_r(0, " \t\n", &save))) m.mnt_opts = "";
        m.mnt_freq = 0; m.mnt_passno = 0;
        return &m;
    }
    return 0;
}
char *hasmntopt(struct mntent *m, char *opt) {
    char *p;
    int n;
    n = strlen(opt);
    p = m->mnt_opts;
    while ((p = strstr(p, opt))) {
        if ((p == m->mnt_opts || p[-1] == ',') && (!p[n] || p[n] == ',' || p[n] == '=')) return p;
        p = p + n;
    }
    return 0;
}

int ufdpath(int fd, char *buf, int len);    // libc4ix's (F4): posix.c's alone
int fstatvfs(int fd, struct statvfs *b) {
    struct stat st;
    char path[PATH_MAX];
    if (fstat(fd, &st) < 0) { errno = EBADF; return -1; }
    if (st.st_dev != 4) return statvfs_ram(b);      // not a disk's (vfs.c: ST_DEV 4)
    // a disk's file or directory: the disk its path is on (SYS_FDPATH, F4)
    if (ufdpath(fd, path, PATH_MAX) < 0) { errno = ENOSYS; return -1; }
    return statvfs(path, b);
}

// ---- the *at calls (F4, docs/c4ix-files.md) ----
//
// PATH as it is when it starts with '/' or DIRFD is AT_FDCWD; else from the
// directory DIRFD is open on (SYS_FDPATH), into BUF (PATH_MAX). 0 with errno
// (EBADF, ENOTDIR, ENAMETOOLONG)
static char *at_path(int dirfd, char *path, char *buf) {
    struct stat st;
    int n, k;
    if (!path) { errno = EFAULT; return 0; }
    if (path[0] == '/' || dirfd == AT_FDCWD) return path;
    if (fstat(dirfd, &st) < 0) { errno = EBADF; return 0; }
    if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return 0; }
    if ((n = ufdpath(dirfd, buf, PATH_MAX)) < 0) { errno = 0 - n; return 0; }
    k = strlen(path);
    if (!k) return buf;
    if (n + 1 + k >= PATH_MAX) { errno = ENAMETOOLONG; return 0; }
    if (n > 1) buf[n++] = '/';
    memcpy(buf + n, path, k + 1);
    return buf;
}
int openat(int dirfd, char *path, int flags, ...) {
    char buf[PATH_MAX];
    va_list ap;
    va_list walk;
    int mode;
    mode = 0;
    if (flags & O_CREAT) { va_start(ap, flags); walk = ap; mode = va_arg(walk, int); va_end(ap); }
    if (!(path = at_path(dirfd, path, buf))) return -1;
    return open(path, flags, mode);
}
int fstatat(int dirfd, char *path, struct stat *st, int flags) {
    char buf[PATH_MAX];
    if ((flags & AT_EMPTY_PATH) && path && !path[0]) return fstat(dirfd, st);
    if (!(path = at_path(dirfd, path, buf))) return -1;
    return (flags & AT_SYMLINK_NOFOLLOW) ? lstat(path, st) : stat(path, st);
}
int unlinkat(int dirfd, char *path, int flags) {
    char buf[PATH_MAX];
    struct stat st;
    if (!(path = at_path(dirfd, path, buf))) return -1;
    if (lstat(path, &st) < 0) return -1;
    if (flags & AT_REMOVEDIR) {
        if (!S_ISDIR(st.st_mode)) { errno = ENOTDIR; return -1; }
        return rmdir(path);
    }
    if (S_ISDIR(st.st_mode)) { errno = EISDIR; return -1; }
    return unlink(path);
}
int mkdirat(int dirfd, char *path, mode_t mode) {
    char buf[PATH_MAX];
    if (!(path = at_path(dirfd, path, buf))) return -1;
    return mkdir(path, mode);
}
int renameat(int olddirfd, char *oldpath, int newdirfd, char *newpath) {
    char b1[PATH_MAX], b2[PATH_MAX];
    if (!(oldpath = at_path(olddirfd, oldpath, b1)) || !(newpath = at_path(newdirfd, newpath, b2))) return -1;
    return rename(oldpath, newpath);
}
int linkat(int olddirfd, char *oldpath, int newdirfd, char *newpath, int flags) {
    char b1[PATH_MAX], b2[PATH_MAX];
    if (!(oldpath = at_path(olddirfd, oldpath, b1)) || !(newpath = at_path(newdirfd, newpath, b2))) return -1;
    return link(oldpath, newpath);
}
// ... as the effective ids with AT_EACCESS (plan-users.md U2), which
// eaccess and euidaccess are
int faccessat(int dirfd, char *path, int mode, int flags) {
    char buf[PATH_MAX];
    int r;
    if (!(path = at_path(dirfd, path, buf))) return -1;
    if (!(flags & AT_EACCESS)) return access(path, mode);
    if (!path[0]) { errno = ENOENT; return -1; }
    if ((r = ufaccess(path, (mode & 7) | AT_EACCESS)) >= 0) return 0;
    errno = r < -1 ? 0 - r : ENOENT;
    return -1;
}
int eaccess(char *path, int mode) { return faccessat(AT_FDCWD, path, mode, AT_EACCESS); }
int euidaccess(char *path, int mode) { return eaccess(path, mode); }
int fchmodat(int dirfd, char *path, mode_t mode, int flags) {
    char buf[PATH_MAX];
    struct stat st;
    if (!(path = at_path(dirfd, path, buf))) return -1;
    // a link's own mode is not kept (Linux's EOPNOTSUPP)
    if ((flags & AT_SYMLINK_NOFOLLOW) && lstat(path, &st) == 0 && S_ISLNK(st.st_mode)) { errno = EOPNOTSUPP; return -1; }
    return chmod(path, mode);
}
// dup2 with O_CLOEXEC (F4, the kernel's SYS_DUP2 flags); dup3 refuses the same fd twice
int dup3(int oldfd, int newfd, int flags) {
    int r;
    if (oldfd == newfd || (flags & ~O_CLOEXEC)) { errno = EINVAL; return -1; }
    if ((r = __c4ix_sys(211, oldfd, newfd, flags & O_CLOEXEC)) < 0) { errno = EBADF; return -1; }
    return r;
}
// a pipe with O_CLOEXEC and O_NONBLOCK on both ends (SYS_PIPE's flags)
#ifdef __c4_lp64__
// (LP64, plan-lp64: the kernel's two words, the caller's two ints)
int pipe2(int *fds, int flags) {
    long w[2];
    if (flags & ~(O_CLOEXEC | O_NONBLOCK)) { errno = EINVAL; return -1; }
    if (__c4ix_sys(212, (long)w, flags, 0) < 0) { errno = EMFILE; return -1; }
    fds[0] = w[0];
    fds[1] = w[1];
    return 0;
}
#else
int pipe2(int *fds, int flags) {
    if (flags & ~(O_CLOEXEC | O_NONBLOCK)) { errno = EINVAL; return -1; }
    if (__c4ix_sys(212, (long)fds, flags, 0) < 0) { errno = EMFILE; return -1; }
    return 0;
}
#endif
// /proc/loadavg's three averages
double strtod(char *s, char **end);
int getloadavg(double *loadavg, int nelem) {
    char buf[128];
    char *p;
    int fd, n, i;
    if (nelem < 0) return -1;
    if ((fd = open("/proc/loadavg", O_RDONLY)) < 0) return -1;
    n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return -1;
    buf[n] = 0;
    p = buf;
    i = 0;
    while (i < nelem && i < 3) {
        loadavg[i] = strtod(p, &p);
        ++i;
    }
    return i;
}

// ---- the program's name, and BSD's err.h ----
//
// __progname, as the BSDs' and glibc's libc have it: the last part of
// argv[0], set before main from the command line the kernel keeps for
// the task (SYS_TASKARGS, task.c's task_set_cmdline: argv joined by
// spaces). getprogname gives it; bsd-games' lib/getprogname.c reads it
// itself. A task with no command line keeps "".
enum { KS_TASKARGS = 282 };
static char progname_buf[64];
char *__progname;
void __attribute__((constructor (100))) __progname_init() {
    char line[256];
    int n, i, s;
    __progname = progname_buf;
    n = __c4ix_sys(KS_TASKARGS, getpid(), (long)line, sizeof(line));
    if (n <= 0) return;
    i = 0;
    s = 0;
    while (i < n && line[i] != ' ') { if (line[i] == '/') s = i + 1; ++i; }
    n = i - s;
    if (n > (int)sizeof(progname_buf) - 1) n = (int)sizeof(progname_buf) - 1;
    memcpy(progname_buf, line + s, n);
    progname_buf[n] = 0;
}
const char *getprogname(void) { return __progname; }

// err.h: "NAME: MESSAGE: strerror(errno)" on stderr, or without the
// strerror (the x forms), or without the message (a null FMT); err and
// errx then exit. ERRNO is taken first: writing may change it.
static void err_say(const char *fmt, va_list ap, int e, int with) {
    fprintf(stderr, "%s: ", __progname);
    if (fmt) {
        vfprintf(stderr, (char *)fmt, ap);
        if (with) fputs(": ", stderr);
    }
    if (with) fputs(strerror(e), stderr);
    fputc('\n', stderr);
}
void vwarn(const char *fmt, va_list ap) { err_say(fmt, ap, errno, 1); }
void vwarnx(const char *fmt, va_list ap) { err_say(fmt, ap, 0, 0); }
void verr(int code, const char *fmt, va_list ap) { err_say(fmt, ap, errno, 1); exit(code); }
void verrx(int code, const char *fmt, va_list ap) { err_say(fmt, ap, 0, 0); exit(code); }
void warn(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vwarn(fmt, ap); va_end(ap); }
void warnx(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vwarnx(fmt, ap); va_end(ap); }
void err(int code, const char *fmt, ...) { va_list ap; va_start(ap, fmt); verr(code, fmt, ap); va_end(ap); }
void errx(int code, const char *fmt, ...) { va_list ap; va_start(ap, fmt); verrx(code, fmt, ap); va_end(ap); }

// ---- wait3 and wait4: BSD's waitpid, with a usage C4IX does not keep ----
#include <sys/resource.h>
int wait4(int pid, int *status, int options, struct rusage *ru) {
    if (ru) memset(ru, 0, sizeof(struct rusage));
    return waitpid(pid, status, options);
}
int wait3(int *status, int options, struct rusage *ru) { return wait4(-1, status, options, ru); }

// ---- POSIX semaphores (semaphore.h, L8) ----
// The value is taken by compare-and-swap; a waiter counts itself in
// waiters and sleeps on the value's word while it is 0, and a post wakes
// one when any waits. Always the atomics: a waiter may be another process,
// which a program's no-threads shortcut cannot see (docs/c4ix-threads.md).
#include <semaphore.h>
enum { KS_FUTEX = 268, KF_WAIT = 1, KF_WAKE = 2, KF_TIMED = 3 };
int sem_init(sem_t *s, int pshared, unsigned int value) {
    if ((int) value < 0) { errno = EINVAL; return -1; }
    s->value = (int) value;
    s->waiters = 0;
    return 0;
}
int sem_destroy(sem_t *s) { return 0; }
int sem_trywait(sem_t *s) {
    int c;
    for (;;) {
        c = s->value;
        if (c <= 0) { errno = EAGAIN; return -1; }
        if (__c4_cas((long) &s->value, c, c - 1) == c) return 0;
    }
}
int sem_wait(sem_t *s) {
    for (;;) {
        if (s->value > 0 && sem_trywait(s) == 0) return 0;
        __c4_fadd((long) &s->waiters, 1);
        __c4ix_sys(KS_FUTEX, KF_WAIT, (long) &s->value, 0);
        __c4_fadd((long) &s->waiters, -1);
    }
}
int sem_timedwait(sem_t *s, const struct timespec *when) {
    struct timespec now;
    int ms;
    if (when->tv_nsec < 0 || when->tv_nsec >= 1000000000) { errno = EINVAL; return -1; }
    for (;;) {
        if (s->value > 0 && sem_trywait(s) == 0) return 0;
        clock_gettime(CLOCK_REALTIME, &now);
        ms = (int) ((when->tv_sec - now.tv_sec) * 1000 + (when->tv_nsec - now.tv_nsec) / 1000000);
        if (ms <= 0) { errno = ETIMEDOUT; return -1; }
        if (ms > 100000) ms = 100000;       // (the kernel's most is 37 hours: woken, it looks again)
        __c4_fadd((long) &s->waiters, 1);
        __c4ix_sys(KS_FUTEX, KF_TIMED + ms * 16, (long) &s->value, 0);
        __c4_fadd((long) &s->waiters, -1);
    }
}
int sem_post(sem_t *s) {
    if (s->value == SEM_VALUE_MAX) { errno = EOVERFLOW; return -1; }
    __c4_fadd((long) &s->value, 1);
    if (s->waiters) __c4ix_sys(KS_FUTEX, KF_WAKE, (long) &s->value, 1);
    return 0;
}
int sem_getvalue(sem_t *s, int *v) { *v = s->value; return 0; }
sem_t *sem_open(const char *name, int oflag, ...) { errno = ENOSYS; return SEM_FAILED; }
int sem_close(sem_t *s) { errno = ENOSYS; return -1; }
int sem_unlink(const char *name) { errno = ENOSYS; return -1; }


// ---- tmpfile and posix_spawn (helios ~/gate/plans/plan-buildtools.md, T0) ----

// tmpfile: a file nobody else can name, "w+": made in /tmp by mkstemp and
// its name unlinked at once; the file goes at its last close
FILE *tmpfile() {
    char name[24];
    int fd, e;
    FILE *f;
    strcpy(name, "/tmp/tmpfXXXXXX");
    if ((fd = mkstemp(name)) < 0) return 0;
    unlink(name);
    if (!(f = fdopen(fd, "w+"))) { e = errno; close(fd); errno = e; return 0; }
    return f;
}

#include <spawn.h>

// a file action: what the child does, in order, before execve
enum { SPA_OPEN = 1, SPA_CLOSE, SPA_DUP2, SPA_CHDIR, SPA_FCHDIR };
struct __c4ix_spawn_act { int op, fd, fd2, oflag, mode; char *path; };

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *a) {
    a->__used = 0; a->__cap = 0; a->__acts = 0;
    return 0;
}
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *a) {
    int i;
    i = 0;
    while (i < a->__used) { if (a->__acts[i].path) free(a->__acts[i].path); ++i; }
    if (a->__acts) free((char *)a->__acts);
    a->__used = 0; a->__cap = 0; a->__acts = 0;
    return 0;
}
// a descriptor a child can have: 0 to OPEN_MAX - 1 (EBADF otherwise, as POSIX says)
static int spa_badfd(int fd) { return fd < 0 || fd >= sysconf(_SC_OPEN_MAX); }
static struct __c4ix_spawn_act *spa_add(posix_spawn_file_actions_t *a, int op) {
    struct __c4ix_spawn_act *n, *p;
    int cap;
    if (a->__used == a->__cap) {
        cap = a->__cap ? a->__cap * 2 : 8;
        if (!(n = (struct __c4ix_spawn_act *)realloc((char *)a->__acts, cap * sizeof(struct __c4ix_spawn_act)))) return 0;
        a->__acts = n;
        a->__cap = cap;
    }
    p = a->__acts + a->__used;
    ++a->__used;
    p->op = op; p->fd = -1; p->fd2 = -1; p->oflag = 0; p->mode = 0; p->path = 0;
    return p;
}
static int spa_path(posix_spawn_file_actions_t *a, int op, int fd, const char *path, int oflag, int mode) {
    struct __c4ix_spawn_act *p;
    char *s;
    if (!(s = strdup((char *)path))) return ENOMEM;
    if (!(p = spa_add(a, op))) { free(s); return ENOMEM; }
    p->fd = fd; p->path = s; p->oflag = oflag; p->mode = mode;
    return 0;
}
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *a, int fd, const char *path, int oflag, mode_t mode) {
    if (spa_badfd(fd)) return EBADF;
    return spa_path(a, SPA_OPEN, fd, path, oflag, mode);
}
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *a, int fd) {
    struct __c4ix_spawn_act *p;
    if (spa_badfd(fd)) return EBADF;
    if (!(p = spa_add(a, SPA_CLOSE))) return ENOMEM;
    p->fd = fd;
    return 0;
}
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *a, int fd, int newfd) {
    struct __c4ix_spawn_act *p;
    if (spa_badfd(fd) || spa_badfd(newfd)) return EBADF;
    if (!(p = spa_add(a, SPA_DUP2))) return ENOMEM;
    p->fd = fd; p->fd2 = newfd;
    return 0;
}
int posix_spawn_file_actions_addchdir(posix_spawn_file_actions_t *a, const char *path) { return spa_path(a, SPA_CHDIR, -1, path, 0, 0); }
int posix_spawn_file_actions_addfchdir(posix_spawn_file_actions_t *a, int fd) {
    struct __c4ix_spawn_act *p;
    if (spa_badfd(fd)) return EBADF;
    if (!(p = spa_add(a, SPA_FCHDIR))) return ENOMEM;
    p->fd = fd;
    return 0;
}
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *a, const char *path) { return posix_spawn_file_actions_addchdir(a, path); }
int posix_spawn_file_actions_addfchdir_np(posix_spawn_file_actions_t *a, int fd) { return posix_spawn_file_actions_addfchdir(a, fd); }

int posix_spawnattr_init(posix_spawnattr_t *at) {
    at->__flags = 0; at->__pgrp = 0;
    sigemptyset(&at->__sd); sigemptyset(&at->__ss);
    return 0;
}
int posix_spawnattr_destroy(posix_spawnattr_t *at) { return 0; }
int posix_spawnattr_getflags(const posix_spawnattr_t *at, short *flags) { *flags = at->__flags; return 0; }
int posix_spawnattr_setflags(posix_spawnattr_t *at, short flags) {
    if (flags & ~0xFF) return EINVAL;
    at->__flags = flags;
    return 0;
}
int posix_spawnattr_getpgroup(const posix_spawnattr_t *at, pid_t *pg) { *pg = at->__pgrp; return 0; }
int posix_spawnattr_setpgroup(posix_spawnattr_t *at, pid_t pg) { at->__pgrp = pg; return 0; }
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *at, sigset_t *s) { *s = at->__sd; return 0; }
int posix_spawnattr_setsigdefault(posix_spawnattr_t *at, const sigset_t *s) { at->__sd = *s; return 0; }
int posix_spawnattr_getsigmask(const posix_spawnattr_t *at, sigset_t *s) { *s = at->__ss; return 0; }
int posix_spawnattr_setsigmask(posix_spawnattr_t *at, const sigset_t *s) { at->__ss = *s; return 0; }

// The child's side, between vfork and execve: it shares this program's
// memory then (libc.h), so it changes nothing here -- not libc's signal
// table, not environ -- only its own task's descriptors, directory, ids,
// group and the kernel's ignored marks. 0, or the errno that stopped it
static int spawn_child(const posix_spawn_file_actions_t *acts, const posix_spawnattr_t *at) {
    struct __c4ix_spawn_act *p;
    int i, fd, fl;
    fl = at ? at->__flags : 0;
    if (fl & POSIX_SPAWN_SETSID) { if (setsid() < 0) return errno; }
    if (fl & POSIX_SPAWN_SETPGROUP) { if (setpgid(0, at->__pgrp) < 0) return errno; }
    if (fl & POSIX_SPAWN_RESETIDS) {
        if (setgid(getgid()) < 0) return errno;
        if (setuid(getuid()) < 0) return errno;
    }
    if (fl & POSIX_SPAWN_SETSIGDEF) {
        i = 1;
        while (i < NSIG) {
            if (i != SIGKILL && i != SIGSTOP && SIG_HAS(at->__sd.__bits, i)) __c4ix_sys(KS_SIGIGN, i, 0, 0);
            ++i;
        }
    }
    i = 0;
    while (acts && i < acts->__used) {
        p = acts->__acts + i;
        if (p->op == SPA_OPEN) {
            if ((fd = open(p->path, p->oflag, p->mode)) < 0) return errno;
            if (fd != p->fd) {
                if (dup2(fd, p->fd) < 0) return errno;
                close(fd);
            }
        } else if (p->op == SPA_CLOSE) close(p->fd);     // EBADF ignored, as glibc does
        else if (p->op == SPA_DUP2) {
            // to itself: what POSIX 2024 says, its close-on-exec cleared
            if (p->fd == p->fd2) { if (fcntl(p->fd, F_SETFD, 0) < 0) return errno; }
            else if (dup2(p->fd, p->fd2) < 0) return errno;
        } else if (p->op == SPA_CHDIR) { if (chdir(p->path) < 0) return errno; }
        else if (p->op == SPA_FCHDIR) { if (fchdir(p->fd) < 0) return errno; }
        ++i;
    }
    return 0;
}

// FILE along PATH, as execvp looks (the child's side): the errno of the
// last that failed, EACCES before ENOENT
static int spawn_path(const char *file, char *const argv[], char *const envp[]) {
    char buf[PATH_MAX], *path, *e;
    int n, f, err;
    path = getenv("PATH");
    if (!path) path = "/bin:/usr/bin";
    f = strlen((char *)file);
    err = ENOENT;
    while (1) {
        e = strchr(path, ':');
        n = e ? e - path : strlen(path);
        if (n + f + 2 <= PATH_MAX) {
            if (n) { memcpy(buf, path, n); buf[n] = '/'; ++n; }
            memcpy(buf + n, (char *)file, f + 1);
            execve(buf, (char **)argv, (char **)envp);
            if (errno == EACCES) err = EACCES;
            else if (errno != ENOENT && errno != ENOTDIR && err != EACCES) err = errno;
        }
        if (!e) break;
        path = e + 1;
    }
    return err;
}

// both: the child by vfork, its errno brought back through memory the two
// share; a child that could not execve is waited for here, and its errno
// is posix_spawn's answer (as glibc's)
static int spawn_do(pid_t *pidp, const char *path, const posix_spawn_file_actions_t *acts,
                    const posix_spawnattr_t *at, char *const argv[], char *const envp[], int usepath) {
    volatile int err;
    int pid, st, e;
    e = errno;
    err = 0;
    if (!envp) envp = environ;
    fflush(0);
    if (!(pid = vfork())) {
        err = spawn_child(acts, at);
        if (!err) {
            if (usepath && !strchr((char *)path, '/')) err = spawn_path(path, argv, envp);
            else { execve((char *)path, (char **)argv, (char **)envp); err = errno; }
        }
        if (!err) err = ENOEXEC;
        _exit(127);
    }
    if (pid < 0) { err = errno; errno = e; return err; }
    if (err) {
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        errno = e;
        return err;
    }
    if (pidp) *pidp = pid;
    errno = e;
    return 0;
}
int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *acts,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
    return spawn_do(pid, path, acts, attr, argv, envp, 0);
}
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *acts,
                 const posix_spawnattr_t *attr, char *const argv[], char *const envp[]) {
    return spawn_do(pid, file, acts, attr, argv, envp, 1);
}
