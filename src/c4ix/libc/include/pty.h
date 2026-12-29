// pty.h -- openpty, forkpty and login_tty (src/c4ix/libc/posix.c): a
// pseudo-terminal's pair, opened, as BSD and glibc have them. forkpty
// wants fork, so the MMU; without it, openpty, then vfork and execve,
// the child calling login_tty on the slave.

#ifndef __C4IX_PTY_H
#define __C4IX_PTY_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
#include "termios.h"
#include "sys/ioctl.h"

int openpty(int *master, int *slave, char *name, const struct termios *t, const struct winsize *w);
int forkpty(int *master, char *name, const struct termios *t, const struct winsize *w);
int login_tty(int fd);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
