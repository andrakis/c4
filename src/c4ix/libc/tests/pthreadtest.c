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

static void say(char *what, int ok) { printf("pthreadtest: %s: %s\n", what, ok ? "ok" : "FAILED"); }

int main() {
    pthread_t t[N];
    void *r;
    int k, sum, lines, bad;
    char buf[80];
    FILE *f;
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
    printf("pthreadtest: done\n");
    return 0;
}
