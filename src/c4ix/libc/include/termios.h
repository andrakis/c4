// termios.h -- Linux's numbers (src/c4ix/libc/posix.c). On a pty's slave
// they are the kernel's line discipline's, all of them (console.c,
// "terminals"). On the console and a desktop Terminal, its three modes:
// ICANON and ECHO say which -- lines, edited and echoed; lines, edited
// and not echoed (ICANON without ECHO: a password); or raw keys, never
// echoed -- as ESC _ T c, n or r ESC \ asks the console (top does the
// same). The rest is kept, said back by tcgetattr, and has no effect.

#ifndef __C4IX_TERMIOS_H
#define __C4IX_TERMIOS_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

typedef unsigned int tcflag_t;
typedef unsigned char cc_t;
typedef unsigned int speed_t;
#define NCCS 32
struct termios {
    tcflag_t c_iflag;
    tcflag_t c_oflag;
    tcflag_t c_cflag;
    tcflag_t c_lflag;
    cc_t c_line;
    cc_t c_cc[NCCS];
    speed_t c_ispeed;
    speed_t c_ospeed;
};

// c_iflag
#define IGNBRK 1
#define BRKINT 2
#define IGNPAR 4
#define PARMRK 8
#define INPCK 16
#define ISTRIP 32
#define INLCR 64
#define IGNCR 128
#define ICRNL 256
#define IUCLC 512
#define IXON 1024
#define IXANY 2048
#define IXOFF 4096
#define IMAXBEL 8192
#define IUTF8 16384
// c_oflag
#define OPOST 1
#define OLCUC 2
#define ONLCR 4
#define OCRNL 8
#define ONOCR 16
#define ONLRET 32
#define TABDLY 6144
#define TAB0 0
#define TAB3 6144
#define XTABS 6144
// c_cflag
#define CSIZE 48
#define CS5 0
#define CS6 16
#define CS7 32
#define CS8 48
#define CSTOPB 64
#define CREAD 128
#define PARENB 256
#define PARODD 512
#define HUPCL 1024
#define CLOCAL 2048
#define B0 0
#define B50 1
#define B75 2
#define B110 3
#define B134 4
#define B150 5
#define B200 6
#define B300 7
#define B600 8
#define B1200 9
#define B1800 10
#define B2400 11
#define B4800 12
#define B9600 13
#define B19200 14
#define B38400 15
#define B57600 4097
#define B115200 4098
// c_lflag
#define ISIG 1
#define ICANON 2
#define ECHO 8
#define ECHOE 16
#define ECHOK 32
#define ECHONL 64
#define NOFLSH 128
#define TOSTOP 256
#define ECHOCTL 512
#define ECHOPRT 1024
#define ECHOKE 2048
#define IEXTEN 32768
#define FLUSHO 4096        // Linux's: kept, and nothing done by it (Busybox's stty names it)
// c_cc, Linux's indexes. #defines, not an enum, so that a program's #if
// sees them: Busybox's stty asks "#if VSWTCH == VSUSP" and "#if VEOF ==
// VMIN", which an enum's names, 0 to the preprocessor, answered wrongly
#define VINTR 0
#define VQUIT 1
#define VERASE 2
#define VKILL 3
#define VEOF 4
#define VTIME 5
#define VMIN 6
#define VSWTC 7
#define VSTART 8
#define VSTOP 9
#define VSUSP 10
#define VEOL 11
#define VREPRINT 12
#define VDISCARD 13
#define VWERASE 14
#define VLNEXT 15
#define VEOL2 16
// #defines too: perl's POSIX, and ExtUtils::Constant's code for any
// module, gives a constant only "#ifdef" it
#define TCSANOW 0
#define TCSADRAIN 1
#define TCSAFLUSH 2
#define TCIFLUSH 0
#define TCOFLUSH 1
#define TCIOFLUSH 2
// tcflow's actions, Linux's values
#define TCOOFF 0
#define TCOON 1
#define TCIOFF 2
#define TCION 3

int tcgetattr(int fd, struct termios *t);
int tcsetattr(int fd, int how, const struct termios *t);
void cfmakeraw(struct termios *t);
speed_t cfgetispeed(const struct termios *t);
speed_t cfgetospeed(const struct termios *t);
int cfsetispeed(struct termios *t, speed_t s);
int cfsetospeed(struct termios *t, speed_t s);
int tcflush(int fd, int q);
int tcdrain(int fd);
// C4IX's terminals (the console, ptys) have no flow control to suspend and
// no line to send a break on: on a terminal both are accepted and do
// nothing, as tcdrain (posix.c)
int tcflow(int fd, int action);
int tcsendbreak(int fd, int duration);
int tcgetsid(int fd);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
