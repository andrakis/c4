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
// from it -- under the MMU the read faulted when the block had gone; without
// it, the parent first fills memory enough to be given the block, if it was
// freed -- and checks that the machine's memory in use did not drop by
// the zombie's (/proc/meminfo's used; the root archive's unpacking done). Then it reaps the child.
// At once it reads the block again, as the display reads a blit the desktop
// queued before the shell reaped its game: under the MMU a lent block is the
// borrower's a second past its owner's reap (mmu.c, mmu_lent_keep), and
// taken out at once that read faulted (gate g4, 2026-12-27). With "mmu"
// (lenttest mmu) it checks too that a second on the block is given back.
// "lent: ok" if all of that is so.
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

// /proc/meminfo's line NAME, kB, -1 if it cannot be read: "used", the
// heap's (a zombie that gave its memory back takes its size off it), or
// under the MMU "inuse", the frames in use (a region's frames go back to
// their block, which the heap may keep)
static int meminfo_kb(char *name) {
    char b[2048];
    int fd, n, i, k;
    if ((fd = uopen("/proc/meminfo", O_RD)) < 0) return 0 - 1;
    n = uread(fd, b, 2047);
    uclose(fd);
    if (n <= 0) return 0 - 1;
    b[n] = 0;
    i = 0;
    while (i < n) {
        if (i == 0 || b[i - 1] == 10) {
            k = 0;
            while (name[k] && b[i + k] == name[k]) ++k;
            if (!name[k] && b[i + k] == ' ') return uatoi(b + i + k + 1);
        }
        ++i;
    }
    return 0 - 1;
}
static int used_kb() { return meminfo_kb("used"); }

int main(int argc, char **argv) {
    char buf[32];
    char *av[3];
    char *p, *q;
    long v;
    int fd[2], s0, pid, n, k, i, bad, st[2], v1, v2, v3, v4, sum, mmu;
    if (argc > 1 && !ustrcmp(argv[1], "child")) return child();
    mmu = argc > 1 && !ustrcmp(argv[1], "mmu");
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
    // (read where umapfrom says it is here: plan-procspace P4)
    if (!p || (v = umapfrom((long)p, N)) == 0 - 1) { uprintf("lent: could not map the child's block (%s)\n", buf); return 1; }
    p = (char *)v;
    v1 = used_kb();
    // ended, not reaped; then its next safe points come and go
    k = 0;
    while (state_of(pid) != TS_ZOMBIE && k < 500) { umsleep(10); ++k; }
    if (state_of(pid) != TS_ZOMBIE) { uprintf("lent: the child did not end\n"); return 1; }
    umsleep(300);
    v2 = used_kb();
    // Without the MMU there is no mapping to lose: what was freed is read all
    // the same, and is another's once it is given out again. Ask for memory
    // enough to be given the child's, if it was freed, and fill it
    k = 0;
    while (k < 16) {
        if ((q = (char *)ualloc(N + 4096))) { i = 0; while (i < N + 4096) { q[i] = 0x5a; ++i; } }
        ++k;
    }
    bad = 0;
    i = 0;
    while (i < N) { if ((p[i] & 255) != ((i * 7 + 3) & 255)) ++bad; ++i; }
    st[0] = 0; st[1] = 0;
    uwaitpid(pid, st, 0);
    // Reaped: a draw the borrower had queued is read after this, as the
    // desktop's blit of a game the shell has just reaped is. Under the MMU
    // the block is the borrower's a second more (mmu.c, mmu_lent_keep);
    // taken out of its space at once, this read was a page fault
    sum = 0;
    i = 0;
    while (i < N) { sum = sum + (p[i] & 255); ++i; }
    v4 = meminfo_kb("inuse");
    if (bad) { uprintf("lent: %d bytes of the zombie's block changed\n", bad); return 1; }
    if (v1 <= 0 || v2 <= 0 || v1 - v2 >= 120) { uprintf("lent: the zombie gave its memory back before it was reaped (%d kB in use while it ran, %d kB as a zombie)\n", v1, v2); return 1; }
    // ... and a second on it is given back (without the MMU it was, at the reap)
    umsleep(1500);
    v3 = meminfo_kb("inuse");
    if (mmu && (v4 <= 0 || v3 <= 0 || v4 - v3 < 32)) { uprintf("lent: the reaped child's lent block was not given back (frames in use: %d kB once reaped, %d kB a second on; read %d)\n", v4, v3, sum); return 1; }
    uprintf("lent: ok\n");
    return 0;
}
