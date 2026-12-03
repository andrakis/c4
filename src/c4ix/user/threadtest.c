// threadtest -- C4IX's threads through libc4ix (docs/c4ix-threads.md). The
// checks are printed by the first thread, after the others are joined,
// one line each and in this order (src/c4ix/libc/tests/threadtest.txt).
// The threads' own printing ("storm" lines) is counted by the caller:
// 200 lines, each whole.
//
//   threadtest            the checks
//   threadtest spinners   (a child) its threads spin; it returns 5
//   threadtest crasher    (a child) a thread writes to page 0
#include "c4ix_user.h"

enum { N = 4, ROUNDS = 2000 };

int lock, count, fadds;
int results[N];

static int counter(int k) {
    int i, v;
    i = 0;
    while (i < ROUNDS) {
        umutex_lock(&lock);
        v = count;
        if ((i & 127) == 0) uyield();
        count = v + 1;
        umutex_unlock(&lock);
        __c4_fadd((int)&fadds, 1);
        ++i;
    }
    results[k] = 1000 + k;
    return 500 + k;
}

static int storm(int k) {
    int i;
    i = 0;
    while (i < 50) {
        uprintf("storm %d %d abcdefghij\n", k, i);
        ++i;
    }
    return 0;
}

// a thousand blocks of every size class, kept, then freed
static int churn(int k) {
    int *b[64], i, j, n, bad;
    bad = 0;
    j = 0;
    while (j < 30) {
        i = 0;
        while (i < 64) {
            n = 16 << (i % 8);
            if (!(b[i] = (int *)malloc(n))) ++bad;
            else b[i][0] = k * 1000 + i;
            ++i;
        }
        i = 0;
        while (i < 64) {
            if (b[i] && b[i][0] != k * 1000 + i) ++bad;
            free((char *)b[i]);
            ++i;
        }
        ++j;
    }
    return bad;
}

// a queue of one, handed over by a condition
int qlock, qcond, qfull, qval, qgot;
static int consumer(int k) {
    int n;
    n = 0;
    while (n < 100) {
        umutex_lock(&qlock);
        while (!qfull) ucond_wait(&qcond, &qlock);
        qgot = qgot + qval;
        qfull = 0;
        ucond_broadcast(&qcond);
        umutex_unlock(&qlock);
        ++n;
    }
    return n;
}

// a descriptor one thread opened, read by another
int fd_shared;
static int reader(int k) {
    char b[8];
    return uread(fd_shared, b, 5);
}

int once_runs, once_word;
static int once_fn() { ++once_runs; return 0; }
static int oncer(int k) { uonce(&once_word, (int)once_fn); return 0; }

static int spin(int k) { while (1) uyield(); return 0; }

// execve from a thread that is not the first: it takes the program over
static int execer(int k) {
    char *a[4];
    umsleep(20);
    a[0] = "threadtest"; a[1] = "ran"; a[2] = "thread"; a[3] = 0;
    uexecve("/bin/threadtest", a, uenviron());
    uprintf("threadtest: exec from a thread FAILED\n");
    return 0;
}
static int crash(int k) { umsleep(20); *(int *)16 = k; return 0; }

static void say(char *what, int ok) { uprintf("threadtest: %s: %s\n", what, ok ? "ok" : "FAILED"); }

