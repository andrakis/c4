// lenttest.c -- memory lent to its parent outlives its owner until it is
// reaped (task.c, task_shed; test-c4ix-lent.sh).
//
// The desktop draws a windowed program's frames from the program's own
// pages (umapfrom, SYS_MAPFROM) until it sees by the pipe that the program
// has gone. Freeing a lent task's pages takes them out of the borrower's
// space too, so a program that ended must keep them until it is reaped:
// on 2026-12-27 a zombie's were given back as it ended, the desktop read
// them once more, and it was killed for it.
//
// lenttest: a child (lenttest child) fills a 64 KB block of its data with a pattern
// and says where it is; this task maps it (umapfrom), waits until the
// child has ended but does not reap it, waits more (the kernel gives a
// zombie's memory back at its next safe point), and reads the pattern back
// from it. Then it reaps the child. "lent: ok" if every byte is as it was.
#include "c4ix_user.h"

enum { N = 65536 };

// in the program's own data, as a game's frames are (its heap's blocks go
// when it exits, lent or not: task_ufree_all)
static char blk[N];

static int child() {
    char *p;
    int i;
    p = blk;
    i = 0;
    while (i < N) { p[i] = (i * 7 + 3) & 255; ++i; }
    uprintf("%d\n", (int)p);
    // time for the parent to map it, then gone
    umsleep(200);
    return 0;
}

// the child's state in the task table, -1 if it is not there
static int state_of(int pid) {
    int ti[TASKINFO_WORDS];
    int i;
    i = 0;
    while (utaskinfo(i, ti)) { if (ti[0] == pid) return ti[2]; ++i; }
    return 0 - 1;
}

int main(int argc, char **argv) {
    char buf[32];
    char *av[3];
    char *p;
    int fd[2], s0, pid, n, k, i, bad, st[2];
    if (argc > 1 && !ustrcmp(argv[1], "child")) return child();
    if (upipe(fd) < 0) { uprintf("lent: no pipe\n"); return 1; }
    s0 = 9;      // stdout kept here while the child is started with the pipe as its
    udup2(1, s0);
    udup2(fd[1], 1);
    uclose(fd[1]);
    av[0] = argv[0]; av[1] = "child"; av[2] = 0;
    pid = spawn(argv[0], 2, av);
    udup2(s0, 1);
    uclose(s0);
    if (pid < 0) { uprintf("lent: spawn failed\n"); return 1; }
    // a parent that waits with waitpid (as the shell does for its jobs) has
    // its children's zombies kept for it to reap; without one the kernel
    // reaps them itself (task_reap_orphans)
    st[0] = 0; st[1] = 0;
    uwaitpid(pid, st, UWNOHANG);
    n = 0;
    while (n < 31 && (k = uread(fd[0], buf + n, 1)) == 1 && buf[n] != 10) ++n;
    buf[n] = 0;
    p = (char *)uatoi(buf);
    if (!p || umapfrom((int)p, N) < 0) { uprintf("lent: could not map the child's block (%s)\n", buf); return 1; }
    // ended, not reaped; then its next safe points come and go
    k = 0;
    while (state_of(pid) != TS_ZOMBIE && k < 500) { umsleep(10); ++k; }
    if (state_of(pid) != TS_ZOMBIE) { uprintf("lent: the child did not end\n"); return 1; }
    umsleep(300);
    bad = 0;
    i = 0;
    while (i < N) { if ((p[i] & 255) != ((i * 7 + 3) & 255)) ++bad; ++i; }
    st[0] = 0; st[1] = 0;
    uwaitpid(pid, st, 0);
    if (bad) { uprintf("lent: %d bytes of the zombie's block changed\n", bad); return 1; }
    uprintf("lent: ok\n");
    return 0;
}
