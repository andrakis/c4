// C4IX userland: cat. With arguments it copies each named file to
// fd 1; with none it copies fd 0, which is what makes it useful in a
// pipeline. Names resolve through the kernel's VFS, so a "file" may
// be a RAM file that never existed on the host.
//
// It copies up to 1 MB a call (plan-fastdisk D1). Each read() or write()
// of a file on a disk costs disk commands of its own, about five for a
// write past the file's first MB, so 256 bytes a call (as it was) made a
// 16 MB copy 257,000 commands. Calls past 128 KB go in the kernel's steps
// with one metadata commit for the call. With less memory free it takes
// 128 KB, then 4 KB.

#include "c4ix_user.h"

enum { CAT_BIG = 1048576, CAT_MID = 131072, CAT_SMALL = 4096 };

static char *buf;
static int bufn;

// all of B[0..N) to fd 1: 0, or -1 when a write fails: a full disk, or a
// pipe whose reader has gone (`cat f | head`). cat then stops, with status
// 1 and nothing said, as a Linux cat killed by SIGPIPE says nothing.
static int put(char *b, int n) {
    int w;
    while (n > 0) {
        if ((w = write(STDOUT, b, n)) <= 0) return 0 - 1;
        b = b + w;
        n = n - w;
    }
    return 0;
}

// fd to fd 1: 0, or 1 when a read or a write failed
static int cat_fd(int fd, char *name) {
    int n;
    while ((n = uread(fd, buf, bufn)) > 0) {
        if (put(buf, n) < 0) return 1;
    }
    if (n < 0) { ufprintf(STDERR, "cat: %s: a read failed\n", name); return 1; }
    return 0;
}

int main(int argc, char **argv) {
    int i, fd, bad;

    bufn = CAT_BIG;
    if (!(buf = (char *)ualloc(bufn))) { bufn = CAT_MID; buf = (char *)ualloc(bufn); }
    if (!buf) { bufn = CAT_SMALL; buf = (char *)ualloc(bufn); }
    if (!buf) { ufprintf(STDERR, "cat: no memory\n"); return 1; }

    if (argc < 2) return cat_fd(STDIN, "stdin");

    bad = 0;
    i = 1;
    while (i < argc) {
        if ((fd = uopen(argv[i], O_RD)) < 0) {
            ufprintf(STDERR, "cat: cannot open %s\n", argv[i]);
            bad = 1;
        } else {
            if (cat_fd(fd, argv[i])) bad = 1;
            uclose(fd);
        }
        ++i;
    }
    return bad;
}
