//
// libc4ix: the C4IX userland C library, linked into every user
// program as a .c4l archive.
//
// Every service goes through one gate, __c4ix_syscall, which executes
// a custom opcode c4m does not implement, raising TRAP_ILLOP into the
// kernel -- the syscall path, and the one that works from behind
// protected mode.
//
// printf lives here as a formatter over write(fd). Userland never
// executes PRTF; the kernel decides where fd 1 goes.
//
// This is one translation unit on purpose: the va area below is
// static, and statics never merge across objects, so make_va and its
// consumers must share a unit (the lesson from the kernel's va.c).
//

#include "c4ix_user.h"

// Am I running under C4DOS? C4DOS's loader scans every image for this
// symbol and writes
// its API table's address into it before it runs the constructors
// (inject_api, src/c4dos/c4dos.c), so a non-zero here means DOS and
// nothing else. Costs no opcode -- a plain global read -- which is the
// point, because the alternative is finding out via the first write(),
// and that is an OPCD into a kernel that is not there.
//
// Magic is ('C'<<16)+('4'<<8)+'D', matching dos_present() in
// include/c4dos.h and the copy in include/u0.h.
long *__c4dos_api;        // patched by the C4DOS loader; 0 when not under DOS
static int uva_ready;     // library set up? see libc4ix_ready()

static void libc4ix_ready();

// ---- the gate ----

// A custom opcode, which the VM does not know: it traps into the kernel.
// (There was a second door, a call through a table the loader filled in
// for plain c4, which has no traps; no host ever used it.)
static long __c4ix_syscall(int num, long a, long b, long c) {
    if (!uva_ready) libc4ix_ready();
    // __c4_opcode pushes left to right and OPCD reads the opcode
    // number from *sp, so the arguments are listed in REVERSE --
    // then sp[1] is the first argument, which is the shape
    // sched_trap hands to sys_dispatch. (u0.h's wrappers do the
    // same thing for the same reason.)
    return __c4_opcode(c, b, a, num);
}

// ... and for libc's sources, which call the network's syscalls through
// it (src/c4ix/libc/net.c)
long __c4ix_sys(int num, long a, long b, long c) { return __c4ix_syscall(num, a, b, c); }
// ... with a fourth argument, args[3] to sys_dispatch (SYS_CHOWN's flags)
static long __c4ix_syscall4(int num, long a, long b, long c, long d) {
    if (!uva_ready) libc4ix_ready();
    return __c4_opcode(d, c, b, a, num);
}

// write's -1 as errno: libc's hook where libc is linked (unix.c names it
// from a constructor), so that a full socket or terminal with O_NONBLOCK says
// EAGAIN, as read's nothing yet does; a program of libc4ix alone has no errno
void (*__c4ix_write_err)(int fd);
// The last read or write was handed memory that is not the caller's (the
// kernel's -14): -1 as for any failure, and libc's errno is EFAULT (net.c)
int __c4ix_efault;
int write(int fd, char *buf, int len) {
    int r;
    r = __c4ix_syscall(SYS_WRITE, fd, (long)buf, len);
    if (r == 0 - 14) { __c4ix_efault = 1; r = 0 - 1; }
    if (r < 0 && __c4ix_write_err) __c4ix_write_err(fd);
    return r;
}
int uread(int fd, char *buf, int len) {
    int r;
    r = __c4ix_syscall(SYS_READ, fd, (long)buf, len);
    if (r == 0 - 14) { __c4ix_efault = 1; r = 0 - 1; }
    return r;
}
int uopen(char *path, int flags)      { return __c4ix_syscall(SYS_OPEN, (long)path, flags, 0); }
int uclose(int fd)                    { return __c4ix_syscall(SYS_CLOSE, fd, 0, 0); }
int uexit(int code)                   { return __c4ix_syscall(SYS_EXIT, code, 0, 0); }
int uyield()                          { return __c4ix_syscall(SYS_YIELD, 0, 0, 0); }
long uwait(int id)                    { return __c4ix_syscall(SYS_WAIT, id, 0, 0); }
int getpid()                          { return __c4ix_syscall(SYS_GETPID, 0, 0, 0); }
int *ualloc(int bytes)                { return (int *)__c4ix_syscall(SYS_SBRK, bytes, 0, 0); }

