// spawn.h -- posix_spawn and posix_spawnp, with their file actions and
// attributes (posix.c): a program started by vfork and execve, so without
// the MMU too. gnulib's spawn-pipe and execute (m4's syscmd, bison and
// flex running m4) use these when the libc has them.
//
// C4IX's own limits: a blocked signal is the library's (signal.h), so a
// new image starts with none blocked, whatever POSIX_SPAWN_SETSIGMASK
// asks; and there is one scheduling policy (sched.h), so there are no
// sched_param calls. POSIX_SPAWN_SETSIGDEF ends the ignoring of each
// signal it names in the child (the kernel's mark, which execve keeps).
#ifndef __C4IX_SPAWN_H
#define __C4IX_SPAWN_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include <signal.h>

// glibc's numbers
#define POSIX_SPAWN_RESETIDS      0x01
#define POSIX_SPAWN_SETPGROUP     0x02
#define POSIX_SPAWN_SETSIGDEF     0x04
#define POSIX_SPAWN_SETSIGMASK    0x08
#define POSIX_SPAWN_SETSCHEDPARAM 0x10
#define POSIX_SPAWN_SETSCHEDULER  0x20
#define POSIX_SPAWN_USEVFORK      0x40
#define POSIX_SPAWN_SETSID        0x80

typedef struct __c4ix_spawnattr {
    int __flags;
    pid_t __pgrp;
    sigset_t __sd;          // SETSIGDEF's signals
    sigset_t __ss;          // SETSIGMASK's mask
} posix_spawnattr_t;

struct __c4ix_spawn_act;
typedef struct __c4ix_spawn_acts {
    int __used, __cap;
    struct __c4ix_spawn_act *__acts;
} posix_spawn_file_actions_t;

int posix_spawn(pid_t *pid, const char *path, const posix_spawn_file_actions_t *acts,
                const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);
// PATH (or /bin:/usr/bin) searched for FILE when it has no /
int posix_spawnp(pid_t *pid, const char *file, const posix_spawn_file_actions_t *acts,
                 const posix_spawnattr_t *attr, char *const argv[], char *const envp[]);

int posix_spawn_file_actions_init(posix_spawn_file_actions_t *a);
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t *a);
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t *a, int fd, const char *path, int oflag, mode_t mode);
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t *a, int fd);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t *a, int fd, int newfd);
int posix_spawn_file_actions_addchdir(posix_spawn_file_actions_t *a, const char *path);   // POSIX 2024
int posix_spawn_file_actions_addfchdir(posix_spawn_file_actions_t *a, int fd);
int posix_spawn_file_actions_addchdir_np(posix_spawn_file_actions_t *a, const char *path); // glibc's names
int posix_spawn_file_actions_addfchdir_np(posix_spawn_file_actions_t *a, int fd);

int posix_spawnattr_init(posix_spawnattr_t *at);
int posix_spawnattr_destroy(posix_spawnattr_t *at);
int posix_spawnattr_getflags(const posix_spawnattr_t *at, short *flags);
int posix_spawnattr_setflags(posix_spawnattr_t *at, short flags);
int posix_spawnattr_getpgroup(const posix_spawnattr_t *at, pid_t *pg);
int posix_spawnattr_setpgroup(posix_spawnattr_t *at, pid_t pg);
int posix_spawnattr_getsigdefault(const posix_spawnattr_t *at, sigset_t *s);
int posix_spawnattr_setsigdefault(posix_spawnattr_t *at, const sigset_t *s);
int posix_spawnattr_getsigmask(const posix_spawnattr_t *at, sigset_t *s);
int posix_spawnattr_setsigmask(posix_spawnattr_t *at, const sigset_t *s);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif // __C4IX_SPAWN_H
