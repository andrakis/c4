// pthread.h -- POSIX threads over C4IX's (docs/c4ix-threads.md): the
// pthread_* names are libc4ix's, linked into libc. A pthread_t, a mutex, a
// condition and a once are each a word, 0 to begin with. A mutex may be
// recursive (its word is then a block's address), a condition's timed wait
// may be by either clock, and a thread has keys of its own data. Not here:
// cancellation, and what only a scheduler could keep (attributes but the
// stack's size and the detach state are taken and not kept).
#ifndef __C4IX_PTHREAD_H
#define __C4IX_PTHREAD_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "time.h"

typedef long pthread_t;
typedef long pthread_attr_t;        // the stack's bytes, a multiple of 8, and 1: detached
typedef long pthread_mutex_t;
typedef long pthread_mutexattr_t;   // the type
typedef long pthread_cond_t;
typedef long pthread_condattr_t;    // the clock's id
typedef long pthread_once_t;
typedef int pthread_key_t;          // 1 up: never 0
// a lock for many readers or one writer: the mutex and the condition it is
// made of, how many read, and whether one writes
typedef struct { long m, c, readers, writer; } pthread_rwlock_t;
typedef long pthread_rwlockattr_t;
#define PTHREAD_MUTEX_INITIALIZER 0
#define PTHREAD_COND_INITIALIZER 0
#define PTHREAD_RWLOCK_INITIALIZER {0, 0, 0, 0}
#define PTHREAD_ONCE_INIT 0

#define PTHREAD_MUTEX_NORMAL     0
#define PTHREAD_MUTEX_RECURSIVE  1
#define PTHREAD_MUTEX_ERRORCHECK 2      // a normal one, here
#define PTHREAD_MUTEX_DEFAULT    PTHREAD_MUTEX_NORMAL
#define PTHREAD_CREATE_JOINABLE  0
#define PTHREAD_CREATE_DETACHED  1
#define PTHREAD_PROCESS_PRIVATE  0
#define PTHREAD_STACK_MIN        16384
#define PTHREAD_KEYS_MAX         128
#define PTHREAD_DESTRUCTOR_ITERATIONS 4

int  pthread_create(pthread_t *t, const pthread_attr_t *attr, void *(*fn)(void *), void *arg);
int  pthread_join(pthread_t t, void **ret);
int  pthread_detach(pthread_t t);
void pthread_exit(void *v);
pthread_t pthread_self();
int  pthread_equal(pthread_t a, pthread_t b);
int  pthread_attr_init(pthread_attr_t *a);
int  pthread_attr_destroy(pthread_attr_t *a);
int  pthread_attr_setstacksize(pthread_attr_t *a, size_t n);     // EINVAL below PTHREAD_STACK_MIN
int  pthread_attr_getstacksize(const pthread_attr_t *a, size_t *n);
int  pthread_attr_setdetachstate(pthread_attr_t *a, int s);
int  pthread_attr_getdetachstate(const pthread_attr_t *a, int *s);
int  pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *attr);
int  pthread_mutex_destroy(pthread_mutex_t *m);
int  pthread_mutex_lock(pthread_mutex_t *m);
int  pthread_mutex_trylock(pthread_mutex_t *m);
int  pthread_mutex_unlock(pthread_mutex_t *m);
int  pthread_mutexattr_init(pthread_mutexattr_t *a);
int  pthread_mutexattr_destroy(pthread_mutexattr_t *a);
int  pthread_mutexattr_settype(pthread_mutexattr_t *a, int type);
int  pthread_mutexattr_gettype(const pthread_mutexattr_t *a, int *type);
int  pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *attr);
int  pthread_cond_destroy(pthread_cond_t *c);
int  pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
// ETIMEDOUT once the condition's clock (CLOCK_REALTIME, or its attribute's) is past WHEN
int  pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *when);
int  pthread_cond_signal(pthread_cond_t *c);
int  pthread_cond_broadcast(pthread_cond_t *c);
int  pthread_condattr_init(pthread_condattr_t *a);
int  pthread_condattr_destroy(pthread_condattr_t *a);
int  pthread_condattr_setclock(pthread_condattr_t *a, clockid_t id);    // CLOCK_REALTIME or CLOCK_MONOTONIC
int  pthread_condattr_getclock(const pthread_condattr_t *a, clockid_t *id);
int  pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *attr);
int  pthread_rwlock_destroy(pthread_rwlock_t *l);
int  pthread_rwlock_rdlock(pthread_rwlock_t *l);
int  pthread_rwlock_tryrdlock(pthread_rwlock_t *l);
int  pthread_rwlock_wrlock(pthread_rwlock_t *l);
int  pthread_rwlock_trywrlock(pthread_rwlock_t *l);
int  pthread_rwlock_unlock(pthread_rwlock_t *l);
int  pthread_once(pthread_once_t *o, void (*fn)(void));
// a word of each thread's own under KEY, 0 to begin with; DTOR, if any,
// gets it when the thread ends and it is not 0 (not when the program does)
int  pthread_key_create(pthread_key_t *key, void (*dtor)(void *));
int  pthread_key_delete(pthread_key_t key);
void *pthread_getspecific(pthread_key_t key);
int  pthread_setspecific(pthread_key_t key, const void *v);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
