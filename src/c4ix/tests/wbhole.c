// wbhole.c -- the write-behind (plan-fastdisk D4) and a file's holes and
// unwritten blocks (plan-2gb A5), for test-c4ix-writebehind.sh:
//
//   wbhole FILE BLOCK    FILE a disk's file with a hole at BLOCK (4 KB
//                        blocks). SYS_FHOLE there: "before N"; 4 KB of 'w'
//                        written there, held back; SYS_FHOLE again, the
//                        descriptor still open: "after N", which must be 0
//                        (the block is there: what waits is written first,
//                        or a sparse copy would skip it); SYS_FALLOC of BLOCK
//                        and the next: "falloc N", how many are there now
#include "c4ix_user.h"

static int ksys(int num, int a, int b, int c) { return __c4_opcode(c, b, a, num); }

int main(int argc, char **argv) {
    int fd, b, i, pos[2];
    char buf[4096];
    if (argc < 3) { uprintf("usage: wbhole FILE BLOCK\n"); return 2; }
    b = uatoi(argv[2]);
    fd = uopen(argv[1], O_RDWR);
    if (fd < 0) { uprintf("refused open\n"); return 1; }
    uprintf("before %d\n", ksys(SYS_FHOLE, fd, b, 16));
    pos[0] = b * 4096;
    pos[1] = 0;
    if (ulseek64(fd, pos, 0) < 0) { uprintf("refused seek\n"); uclose(fd); return 1; }
    i = 0;
    while (i < 4096) { buf[i] = 'w'; ++i; }
    if (write(fd, buf, 4096) != 4096) { uprintf("refused write\n"); uclose(fd); return 1; }
    uprintf("after %d\n", ksys(SYS_FHOLE, fd, b, 16));
    uprintf("falloc %d\n", ksys(SYS_FALLOC, fd, b, 2));
    if (uclose(fd) < 0) { uprintf("refused close\n"); return 1; }
    return 0;
}
