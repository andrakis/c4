// pthreadtest -- libc with threads (docs/c4ix-threads.md): pthread.h's
// names, each thread's own errno, and stdio's FILEs from four threads at
// once. The checks are printed by the first thread after the others are
// joined, in this order (pthreadtest.txt); the threads' own printf lines
// ("pstorm") are counted by the caller: 200, every one whole.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/wait.h>

#define N 4

pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t c = PTHREAD_COND_INITIALIZER;
pthread_once_t once = PTHREAD_ONCE_INIT;
int count, arrived, once_runs, errs_ok;
FILE *shared;

static void once_fn(void) { ++once_runs; }

// every thread waits here until all N have come
static void barrier() {
    pthread_mutex_lock(&m);
    ++arrived;
    if (arrived == N) pthread_cond_broadcast(&c);
    while (arrived < N) pthread_cond_wait(&c, &m);
    pthread_mutex_unlock(&m);
}

static void *worker(void *arg) {
    int k, i, want;
    k = (int)arg;
    pthread_once(&once, once_fn);
    i = 0;
    while (i < 1000) {
        pthread_mutex_lock(&m);
        ++count;
        pthread_mutex_unlock(&m);
        ++i;
    }
    // errno: each thread's own, set by a failing call, then the others' calls
    if (k & 1) { close(0 - 1); want = EBADF; }
    else { open("/nonexistent/x", O_RDONLY); want = ENOENT; }
    barrier();
    if (errno == want) { pthread_mutex_lock(&m); ++errs_ok; pthread_mutex_unlock(&m); }
    i = 0;
    while (i < 50) {
        printf("pstorm %d %d xyz\n", k, i);
        fprintf(shared, "line %d %d of fifty, whole\n", k, i);
        ++i;
    }
    return (void *)(100 + k);
}

// ---- what glib asks of pthread.h (E6): keys, recursive mutexes, timed
// waits, reader-writer locks, attributes ----
pthread_key_t key, plain;
int dtors, dtor_sum, again, reader_in, writer_busy, rec_busy, rec_after, key_ok, timed;
pthread_mutex_t rec;
pthread_rwlock_t rw = PTHREAD_RWLOCK_INITIALIZER;
pthread_cond_t mono;

static void dtor(void *v) {
    pthread_mutex_lock(&m);
    ++dtors;
    dtor_sum = dtor_sum + (int)v;
    pthread_mutex_unlock(&m);
    if ((int)v == 3 && !again) { again = 1; pthread_setspecific(key, (void *)30); }   // a second round's
}
static void *keyed(void *arg) {
    if (pthread_getspecific(key)) return 0;             // a new thread's is 0
    pthread_setspecific(key, arg);
    pthread_setspecific(plain, (void *)7);
    barrier();
    return (void *)(pthread_getspecific(key) == arg && (int)pthread_getspecific(plain) == 7);
}
static void *other(void *arg) {
    rec_busy = pthread_mutex_trylock(&rec) == EBUSY;
    reader_in = pthread_rwlock_tryrdlock(&rw) == 0;
    writer_busy = pthread_rwlock_trywrlock(&rw) == EBUSY;
    if (reader_in) pthread_rwlock_unlock(&rw);
    pthread_mutex_lock(&rec);
    rec_after = 1;
    pthread_mutex_unlock(&rec);
    return 0;
}
static void *signaller(void *arg) {
    usleep(30000);
    pthread_mutex_lock(&m);
    timed = 1;
    pthread_cond_signal(&mono);
    pthread_mutex_unlock(&m);
    return 0;
}
static int ms_since(struct timespec *a) {
    struct timespec b;
    clock_gettime(CLOCK_MONOTONIC, &b);
    return (b.tv_sec - a->tv_sec) * 1000 + (b.tv_nsec - a->tv_nsec) / 1000000;
}
static void say(char *what, int ok) { printf("pthreadtest: %s: %s\n", what, ok ? "ok" : "FAILED"); }

