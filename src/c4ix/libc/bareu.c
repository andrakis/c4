// bareu.c -- the rest of libc4ix that a program linked with libc and
// bare.c needs, with no C4IX under it: varargs, and the few libc4ix calls
// libarc's archive.c makes (ualloc, ustrlen, uprintf, ufprintf), over libc's own.
// Compiled with -fno-builtin, as libc is, so malloc here is libc's, and
// what ualloc gives, libc's free takes back.

#include "libc.h"

// ---- varargs: libc4ix's, as c4lc's variadic calls expect them ----
//
// c4lc gathers a variadic call's arguments with __c4cc_make_va, on a stack
// of its own, where libc4ix.c says how long a list lives. A stack per
// program: on the bare machine and under C4DOS there is one task.
enum { UVA_STACK = 1024, UVA_TOP = 1024, UVA_WORDS = 1025 };
static int *uva_stack;
static int  uva_vptr;

int *__c4cc_make_va(int count) {
    int *st, *m, *arg, vp, sp, top;
    // &count is a fixed frame slot, so the call below cannot disturb
    // the argument walk that follows it.
    if (!uva_stack) {
        uva_stack = (int *)malloc(sizeof(int) * UVA_WORDS);
        uva_stack[UVA_TOP] = 0;
    }
    st = uva_stack;
    vp = uva_vptr;
    sp = (int)(&count + count);
    top = st[UVA_TOP];
    while (top && st[top - 1] <= sp) { vp = top - 1; top = st[top]; }
    if (vp < 0 || vp + count + 3 > UVA_STACK) { vp = 0; top = 0; }
    st[vp] = sp;
    st[vp + 1] = top;
    m = &st[vp + 2];
    st[UVA_TOP] = vp + 1;
    uva_vptr = vp + 3 + count;
    arg = &count + count;
    m[0] = count;
    vp = 1;
    while (vp <= count) { m[vp] = *arg; ++vp; --arg; }
    return m;
}

// libc.h's va_arg for a long long at 32 bits: libc4ix.c's
int *__c4ix_vawide(int **ap) {
    static int d[2];
    int *p;
    p = *ap;
    *ap = p + 2;
    d[0] = p[1];
    d[1] = p[0];
    return d;
}

// ---- what archive.c asks of libc4ix ----
int *ualloc(int bytes) { return (int *)malloc(bytes); }
int ustrlen(char *s) { return (int)strlen(s); }

int uprintf(char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vprintf(fmt, ap);
    va_end(ap);
    return n;
}

int ufprintf(int fd, char *fmt, ...) {
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vfprintf(fd == 2 ? stderr : stdout, fmt, ap);
    va_end(ap);
    return n;
}

// Threads (docs/c4ix-threads.md): none on a bare machine, so libc's errno
// is errno itself and its FILEs are never locked (unix.c, stdio.c)
long *__c4ix_tb() { return 0; }
int __c4ix_threads() { return 0; }
void umutex_lock(long *m) { }
void umutex_unlock(long *m) { }

// no sockets here: dup and dup2 have no socket options to copy (net.c)
void __libc_net_dup(int from, int to) { }
// ... and no O_NONBLOCK: read's -1 is EBADF (unix.c)
int __libc_io_errno(int fd) { return EBADF; }
int __libc_wr_errno(int fd) { return EBADF; }
// ... and no signal handlers to cut a wait short (posix.c's sig_tramp)
int __libc_eintr() { return 0; }
// libc4ix's write hook, which unix.c names: bare.c's write has none to call
void (*__c4ix_write_err)(int fd);

// signal() and raise() are bare.c's, over the machine's own signal handler

// the bare machine has no ptys, and its 0 to 2 are its console, the
// terminal there is (posix.c's isatty asks C4IX what an fd is)
int __libc_ptykind(int fd) { return 0; }
int isatty(int fd) {
    if (fd >= 0 && fd <= 2) return 1;
    errno = fd < 0 ? EBADF : ENOTTY;
    return 0;
}
int __libc_tty_in(int fd, char *buf, int n) { return n; }

// system: no shell here (C4IX's libc runs /bin/sh, posix.c): system(0)
// says there is none, and anything else fails
int system(char *cmd) {
    if (!cmd) return 0;
    errno = ENOSYS;
    return -1;
}
