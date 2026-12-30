// sched.h -- sched_yield alone: C4IX has one scheduling policy
#ifndef __C4IX_SCHED_H
#define __C4IX_SCHED_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

int sched_yield();

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