// semaphores (L8): three threads take 300 posts between them, each a
// hundred; and, before any thread, two processes pass turns by two
// semaphores in a shared map
sem_t sem_items;
pthread_mutex_t sem_m = PTHREAD_MUTEX_INITIALIZER;
int sem_taken;
static void *sem_taker(void *a) {
    int k;
    k = 0;
    while (k < 100) { sem_wait(&sem_items); pthread_mutex_lock(&sem_m); ++sem_taken; pthread_mutex_unlock(&sem_m); ++k; }
    return 0;
}
static void sem_processes(void) {
    sem_t *sh;
    int *turns, pid, k, st, v;
    sh = (sem_t *) mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (sh == (sem_t *) MAP_FAILED) { say("semaphores between processes (a shared map)", 0); return; }
    turns = (int *) (sh + 2);
    sem_init(&sh[0], 1, 0);
    sem_init(&sh[1], 1, 0);
    *turns = 0;
    pid = fork();
    if (pid == 0) {
        k = 0;
        while (k < 50) { sem_wait(&sh[0]); *turns = *turns + 1; sem_post(&sh[1]); ++k; }
        _exit(0);
    }
    k = 0;
    while (k < 50) { sem_post(&sh[0]); sem_wait(&sh[1]); ++k; }
    waitpid(pid, &st, 0);
    say("two processes pass 50 turns by semaphores in a shared map", pid > 0 && *turns == 50);
    sem_getvalue(&sh[0], &v);
    say("... and each semaphore is 0 after", v == 0 && sem_trywait(&sh[1]) == -1 && errno == EAGAIN);
}

