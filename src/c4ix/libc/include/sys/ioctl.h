// sys/ioctl.h -- the requests C4IX answers (src/c4ix/libc/net.c):
// FIONBIO (an int *: O_NONBLOCK on or off), FIONREAD (an int *: the
// bytes waiting) and TIOCGWINSZ (a struct winsize *: a desktop Terminal's
// size, kept on its pipes; ENOTTY elsewhere, the console too, and a
// program takes its own default size, 80 by 24 for most). Any other is
// ENOTTY. A Terminal resized sends SIGWINCH to its job.

#ifndef __C4IX_SYS_IOCTL_H
#define __C4IX_SYS_IOCTL_H 1
#include "../libc.h"

enum { FIONREAD = 21531, FIONBIO = 21537 };     // Linux's 0x541B and 0x5421
enum { TIOCGWINSZ = 21523, TIOCSWINSZ = 21524 };
struct winsize { unsigned short ws_row; unsigned short ws_col; unsigned short ws_xpixel; unsigned short ws_ypixel; };
int ioctl(int fd, int req, ...);

#endif
