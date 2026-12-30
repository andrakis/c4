// sys/ioctl.h -- the requests C4IX answers (src/c4ix/libc/net.c):
// FIONBIO (an int *: O_NONBLOCK on or off) and FIONREAD (an int *: the
// bytes waiting); and on a pty (posix.c, __libc_tty_ioctl) the terminal's:
// TCGETS and TCSETS (a struct termios *), its size (TIOCGWINSZ,
// TIOCSWINSZ: SIGWINCH to its foreground group), TIOCSCTTY, TIOCNOTTY, its
// foreground group and session, and the master's TIOCGPTN and TIOCSPTLCK.
// TIOCGWINSZ on a desktop Terminal's pipes reads the size it keeps there
// (SYS_WINSZ; a Terminal resized sends SIGWINCH to its job). Any other is
// ENOTTY -- TIOCGWINSZ elsewhere among them (the console too), so a
// program takes its own default size (80 by 24 is what most take).

#ifndef __C4IX_SYS_IOCTL_H
#define __C4IX_SYS_IOCTL_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

enum { FIONREAD = 21531, FIONBIO = 21537 };     // Linux's 0x541B and 0x5421
enum { TIOCSWINSZ = 21524 };
#define TIOCSWINSZ TIOCSWINSZ
// Linux's 0x5401 to 0x5404, 0x540B, 0x540E, 0x540F, 0x5410, 0x5422, 0x5429
enum { TCGETS = 21505, TCSETS = 21506, TCSETSW = 21507, TCSETSF = 21508, TCFLSH = 21515,
       TIOCSCTTY = 21518, TIOCGPGRP = 21519, TIOCSPGRP = 21520, TIOCNOTTY = 21538, TIOCGSID = 21545 };
#define TIOCGPTN 0x80045430L
#define TIOCSPTLCK 0x40045431
// TIOCGWINSZ and struct winsize: c4ix_user.h has them too (uioctl), and
// whichever comes first defines them. The two sizes' requests are macros too,
// of their own names, so that #ifdef TIOCGWINSZ sees them (ncurses asks it)
#ifndef __C4IX_WINSIZE
#define __C4IX_WINSIZE 1
enum { TIOCGWINSZ = 21523 };
#define TIOCGWINSZ TIOCGWINSZ
struct winsize { unsigned short ws_row; unsigned short ws_col; unsigned short ws_xpixel; unsigned short ws_ypixel; };
#endif
int ioctl(int fd, int req, ...);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