int main() {
    pthread_t t[N];
    void *r;
    int k, sum, lines, bad;
    char buf[80];
    FILE *f;
    sem_processes();
    errno = 77;
    shared = fopen("/tmp/pthreadtest.txt", "w");
    k = 0;
    while (k < N) { pthread_create(&t[k], 0, worker, (void *)k); ++k; }
    sum = 0;
    k = 0;
    while (k < N) { pthread_join(t[k], &r); sum = sum + (int)r; ++k; }
    fflush(stdout);
    say("four threads count 4000 under a pthread mutex", count == 4000);
    say("pthread_join gives each thread's value", sum == 406);
    say("pthread_once runs once", once_runs == 1);
    say("errno is each thread's own", errs_ok == N);
    say("... and the first thread's its own", errno == 77);
    fclose(shared);
    // the shared FILE: 200 lines, each whole
    lines = 0; bad = 0;
    f = fopen("/tmp/pthreadtest.txt", "r");
    while (f && fgets(buf, sizeof buf, f)) {
        ++lines;
        if (strncmp(buf, "line ", 5) || !strstr(buf, " of fifty, whole\n")) ++bad;
    }
    if (f) fclose(f);
    say("four threads write one FILE, 200 whole lines", lines == 200 && !bad);
    // keys
    pthread_key_create(&key, dtor);
    pthread_key_create(&plain, 0);
    pthread_setspecific(key, (void *)1000);
    arrived = 0;
    k = 0;
    while (k < N) { pthread_create(&t[k], 0, keyed, (void *)(k + 1)); ++k; }
    sum = 0;
    k = 0;
    while (k < N) { pthread_join(t[k], &r); sum = sum + (int)r; ++k; }
    say("a key's value is each thread's own", sum == N && (int)pthread_getspecific(key) == 1000 && !pthread_getspecific(plain));
    say("its destructor gets each at the thread's end", dtors == N + 1 && dtor_sum == 1 + 2 + 3 + 4 + 30);
    say("a deleted key is refused", pthread_key_delete(plain) == 0 && pthread_setspecific(plain, (void *)1) == EINVAL);
    // a recursive mutex, held twice; a reader-writer lock, read here
    {
        pthread_mutexattr_t ma;
        pthread_attr_t ta;
        pthread_condattr_t ca;
        struct timespec from, when;
        size_t size;
        pthread_mutexattr_init(&ma);
        pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&rec, &ma);
        pthread_mutex_lock(&rec);
        say("a recursive mutex is locked again by its owner", pthread_mutex_trylock(&rec) == 0 && pthread_mutex_lock(&rec) == 0);
        pthread_rwlock_rdlock(&rw);
        pthread_attr_init(&ta);
        say("a thread's stack size is kept, too small a one refused",
            pthread_attr_setstacksize(&ta, 65536) == 0 && pthread_attr_getstacksize(&ta, &size) == 0 && size == 65536 &&
            pthread_attr_setstacksize(&ta, 100) == EINVAL);
        pthread_create(&t[0], &ta, other, 0);
        usleep(50000);
        say("another thread finds it busy", rec_busy && !rec_after);
        pthread_mutex_unlock(&rec);
        pthread_mutex_unlock(&rec);
        usleep(20000);
        k = rec_after;
        pthread_mutex_unlock(&rec);
        pthread_join(t[0], 0);
        say("and gets it once it is unlocked as often", !k && rec_after);
        say("readers share a reader-writer lock, a writer waits", reader_in && writer_busy);
        pthread_rwlock_unlock(&rw);
        say("and writes when none reads", pthread_rwlock_trywrlock(&rw) == 0 && pthread_rwlock_tryrdlock(&rw) == EBUSY && pthread_rwlock_unlock(&rw) == 0);
        pthread_mutex_destroy(&rec);
        // timed waits, by the monotonic clock
        pthread_condattr_init(&ca);
        pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
        pthread_cond_init(&mono, &ca);
        pthread_mutex_lock(&m);
        clock_gettime(CLOCK_MONOTONIC, &from);
        when = from;
        when.tv_nsec = when.tv_nsec + 60000000;
        if (when.tv_nsec >= 1000000000) { when.tv_nsec = when.tv_nsec - 1000000000; ++when.tv_sec; }
        while ((k = pthread_cond_timedwait(&mono, &m, &when)) == 0) { }
        sum = ms_since(&from);
        say("a timed wait ends at its time", k == ETIMEDOUT && sum >= 60 && sum < 2000);
        say("one already past does not wait", pthread_cond_timedwait(&mono, &m, &from) == ETIMEDOUT);
        pthread_create(&t[0], 0, signaller, 0);
        clock_gettime(CLOCK_MONOTONIC, &from);
        when = from;
        when.tv_sec = when.tv_sec + 20;
        k = 0;
        while (!timed && k == 0) k = pthread_cond_timedwait(&mono, &m, &when);
        say("a signal ends one before its time", timed && k == 0 && ms_since(&from) < 10000);
        pthread_mutex_unlock(&m);
        pthread_join(t[0], 0);
        // a sleep after a timed wait is an ordinary one again: no signal cuts it short
        clock_gettime(CLOCK_MONOTONIC, &from);
        timed = 0;
        pthread_create(&t[0], 0, signaller, 0);
        usleep(100000);
        say("and no later sleep", ms_since(&from) >= 100);
        pthread_join(t[0], 0);
    }
    {
        struct timespec when;
        sem_init(&sem_items, 0, 0);
        k = 0;
        while (k < 3) { pthread_create(&t[k], 0, sem_taker, 0); ++k; }
        k = 0;
        while (k < 300) { sem_post(&sem_items); ++k; }
        k = 0;
        while (k < 3) { pthread_join(t[k], 0); ++k; }
        say("three threads take 300 posts of a semaphore", sem_taken == 300);
        clock_gettime(CLOCK_REALTIME, &when);
        when.tv_nsec = when.tv_nsec + 50000000;
        if (when.tv_nsec >= 1000000000) { when.tv_nsec = when.tv_nsec - 1000000000; ++when.tv_sec; }
        say("a timed wait on an empty one ends ETIMEDOUT", sem_timedwait(&sem_items, &when) == -1 && errno == ETIMEDOUT);
        sem_post(&sem_items);
        say("and one with a post takes it", sem_timedwait(&sem_items, &when) == 0);
    }
    printf("pthreadtest: done\n");
    return 0;
}
