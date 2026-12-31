// atomtest.c -- CAS, XCHG and FADD on a machine of one CPU (plan-pgaccel
// A1; test-c4ix-atom1.sh). Built with c4lc at either word, linked with
// nothing. c4pc and libjs run the three as instructions on one CPU; before
// that, each trapped and the kernel did it (sched.c sched_atomic). It says:
//   each op's result and word: a match, a miss, a swap, an add, a wrap;
//   100,000 FADDs, and how many traps the task took over them (taskinfo):
//     a handful (the clock's) where the engine runs them, 100,000 where not;
//   after fork, the child's CAS on a word of the parent's: its own copy;
//   a CAS that misses on a read-only map: no store, so no fault;
//   one that matches there, an XCHG there, and a CAS on an unmapped page:
//     each child stopped by SIGSEGV (11), where the trap killed it (-1).

int put(char *s) {
    int n;
    n = 0;
    while (s[n]) ++n;
    return __c4_opcode(n, (int)s, 1, 200);
}
void num(int v) {
    char b[24];
    int i, neg, d;
    i = 22;
    b[23] = 0;
    neg = v < 0;
    if (v == 0) b[i--] = '0';
    while (v != 0) { d = v % 10; if (d < 0) d = 0 - d; b[i--] = '0' + d; v = v / 10; }
    if (neg) b[i--] = '-';
    put(b + i + 1);
}
int sys3(int n, int a, int b, int c) { return __c4_opcode(c, b, a, n); }

enum { SYS_EXIT = 204, SYS_GETPID = 209, SYS_TASKINFO = 214, SYS_WAITPID = 234, SYS_FORK = 273, SYS_MMAN = 302 };
enum { PROT_READ = 1, PROT_WRITE = 2, MAP_PRIVATE = 2, MAP_ANON = 32 };

// this task's traps so far (taskinfo's sixth word), or -1
int mytraps() {
    int w[24];
    int i, pid;
    pid = sys3(SYS_GETPID, 0, 0, 0);
    i = 0;
    while (i < 500) {
        if (!sys3(SYS_TASKINFO, i, (int)w, 0)) return 0 - 1;
        if (w[0] == pid) return w[5];
        ++i;
    }
    return 0 - 1;
}

int *map(int prot) {
    int w[6];
    w[0] = 0; w[1] = 4096; w[2] = prot; w[3] = MAP_PRIVATE | MAP_ANON; w[4] = 0 - 1; w[5] = 0;
    return (int *)sys3(SYS_MMAN, 0, (int)w, 0);
}
void unmap(int *p) {
    int w[6];
    w[0] = (int)p; w[1] = 4096; w[2] = 0; w[3] = 0; w[4] = 0; w[5] = 0;
    sys3(SYS_MMAN, 1, (int)w, 0);
}

// a child that runs one op on P, and exits 0 if it lived; what stopped it
int g;
void child(char *what, int op, int *p) {
    int pid, n;
    int wst[2];
    pid = sys3(SYS_FORK, 0, 0, 0);
    if (pid == 0) {
        if (op == 0) __c4_cas((int)p, 0, 1);
        else if (op == 1) __c4_cas((int)p, 5, 1);
        else if (op == 2) __c4_xchg((int)p, 1);
        else __c4_fadd((int)p, 1);
        sys3(SYS_EXIT, 0, 0, 0);
    }
    wst[0] = 0 - 7; wst[1] = 0 - 7;
    n = sys3(SYS_WAITPID, pid, (int)wst, 0);
    put("atom: "); put(what); put(" waited "); num(n == pid);
    put(" status "); num(wst[0]); put(" signal "); num(wst[1]); put("\n");
}

int main(int argc, char **argv) {
    int x, r, i, t0, t1, hi, pid, n;
    int wst[2];
    int *ro, *gone;

    put("atom: word of "); num(sizeof(int)); put("\n");
    x = 5;
    r = __c4_cas((int)&x, 5, 9);
    put("atom: cas match "); num(r); put(" "); num(x); put("\n");
    r = __c4_cas((int)&x, 5, 1);
    put("atom: cas miss "); num(r); put(" "); num(x); put("\n");
    r = __c4_xchg((int)&x, 0 - 3);
    put("atom: xchg "); num(r); put(" "); num(x); put("\n");
    r = __c4_fadd((int)&x, 10);
    put("atom: fadd "); num(r); put(" "); num(x); put("\n");
    hi = 1 << (8 * sizeof(int) - 1);
    x = hi - 1;
    r = __c4_fadd((int)&x, 1);
    put("atom: fadd wraps "); num(r == hi - 1 && x == hi && x < 0); put("\n");

    // 100,000 FADDs, and the traps over them
    x = 0;
    t0 = mytraps();
    i = 0;
    while (i < 100000) { __c4_fadd((int)&x, 1); ++i; }
    t1 = mytraps();
    put("atom: 100000 fadds "); num(x); put(" traps "); num(t1 - t0);
    put(" few "); num(t0 >= 0 && t1 - t0 < 1000); put("\n");

    // a word the parent and the child share after fork, until one writes
    g = 1;
    pid = sys3(SYS_FORK, 0, 0, 0);
    if (pid == 0) {
        r = __c4_cas((int)&g, 1, 2);
        sys3(SYS_EXIT, r * 10 + g, 0, 0);
    }
    wst[0] = 0 - 7; wst[1] = 0 - 7;
    n = sys3(SYS_WAITPID, pid, (int)wst, 0);
    put("atom: fork child cas "); num(wst[0]); put(" parent's word "); num(g); put("\n");

    // a read-only map, and a page no longer mapped
    ro = map(PROT_READ);
    put("atom: read-only map "); num((int)ro > 0 && *ro == 0); put("\n");
    child("ro cas miss", 1, ro);
    child("ro cas match", 0, ro);
    child("ro xchg", 2, ro);
    gone = map(PROT_READ | PROT_WRITE);
    unmap(gone);
    child("unmapped fadd", 3, gone);
    put("atom: done\n");
    return 0;
}
