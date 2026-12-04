// sys/time.h -- timeval and gettimeofday (src/c4ix/libc/unix.c). C4IX
// knows how long it has been up, not the date: gettimeofday counts from
// the boot, as time() does.

#ifndef __C4IX_SYS_TIME_H
#define __C4IX_SYS_TIME_H 1
#include "../libc.h"

struct timeval { long tv_sec; long tv_usec; };
struct timezone { int tz_minuteswest; int tz_dsttime; };
int gettimeofday(struct timeval *tv, struct timezone *tz);

#endif
