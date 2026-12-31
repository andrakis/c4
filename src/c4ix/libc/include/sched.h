// sched.h -- sched_yield, and sched_getaffinity (every processor, posix.c):
// C4IX has one scheduling policy
#ifndef __C4IX_SCHED_H
#define __C4IX_SCHED_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

int sched_yield();
int sched_getaffinity(int pid, size_t size, void *mask);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
