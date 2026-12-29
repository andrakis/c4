// sys.h -- what libc's own sources call underneath: libc4ix's syscall
// functions (src/c4ix/lib/libc4ix.c, linked into libc.c4s). Private to
// the library: c4ix_user.h itself cannot be included beside libc.h, since
// it has its own O_RDWR and friends.

#ifndef __C4IX_LIBC_SYS_H
#define __C4IX_LIBC_SYS_H 1

int  uread(int fd, char *buf, int len);
int  uopen(char *path, int flags);
int  uclose(int fd);
int  uexit(int code);
int  udup(int fd);
int  udup2(int oldfd, int newfd);
int  upipe(long *fds);
int  uchdir(char *path);
int  umkdir(char *path);
int  ugetcwd(char *buf, int len);
int  ureaddir(char *path, int index, char *name);
// many entries, names whole (SYS_READDIR2, c4ix_user.h): a kind byte, the
// name, a 0 each; how many, 0 past the end, or -errno
int  ureaddir2(char *path, int index, char *buf, int len);
int  umsleep(int ms);
int  ustat(char *path, long *out);
int  uunlink(char *path);
int  urename(char *path, char *newname);
int  getpid();
int  uexecve(char *path, char **argv, char **envp);
int  ufork();             // the child's id, 0 in the child, or -errno
int  uwaitpid(int pid, long *st, int opts);
long ulseek(int fd, long off, int whence);
int  ulseek64(int fd, long *pos, int whence);  // SYS_LSEEK64: POS two words, low then high, in and out
int  ustat2(char *path, long *out, int n);
int  ufstat(int fd, long *out, int n);
int  ulink(char *path, char *newpath);
// symbolic links (the kernel's SYS_SYMLINK, SYS_LSTAT, SYS_REALPATH; bare.c
// says there are none): 0 or -errno; ustat2's words of a link itself; the
// path of what PATH names, its length or -errno
int  usymlink(char *target, char *path);
int  ulstat2(char *path, long *out, int n);
int  urealpath(char *path, char *buf, int len);
// ureaddir's INDEX with this set: 2 for a symbolic link, not 0 (an older
// kernel, and bare.c, take it off and say 0)
enum { RD_KINDS = 0x40000000 };
int  uftruncate(int fd, int len);
char **uenviron();
int  uavail(int fd);
int  ugetrandom(char *buf, int len);     // the kernel's random bytes, at most 4096
int  uclock(int which, long *out);       // 0 the date, 1 since the start: seconds, nanoseconds
// any syscall, NUM with three arguments: net.c's and netdb.c's, which
// libc4ix has no u* function for (c4ix.h's numbers)
long __c4ix_sys(int num, long a, long b, long c);
// the kernel's stat record (c4ix_user.h's ST_*)
// (ST_WTIME, ST_ATIME, ST_CTIME: its times, docs/c4ix-files.md F2;
// ST_MTIME the order of changes)
enum { ST_TYPE = 0, ST_SIZE = 1, ST_PROG = 2, ST_MTIME = 3, ST_INO = 4,
       ST_NLINK = 5, ST_MODE = 6, ST_DEV = 7, ST_SIZE_LO = 8, ST_SIZE_HI = 9, ST_WTIME = 10, ST_ATIME = 11, ST_CTIME = 12,
       ST_UID = 13, ST_GID = 14, ST_WORDS = 15 };
// F3: open and mkdir with a MODE (with UMODE_GIVEN: the kernel takes the
// task's umask off it); bare.c's ignore it
enum { UMODE_GIVEN = 65536 };
int  uopen3(char *path, int flags, int mode);
int  umkdir2(char *path, int mode);
// access(2) (SYS_ACCESS, plan-users.md U2): MODE's R 4, W 2, X 1, and 512
// for the effective ids; 0, or -errno. bare.c's: is it there
int  ufaccess(char *path, int mode);
// a file's times (SYS_UTIME): TV {atime, how, mtime, how}, how 0 given,
// 1 now, 2 left; FLAGS 1 PATH is an fd, 2 not following a link. 0, or -errno
int  uutime(char *path, long *tv, int flags);
char **__libc_envp();   // stdlib.c: the environment as execve passes it

// the VM's opcodes, from opcodes.c (compiled without -fno-builtin)
char *__libc_malloc(int n);
void  __libc_free(char *p);
char *__libc_memcpy(char *d, char *s, int n);
char *__libc_memset(char *d, int c, int n);
int   __libc_memcmp(char *a, char *b, int n);

#endif
