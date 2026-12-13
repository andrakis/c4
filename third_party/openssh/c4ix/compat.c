/* third_party/openssh/c4ix/compat.c -- what sftp-server's units call that
 * neither C4IX's libc nor the units taken from openbsd-compat have
 * (docs/c4ix-ssh.md, S7); this tree's own. explicit_bzero clears keys and
 * passwords elsewhere; only misc.c calls the rest, in
 * functions sftp-server does not use (waitrfd, ssh_signal's trace), but
 * the link wants them all. */
#include "includes.h"

#include <signal.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#ifndef HAVE_PPOLL
/* poll with the timespec's milliseconds, under MASK when one is given */
int
ppoll(struct pollfd *fds, nfds_t nfds, const struct timespec *tmoutp,
    const sigset_t *sigmask)
{
	sigset_t old;
	int ms, r;

	ms = -1;
	if (tmoutp != NULL)
		ms = tmoutp->tv_sec * 1000 + tmoutp->tv_nsec / 1000000;
	if (sigmask != NULL)
		sigprocmask(SIG_SETMASK, sigmask, &old);
	r = poll(fds, nfds, ms);
	if (sigmask != NULL)
		sigprocmask(SIG_SETMASK, &old, NULL);
	return r;
}
#endif

#ifndef HAVE_STRSIGNAL
/* "Signal N", C4IX's libc having no names for them */
char *
strsignal(int sig)
{
	static char buf[32];

	snprintf(buf, sizeof(buf), "Signal %d", sig);
	return buf;
}
#endif

#ifndef HAVE_EXPLICIT_BZERO
/* memset: c4lc drops no call (-fno-builtin), so it is not optimised away.
 * openbsd-compat's explicit_bzero.c wants bzero, which C4IX's libc has
 * not, and a shared library's function cannot be put in data (c4rlink). */
void
explicit_bzero(void *p, size_t n)
{
	if (n > 0)
		memset(p, 0, n);
}
#endif

/* sftp-server's positions and sizes whole (c4ix/c4ix_sftp.h) */
#include <errno.h>
#include <unistd.h>
#include "c4ix/c4ix_sftp.h"

int ulseek64(int fd, int *pos, int whence);	/* libc4ix's, in libc */

/* the word's own when it holds OFF; else SYS_LSEEK64, low word first */
int
c4ix_seek(int fd, u_int64_t off)
{
	int pos[2];

	if (sizeof(off_t) >= 8 || off <= 0x7fffffff)
		return lseek(fd, (off_t)off, SEEK_SET) == -1 ? -1 : 0;
	pos[0] = (int)(off & 0xffffffff);
	pos[1] = (int)(off >> 32);
	if (ulseek64(fd, pos, SEEK_SET) < 0) {
		errno = EFBIG;
		return -1;
	}
	return 0;
}

int
c4ix_truncate(const char *path, u_int64_t size)
{
	if (sizeof(off_t) < 8 && size > 0x7fffffff) {
		errno = EFBIG;
		return -1;
	}
	return truncate((char *)path, (off_t)size);
}

int
c4ix_ftruncate(int fd, u_int64_t size)
{
	if (sizeof(off_t) < 8 && size > 0x7fffffff) {
		errno = EFBIG;
		return -1;
	}
	return ftruncate(fd, (off_t)size);
}

/* root's owner, or none given: the only ones C4IX keeps (c4ix_sftp.h) */
static int
owner_ok(uid_t uid, gid_t gid)
{
	if ((uid == 0 || uid == (uid_t)-1) && (gid == 0 || gid == (gid_t)-1))
		return 1;
	errno = EPERM;
	return 0;
}

int
c4ix_chown(const char *path, uid_t uid, gid_t gid)
{
	return owner_ok(uid, gid) ? chown((char *)path, uid, gid) : -1;
}

int
c4ix_fchown(int fd, uid_t uid, gid_t gid)
{
	return owner_ok(uid, gid) ? fchown(fd, uid, gid) : -1;
}
