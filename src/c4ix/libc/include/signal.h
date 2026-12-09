// signal.h -- signals with handlers (src/c4ix/libc/posix.c), Linux's
// numbers. A handler runs as the kernel runs C4KE's: on the task's
// stack, between two instructions, after which a call that was waiting
// waits again (SA_RESTART, whatever sa_flags say). Blocking is the
// library's: a blocked signal waits until sigprocmask lets it through.
// With no handler, SIGHUP, SIGINT, SIGQUIT, SIGTERM and SIGKILL end the
// task and the rest do nothing (SIGALRM and SIGPIPE included, which POSIX
// makes fatal).

#ifndef __C4IX_SIGNAL_H
#define __C4IX_SIGNAL_H 1
#include "libc.h"

enum { SIGHUP = 1, SIGINT = 2, SIGQUIT = 3, SIGILL = 4, SIGTRAP = 5, SIGABRT = 6, SIGBUS = 7,
       SIGFPE = 8, SIGKILL = 9, SIGUSR1 = 10, SIGSEGV = 11, SIGUSR2 = 12, SIGPIPE = 13,
       SIGALRM = 14, SIGTERM = 15, SIGSTKFLT = 16, SIGCHLD = 17, SIGCONT = 18, SIGSTOP = 19,
       SIGTSTP = 20, SIGTTIN = 21, SIGTTOU = 22, SIGURG = 23, SIGXCPU = 24, SIGXFSZ = 25,
       SIGVTALRM = 26, SIGPROF = 27, SIGWINCH = 28, SIGIO = 29, SIGPWR = 30, SIGSYS = 31 };
#define NSIG 65
#define _NSIG NSIG
#define SIGIOT SIGABRT
#define SIGPOLL SIGIO
#define SIGCLD SIGCHLD

typedef void (*sighandler_t)(int);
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
#define SA_NOCLDSTOP 1
#define SA_NOCLDWAIT 2
#define SA_SIGINFO 4
#define SA_ONSTACK 0x08000000
#define SA_RESTART 0x10000000
#define SA_NODEFER 0x40000000
#define SA_RESETHAND 0x80000000
#define SA_ONESHOT SA_RESETHAND
#define SA_NOMASK SA_NODEFER
enum { SIG_BLOCK = 0, SIG_UNBLOCK = 1, SIG_SETMASK = 2 };

sighandler_t signal(int sig, sighandler_t h);
int sigaction(int sig, struct sigaction *act, struct sigaction *old);
int sigprocmask(int how, sigset_t *set, sigset_t *old);
int pthread_sigmask(int how, sigset_t *set, sigset_t *old);
int sigsuspend(sigset_t *mask);
int sigemptyset(sigset_t *s);
int sigfillset(sigset_t *s);
int sigaddset(sigset_t *s, int sig);
int sigdelset(sigset_t *s, int sig);
int sigismember(sigset_t *s, int sig);
int sigisemptyset(sigset_t *s);
int kill(int pid, int sig);
int raise(int sig);

#endif
