// adoptask.c -- asks the window it runs in for a window of its own for task
// PID, as window.c's win_open does for a program in the background (window.h's
// O op); test-desktop-adopt.mjs runs it.
//
//   adoptask PID TITLE     ask for task PID
//   adoptask self TITLE    ask for itself, then (given its window's pipes, its
//                          stdin live) write a line there and wait a moment
#include "c4ix_user.h"

static char b[160];

int main(int argc, char **argv) {
    int pid, n, k, me;
    char *s, d[16];
    if (argc < 3) { uprintf("usage: adoptask PID|self TITLE\n"); return 1; }
    me = getpid();
    if (!ustrcmp(argv[1], "self")) pid = me;
    else { pid = 0; s = argv[1]; while (*s >= '0' && *s <= '9') { pid = pid * 10 + (*s - '0'); ++s; } }
    n = 0;
    b[n] = 27; ++n; b[n] = '_'; ++n; b[n] = 'G'; ++n; b[n] = 'O'; ++n;
    k = 0;
    while (1) { d[k] = '0' + pid % 10; ++k; pid = pid / 10; if (!pid) break; }
    while (k > 0) { --k; b[n] = d[k]; ++n; }
    b[n] = ';'; ++n;
    s = argv[2];
    while (*s && n < 140) { b[n] = *s; ++n; ++s; }
    b[n] = 27; ++n; b[n] = '\\'; ++n;
    write(1, b, n);
    if (!ustrcmp(argv[1], "self")) {
        k = 0;
        while (uavail(0) < 0 && k < 250) { umsleep(20); ++k; }
        if (k < 250) { write(1, "adopted: here\n", 14); umsleep(3000); }
    }
    return 0;
}
