// sys/times.h -- a process's times: its own, from its task's cycles (its
// children's 0), and the clock since boot, in CLK_TCK's ticks (posix.c)

#ifndef __C4IX_SYS_TIMES_H
#define __C4IX_SYS_TIMES_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

#ifndef __C4IX_CLOCK_T
#define __C4IX_CLOCK_T 1
typedef long clock_t;
#endif
struct tms {
    clock_t tms_utime;
    clock_t tms_stime;
    clock_t tms_cutime;
    clock_t tms_cstime;
};
#ifndef CLK_TCK
#define CLK_TCK 100
#endif
clock_t times(struct tms *t);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
