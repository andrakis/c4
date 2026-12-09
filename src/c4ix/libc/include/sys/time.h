// sys/time.h -- timeval and gettimeofday (src/c4ix/libc/net.c). Where the
// machine has a date (the host's: docs/c4ix-tls.md) gettimeofday gives it,
// as time() does; else it counts from the boot. setitimer is ITIMER_REAL's
// alone, over the kernel's SYS_ALARM (posix.c), in milliseconds.

#ifndef __C4IX_SYS_TIME_H
#define __C4IX_SYS_TIME_H 1
#include "../libc.h"

struct timeval { long tv_sec; long tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };
int gettimeofday(struct timeval *tv, struct timezone *tz);
// a file's times: accepted, and the file's mtime left as it is (posix.c)
int utimes(char *path, struct timeval *tv);
int settimeofday(struct timeval *tv, struct timezone *tz);     // EPERM
struct itimerval { struct timeval it_interval; struct timeval it_value; };
enum { ITIMER_REAL = 0, ITIMER_VIRTUAL = 1, ITIMER_PROF = 2 };
int setitimer(int which, struct itimerval *nv, struct itimerval *ov);
int getitimer(int which, struct itimerval *cur);

#endif
