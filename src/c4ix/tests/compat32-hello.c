// compat32-hello.c -- a 32-bit program for the 64-bit kernel (plan-compat32
// C2; src/c4pc/tests/test-c4ix-compat32.sh). Built with the 32-bit c4lc
// (c4sc-host32), linked with nothing: it talks to C4IX through its gate
// alone (OPCD, the number on top), as libc4ix does. It says its word, its
// arguments, a sum that wraps at 32 bits, its pid and memory from SYS_SBRK,
// a file it writes and reads back, and exits 7.

int put(char *s) {
    int n;
    n = 0;
    while (s[n]) ++n;
    return __c4_opcode(n, (int)s, 1, 200);          // SYS_WRITE(1, s, n)
}

// its digits taken from V as it is: the most negative word has no
// positive twin, at 32 bits as at 64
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

int main(int argc, char **argv) {
    int i, x, fd, n;
    char *p;
    char buf[32];
    put("compat32: a word of "); num(sizeof(int)); put(" bytes\n");
    put("compat32: argc "); num(argc);
    i = 0;
    while (i < argc) { put(" ["); put(argv[i]); put("]"); ++i; }
    put("\n");
    x = 2147483647;
    x = x + 1;
    put("compat32: 2147483647 + 1 = "); num(x); put("\n");
    put("compat32: pid "); num(__c4_opcode(0, 0, 0, 209) > 0); put("\n");   // SYS_GETPID: one of its own
    p = (char *)__c4_opcode(0, 0, 65536, 208);                               // SYS_SBRK(65536)
    i = 0;
    while (i < 65536) { p[i] = 'x'; i = i + 4096; }
    put("compat32: 64 KB from SYS_SBRK, touched: "); num(p != 0); put("\n");
    fd = __c4_opcode(0, 769, (int)"/tmp/compat32.txt", 202);                 // SYS_OPEN(path, O_WR | O_CREATE | O_TRUNCATE)
    __c4_opcode(5, (int)"kept\n", fd, 200);
    __c4_opcode(0, 0, fd, 203);                                              // SYS_CLOSE
    fd = __c4_opcode(0, 0, (int)"/tmp/compat32.txt", 202);
    n = __c4_opcode(31, (int)buf, fd, 201);                                  // SYS_READ
    __c4_opcode(0, 0, fd, 203);
    if (n < 0) n = 0;
    buf[n] = 0;
    put("compat32: read back: "); put(buf);
    return 7;
}