int udup(int fd)                      { return __c4ix_syscall(SYS_DUP, fd, 0, 0); }
int udup2(int oldfd, int newfd)       { return __c4ix_syscall(SYS_DUP2, oldfd, newfd, 0); }
int upipe(long *fds)                  { return __c4ix_syscall(SYS_PIPE, (long)fds, 0, 0); }
// The cycle opcode is allowed behind protected mode, so this needs no
// trap: it was a syscall, the commonest one a busy loop makes, at about
// 400 cycles a call for what one instruction answers. SYS_CYCLES stays
// for the programs already linked against it.
int ucycles()                         { return __c4_cycles(); }
int utaskinfo(int i, long *out)       { return __c4ix_syscall(SYS_TASKINFO, i, (long)out, 0); }
int ucpustat(long *h, long *r, int max) { return __c4ix_syscall(SYS_CPUSTAT, (long)h, (long)r, max); }
int uevwait(int ms, long *ring, int p) { return __c4ix_syscall(SYS_EVWAIT, ms, (long)ring, p); }
// libjs's display, kept by the kernel (include/display.h): asking again
// every 10 ms while the desktop gives way, which the kernel stops waiting
// for after a second
int udisplay(int op, int flags)       { return __c4ix_syscall(SYS_DISPLAY, op, flags, 0); }
int udisplay_take(int flags) {
    int r;
    while (!(r = udisplay(DISP_TAKE, flags))) umsleep(10);
    return r > 0;
}
void udisplay_give()                  { udisplay(DISP_GIVE, 0); }
int uchdir(char *path)                { return __c4ix_syscall(SYS_CHDIR, (long)path, 0, 0); }
int umkdir(char *path)                { return __c4ix_syscall(SYS_MKDIR, (long)path, 0, 0); }
int ugetcwd(char *buf, int len)       { return __c4ix_syscall(SYS_GETCWD, (long)buf, len, 0); }
int ugethostname(char *buf, int len)   { return __c4ix_syscall(SYS_HOSTNAME, 0, (long)buf, len); }
int usethostname(char *name, int len)  { return __c4ix_syscall(SYS_HOSTNAME, 1, (long)name, len); }
int ureload_hostname()                 { return __c4ix_syscall(SYS_HOSTNAME, 2, 0, 0); }
int ugetrandom(char *buf, int len)     { return __c4ix_syscall(SYS_GETRANDOM, (long)buf, len, 0); }
int uclock(int which, long *out)       { return __c4ix_syscall(SYS_CLOCK, which, (long)out, 0); }
int uwinsize(int fd)                   { return __c4ix_syscall(SYS_WINSZ, 0, fd, 0); }
int uwinsize_set(int fd, int rows, int cols) { return __c4ix_syscall(SYS_WINSZ, 1, fd, (rows << 16) | cols); }
int uwinch(int pid)                    { return __c4ix_syscall(SYS_WINSZ, 2, pid, 0); }
// SYS_TTY's TTY_ISTTY (0): 1 a pty's slave, 2 its master, 0 neither
int uptykind(int fd)                   { int r; r = __c4ix_syscall(SYS_TTY, 0, fd, 0); return r > 0 ? r : 0; }
// SYS_TTY's TTY_GETATTR (1) and TTY_SETATTR (2): a pty's termios, UTW_WORDS words
int uptyattr(int fd, int set, long *w) { return __c4ix_syscall(SYS_TTY, set ? 2 : 1, fd, (long)w); }
// SYS_TTY's TTY_GETWINSZ (3): a pty's size, rows << 16 | columns (0 never set), -1 no pty
int uptysize(int fd)                   { return __c4ix_syscall(SYS_TTY, 3, fd, 0); }
// SYS_TTY's TTY_CONRAW (17): the console's keys raw at the host (1) or its lines (0), -1 not the console
int uconraw(int fd)                    { return __c4ix_syscall(SYS_TTY, 17, fd, 0); }
// SYS_TTY's TTY_ISTTY (0) and TTY_GETWINSZ (3): a pty's size first, as libc's
// ioctl asks (posix.c __libc_tty_ioctl, then net.c), else a Terminal's pipes'
int uioctl(int fd, int req, void *arg) {
    struct winsize *w;
    int s;
    if (req != TIOCGWINSZ) return -1;
    if (__c4ix_syscall(SYS_TTY, 0, fd, 0) > 0) s = __c4ix_syscall(SYS_TTY, 3, fd, 0);
    else s = __c4ix_syscall(SYS_WINSZ, 0, fd, 0);
    if (s <= 0) return -1;
    w = (struct winsize *)arg;
    w->ws_row = (s >> 16) & 65535;
    w->ws_col = s & 65535;
    w->ws_xpixel = 0;
    w->ws_ypixel = 0;
    return 0;
}
int ureaddir(char *path, int i, char *nm) { return __c4ix_syscall(SYS_READDIR, (long)path, i, (long)nm); }
int ureaddir2(char *path, int i, char *buf, int len) { return __c4ix_syscall4(SYS_READDIR2, (long)path, i, (long)buf, len); }
int udirent(char *path, int i, char *nm) {
    char b[UNAME_BUF + 2];
    int r, n, kinds;
    kinds = i & UREADDIR_KINDS;
    i = i & ~UREADDIR_KINDS;
    // as ureaddir answers: -13 for no r on it, -1 past the end and for the rest
    if ((r = ureaddir2(path, i, b, UNAME_BUF + 2)) < 0) return r == 0 - 13 ? r : 0 - 1;
    if (!r) return 0 - 1;
    n = 0;
    while (b[1 + n]) { nm[n] = b[1 + n]; ++n; }
    nm[n] = 0;
    r = b[0];
    if (r == 2 && !kinds) r = 0;       // a link a 0, as ureaddir says without UREADDIR_KINDS
    return r;
}
int ukill(int pid, int sig)           { return __c4ix_syscall(SYS_KILL, pid, sig, 0); }
int umsleep(int ms)                   { return __c4ix_syscall(SYS_SLEEP, ms, 0, 0); }
int uavail(int fd)                    { return __c4ix_syscall(SYS_AVAIL, fd, 0, 0); }
int uintr(int pid)                    { return __c4ix_syscall(SYS_INTR, pid, 0, 0); }
int udiscard(int fd)                  { return __c4ix_syscall(SYS_DISCARD, fd, 0, 0); }
int ucloexec(int fd, int on)          { return __c4ix_syscall(SYS_CLOEXEC, fd, on, 0); }
int ustat(char *path, long *out)      { return __c4ix_syscall(SYS_STAT, (long)path, (long)out, 0); }
int uunlink(char *path)               { return __c4ix_syscall(SYS_UNLINK, (long)path, 0, 0); }
int urename(char *path, char *nn)     { return __c4ix_syscall(SYS_RENAME, (long)path, (long)nn, 0); }
int ulazyfile(char *p, char *h, int n) { return __c4ix_syscall(SYS_LAZYFILE, (long)p, (long)h, n); }
int urelazy(char *p, char *h, int s)  { return __c4ix_syscall(SYS_RELAZY, (long)p, (long)h, s); }
int ustack(int bytes)                 { return __c4ix_syscall(SYS_STACK, bytes, 0, 0); }

int uaffinity(int id, int mask)       { return __c4ix_syscall(SYS_AFFINITY, id, mask, 0); }
int unice(int id, int nice)           { return __c4ix_syscall(SYS_NICE, id, nice, 0); }
int ugeteuid()                        { return __c4ix_syscall(SYS_CRED, CR_ID, 1, 0); }
// is this task root: if not, "ME: only root may WHAT" said, and 0 (plan-users.md U3)
int uroot(char *me, char *what) {
    if (!ugeteuid()) return 1;
    ufprintf(STDERR, "%s: only root may %s\n", me, what);
    return 0;
}
// become user NAME for good (plan-nonroot.md NR1): a server that has had of
// root's what it needed (its port) runs on as its own user. Its uid and gid
// from /etc/passwd, no other group, real, effective and saved ids alike, and
// root's way back gone (checked). 0, or -1: no such user, or refused
int udropto(char *name) {
    char buf[8192], *p, *q;
    int n, len, uid, gid; long id[3], g[1];
    if ((n = uslurp("/etc/passwd", buf, 8191)) <= 0) return 0 - 1;
    buf[n] = 0;
    len = ustrlen(name);
    if (len == 0) return 0 - 1;
    p = buf;
    while (*p) {
        if (!ustrncmp(p, name, len) && p[len] == ':') {
            // NAME:PASSWORD:UID:GID:...
            q = p + len + 1;
            while (*q && *q != ':' && *q != 10) ++q;
            if (*q != ':' || q[1] < '0' || q[1] > '9') return 0 - 1;
            ++q;
            uid = uatoi(q);
            while (*q >= '0' && *q <= '9') ++q;
            if (*q != ':' || q[1] < '0' || q[1] > '9') return 0 - 1;
            gid = uatoi(q + 1);
            if (uid == 0) return 0 - 1;
            g[0] = gid;
            id[0] = gid; id[1] = gid; id[2] = gid;
            if (__c4ix_syscall(SYS_CRED, CR_SETGROUPS, (long)g, 1) != 0) return 0 - 1;
            if (__c4ix_syscall(SYS_CRED, CR_SETRESGID, (long)id, 0) != 0) return 0 - 1;
            id[0] = uid; id[1] = uid; id[2] = uid;
            if (__c4ix_syscall(SYS_CRED, CR_SETRESUID, (long)id, 0) != 0) return 0 - 1;
            // root's way back: refused, or this is not what it seems
            id[0] = 0; id[1] = 0; id[2] = 0;
            if (__c4ix_syscall(SYS_CRED, CR_SETRESUID, (long)id, 0) == 0) return 0 - 1;
            return ugeteuid() == uid ? 0 : 0 - 1;
        }
        while (*p && *p != 10) ++p;
        if (*p) ++p;
    }
    return 0 - 1;
}
int uioperm(int bits)                 { return __c4ix_syscall(SYS_IOPERM, bits, 0, 0); }
long umapfrom(long addr, int n)       { return __c4ix_syscall(SYS_MAPFROM, addr, n, 0); }
long umapfrom_pid(int pid, long addr, int n) { return __c4ix_syscall(SYS_MAPFROM, addr, n, pid); }
int ufdgive(int pid, int fd, int to)  { return __c4ix_syscall(SYS_FDGIVE, pid, fd, to); }