int main(int argc, char **argv) {
    int id[N], k, r, sum, bad, t0, i;
    char *a[4];
    if (argc > 1 && !ustrcmp(argv[1], "spinners")) {
        uthread_create((int)spin, 1, 0);
        uthread_create((int)spin, 2, 0);
        umsleep(30);
        return 5;
    }
    if (argc > 1 && !ustrcmp(argv[1], "crasher")) {
        uthread_create((int)crash, 7, 0);
        umsleep(3000);
        return 0;
    }
    // what an exec below runs: says which
    if (argc > 2 && !ustrcmp(argv[1], "ran")) {
        uprintf("threadtest: exec ran: %s\n", argv[2]);
        return 0;
    }
    // the first thread execs while two others spin: they end, the image goes
    if (argc > 1 && !ustrcmp(argv[1], "execleader")) {
        uthread_create((int)spin, 1, 0);
        uthread_create((int)spin, 2, 0);
        umsleep(20);
        a[0] = "threadtest"; a[1] = "ran"; a[2] = "leader"; a[3] = 0;
        uexecve("/bin/threadtest", a, uenviron());
        uprintf("threadtest: exec from the first thread FAILED\n");
        return 9;
    }
    // another thread execs while the first sleeps: the first ends, the
    // execing thread is the program now, and the parent's wait is its
    if (argc > 1 && !ustrcmp(argv[1], "execthread")) {
        uthread_create((int)spin, 1, 0);
        uthread_create((int)execer, 2, 0);
        umsleep(3000);
        return 8;
    }
    // counting under a mutex, and by FADD; joins give each thread's value
    k = 0; while (k < N) { id[k] = uthread_create((int)counter, k, 0); ++k; }
    sum = 0; bad = 0;
    k = 0; while (k < N) { uthread_join(id[k], &r); sum = sum + r; if (results[k] != 1000 + k) ++bad; ++k; }
    say("four threads count 8000 under a mutex", count == N * ROUNDS);
    say("... and 8000 by FADD", fadds == N * ROUNDS);
    say("joins give each thread's value", sum == 500 * N + 6 && !bad);
    // printing from four threads at once (the caller counts the lines)
    k = 0; while (k < N) { id[k] = uthread_create((int)storm, k, 0); ++k; }
    k = 0; while (k < N) { uthread_join(id[k], &r); ++k; }
    say("four threads printed", 1);
    // the heap from four threads at once
    k = 0; while (k < N) { id[k] = uthread_create((int)churn, k, 16384); ++k; }
    bad = 0;
    k = 0; while (k < N) { uthread_join(id[k], &r); bad = bad + r; ++k; }
    say("malloc and free from four threads, every block its own", bad == 0);
    // a condition: 100 values handed to a consumer, one at a time
    id[0] = uthread_create((int)consumer, 0, 0);
    i = 1;
    while (i <= 100) {
        umutex_lock(&qlock);
        while (qfull) ucond_wait(&qcond, &qlock);
        qval = i; qfull = 1;
        ucond_broadcast(&qcond);
        umutex_unlock(&qlock);
        ++i;
    }
    uthread_join(id[0], &r);
    say("a condition hands over 100 values", r == 100 && qgot == 5050);
    // descriptors are the program's: opened here, read by a thread, closed
    fd_shared = uopen("/etc/motd", 0);
    if (fd_shared < 0) fd_shared = uopen("/bin/sh", 0);
    id[0] = uthread_create((int)reader, 0, 0);
    uthread_join(id[0], &r);
    say("a thread reads a descriptor the first opened", fd_shared >= 0 && r == 5);
    uclose(fd_shared);
    // once
    k = 0; while (k < N) { id[k] = uthread_create((int)oncer, k, 0); ++k; }
    k = 0; while (k < N) { uthread_join(id[k], &r); ++k; }
    say("uonce runs its function once", once_runs == 1);
    // a program whose threads spin ends with its first thread
    a[0] = "threadtest"; a[1] = "spinners"; a[2] = 0;
    t0 = __time();
    r = uwait(spawn("/bin/threadtest", 2, a));
    say("a program ends with its first thread, its threads with it", r == 5 && __time() - t0 < 2000);
    // a thread's fault ends its program (with the MMU: without, nothing faults)
    if (__c4_info() & 0x80000) {
        a[1] = "crasher";
        t0 = __time();
        r = uwait(spawn("/bin/threadtest", 2, a));
        say("a thread's fault ends its program", r != 0 && __time() - t0 < 2000);
    } else say("a thread's fault ends its program (no MMU: nothing faults)", 1);
    // execve with threads: from the first thread, and from another
    a[1] = "execleader";
    t0 = __time();
    r = uwait(spawn("/bin/threadtest", 2, a));
    say("exec from the first thread ends the others", r == 0 && __time() - t0 < 2000);
    a[1] = "execthread";
    t0 = __time();
    r = uwait(spawn("/bin/threadtest", 2, a));
    say("exec from another thread takes the program over", r == 0 && __time() - t0 < 2000);
    uprintf("threadtest: done\n");
    return 0;
}
