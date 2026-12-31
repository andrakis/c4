// sys/time.h -- timeval and gettimeofday (src/c4ix/libc/net.c). Where the
// machine has a date (the host's: docs/c4ix-tls.md) gettimeofday gives it,
// as time() does; else it counts from the boot. setitimer is ITIMER_REAL's
// alone, over the kernel's SYS_ALARM (posix.c), in milliseconds.

#ifndef __C4IX_SYS_TIME_H
#define __C4IX_SYS_TIME_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

struct timeval { long tv_sec; long tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };
int gettimeofday(struct timeval *tv, struct timezone *tz);
// a file's times, its access and modification (TV 0: now), by name, by
// name not following a link at the end, by fd (posix.c)
int utimes(const char *path, struct timeval *tv);
int lutimes(const char *path, struct timeval *tv);
int futimes(int fd, struct timeval *tv);
// the date set (CLOCK_REALTIME's: date -s, sntp)
int settimeofday(const struct timeval *tv, const struct timezone *tz);
struct itimerval { struct timeval it_interval; struct timeval it_value; };
// #defines, not an enum, so that a program's #if sees them: Time::HiRes
// has its ualarm from setitimer only "#if defined(ITIMER_REAL)"
#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2
int setitimer(int which, const struct itimerval *nv, struct itimerval *ov);
int getitimer(int which, struct itimerval *cur);
// BSD's timeval arithmetic, as glibc has it
#define timerisset(t)    ((t)->tv_sec || (t)->tv_usec)
#define timerclear(t)    ((t)->tv_sec = (t)->tv_usec = 0)
#define timercmp(a, b, CMP) \
    (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec CMP (b)->tv_usec) : ((a)->tv_sec CMP (b)->tv_sec))
#define timeradd(a, b, r) do { (r)->tv_sec = (a)->tv_sec + (b)->tv_sec; \
    (r)->tv_usec = (a)->tv_usec + (b)->tv_usec; \
    if ((r)->tv_usec >= 1000000) { (r)->tv_sec++; (r)->tv_usec -= 1000000; } } while (0)
#define timersub(a, b, r) do { (r)->tv_sec = (a)->tv_sec - (b)->tv_sec; \
    (r)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
    if ((r)->tv_usec < 0) { (r)->tv_sec--; (r)->tv_usec += 1000000; } } while (0)
// POSIX has <sys/time.h> declare select and fd_set as well, and Dropbear's
// includes.h counts on it (docs/c4ix-ssh.md): sys/select.h, after timeval,
// which it needs
#include "select.h"

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