int spawn(char *path, int argc, char **argv) {
    return __c4ix_syscall(SYS_SPAWN, (long)path, argc, (long)argv);
}

// The kernel returns the child from the function that executed the
// syscall (sched_vfork), so this must execute it itself, through no
// helper: its caller is where the child goes on.
int vfork() { return __c4_opcode(0, 0, 0, SYS_VFORK); }
// fork, the same way: the child returns from here with 0 into the caller
// (libc's fork), which has a copy of all its memory; the parent gets the
// child's id, or -errno (sched_fork)
int ufork() { return __c4_opcode(0, 0, 0, SYS_FORK); }
int usigign(int sig, int how) { return __c4ix_syscall(SYS_SIGIGN, sig, how, 0); }
int uexecve(char *p, char **v, char **e) { return __c4ix_syscall(SYS_EXECVE, (long)p, (long)v, (long)e); }
int uwaitpid(int pid, long *st, int o) { return __c4ix_syscall(SYS_WAITPID, pid, (long)st, o); }
long ulseek(int fd, long off, int whence) { return __c4ix_syscall(SYS_LSEEK, fd, off, whence); }
int ulseek64(int fd, long *pos, int whence) { return __c4ix_syscall(SYS_LSEEK64, fd, (long)pos, whence); }
int ustat2(char *path, long *out, int n) { return __c4ix_syscall(SYS_STAT, (long)path, (long)out, n); }
int ufstat(int fd, long *out, int n)  { return __c4ix_syscall(SYS_FSTAT, fd, (long)out, n); }
int ulink(char *path, char *np)       { return __c4ix_syscall(SYS_LINK, (long)path, (long)np, 0); }
int usymlink(char *target, char *path) { return __c4ix_syscall(SYS_SYMLINK, (long)target, (long)path, 0); }
int ulstat2(char *path, long *out, int n) { return __c4ix_syscall(SYS_LSTAT, (long)path, (long)out, n); }
int ureadlink(char *path, char *buf, int len) { return __c4ix_syscall(SYS_READLINK, (long)path, (long)buf, len); }
int urealpath(char *path, char *buf, int len) { return __c4ix_syscall(SYS_REALPATH, (long)path, (long)buf, len); }
int uutime(char *path, long *tv, int flags) { return __c4ix_syscall(SYS_UTIME, (long)path, (long)tv, flags); }
int uclockset(long *ts)               { return __c4ix_syscall(SYS_CLOCK, 2, (long)ts, 0); }
int uopen3(char *path, int flags, int mode) { return __c4ix_syscall(SYS_OPEN, (long)path, flags, mode); }
int umkdir2(char *path, int mode)      { return __c4ix_syscall(SYS_MKDIR, (long)path, mode, 0); }
int ufaccess(char *path, int mode)     { return __c4ix_syscall(SYS_ACCESS, (long)path, mode & 7, mode & ACC_EFFECTIVE); }
int uumask(int mask)                   { return __c4ix_syscall(SYS_UMASK, mask, 0, 0); }
int uchmod(char *path, int mode)       { return __c4ix_syscall(253, (long)path, mode, 0); }      // SYS_CHMOD
int ufchmod(int fd, int mode)          { return __c4ix_syscall(253, fd, mode, 1); }
int uchown(char *path, int uid, int gid, int flags) { return __c4ix_syscall4(SYS_CHOWN, (long)path, uid, gid, flags); }
int ufdpath(int fd, char *buf, int len) { return __c4ix_syscall(SYS_FDPATH, fd, (long)buf, len); }
int umkfifo(char *path, int mode)      { return __c4ix_syscall(SYS_MKNOD, (long)path, 4096 | (mode & 4095), 0); }

