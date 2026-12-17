// bareu.c -- the rest of libc4ix that a program linked with libc and
// bare.c needs, with no C4IX under it: varargs, and the few libc4ix calls
// libarc's archive.c makes (ualloc, uprintf, ufprintf), over libc's own.
// Compiled with -fno-builtin, as libc is, so malloc here is libc's, and
// what ualloc gives, libc's free takes back.

#include "libc.h"

// ---- varargs: libc4ix's, as c4lc's variadic calls expect them ----
//
// c4lc gathers a variadic call's arguments with __c4cc_make_va, on a stack
// of its own, and va_end gives them back (__c4ix_uva_adj). A stack per
// program: on the bare machine and under C4DOS there is one task.
enum { UVA_STACK = 1024 };
// A variadic function that never calls va_end -- Rise of the Triad's
// SoftError is one, its body compiled out -- leaves its arguments on the
// stack, and the stack grew past its end into whatever the heap put after
// it (the game's zone). So a list that would not fit starts again at the
// bottom: one left behind is overwritten, never written past.
static int *uva_stack;
static int  uva_vptr;
static int *uva_m_ptr;
static int *uva_m_arg;
static int  uva_m_n;

int *__c4cc_make_va(int count) {
    // &count is a fixed frame slot, so the call below cannot disturb
    // the argument walk that follows it.
    if (!uva_stack) uva_stack = (int *)malloc(sizeof(int) * UVA_STACK);
    uva_m_n   = count;
    uva_m_arg = &count + count;
    if (uva_vptr < 0 || uva_vptr + count + 1 > UVA_STACK) uva_vptr = 0;
    uva_m_ptr = &uva_stack[uva_vptr];

    uva_stack[uva_vptr] = count; ++uva_vptr;
    while (uva_m_n--) {
        uva_stack[uva_vptr] = *uva_m_arg; ++uva_vptr;
        --uva_m_arg;
    }
    return uva_m_ptr;
}

void __c4ix_uva_adj(int n) {
    uva_vptr = uva_vptr - n;
    if (uva_vptr < 0) uva_vptr = 0;
}

// ---- what archive.c asks of libc4ix ----
int *ualloc(int bytes) { return (int *)malloc(bytes); }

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
int *__c4ix_tb() { return 0; }
int __c4ix_threads() { return 0; }
static int wide_pair[2];
int *__c4ix_va_wide(int **ap) { wide_pair[0] = (*ap)[1]; wide_pair[1] = (*ap)[0]; *ap = *ap + 2; return wide_pair; }
void umutex_lock(int *m) { }
void umutex_unlock(int *m) { }

// no sockets here: dup and dup2 have no socket options to copy (net.c)
void __libc_net_dup(int from, int to) { }
// ... and no O_NONBLOCK: read's -1 is EBADF (unix.c)
int __libc_io_errno(int fd) { return EBADF; }
int __libc_wr_errno(int fd) { return EBADF; }
// libc4ix's write hook, which unix.c names: bare.c's write has none to call
void (*__c4ix_write_err)(int fd);

// signal() and raise() are bare.c's, over the machine's own signal handler

// the bare machine has no ptys (unix.c's isatty asks)
int __libc_ptykind(int fd) { return 0; }
int __libc_tty_in(int fd, char *buf, int n) { return n; }
