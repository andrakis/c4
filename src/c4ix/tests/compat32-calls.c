// compat32-calls.c -- a 32-bit program's calls with records, vectors and long
// transfers on the 64-bit kernel (plan-compat32 C3; test-c4ix-compat32.sh).
// Built with the 32-bit c4lc, linked with nothing: C4IX's gate alone.
//   a pipe's two fds (out), a write and a read of
//   300 KB (past one step: their progress written back in 4-byte words),
//   fstat's size, stat's record (out), lseek64's two words (in and out), the monotonic clock,
//   getcwd's bytes, the environment's vector (4-byte pointers), and a
//   64-bit program spawned with a 4-byte argv, waited for (waitpid's record)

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

int main(int argc, char **argv) {
    int st[15], fds[2], pos[2], clk[2], wst[2];
    char buf[64];
    char *big, *back, **env;
    char *av[3];
    int fd, n, i, sum, pid;

    fds[0] = fds[1] = 0 - 1;
    sys3(212, (int)fds, 0, 0);
    sys3(200, fds[1], (int)"pipe!", 5);
    n = sys3(201, fds[0], (int)buf, 63);
    if (n < 0) n = 0;
    buf[n] = 0;
    put("calls: pipe fds "); num(fds[0] >= 0 && fds[1] > fds[0]); put(" carried "); put(buf); put("\n");

    big = (char *)sys3(208, 307200, 0, 0);
    back = (char *)sys3(208, 307200, 0, 0);
    i = 0;
    while (i < 307200) { big[i] = 'a' + i % 23; ++i; }
    fd = sys3(202, (int)"/tmp/big", 769, 0);
    n = sys3(200, fd, (int)big, 307200);
    put("calls: wrote "); num(n);
    sys3(236, fd, (int)st, 15);
    put(" fstat size "); num(st[1]);
    sys3(203, fd, 0, 0);
    fd = sys3(202, (int)"/tmp/big", 0, 0);
    n = sys3(201, fd, (int)back, 307200);
    sum = 0;
    i = 0;
    while (i < 307200) { if (back[i] != big[i]) ++sum; ++i; }
    put(" read "); num(n); put(" differing "); num(sum); put("\n");
    i = 0;
    while (i < 15) { st[i] = 0 - 7; ++i; }
    put("calls: stat "); num(sys3(224, (int)"/tmp/big", (int)st, 15));
    put(" type "); num(st[0]); put(" size "); num(st[1]); put("\n");

    pos[0] = 100; pos[1] = 0;
    put("calls: lseek64 "); num(sys3(256, fd, (int)pos, 0)); put(" at "); num(pos[0]); put(" "); num(pos[1]); put("\n");
    sys3(203, fd, 0, 0);
    sys3(225, (int)"/tmp/big", 0, 0);

    clk[0] = clk[1] = 0 - 1;
    put("calls: clock "); num(sys3(279, 1, (int)clk, 0)); put(" seconds>=0 "); num(clk[0] >= 0); put(" ns<1e9 "); num(clk[1] >= 0 && clk[1] < 1000000000); put("\n");

    sys3(217, (int)buf, 64, 0);
    put("calls: cwd "); put(buf); put("\n");

    env = (char **)sys3(239, 0, 0, 0);
    put("calls: environ "); num(env != 0 && env[0] != 0);
    if (env && env[0]) { put(" first "); n = 0; while (env[0][n] && env[0][n] != '=') { buf[n] = env[0][n]; ++n; } buf[n] = 0; put(buf); }
    put("\n");

    av[0] = "/c4ix-echo.c4r"; av[1] = "spawned-by-a-32-bit-program"; av[2] = 0;
    pid = sys3(206, (int)av[0], 2, (int)av);
    wst[0] = wst[1] = 0 - 7;
    n = sys3(234, pid, (int)wst, 0);
    put("calls: spawn "); num(pid > 0); put(" waitpid "); num(n == pid); put(" status "); num(wst[0]); put("\n");
    return 0;
}
