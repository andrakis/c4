// semaphore.h -- POSIX's unnamed semaphores (posix.c): a count, and a count
// of those waiting, words the kernel's futex sleeps on. They work between
// the threads of a process and between processes (pshared): a shared map
// is at one address in every process that has it, and the futex is keyed
// by that address (docs/c4ix-threads.md, docs/c4ix-mmu.md "mmap").
// PostgreSQL keeps its processes' semaphores so (study-mariadb.md, gap L8).
// Named ones (sem_open) are not here: ENOSYS.

#ifndef __C4IX_SEMAPHORE_H
#define __C4IX_SEMAPHORE_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include <time.h>

typedef struct { long value; long waiters; } sem_t;
#define SEM_FAILED ((sem_t *) 0)
#define SEM_VALUE_MAX 2147483647

int sem_init(sem_t *s, int pshared, unsigned int value);
int sem_destroy(sem_t *s);
int sem_wait(sem_t *s);
int sem_trywait(sem_t *s);
int sem_timedwait(sem_t *s, const struct timespec *when);   // when by CLOCK_REALTIME
int sem_post(sem_t *s);
int sem_getvalue(sem_t *s, int *v);
sem_t *sem_open(const char *name, int oflag, ...);           // ENOSYS
int sem_close(sem_t *s);                                     // ENOSYS
int sem_unlink(const char *name);                            // ENOSYS

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
