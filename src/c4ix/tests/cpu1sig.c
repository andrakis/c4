// cpu1sig.c -- a program's signals on CPU 1 of a machine whose CPUs run at
// once (test-c4ix-cpu1sig.sh): built with libc, at 32 bits for 64-bit C4IX's
// compat32 and at 64. It pins itself to CPU 1 and, there, as PostgreSQL's
// processes wait for one another: a handler that writes to a pipe of its
// own, and a poll on that pipe (PostgreSQL's latch). Its own SIGUSR1 first,
// then SIGCHLD from children that end at once. A handler's first run is
// where libc's trampoline looks the OPCD opcode up by name (posix.c,
// sig_tramp), which CPU 1 asks of CPU 0 (c4pc's par.c): at 32 bits, under
// the 64-bit engine's 32-bit copy, that request went where CPU 0 never
// looked, and CPU 1 waited for its answer for ever (the program "run" on
// CPU 1 in ps, its cycles stopped; PostgreSQL's fast shutdown at 2 CPUs).
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/wait.h>

int sys3(int n, int a, int b, int c) { return __c4_opcode(c, b, a, n); }
enum { SYS_YIELD = 205, SYS_AFFINITY = 242 };

int fds[2];
int got;

void on_sig(int s) {
    char c;
    c = 'x';
    ++got;
    write(fds[1], &c, 1);
}

// woken through the pipe within MS: 1, or 0
int woke(int ms) {
    struct pollfd p;
    char b[16];
    int r;
    p.fd = fds[0]; p.events = POLLIN; p.revents = 0;
    for (;;) {
        r = poll(&p, 1, ms);
        if (r > 0) { while (read(fds[0], b, 16) > 0) ; return 1; }
        if (r == 0) return 0;
    }
}

int main(int argc, char **argv) {
    struct sigaction sa;
    int i, n, pid, st;
    setvbuf(stdout, 0, _IONBF, 0);
    sys3(SYS_AFFINITY, 0, 2, 0);        // this task on CPU 1 alone
    i = 0;
    while (__c4_cpu_id() != 1 && i < 1000) { sys3(SYS_YIELD, 0, 0, 0); ++i; }
    printf("cpu1sig: a word of %d bytes, on cpu %d\n", (int)sizeof(long), __c4_cpu_id());
    pipe(fds);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    fcntl(fds[1], F_SETFL, O_NONBLOCK);
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sig;
    sa.sa_flags = SA_RESTART;
    sigaction(SIGUSR1, &sa, 0);
    sigaction(SIGCHLD, &sa, 0);
    kill(getpid(), SIGUSR1);
    printf("cpu1sig: its own SIGUSR1 %s, on cpu %d\n", woke(3000) ? "woke it" : "did not wake it", __c4_cpu_id());
    n = 0;
    for (i = 0; i < 20; i++) {
        if ((pid = fork()) == 0) _exit(0);
        if (woke(3000)) ++n;
        waitpid(pid, &st, 0);
    }
    printf("cpu1sig: SIGCHLD woke it %d of 20 times, on cpu %d\n", n, __c4_cpu_id());
    printf("cpu1sig: done, %d handled\n", got >= 21);
    return 0;
}
