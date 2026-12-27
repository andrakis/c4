// compat32-more.c -- a 32-bit program's signals, forks, execs, host opcodes,
// atomics and futex on the 64-bit kernel (plan-compat32 C3b;
// test-c4ix-compat32.sh). Built with the 32-bit c4lc, linked with nothing.
//   a handler (__c4_signal: a host opcode) for a signal it sends itself;
//   fork, the child's exit status waited for; vfork and an execve of a
//   64-bit program; fork and an execve of itself (32 to 32); printf, a host
//   opcode with its arguments in 4-byte words; a compare-and-swap; futex's
//   compare of a 4-byte word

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

int got;
void onsig() { got = got + 1; }

int main(int argc, char **argv) {
    int pid, n, i, x, r;
    int wst[2];
    char *av[4];
    char **env;

    if (argc > 1 && argv[1][0] == 'a') {
        put("more: exec'd again, a word of "); num(sizeof(int)); put("\n");
        return 5;
    }
    env = (char **)sys3(239, 0, 0, 0);

    got = 0;
    __c4_signal(10, (int)&onsig);
    sys3(219, sys3(209, 0, 0, 0), 10, 0);
    i = 0;
    while (!got && i < 50) { sys3(205, 0, 0, 0); ++i; }      // SYS_YIELD till it comes
    put("more: signal handled "); num(got); put("\n");

    pid = sys3(273, 0, 0, 0);                                 // SYS_FORK
    if (pid == 0) { put("more: the fork's child\n"); return 3; }
    wst[0] = 0 - 7;
    n = sys3(234, pid, (int)wst, 0);
    put("more: fork "); num(pid > 0 && n == pid); put(" status "); num(wst[0]); put("\n");

    av[0] = "/c4ix-echo.c4r"; av[1] = "execd-64-from-32"; av[2] = 0;
    pid = sys3(232, 0, 0, 0);                                 // SYS_VFORK
    if (pid == 0) { sys3(233, (int)av[0], (int)av, (int)env); sys3(204, 99, 0, 0); }
    wst[0] = 0 - 7;
    n = sys3(234, pid, (int)wst, 0);
    put("more: vfork and execve "); num(n == pid); put(" status "); num(wst[0]); put("\n");

    av[0] = "/compat32-more.c4r"; av[1] = "again"; av[2] = 0;
    pid = sys3(273, 0, 0, 0);
    if (pid == 0) { sys3(233, (int)av[0], (int)av, (int)env); sys3(204, 98, 0, 0); }
    wst[0] = 0 - 7;
    n = sys3(234, pid, (int)wst, 0);
    put("more: execve 32 to 32 "); num(n == pid); put(" status "); num(wst[0]); put("\n");

    printf("more: printf %d %s %d\n", 42, "ok", 0 - 7);

    x = 5;
    r = __c4_cas((int)&x, 5, 9);
    put("more: cas "); num(r); put(" "); num(x); put("\n");

    x = 1;
    put("more: futex "); num(sys3(268, 1, (int)&x, 2)); put("\n");   // a wait whose word is not its value
    return 0;
}
