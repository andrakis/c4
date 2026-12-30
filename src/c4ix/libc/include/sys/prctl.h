// sys/prctl.h -- prctl, accepted and ignored (src/c4ix/libc/posix.c)

#ifndef __C4IX_SYS_PRCTL_H
#define __C4IX_SYS_PRCTL_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

#define PR_SET_PDEATHSIG 1
#define PR_GET_PDEATHSIG 2
#define PR_SET_NAME 15
#define PR_GET_NAME 16
int prctl(int option, ...);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
