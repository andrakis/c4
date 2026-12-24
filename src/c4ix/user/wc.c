// C4IX userland: read fd 0 to end of file and report the counts,
// like wc. Reading an empty pipe whose writer is still alive blocks
// in the kernel; the syscall is restarted when data arrives.
//
// It reads 128 KB a call (plan-fastdisk D1): from a file on a disk each
// read() is a disk command of its own, so 128 bytes a call (as it was) was
// 32 commands for each 4 KB block. With less memory free it takes 4 KB.

#include "c4ix_user.h"

enum { WC_BUF = 131072, WC_SMALL = 4096 };

int main(int argc, char **argv) {
    char *buf;
    int n, i, bytes, lines, bufn;

    bufn = WC_BUF;
    if (!(buf = (char *)ualloc(bufn))) { bufn = WC_SMALL; buf = (char *)ualloc(bufn); }
    if (!buf) { ufprintf(STDERR, "wc: no memory\n"); return 1; }
    bytes = 0;
    lines = 0;
    while ((n = uread(STDIN, buf, bufn)) > 0) {
        bytes = bytes + n;
        i = 0;
        while (i < n) {
            if (buf[i] == '\n') ++lines;
            ++i;
        }
    }
    uprintf("%d bytes %d lines\n", bytes, lines);
    return 0;
}
