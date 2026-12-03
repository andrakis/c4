// pthread.h -- POSIX threads over C4IX's (docs/c4ix-threads.md): the
// pthread_* names are libc4ix's, linked into libc. A pthread_t, a mutex, a
// condition and a once are each an int, 0 to begin with; attributes are
// taken and not kept. Not here: cancellation, thread-specific data, rwlocks.
#ifndef __C4IX_PTHREAD_H
#define __C4IX_PTHREAD_H 1

typedef int pthread_t;
typedef int pthread_attr_t;
typedef int pthread_mutex_t;
typedef int pthread_mutexattr_t;
typedef int pthread_cond_t;
typedef int pthread_condattr_t;
typedef int pthread_once_t;
#define PTHREAD_MUTEX_INITIALIZER 0
#define PTHREAD_COND_INITIALIZER 0
#define PTHREAD_ONCE_INIT 0

int  pthread_create(pthread_t *t, pthread_attr_t *attr, void *(*fn)(void *), void *arg);
int  pthread_join(pthread_t t, void **ret);
void pthread_exit(void *v);
pthread_t pthread_self();
int  pthread_equal(pthread_t a, pthread_t b);
int  pthread_mutex_init(pthread_mutex_t *m, pthread_mutexattr_t *attr);
int  pthread_mutex_destroy(pthread_mutex_t *m);
int  pthread_mutex_lock(pthread_mutex_t *m);
int  pthread_mutex_trylock(pthread_mutex_t *m);
int  pthread_mutex_unlock(pthread_mutex_t *m);
int  pthread_cond_init(pthread_cond_t *c, pthread_condattr_t *attr);
int  pthread_cond_destroy(pthread_cond_t *c);
int  pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m);
int  pthread_cond_signal(pthread_cond_t *c);
int  pthread_cond_broadcast(pthread_cond_t *c);
int  pthread_once(pthread_once_t *o, void (*fn)(void));

#endif
