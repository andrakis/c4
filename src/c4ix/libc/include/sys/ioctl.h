// sys/ioctl.h -- the two requests C4IX answers (src/c4ix/libc/unix.c):
// FIONBIO (an int *: O_NONBLOCK on or off) and FIONREAD (an int *: the
// bytes waiting). Any other is ENOTTY.

#ifndef __C4IX_SYS_IOCTL_H
#define __C4IX_SYS_IOCTL_H 1
#include "../libc.h"

enum { FIONREAD = 21531, FIONBIO = 21537 };     // Linux's 0x541B and 0x5421
int ioctl(int fd, int req, ...);

#endif
