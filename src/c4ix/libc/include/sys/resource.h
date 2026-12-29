// sys/resource.h -- limits and usage: the structs and names, for the
// programs that mention them. Of the limits C4IX keeps the stack's
// (RLIMIT_STACK: a task's own, and what its spawns get, posix.c); the rest
// are unlimited, and setrlimit accepts and keeps nothing of them.

#ifndef __C4IX_SYS_RESOURCE_H
#define __C4IX_SYS_RESOURCE_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"
#include <sys/time.h>

typedef unsigned long rlim_t;
struct rlimit { rlim_t rlim_cur; rlim_t rlim_max; };
#define RLIM_INFINITY (~0UL)
// macros, as C's headers have them: a program asks #ifdef RLIMIT_STACK
// (Busybox's ulimit builds its options so)
#define RLIMIT_CPU     0
#define RLIMIT_FSIZE   1
#define RLIMIT_DATA    2
#define RLIMIT_STACK   3
#define RLIMIT_CORE    4
#define RLIMIT_RSS     5
#define RLIMIT_NPROC   6
#define RLIMIT_NOFILE  7
#define RLIMIT_MEMLOCK 8
#define RLIMIT_AS      9
struct rusage {
    struct timeval ru_utime;
    struct timeval ru_stime;
    long ru_maxrss, ru_ixrss, ru_idrss, ru_isrss, ru_minflt, ru_majflt, ru_nswap;
    long ru_inblock, ru_oublock, ru_msgsnd, ru_msgrcv, ru_nsignals, ru_nvcsw, ru_nivcsw;
};
enum { RUSAGE_SELF = 0, RUSAGE_CHILDREN = -1 };
enum { PRIO_PROCESS = 0, PRIO_PGRP = 1, PRIO_USER = 2 };
int getrlimit(int resource, struct rlimit *r);
// getrusage: the times times() knows (none of a task's own yet: 0), the
// rest 0. PostgreSQL's ShowUsage and SQLite's shell .timer call it
// (study-mariadb.md, gap L1)
int getrusage(int who, struct rusage *u);
int setrlimit(int resource, const struct rlimit *r);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
