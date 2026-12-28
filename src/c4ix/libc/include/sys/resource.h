// sys/resource.h -- limits and usage: the structs and names, for the
// programs that mention them. C4IX keeps neither: getrlimit says there is
// no limit, and setrlimit accepts and keeps nothing (posix.c)

#ifndef __C4IX_SYS_RESOURCE_H
#define __C4IX_SYS_RESOURCE_H 1
#include "../libc.h"
#include <sys/time.h>

typedef unsigned long rlim_t;
struct rlimit { rlim_t rlim_cur; rlim_t rlim_max; };
#define RLIM_INFINITY (~0UL)
enum { RLIMIT_CPU = 0, RLIMIT_FSIZE = 1, RLIMIT_DATA = 2, RLIMIT_STACK = 3, RLIMIT_CORE = 4,
       RLIMIT_RSS = 5, RLIMIT_NPROC = 6, RLIMIT_NOFILE = 7, RLIMIT_MEMLOCK = 8, RLIMIT_AS = 9 };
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
int setrlimit(int resource, struct rlimit *r);

#endif