// ---- the calendar (UTC: C4IX keeps no time zone) ----
// days to the date and back, H. Hinnant's civil_from_days and
// days_from_civil, in unsigned seconds (to 2106)
void ucivil(int s, int *f) {
    int d, sec, z, era, doe, yoe, y, doy, mp;
    d = (int)((unsigned)s / 86400);
    sec = (int)((unsigned)s % 86400);
    z = d + 719468;
    era = z / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    f[2] = doy - (153 * mp + 2) / 5 + 1;
    f[1] = mp < 10 ? mp + 3 : mp - 9;
    f[0] = f[1] <= 2 ? y + 1 : y;
    f[3] = sec / 3600; f[4] = sec / 60 % 60; f[5] = sec % 60;
    f[6] = (d + 4) % 7;
}
static int udays(int y, int m, int d) {
    int era, yoe, doy, doe;
    if (m <= 2) --y;
    era = y / 400;
    yoe = y - era * 400;
    doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
// N digits of S into *V: the text after them, or 0
static char *udate_num(char *s, int n, int *v) {
    *v = 0;
    while (n > 0) {
        if (*s < '0' || *s > '9') return 0;
        *v = *v * 10 + *s - '0';
        ++s; --n;
    }
    return s;
}
int uparsedate(char *s) {
    int y, mo, d, h, mi, se, v;
    if (*s == '@') {
        ++s; v = 0;
        if (!*s) return 0 - 1;
        while (*s >= '0' && *s <= '9') { v = v * 10 + *s - '0'; ++s; }
        return *s ? 0 - 1 : v;
    }
    h = 0; mi = 0; se = 0;
    if (!(s = udate_num(s, 4, &y)) || *s++ != '-' || !(s = udate_num(s, 2, &mo)) || *s++ != '-' || !(s = udate_num(s, 2, &d))) return 0 - 1;
    if (*s == ' ' || *s == 'T') {
        ++s;
        if (!(s = udate_num(s, 2, &h)) || *s++ != ':' || !(s = udate_num(s, 2, &mi))) return 0 - 1;
        if (*s == ':') { ++s; if (!(s = udate_num(s, 2, &se))) return 0 - 1; }
    }
    if (*s || y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 60) return 0 - 1;
    return udays(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
}
int uftruncate(int fd, int len)       { return __c4ix_syscall(SYS_FTRUNCATE, fd, len, 0); }
char **uenviron()                     { return (char **)__c4ix_syscall(SYS_ENVIRON, 0, 0, 0); }
int uenviron_set(char **env)          { return __c4ix_syscall(SYS_ENVIRON, 1, (long)env, 0); }

// ---- varargs, private to this image ----

// the stack's words, and past them va_arg's two for a wide one (__c4ix_vawide)
// and the newest list's place, from 1, 0 none
enum { UVA_STACK = 1024, UVA_WIDE = 1024, UVA_TOP = 1026, UVA_WORDS = 1027 };
// A list is dead once its function has returned: when a later one is made from
// as far up the stack as it was, or further. Where is &count + count, the slot
// its function's last argument takes: the function and all it calls are below
// it. (&count itself is too low: the arguments gathered here are popped before
// the call, so a function of many and with few locals makes its own calls
// from above that, and lost its list to the first of them.) So making one
// first drops those, and va_end does nothing. It took back as many words as the
// count before AP says, which is right only for a list that nothing was read
// from: after va_arg that word is an argument, for a va_copy the list is still
// in use, and a list left without va_end (Rise of the Triad's SoftError, its
// body compiled out; a longjmp) was never dropped. One that would not fit
// starts again at the bottom, over the oldest, never past the end.
// On the stack: where it was made, the list before it, then what va_start
// reads, the count and the arguments.
// A word of it: an int, the word, but under -mlp64 (plan-lp64), where an int
// is 4 bytes, a long. c4lc's list is words either way, and so are the places
// kept here (sp, an address)
#ifdef __c4_lp64__
typedef long uva_w;
#else
typedef int uva_w;
#endif
static uva_w *uva_stack;
static int  uva_vptr;

static long *uthr_tb();
uva_w *__c4cc_make_va(uva_w count) {
    long *tb; uva_w *st, *m, *arg; int vp; uva_w sp; int top;
    // &count is a fixed frame slot, so the call below cannot disturb
    // the argument walk that follows it.
    if (!uva_ready) libc4ix_ready();
    // a thread's own: its block's stack and place in it (threads, below)
    tb = uthr_tb();
    st = tb ? (uva_w *)tb[0] : uva_stack;
    vp = tb ? tb[1] : uva_vptr;
    sp = (uva_w)(&count + count);
    top = st[UVA_TOP];
    while (top && st[top - 1] <= sp) { vp = top - 1; top = st[top]; }
    if (vp < 0 || vp + count + 3 > UVA_STACK) { vp = 0; top = 0; }
    st[vp] = sp;
    st[vp + 1] = top;
    m = &st[vp + 2];
    st[UVA_TOP] = vp + 1;
    vp = vp + 3 + count;
    if (tb) tb[1] = vp; else uva_vptr = vp;
    arg = &count + count;
    m[0] = count;
    vp = 1;
    while (vp <= count) { m[vp] = *arg; ++vp; --arg; }
    return m;
}

// c4ix_user.h's va_end, and older programs' libc.h's: nothing to do (above)
void __c4ix_uva_adj(int n) { }

// libc.h's va_arg for a type of two words, a long long at 32 bits: past it in
// *AP, and where it is with its low word first. That is a copy, in two words
// past the stack's end, the thread's own as the stack is: good until the
// next one, and va_arg reads it at once.
uva_w *__c4ix_vawide(uva_w **ap) {
    long *tb; uva_w *d, *p;
    if (!uva_ready) libc4ix_ready();
    d = ((tb = uthr_tb()) ? (uva_w *)tb[0] : uva_stack) + UVA_WIDE;
    p = *ap;
    *ap = p + 2;
    d[0] = p[1];
    d[1] = p[0];
    return d;
}

// ---- stdio over write() ----

// ---- column output ----
//
// These helpers come from when libc4ix's printf took no width
// specifiers; it has since 8c53fff (uformat, below). ps and top still
// pad through them, so both look the same, and upadcycles scales a
// cycle count, which no printf width does.
// These build into the shared format buffer and flush once per
// call. Writing a character at a time would be one kernel round trip
// per character -- fine on a host, ruinous through a trap gateway.
static void upad_emit(char *s, int len, int width, int right) {
    char line[64];
    int n, i;

    n = 0;
    if (right) { while (n + len < width) { line[n] = ' '; ++n; } }
    i = 0;
    while (i < len && n < 63) { line[n] = s[i]; ++n; ++i; }
    if (!right) { while (n < width && n < 63) { line[n] = ' '; ++n; } }
    write(STDOUT, line, n);
}

// A column HEADING for a right-aligned numeric column: the label
// right-aligned in WIDTH, then the same trailing space upadnum and
// upadcycles emit. Headings built with this cannot drift out of step
// with their data, because both are given the same width.
int upadhdr(char *s, int width) {
    char line[64];
    int n, len, i;

    len = ustrlen(s);
    n = 0;
    while (n + len < width && n < 63) { line[n] = ' '; ++n; }
    i = 0;
    while (i < len && n < 63) { line[n] = s[i]; ++n; ++i; }
    if (n < 63) { line[n] = ' '; ++n; }
    write(STDOUT, line, n);
    return n;
}

int upadstr(char *s, int width) {
    int n;
    n = ustrlen(s);
    upad_emit(s, n, width, 0);
    return (n > width) ? n : width;
}

// Right-aligned integer in WIDTH columns, followed by one space.
// digits of V into BUF, most significant first; returns the length
static int upad_digits(int v, char *buf) {
    char tmp[24];
    int n, i, neg;

    neg = 0;
    if (v < 0) { neg = 1; v = -v; }
    n = 0;
    if (v == 0) { tmp[0] = '0'; n = 1; }
    while (v) { tmp[n] = '0' + v - (v / 10) * 10; ++n; v = v / 10; }
    if (neg) { tmp[n] = '-'; ++n; }
    i = 0;
    while (n) { --n; buf[i] = tmp[n]; ++i; }
    return i;
}

int upadnum(int v, int width) {
    char buf[24];
    int n;
    n = upad_digits(v, buf);
    buf[n] = ' ';
    upad_emit(buf, n + 1, width + 1, 1);
    return (n > width ? n : width) + 1;
}

// Cycle counts get large fast, so scale them the way C4KE's ps does.
//
// The two-word form: hi counts BILLIONS (sys.c's sys_taskinfo),
// so a value with a high word is already at least giga and is scaled
// from there. Nothing here is wider than an int, which is the point --
// one word overflowed at 2^31 and printed a negative number of cycles.
int upadcycles2(int hi, int lo, int width) {
    char buf[32];
    int whole, frac, n;
    char suffix;

    if (!hi) return upadcycles(lo, width);

    whole = hi;
    frac = lo / 1000000;                   // three decimals of the billions
    suffix = 'G';
    if (hi >= 1000000) { whole = hi / 1000000; frac = (hi / 1000) - whole * 1000; suffix = 'P'; }
    else if (hi >= 1000) { whole = hi / 1000; frac = hi - whole * 1000; suffix = 'T'; }

    n = upad_digits(whole, buf);
    buf[n] = '.'; ++n;
    buf[n] = '0' + frac / 100; ++n;
    buf[n] = '0' + (frac / 10) - (frac / 100) * 10; ++n;
    buf[n] = '0' + frac - (frac / 10) * 10; ++n;
    buf[n] = suffix; ++n;
    buf[n] = ' '; ++n;
    upad_emit(buf, n, width + 1, 1);
    return (n > width) ? n : width;
}

int upadcycles(int v, int width) {
    char buf[32];
    int whole, frac, n;

    whole = v;
    frac = -1;
    if (v >= 1000000) { whole = v / 1000000; frac = (v / 1000) - whole * 1000; }
    else if (v >= 1000) { whole = v / 1000; frac = v - whole * 1000; }

    n = upad_digits(whole, buf);
    if (frac >= 0) {
        buf[n] = '.'; ++n;
        buf[n] = '0' + frac / 100; ++n;
        buf[n] = '0' + (frac / 10) - (frac / 100) * 10; ++n;
        buf[n] = '0' + frac - (frac / 10) * 10; ++n;
        buf[n] = (v >= 1000000) ? 'M' : 'k'; ++n;
    }
    buf[n] = ' '; ++n;
    upad_emit(buf, n, width + 1, 1);
    return (n > width) ? n : width;
}

int uputchar(int c) {
    char b[2];
    b[0] = c;
    write(STDOUT, b, 1);
    return c;
}

int ustrlen(char *s) {
    int n;
    n = 0;
    while (s[n]) ++n;
    return n;
}

int ustrcmp(char *a, char *b) {
    int i;
    i = 0;
    while (a[i] && a[i] == b[i]) ++i;
    return a[i] - b[i];
}

// Copy src into dst and return the byte after the terminator, so
// callers can pack several strings into one buffer.
char *ustrcpy(char *dst, char *src) {
    int i;
    i = 0;
    while (src[i]) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
    return dst + i + 1;
}

// The rest of what programs kept writing for themselves (install, df,
// mount, cp, cc, persist ... each had its own num, join, cat or starts)
int ustrncmp(char *a, char *b, int n) {
    while (n > 0 && *a && *a == *b) { ++a; ++b; --n; }
    if (n <= 0) return 0;
    return (*a & 255) - (*b & 255);
}
int ustarts(char *s, char *prefix) {
    while (*prefix) { if (*s != *prefix) return 0; ++s; ++prefix; }
    return 1;
}
char *ustpcpy(char *dst, char *src) {
    while (*src) { *dst = *src; ++dst; ++src; }
    *dst = 0;
    return dst;
}
char *ustrcat(char *dst, char *src) {
    ustpcpy(dst + ustrlen(dst), src);
    return dst;
}
int uatoi(char *s) {
    int v, neg;
    while (*s == ' ' || *s == 9) ++s;
    neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;
    v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + *s - '0'; ++s; }
    return neg ? 0 - v : v;
}
char *uitoa(int v, char *buf) {
    char t[24];
    int n, k, neg;
    neg = v < 0;
    n = 0;
    // the digits from the last, of the value or (for the most negative)
    // of each step's remainder, so that -v is never needed
    k = 1;
    while (k || v) { k = v % 10; if (k < 0) k = 0 - k; t[n] = '0' + k; ++n; v = v / 10; k = 0; }
    k = 0;
    if (neg) { buf[k] = '-'; ++k; }
    while (n > 0) { --n; buf[k] = t[n]; ++k; }
    buf[k] = 0;
    return buf;
}
int utolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int utoupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int upathjoin(char *out, int max, char *dir, char *name) {
    int n, m;
    n = ustrlen(dir); m = ustrlen(name);
    // OUT may be DIR itself (install: dir/boot, then that/NAME): nothing of
    // it is touched before it is copied
    if (n + m + 2 > max) { out[0] = 0; return 0 - 1; }
    if (out != dir) ustrcpy(out, dir);
    if (!(n && dir[n - 1] == '/')) { out[n] = '/'; ++n; }
    ustrcpy(out + n, name);
    while (n + m > 1 && out[n + m - 1] == '/') { out[n + m - 1] = 0; --m; }
    return 0;
}
int uslurp(char *path, char *buf, int max) {
    int fd, got, r;
    buf[0] = 0;
    if ((fd = uopen(path, O_RD)) < 0) return 0 - 1;
    got = 0;
    while (got < max - 1 && (r = uread(fd, buf + got, max - 1 - got)) > 0) got = got + r;
    uclose(fd);
    buf[got] = 0;
    return got;
}

int uputs(char *s) {
    if (!s) s = "(null)";
    return write(STDOUT, s, ustrlen(s));
}

// Formatting accumulates into this buffer and flushes as one write:
// each character must NOT cost a syscall -- through the trap gateway
// that would be a kernel round trip per letter. Static is fine: one
// task per image.
enum { UFMT_BUF = 256 };
static char ufmt_buf[UFMT_BUF];
static long uprint_lock;      // uformat's buffer, one thread's at a time (threads, below)
static long *uthr_slot;
void umutex_lock(long *m);
void umutex_unlock(long *m);
static int  ufmt_n;
static int  ufmt_fd;

static void uflush() {
    if (ufmt_n) write(ufmt_fd, ufmt_buf, ufmt_n);
    ufmt_n = 0;
}

static void uputb(int c) {
    ufmt_buf[ufmt_n] = c; ++ufmt_n;
    if (ufmt_n == UFMT_BUF) uflush();
}

// printf's formatter is the kernel's (include/c4ix_fmt.h), so that a
// program's output does not depend on whether it went through here or
// through PRTF, which behind protected mode the kernel formats (sys.c's
// sys_vprintf): test-c4ix-fmt holds the two to each other. What it
// supports is there. Its characters go into the buffer above; a %s is
// the program's own memory, read as it is.
static void fmt_put(int to, int c) {
    uputb(c);
}

static int fmt_slen(int to, char *s, int max) {
    int n;
    n = 0;
    while (n < max && s[n]) ++n;
    return n;
}

#include "c4ix_fmt.h"

// va_end must see the va_list exactly where va_start left it (it
// re-reads the count slot), so the caller passes a copy. The word before
// the arguments is how many there are (__c4cc_make_va), so a format that
// asks for more gets 0s, not what lies past them. Returns characters
// written.
static int uformat(int fd, char *fmt, uva_w *walk) {
    char *fe;
    int n;

    ufmt_fd = fd;
    fe = fmt;
    while (*fe) ++fe;
    n = fmt_format(0, fmt, fe, walk, walk[-1]);
    uflush();
    return n;
}

int uprintf(char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;

    va_start(ap, fmt);
    walk = ap;
    if (uthr_slot) umutex_lock(&uprint_lock);
    n = uformat(STDOUT, fmt, walk);
    if (uthr_slot) umutex_unlock(&uprint_lock);
    va_end(ap);
    return n;
}

int ufprintf(int fd, char *fmt, ...) {
    va_list ap;
    va_list walk;
    int n;

    va_start(ap, fmt);
    walk = ap;
    if (uthr_slot) umutex_lock(&uprint_lock);
    n = uformat(fd, fmt, walk);
    if (uthr_slot) umutex_unlock(&uprint_lock);
    va_end(ap);
    return n;
}

// ---- threads (docs/c4ix-threads.md) ----
//
// A thread is a task in its program's memory (SYS_THREAD). Each has a
// block of its own, which its TLS word points at and the TLS slot gives
// back without a syscall (SYS_THREAD 6): its varargs stack, so that two
// threads' printf calls gather their arguments apart, and what it runs.
// The program's first thread has none (its word is 0): it keeps the
// globals, and a program that never makes a thread never reads the slot.
enum { SYS_THREAD = 241, SYS_FUTEX = 268,
       TB_VA = 0, TB_VP = 1, TB_FN = 2, TB_ARG = 3, TB_ERRNO = 4, TB_KEYS = 5,
       TB_N = 6 };

// this thread's block, or 0 for the first thread's (the globals)
static long *uthr_tb() { return uthr_slot ? (long *)*uthr_slot : 0; }

static void uthr_free(long *tb) {
    if (!tb) return;
    free((char *)tb[TB_VA]);
    free((char *)tb);
}

// a thread's first function: its block made its TLS word, then FN(ARG),
// and its end alone with what FN returned, which its join gets
static void uthr_start(long *tb) {
    long r;
    long (*fn)(long);
    __c4ix_syscall(SYS_THREAD, 4, (long)tb, 0);
    fn = (long (*)(long))tb[TB_FN];
    r = fn(tb[TB_ARG]);
    uthread_exit(r);
}

// a thread running FN(ARG), on a stack of STACK bytes (0: the default):
// its id, or -1
int uthread_create(long fn, long arg, int stack) {
    long *tb;
    int id;
    if (!uthr_slot) uthr_slot = (long *)__c4ix_syscall(SYS_THREAD, 6, 0, 0);
    if (!uthr_slot) return 0 - 1;
    if (!(tb = (long *)malloc(TB_N * sizeof(long)))) return 0 - 1;
    if (!(tb[TB_VA] = (long)malloc(UVA_WORDS * sizeof(uva_w)))) { free((char *)tb); return 0 - 1; }
    ((uva_w *)tb[TB_VA])[UVA_TOP] = 0;
    tb[TB_VP] = 0;
    tb[TB_ERRNO] = 0;
    tb[TB_KEYS] = 0;
    tb[TB_FN] = fn;
    tb[TB_ARG] = arg;
    if (stack > 0) ustack(stack);
    id = __c4ix_syscall(SYS_THREAD, 1, (long)uthr_start, (long)tb);
    if (stack > 0) ustack(0);
    if (id < 0) { uthr_free(tb); return 0 - 1; }
    return id;
}

// this thread's keys' destructors (pthread_key_create sets it; 0: no keys)
static long ukey_end;

// this thread done, V its join's; the first thread's is its program's exit
void uthread_exit(long v) {
    long *tb;
    void (*f)(long);
    if (!(tb = uthr_tb())) { uexit(v); return; }
    if (tb[TB_KEYS] && ukey_end) { f = (void (*)(long))ukey_end; f((long)tb); }
    uthr_free(tb);
    __c4ix_syscall(SYS_THREAD, 2, v, 0);
}

// thread ID's end, waited for: 0 and its value at *RET (if not 0), or -1
int uthread_join(int id, long *ret) {
    long r;
    r = uwait(id);
    if (ret) *ret = r;
    return 0;
}

int uthread_self() { return __c4ix_syscall(SYS_THREAD, 3, 0, 0); }

// for libc (unix.c, stdio.c): this thread's block (0: the first thread),
// and whether the program has made a thread yet
long *__c4ix_tb() { return uthr_tb(); }
int __c4ix_threads() { return uthr_slot != 0; }

// A mutex is a word: 0 free, 1 held, 2 held with some waiting (Drepper's
// "Futexes are tricky", mutex 2). Its waits are the kernel's (SYS_FUTEX):
// an uncontended lock and unlock are one atomic each, no syscall. A program
// that has made no thread has nothing to be atomic against, and on one CPU
// an atomic is a trap (docs/c4ix-threads.md): it is the plain store then.
void umutex_lock(long *m) {
    int c;
    if (!uthr_slot && !*m) { *m = 1; return; }
    if ((c = __c4_cas((long)m, 0, 1)) == 0) return;
    if (c != 2) c = __c4_xchg((long)m, 2);
    while (c != 0) {
        __c4ix_syscall(SYS_FUTEX, 1, (long)m, 2);
        c = __c4_xchg((long)m, 2);
    }
}
int umutex_trylock(long *m) {
    if (!uthr_slot) { if (*m) return 0 - 1; *m = 1; return 0; }
    return __c4_cas((long)m, 0, 1) == 0 ? 0 : 0 - 1;
}
void umutex_unlock(long *m) {
    if (!uthr_slot) { *m = 0; return; }
    if (__c4_fadd((long)m, 0 - 1) != 1) {
        *m = 0;
        __c4ix_syscall(SYS_FUTEX, 2, (long)m, 1);
    }
}

// A condition is a word counted up at each signal: a waiter sleeps while
// it still holds what it read before letting the mutex go, so a signal
// between the two is not lost.
void ucond_wait(long *c, long *m) {
    long s;
    s = *c;
    umutex_unlock(m);
    __c4ix_syscall(SYS_FUTEX, 1, (long)c, s);
    umutex_lock(m);
}
// ... until WHEN, seconds and nanoseconds by uclock's clock WHICH (1, the time
// since the boot; 0, the date, where there is one): 0 if the word changed, else
// -1. The kernel's milliseconds and the clock's nanoseconds do not turn over
// together, so a wait that ends a little before WHEN goes back for the rest.
static int cond_until(long *c, long *m, int which, long *when) {
    long now[2], s; int ms;
    s = *c;
    umutex_unlock(m);
    while (*c == s) {
        if (which || uclock(0, now) < 0) uclock(1, now);
        ms = when[0] - now[0];
        if (ms > 130000) ms = 130000;       // (37 hours is the kernel's most)
        ms = ms < -1 ? 0 : ms * 1000 + (when[1] - now[1] + 999999) / 1000000;
        if (ms <= 0) break;
        __c4ix_syscall(SYS_FUTEX, 3 + ms * 16, (long)c, s);
    }
    umutex_lock(m);
    return *c != s ? 0 : 0 - 1;
}
// ... and for at most MS milliseconds
int ucond_timedwait(long *c, long *m, int ms) {
    long when[2];
    uclock(1, when);
    if (ms > 0) {
        when[0] = when[0] + ms / 1000;
        when[1] = when[1] + ms % 1000 * 1000000;
        if (when[1] >= 1000000000) { when[1] = when[1] - 1000000000; ++when[0]; }
    }
    return cond_until(c, m, 1, when);
}
void ucond_signal(long *c)   { __c4_fadd((long)c, 1); __c4ix_syscall(SYS_FUTEX, 2, (long)c, 1); }
void ucond_broadcast(long *c) { __c4_fadd((long)c, 1); __c4ix_syscall(SYS_FUTEX, 2, (long)c, 0); }

// FN run once, by the first to ask; the rest wait for it to have run
void uonce(long *o, long fn) {
    int (*f)();
    if (*o == 2) return;
    if (__c4_cas((long)o, 0, 1) == 0) {
        f = (int (*)())fn;
        f();
        __c4_xchg((long)o, 2);
        __c4ix_syscall(SYS_FUTEX, 2, (long)o, 0);
        return;
    }
    while (*o != 2) __c4ix_syscall(SYS_FUTEX, 1, (long)o, 1);
}

// The POSIX names (libc/include/pthread.h), for ports: a pthread_t, a
// mutex, a condition and a once are each a word. An attribute is a word too:
// a thread's is its stack's bytes, with 1 for a detached one (a thread no one
// joins is reaped anyway); a mutex's its type; a condition's its clock.
int pthread_create(long *t, long attr, long fn, long arg) {
    int id;
    if ((id = uthread_create(fn, arg, attr ? *(long *)attr & ~7 : 0)) < 0) return 11;      // EAGAIN
    *t = id;
    return 0;
}
int pthread_detach(long t)                     { return 0; }
int pthread_attr_init(long *a)                 { *a = 0; return 0; }
int pthread_attr_destroy(long *a)              { return 0; }
int pthread_attr_setstacksize(long *a, int n) {
    if (n < 16384 || n > 16777216) return 22;            // EINVAL
    *a = (*a & 7) | ((n + 7) & ~7);
    return 0;
}
int pthread_attr_getstacksize(long *a, int *n) { *n = *a & ~7; return 0; }
int pthread_attr_setdetachstate(long *a, int s) { *a = (*a & ~7) | (s != 0); return 0; }
int pthread_attr_getdetachstate(long *a, int *s) { *s = *a & 1; return 0; }
int pthread_join(long t, long *ret)            { return uthread_join(t, ret); }
void pthread_exit(long v)                      { uthread_exit(v); }
long pthread_self()                            { return uthread_self(); }
int pthread_equal(long a, long b)              { return a == b; }
int pthread_mutexattr_init(long *a)            { *a = 0; return 0; }
int pthread_mutexattr_destroy(long *a)         { return 0; }
int pthread_mutexattr_settype(long *a, int k)  { if (k < 0 || k > 2) return 22; *a = k; return 0; }
int pthread_mutexattr_gettype(long *a, int *k) { *k = *a; return 0; }

// A recursive mutex's word is the address of a block: the lock proper, whose
// it is (the thread's block, 1 for the first thread's), and how deep. An
// address is never 0, 1 or 2, a plain mutex's values.
enum { RM_LK = 0, RM_OWN = 1, RM_DEEP = 2, RM_N = 3 };
#define PM_REC(m) (*(m) & ~3)
static long uthr_me() { long *tb; tb = uthr_tb(); return tb ? (long)tb : 1; }

int pthread_mutex_init(long *m, long attr) {
    long *b;
    *m = 0;
    if (!attr || *(long *)attr != 1) return 0;
    if (!(b = (long *)malloc(RM_N * sizeof(long)))) return 12;   // ENOMEM
    b[RM_LK] = 0; b[RM_OWN] = 0; b[RM_DEEP] = 0;
    *m = (long)b;
    return 0;
}
int pthread_mutex_destroy(long *m) {
    if (PM_REC(m)) free((char *)*m);
    *m = 0;
    return 0;
}
int pthread_mutex_lock(long *m) {
    long *b, me;
    if (!PM_REC(m)) { umutex_lock(m); return 0; }
    b = (long *)*m;
    me = uthr_me();
    if (b[RM_OWN] == me) { ++b[RM_DEEP]; return 0; }
    umutex_lock(b);
    b[RM_OWN] = me;
    b[RM_DEEP] = 1;
    return 0;
}
int pthread_mutex_trylock(long *m) {
    long *b, me;
    if (!PM_REC(m)) return umutex_trylock(m) ? 16 : 0;         // EBUSY
    b = (long *)*m;
    me = uthr_me();
    if (b[RM_OWN] == me) { ++b[RM_DEEP]; return 0; }
    if (umutex_trylock(b)) return 16;
    b[RM_OWN] = me;
    b[RM_DEEP] = 1;
    return 0;
}
int pthread_mutex_unlock(long *m) {
    long *b;
    if (!PM_REC(m)) { umutex_unlock(m); return 0; }
    b = (long *)*m;
    if (b[RM_OWN] != uthr_me()) return 1;                      // EPERM
    if (--b[RM_DEEP] == 0) { b[RM_OWN] = 0; umutex_unlock(b); }
    return 0;
}

// A condition's word counts its signals by 2; its low bit is the clock its
// timed waits go by, 1 the monotonic one.
int pthread_condattr_init(long *a)             { *a = 0; return 0; }
int pthread_condattr_destroy(long *a)          { return 0; }
int pthread_condattr_setclock(long *a, int id) { if (id != 0 && id != 1) return 22; *a = id; return 0; }
int pthread_condattr_getclock(long *a, int *id) { *id = *a; return 0; }
int pthread_cond_init(long *c, long attr)      { *c = attr && *(long *)attr == 1; return 0; }
int pthread_cond_destroy(long *c)              { return 0; }
// a wait, until WHEN (0: no limit), with the mutex let go whole, however deep:
// 0 if the word changed
static int pc_wait(long *c, long *m, long *when) {
    long *b, own; int deep, r;
    if (!PM_REC(m)) b = 0;
    else {
        b = (long *)*m;
        own = b[RM_OWN]; deep = b[RM_DEEP];
        b[RM_OWN] = 0;
        m = b;
    }
    r = 0;
    if (!when) ucond_wait(c, m);
    else r = cond_until(c, m, *c & 1, when);
    if (b) { b[RM_OWN] = own; b[RM_DEEP] = deep; }
    return r;
}
int pthread_cond_wait(long *c, long *m)        { pc_wait(c, m, 0); return 0; }
int pthread_cond_timedwait(long *c, long *m, long *when) {
    if (when[1] < 0 || when[1] >= 1000000000) return 22;       // EINVAL
    return pc_wait(c, m, when) ? 110 : 0;                      // ETIMEDOUT
}
int pthread_cond_signal(long *c)               { __c4_fadd((long)c, 2); __c4ix_syscall(SYS_FUTEX, 2, (long)c, 1); return 0; }
int pthread_cond_broadcast(long *c)            { __c4_fadd((long)c, 2); __c4ix_syscall(SYS_FUTEX, 2, (long)c, 0); return 0; }

// A reader-writer lock: {mutex, condition, readers, writing}. Readers go in
// whenever no one writes, so one may take it again (glibc's default too).
enum { RW_M = 0, RW_C = 1, RW_R = 2, RW_W = 3 };
int pthread_rwlock_init(long *l, long attr)    { l[RW_M] = 0; l[RW_C] = 0; l[RW_R] = 0; l[RW_W] = 0; return 0; }
int pthread_rwlock_destroy(long *l)            { return 0; }
static int rw_take(long *l, int w, int wait) {
    int r;
    r = 0;
    umutex_lock(l + RW_M);
    while (l[RW_W] || (w && l[RW_R])) {
        if (!wait) { r = 16; break; }                          // EBUSY
        ucond_wait(l + RW_C, l + RW_M);
    }
    if (!r) { if (w) l[RW_W] = 1; else ++l[RW_R]; }
    umutex_unlock(l + RW_M);
    return r;
}
int pthread_rwlock_rdlock(long *l)             { return rw_take(l, 0, 1); }
int pthread_rwlock_tryrdlock(long *l)          { return rw_take(l, 0, 0); }
int pthread_rwlock_wrlock(long *l)             { return rw_take(l, 1, 1); }
int pthread_rwlock_trywrlock(long *l)          { return rw_take(l, 1, 0); }
int pthread_rwlock_unlock(long *l) {
    umutex_lock(l + RW_M);
    if (l[RW_W]) l[RW_W] = 0;
    else if (l[RW_R]) --l[RW_R];
    umutex_unlock(l + RW_M);
    if (!l[RW_R] && uthr_slot) ucond_broadcast(l + RW_C);
    return 0;
}

// Keys: each thread's words by key, in a table it makes at its first
// pthread_setspecific (the first thread's is ukey_first). A key is its place
// in the table plus 1, never 0, which glib's GPrivate means "none yet" by.
enum { UKEYS = 128 };
static long *ukey_dtor;         // each key's destructor; 1, no destructor; 0, a free place
static long *ukey_first;
static long ukey_lk;

static long *ukey_tab(int make) {
    long *tb, *k;
    tb = uthr_tb();
    k = tb ? (long *)tb[TB_KEYS] : ukey_first;
    if (k || !make || !(k = (long *)malloc(UKEYS * sizeof(long)))) return k;
    memset(k, 0, UKEYS * sizeof(long));
    if (tb) tb[TB_KEYS] = (long)k; else ukey_first = k;
    return k;
}
// thread TB's end (uthread_exit): its values to their destructors, again
// while one sets another, four times at most; then its table
static void ukey_ending(long tb) {
    long *k; int i, n; long v; int round;
    void (*f)(long);
    k = (long *)((long *)tb)[TB_KEYS];
    round = 0;
    n = 1;
    while (n && round < 4) {
        n = 0;
        i = 0;
        while (i < UKEYS) {
            if ((v = k[i])) {
                k[i] = 0;
                if (ukey_dtor[i] > 1 || ukey_dtor[i] < 0) { f = (void (*)(long))ukey_dtor[i]; f(v); n = 1; }
            }
            ++i;
        }
        ++round;
    }
    free((char *)k);
}
int pthread_key_create(int *key, long dtor) {
    int i; long *d;
    umutex_lock(&ukey_lk);
    if (!ukey_dtor && (d = (long *)malloc(UKEYS * sizeof(long)))) { memset(d, 0, UKEYS * sizeof(long)); ukey_dtor = d; }
    i = 0;
    while (ukey_dtor && i < UKEYS && ukey_dtor[i]) ++i;
    if (ukey_dtor && i < UKEYS) ukey_dtor[i] = dtor ? dtor : 1;
    else i = 0 - 1;
    ukey_end = (long)ukey_ending;
    umutex_unlock(&ukey_lk);
    if (i < 0) return ukey_dtor ? 11 : 12;                     // EAGAIN, ENOMEM
    *key = i + 1;
    return 0;
}
// (a value another thread has under it stays there, as POSIX lets it, until
// the key's place is another's: that one is given 0 only in this thread)
int pthread_key_delete(int key) {
    long *k;
    if (key < 1 || key > UKEYS || !ukey_dtor || !ukey_dtor[key - 1]) return 22;
    if ((k = ukey_tab(0))) k[key - 1] = 0;
    ukey_dtor[key - 1] = 0;
    return 0;
}
long pthread_getspecific(int key) {
    long *k;
    if (key < 1 || key > UKEYS || !(k = ukey_tab(0))) return 0;
    return k[key - 1];
}
int pthread_setspecific(int key, long v) {
    long *k;
    if (key < 1 || key > UKEYS || !ukey_dtor || !ukey_dtor[key - 1]) return 22;
    if (!(k = ukey_tab(v != 0))) return v ? 12 : 0;
    k[key - 1] = v;
    return 0;
}
int pthread_once(long *o, long fn)             { uonce(o, fn); return 0; }

// ---- startup ----
//
// Setup happens ON DEMAND, not only from the constructor, because a
// constructor cannot know it runs first. The program's OWN
// constructors are in the same list as this one, and one of them can
// make a syscall, or printf, before this has run -- for want of an
// ordering guarantee the C4R format does not actually give us (the
// priority field exists but load-c4r.c never reads it). (It once also
// picked the gate's door, and a call through an empty systable was a
// call to address zero from the first line of a program.)
//
// So every entry point that needs the library checks. The constructor
// stays, because doing it once up front is still cheaper than the
// branch being taken later, and because it keeps the common case
// exactly as it was.
static void libc4ix_ready() {
    if (uva_ready) return;
    uva_ready = 1;
    uva_stack = malloc(sizeof(uva_w) * UVA_WORDS);
    memset(uva_stack, 0, sizeof(uva_w) * UVA_WORDS);
    uva_vptr = 0;
}

// Returns C4DOS_REFUSE to decline the program: C4DOS's run_program
// treats that one value as "do not run this", which is the only way a
// transient can decline (there is no exit that does not halt the
// machine). Without it a C4IX binary typed at the A> prompt trap-storms
// on its first write() and takes the session down with it.
static int __attribute__((constructor)) libc4ix_init() {
    // 1127037010 is C4DOS_REFUSE ('C','4','D','R'): a DISTINGUISHED
    // value, because a constructor with no return statement returns
    // whatever was in the accumulator. See src/c4dos/c4dos.c.
    if (__c4dos_api && __c4dos_api[0] == 4404292) {
        printf("C4DOS: This application requires C4IX.\n");
        return 1127037010;
    }
    libc4ix_ready();
    return 0;
}
