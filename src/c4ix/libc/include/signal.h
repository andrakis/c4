// signal.h -- signals with handlers (src/c4ix/libc/posix.c), Linux's
// numbers. A handler runs as the kernel runs C4KE's: on the task's
// stack, between two instructions, after which a call that was waiting
// waits again (SA_RESTART, whatever sa_flags say). Blocking is the
// library's: a blocked signal waits until sigprocmask lets it through.
// With no handler, SIGHUP, SIGINT, SIGQUIT, SIGTERM, SIGKILL, SIGALRM and
// SIGPIPE end the task (the last two since c4pc-sigdfl, as POSIX has them),
// and the rest do nothing. libc sends SIGPIPE for a write with no reader
// (a pipe, FIFO or socketpair, a connection over), but for send's
// MSG_NOSIGNAL; ignored, the write says EPIPE alone.

#ifndef __C4IX_SIGNAL_H
#define __C4IX_SIGNAL_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

// macros, as C has them: programs ask #ifdef SIGWINCH (nano, ncurses, Busybox)
#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGILL    4
#define SIGTRAP   5
#define SIGABRT   6
#define SIGBUS    7
#define SIGFPE    8
#define SIGKILL   9
#define SIGUSR1   10
#define SIGSEGV   11
#define SIGUSR2   12
#define SIGPIPE   13
#define SIGALRM   14
#define SIGTERM   15
#define SIGSTKFLT 16
#define SIGCHLD   17
#define SIGCONT   18
#define SIGSTOP   19
#define SIGTSTP   20
#define SIGTTIN   21
#define SIGTTOU   22
#define SIGURG    23
#define SIGXCPU   24
#define SIGXFSZ   25
#define SIGVTALRM 26
#define SIGPROF   27
#define SIGWINCH  28
#define SIGIO     29
#define SIGPWR    30
#define SIGSYS    31
#define NSIG 65
#define _NSIG NSIG
#define SIGIOT SIGABRT
#define SIGPOLL SIGIO
#define SIGCLD SIGCHLD

typedef void (*sighandler_t)(int);
// ... and the BSDs' name for it (bsd-games' signal.h asks for it)
typedef sighandler_t sig_t;
typedef int sig_atomic_t;
#define SIG_DFL ((sighandler_t)0)
#define SIG_IGN ((sighandler_t)1)
#define SIG_ERR ((sighandler_t)-1)

typedef struct __c4ix_sigset { unsigned int __bits[2]; } sigset_t;
struct sigaction {
    sighandler_t sa_handler;
    sigset_t sa_mask;
    int sa_flags;
};
// one handler: SA_SIGINFO's is called with the number alone
#define sa_sigaction sa_handler
// what an SA_SIGINFO handler may be given (POSIX). C4IX calls each handler
// with the signal's number alone, so none is ever filled in or passed;
// perl.h declares its handlers' third argument with it (plan-perl P3)
union sigval { int sival_int; void *sival_ptr; };
typedef struct __c4ix_siginfo {
    int si_signo;
    int si_errno;
    int si_code;
    int si_pid;
    int si_uid;
    int si_status;
    void *si_addr;
    long si_band;
    union sigval si_value;
} siginfo_t;
#define SA_NOCLDSTOP 1
#define SA_NOCLDWAIT 2
#define SA_SIGINFO 4
#define SA_ONSTACK 0x08000000
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000L
#define SA_ONESHOT SA_RESETHAND
#define SA_NOMASK SA_NODEFER
// #defines, not an enum: perl's POSIX gives each only #ifdef it
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2

sighandler_t signal(int sig, sighandler_t h);
int sigaction(int sig, const struct sigaction *act, struct sigaction *old);
int sigprocmask(int how, const sigset_t *set, sigset_t *old);
int pthread_sigmask(int how, const sigset_t *set, sigset_t *old);
int sigsuspend(const sigset_t *mask);
int sigpending(sigset_t *set);               // come while blocked, and waiting
int sigwait(const sigset_t *set, int *sig);        // one of SET, blocked, taken when it waits (L7)
int sigemptyset(sigset_t *s);
int sigfillset(sigset_t *s);
int sigaddset(sigset_t *s, int sig);
int sigdelset(sigset_t *s, int sig);
int sigismember(const sigset_t *s, int sig);
int sigisemptyset(const sigset_t *s);
int kill(int pid, int sig);
int raise(int sig);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
