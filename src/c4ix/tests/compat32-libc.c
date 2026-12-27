// compat32-libc.c -- a 32-bit program linked with the 32-bit libc4ix.c4s on
// the 64-bit kernel (plan-compat32 C4; test-c4ix-compat32.sh): the loader
// finds its library at /lib32, links and relocates it in 4-byte words, and
// gives the -fpic library's data its base (__c4_dbase). uprintf, the string
// calls, ualloc and uenviron are the library's, its globals with them.
#include "c4ix_user.h"

int kept;

int main(int argc, char **argv) {
    char buf[64], num[16];
    char **env;
    int *p;
    kept = 41;
    uprintf("libc: a word of %d bytes, argc %d, last [%s]\n", sizeof(int), argc, argv[argc - 1]);
    ustrcpy(buf, "abc");
    ustrcat(buf, "def");
    uprintf("libc: ustrcat %s %d\n", buf, ustrlen(buf));
    uprintf("libc: uitoa %s uatoi %d\n", uitoa(0 - 12345, num), uatoi("678"));
    p = ualloc(4096);
    p[0] = 7;
    p[1023] = 9;
    uprintf("libc: ualloc %d %d\n", p != 0, p[0] + p[1023]);
    env = uenviron();
    uprintf("libc: uenviron %d\n", env != 0 && env[0] != 0);
    ++kept;
    uprintf("libc: its own global %d\n", kept);
    return 0;
}
