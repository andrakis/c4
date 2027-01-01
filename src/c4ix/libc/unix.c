// libc: the POSIX calls -- unistd.h, fcntl.h, sys/stat.h, dirent.h --
// over C4IX's syscalls (libc4ix's u* functions), and errno, getopt and
// time. libc.h has the interface.
//
// C4IX's own flag values are the ones libc.h gives O_CREAT and the rest,
// O_APPEND and O_EXCL included, so open() passes them straight through.

#include "sys.h"
#include "libc.h"

// errno: the first thread's, and the one programs built before threads
// name; a thread's is a word of its block (libc.h's errno)
#undef errno
int errno;
long *__c4ix_tb();
int *__c4ix_errno() {
    long *tb;
    tb = __c4ix_tb();
    return tb ? (int *)(tb + 4) : &errno;
}
#define errno (*__c4ix_errno())

// Linux's numbers up to ENOTRECOVERABLE (131)
#define ERR_N 132
static char *err_text[ERR_N];
static int err_ready;

char *strerror(int e) {
    if (!err_ready) {
        err_ready = 1;
        err_text[0] = "Success";
        err_text[EPERM] = "Operation not permitted";
        err_text[ENOENT] = "No such file or directory";
        err_text[ESRCH] = "No such process";
        err_text[EINTR] = "Interrupted system call";
        err_text[EIO] = "Input/output error";
        err_text[ENOEXEC] = "Exec format error";
        err_text[EBADF] = "Bad file descriptor";
        err_text[ECHILD] = "No child processes";
        err_text[EAGAIN] = "Resource temporarily unavailable";
        err_text[ENOMEM] = "Cannot allocate memory";
        err_text[EACCES] = "Permission denied";
        err_text[EEXIST] = "File exists";
        err_text[ENOTDIR] = "Not a directory";
        err_text[EISDIR] = "Is a directory";
        err_text[EINVAL] = "Invalid argument";
        err_text[EMFILE] = "Too many open files";
        err_text[ENOSPC] = "No space left on device";
        err_text[ESPIPE] = "Illegal seek";
        err_text[EROFS] = "Read-only file system";
        err_text[EPIPE] = "Broken pipe";
        err_text[ERANGE] = "Numerical result out of range";
        err_text[ENOSYS] = "Function not implemented";
        err_text[ENOTEMPTY] = "Directory not empty";
        err_text[EFAULT] = "Bad address";
        err_text[ENOTTY] = "Inappropriate ioctl for device";
        err_text[EDOM] = "Numerical argument out of domain";
        err_text[ENAMETOOLONG] = "File name too long";
        err_text[ENOTSOCK] = "Socket operation on non-socket";
        err_text[EDESTADDRREQ] = "Destination address required";
        err_text[EMSGSIZE] = "Message too long";
        err_text[ENOPROTOOPT] = "Protocol not available";
        err_text[EPROTONOSUPPORT] = "Protocol not supported";
        err_text[ESOCKTNOSUPPORT] = "Socket type not supported";
        err_text[EOPNOTSUPP] = "Operation not supported";
        err_text[EAFNOSUPPORT] = "Address family not supported by protocol";
        err_text[EADDRINUSE] = "Address already in use";
        err_text[EADDRNOTAVAIL] = "Cannot assign requested address";
        err_text[ENETUNREACH] = "Network is unreachable";
        err_text[ECONNABORTED] = "Software caused connection abort";
        err_text[ECONNRESET] = "Connection reset by peer";
        err_text[EISCONN] = "Transport endpoint is already connected";
        err_text[ENOTCONN] = "Transport endpoint is not connected";
        err_text[ETIMEDOUT] = "Connection timed out";
        err_text[ECONNREFUSED] = "Connection refused";
        err_text[EHOSTUNREACH] = "No route to host";
        err_text[EALREADY] = "Operation already in progress";
        err_text[EINPROGRESS] = "Operation now in progress";
        err_text[ENXIO] = "No such device or address";
        err_text[E2BIG] = "Argument list too long";
        err_text[EXDEV] = "Invalid cross-device link";
        err_text[ENODEV] = "No such device";
        err_text[ENFILE] = "Too many open files in system";
        err_text[ETXTBSY] = "Text file busy";
        err_text[EFBIG] = "File too large";
        err_text[EMLINK] = "Too many links";
        err_text[ENOLCK] = "No locks available";
        err_text[ELOOP] = "Too many levels of symbolic links";
        err_text[ENOMSG] = "No message of desired type";
        err_text[EOVERFLOW] = "Value too large for defined data type";
        err_text[EILSEQ] = "Invalid or incomplete multibyte or wide character";
        err_text[ENOBUFS] = "No buffer space available";
        err_text[ESHUTDOWN] = "Cannot send after transport endpoint shutdown";
        err_text[EHOSTDOWN] = "Host is down";
        // ... and the rest libc.h names, glibc's words (Perl's tests print
        // $! of an EBUSY: the kernel's refusal of an open file's unlink)
        err_text[ENOTBLK] = "Block device required";
        err_text[EBUSY] = "Device or resource busy";
        err_text[EDEADLK] = "Resource deadlock avoided";
        err_text[EIDRM] = "Identifier removed";
        err_text[ENOSTR] = "Device not a stream";
        err_text[ENODATA] = "No data available";
        err_text[ETIME] = "Timer expired";
        err_text[ENOSR] = "Out of streams resources";
        err_text[ENOLINK] = "Link has been severed";
        err_text[EPROTO] = "Protocol error";
        err_text[EMULTIHOP] = "Multihop attempted";
        err_text[EBADMSG] = "Bad message";
        err_text[EPROTOTYPE] = "Protocol wrong type for socket";
        err_text[ENETDOWN] = "Network is down";
        err_text[ENETRESET] = "Network dropped connection on reset";
        err_text[ETOOMANYREFS] = "Too many references: cannot splice";
        err_text[ESTALE] = "Stale file handle";
        err_text[EDQUOT] = "Disk quota exceeded";
        err_text[ECANCELED] = "Operation canceled";
        err_text[EOWNERDEAD] = "Owner died";
        err_text[ENOTRECOVERABLE] = "State not recoverable";
    }
    if (e >= 0 && e < ERR_N && err_text[e]) return err_text[e];
    return "Unknown error";
}
int strerror_r(int e, char *buf, size_t n) {
    char *s;
    s = strerror(e);
    if (n < 1) return ERANGE;
    if (strlen(s) >= n) { memcpy(buf, s, n - 1); buf[n - 1] = 0; return ERANGE; }
    strcpy(buf, s);
    return 0;
}

// a C4IX syscall's -1 becomes errno E, and -1
static int fail(int e) { errno = e; return -1; }

// An empty path names nothing, as POSIX has it (ENOENT): the kernel's
// walk takes "" for the working directory, and neatvi with no file opened
// "" and said it had read it
#define NO_PATH(path) (!(path) || !(path)[0])

// why PATH names nothing, as the kernel's walk says it (urealpath's
// -errno: ENOENT, ENOTDIR, ELOOP, ENAMETOOLONG); ENOENT where it cannot
static int path_errno(char *path) {
    char b[2];
    int r;
    if (NO_PATH(path)) return ENOENT;
    r = urealpath(path, b, 2);
    return r < 0 && r != 0 - ERANGE && r != 0 - ENOSYS ? 0 - r : ENOENT;
}

// A path that ends in '/' (but "/" itself) names a directory, or nothing
// (POSIX): C4IX's kernel looks the name up without the slash, so libc
// answers as Linux does -- ENOTDIR for a file (through a symbolic link
// too), EISDIR for one to make, EEXIST or ENOENT for a new name. gnulib's
// configure checks stat, lstat, open, rename, rmdir, link, symlink,
// readlink and mkfifo for it and replaces each that does not; its stat
// replacement then hid libc.h's struct stat (stat is __c4ix64_stat at 32
// bits): GNU m4's build, plan-buildtools.md T1. posix.c's use it too
int __c4ix_slash(char *p) {
    int n;
    if (!p) return 0;
    n = strlen(p);
    return n > 1 && p[n - 1] == '/';
}
// PATH without its trailing slashes, in BUF (PATH_MAX); "/" stays
static char *slash_cut(char *path, char *buf) {
    int n;
    n = strlen(path);
    if (n >= PATH_MAX) return path;
    memcpy(buf, path, n + 1);
    while (n > 1 && buf[n - 1] == '/') buf[--n] = 0;
    return buf;
}
// for a name to make that ends in '/': EEXIST if it is there, else ENOENT
int __c4ix_slash_new(char *path) {
    char buf[PATH_MAX];
    struct stat s;
    return fail(lstat(slash_cut(path, buf), &s) == 0 ? EEXIST : ENOENT);
}

int open(char *path, int flags, ...) {
    int fd; long st[4]; int mode;
    struct stat s;
    va_list ap;
    va_list walk;
    // O_CREAT's mode, the third argument: the kernel takes the umask off
    // it (F3), and a file it makes has it
    mode = 0;
    if (flags & O_CREAT) {
        va_start(ap, flags);
        walk = ap;
        mode = va_arg(walk, int);
        va_end(ap);
        mode = (mode & 4095) | UMODE_GIVEN;
    }
    if (NO_PATH(path)) return fail(ENOENT);
    if ((flags & O_DIRECTORY) && stat(path, &s) == 0 && !S_ISDIR(s.st_mode)) return fail(ENOTDIR);
    // "NAME/": a directory, or nothing -- and nothing made by that name
    // (stat says ENOTDIR itself for a file there)
    if (__c4ix_slash(path) && stat(path, &s) < 0) {
        if (errno == ENOTDIR) return -1;
        if (flags & O_CREAT) return fail(EISDIR);
    }
    // O_NOFOLLOW: a symbolic link at the end is refused with ELOOP. The
    // kernel enforces it in the VFS, in one step with the open (sys_open2),
    // so pass the bit through -- a libc lstat-then-open here would be the
    // very race the flag exists to close.
    fd = uopen3(path, flags & (O_ACCMODE | O_CREAT | O_TRUNC | O_NONBLOCK | O_APPEND | O_EXCL | O_NOCTTY | O_CLOEXEC | O_NOFOLLOW), mode);
    if (fd >= 0) return fd;
    // the kernel's own errno: EACCES (plan-users.md U2), ENXIO
    if (fd < -1) return fail(0 - fd);
    if ((flags & O_EXCL) && (flags & O_CREAT) && ulstat2(path, st, 1) == 0) return fail(EEXIST);
    // a FIFO with no reader, opened to write without waiting (F6)
    if ((flags & O_NONBLOCK) && (flags & O_ACCMODE) != O_RDONLY && stat(path, &s) == 0 && S_ISFIFO(s.st_mode)) return fail(ENXIO);
    if (ustat(path, st) == 0) return fail(EACCES);
    return fail(path_errno(path));
}

int creat(char *path, int mode) { return open(path, O_WRONLY | O_CREAT | O_TRUNC, mode); }
int close(int fd) { return uclose(fd) < 0 ? fail(EBADF) : 0; }
// the kernel's -1 as errno: nothing yet on a descriptor with O_NONBLOCK
// is EAGAIN (sys.c's sys_read). net.c knows the descriptor's flags; the
// bare machine's libc says EBADF (bareu.c)
int __libc_io_errno(int fd);
// (what the console or a Terminal gives a program with its keys raw goes
// through c_iflag: posix.c, __libc_tty_in)
extern int __libc_tty_in(int fd, char *buf, int n);
ssize_t read(int fd, char *buf, int n) {
    int r;
    r = uread(fd, buf, n);
    if (r < 0) return fail(__libc_io_errno(fd));
    return r > 0 && fd <= 2 ? __libc_tty_in(fd, buf, r) : r;
}
// write is libc4ix's, which knows no errno: it calls this for its -1, so a
// full socket or terminal with O_NONBLOCK is EAGAIN as for read (Dropbear
// took the errno before it as a broken connection: docs/c4ix-ssh.md, S5),
// and a connection that is over is ECONNRESET or EPIPE
int __libc_wr_errno(int fd);
extern void (*__c4ix_write_err)(int fd);
static void write_err(int fd) { errno = __libc_wr_errno(fd); }
void __attribute__((constructor (100))) __unix_write_err() { __c4ix_write_err = write_err; }

// A RAM file seeks; anything else is a pipe, the console or a host file
off_t lseek(int fd, off_t off, int whence) {
    long r, st[ST_WORDS], pos[2];
    if (sizeof(long) == 4) {
        // two words: SYS_LSEEK64 (docs/c4ix-lfs.md), which a kernel without
        // C4IX_LFS answers too, to 2 GB less a byte
        pos[0] = (long)off; pos[1] = (long)(off >> 32);
        if (ulseek64(fd, pos, whence) >= 0) return ((off_t)pos[1] << 32) | ((off_t)pos[0] & 0xFFFFFFFFll);
    } else if ((r = ulseek(fd, off, whence)) >= 0) return r;
    if (ufstat(fd, st, ST_WORDS) < 0) return fail(EBADF);
    return fail(st[ST_TYPE] == 2 ? EINVAL : ESPIPE);
}

// N bytes at OFF, the descriptor's own position left where it was: seeked
// there and back (a pipe, a terminal or a socket: ESPIPE, as lseek says)
ssize_t pread(int fd, void *buf, size_t n, off_t off) {
    off_t at;
    ssize_t r;
    int e;
    if (off < 0) return fail(EINVAL);
    if ((at = lseek(fd, 0, SEEK_CUR)) < 0 || lseek(fd, off, SEEK_SET) < 0) return -1;
    r = read(fd, buf, n);
    e = errno;
    lseek(fd, at, SEEK_SET);
    errno = e;
    return r;
}
ssize_t pwrite(int fd, void *buf, size_t n, off_t off) {
    off_t at;
    ssize_t r;
    int e;
    if (off < 0) return fail(EINVAL);
    if ((at = lseek(fd, 0, SEEK_CUR)) < 0 || lseek(fd, off, SEEK_SET) < 0) return -1;
    r = write(fd, buf, n);
    e = errno;
    lseek(fd, at, SEEK_SET);
    errno = e;
    return r;
}

// the kernel says why (ENOENT, EEXIST, EACCES, EXDEV ...); its -1 is EPERM:
// not a file, or not the caller's to link (U2's protected hard links)
int link(char *path, char *newpath) {
    struct stat s;
    int r;
    if (__c4ix_slash(newpath)) return __c4ix_slash_new(newpath);
    if (__c4ix_slash(path)) {
        if (stat(path, &s) < 0) return -1;
        return fail(S_ISDIR(s.st_mode) ? EPERM : ENOTDIR);
    }
    if ((r = ulink(path, newpath)) == 0) return 0;
    return fail(r < -1 ? 0 - r : EPERM);
}

int ftruncate(int fd, off_t len) {
    if (len < 0) return fail(EINVAL);
    // the kernel's call takes a word: past 2 GB, not yet (plan-2gb A5)
    if (len > 0x7FFFFFFF) return fail(EFBIG);
    return uftruncate(fd, len) < 0 ? fail(EINVAL) : 0;
}

int truncate(char *path, off_t len) {
    int fd, r;
    if ((fd = open(path, O_WRONLY)) < 0) return -1;
    r = ftruncate(fd, len);
    uclose(fd);
    return r;
}

// ---- processes ----

int execve(char *path, char **argv, char **envp) {
    long st[4]; int r;
    r = uexecve(path, argv, envp);
    // it returns only when it failed: EACCES, no x bit for the caller (U2)
    if (r < -1) return fail(0 - r);
    return fail(ustat(path, st) == 0 ? ENOEXEC : ENOENT);
}

int execv(char *path, char **argv) { return execve(path, argv, __libc_envp()); }

// A copy of this process, memory and all: with C4IX's MMU (the kernel's
// sched_fork); without it, ENOSYS -- vfork and exec are what there is
int fork() {
    int r;
    if ((r = ufork()) < 0) return fail(0 - r);
    return r;
}

// The kernel's exit code and signal, as POSIX encodes them in a status.
// EINTR when a handler without SA_RESTART cut the wait short (posix.c,
// sig_tramp)
int __libc_eintr();
int waitpid(int pid, int *status, int options) {
    int r; long st[2];
    st[0] = 0; st[1] = 0;
    __libc_eintr();
    if ((r = uwaitpid(pid, st, options & WNOHANG)) < 0) return fail(__libc_eintr() ? EINTR : ECHILD);
    if (r > 0 && status) *status = st[1] ? st[1] & 127 : (st[0] & 255) << 8;
    return r;
}

int wait(int *status) { return waitpid(-1, status, 0); }
// A socket's options are net.c's, by descriptor: dup and dup2 copy them
void __libc_net_dup(int from, int to);
int dup(int fd) {
    int r;
    r = udup(fd);
    if (r < 0) return fail(EBADF);
    __libc_net_dup(fd, r);
    return r;
}
int dup2(int fd, int to) {
    int r;
    r = udup2(fd, to);
    if (r < 0) return fail(EBADF);
    if (r != fd) __libc_net_dup(fd, r);
    return r;
}
#ifdef __c4_lp64__
// LP64 (plan-lp64): the kernel writes two words, and the caller has two ints
int pipe(int *fds) {
    long w[2];
    if (upipe(w) < 0) return fail(EMFILE);
    fds[0] = w[0];
    fds[1] = w[1];
    return 0;
}
#else
int pipe(int *fds) { return upipe(fds) < 0 ? fail(EMFILE) : 0; }
#endif
// the kernel's errno (ENOENT, EACCES, EBUSY ...); its -1 is EPERM (U2: a
// sticky directory's entry of someone else's) where the entry is there
static int unlink_err(char *path, int r) {
    long st[4];
    if (r < -1) return fail(0 - r);
    return fail(ulstat2(path, st, 1) == 0 ? EPERM : ENOENT);
}
int unlink(char *path) {
    int r;
    return (r = uunlink(path)) < 0 ? unlink_err(path, r) : 0;
}
int remove(char *path) { return unlink(path); }
// tmpnam(s): a name no file has yet, in the current directory as DOS
// compilers gave one, so that renaming the file into place is a rename and
// not a copy (Blood's tile.cpp writes an ART file so): tmp<pid>.<n>, into
// s (L_tmpnam bytes) or, when s is 0, into a buffer of its own
char *tmpnam(char *s) {
    static char own[L_tmpnam];
    static int n;
    long st[4]; int tries;
    if (!s) s = own;
    for (tries = 0; tries < TMP_MAX; tries++) {
        sprintf(s, "tmp%d.%d", getpid(), n++);
        if (ustat(s, st) < 0) return s;
    }
    return 0;
}
int rmdir(char *path) {
    char buf[PATH_MAX], *p, *b;
    struct stat s;
    int r;
    // what is not a directory (a link to one neither) is ENOTDIR, before the
    // kernel's unlink, which takes a file too, is asked
    p = slash_cut(path, buf);
    if (lstat(p, &s) == 0 && !S_ISDIR(s.st_mode)) return fail(ENOTDIR);
    // its last name . or ..: EINVAL, as POSIX has it ("d/." and "d/./")
    b = strrchr(p, '/');
    b = b ? b + 1 : p;
    if (!strcmp(b, ".") || !strcmp(b, "..")) return fail(EINVAL);
    return (r = uunlink(p)) < 0 ? unlink_err(p, r) : 0;
}
int mkdir(char *path, int mode) {
    long st[4]; int r;
    if (NO_PATH(path)) return fail(ENOENT);
    if (ustat(path, st) == 0) return fail(EEXIST);
    if ((r = umkdir2(path, (mode & 4095) | UMODE_GIVEN)) >= 0) return 0;
    return fail(r < -1 ? 0 - r : path_errno(path) == EACCES ? EACCES : ENOENT);
}
int chdir(char *path) {
    int r;
    if (NO_PATH(path)) return fail(ENOENT);
    if ((r = uchdir(path)) >= 0) return 0;
    return fail(r < -1 ? 0 - r : ENOENT);
}
// getcwd(NULL, N) allocates the buffer, N bytes or (N 0) as many as the
// path takes, as glibc and musl do: Busybox's ash asks so at its start
char *getcwd(char *buf, int n) {
    char *b, *r;
    if (buf) { if (ugetcwd(buf, n) < 0) { errno = ERANGE; return 0; } return buf; }
    if (!(b = malloc(n > 0 ? n : PATH_MAX))) { errno = ENOMEM; return 0; }
    if (ugetcwd(b, n > 0 ? n : PATH_MAX) < 0) { free(b); errno = ERANGE; return 0; }
    if (n <= 0 && (r = realloc(b, strlen(b) + 1))) b = r;
    return b;
}
// isatty is posix.c's on C4IX, which asks what the fd is, and bareu.c's on
// the bare machine and C4DOS, whose 0 to 2 are the console
unsigned int sleep(unsigned int s) { umsleep(s * 1000); return 0; }
int usleep(int us) { umsleep(us / 1000); return 0; }

// rename(from, to): the kernel moves FROM anywhere on its filesystem,
// replacing what TO names; to another filesystem it says EXDEV, and mv
// copies. To the kernel a TO with no '/' is a name in FROM's directory, so
// one of the working directory's goes as "./TO". (Bare machines and C4DOS,
// whose urename is a copy and a delete, take TO as a path.)
int rename(char *from, char *to) {
    char *t, b1[PATH_MAX], b2[PATH_MAX];
    struct stat s;
    int r;
    // either one "NAME/": FROM must be a directory (ENOTDIR), and the
    // kernel gets both without the slash
    if (__c4ix_slash(from) || __c4ix_slash(to)) {
        if (stat(from, &s) < 0) return -1;
        if (!S_ISDIR(s.st_mode)) return fail(ENOTDIR);
        from = slash_cut(from, b1);
        to = slash_cut(to, b2);
    }
    t = 0;
    if (strchr(from, '/') && !strchr(to, '/')) {
        if (!(t = malloc(strlen(to) + 3))) return fail(ENOMEM);
        t[0] = '.'; t[1] = '/';
        strcpy(t + 2, to);
    }
    r = urename(from, t ? t : to);
    if (t) free(t);
    return r < 0 ? fail(0 - r) : 0;
}

// the kernel's answer (SYS_ACCESS, plan-users.md U2): the real ids, every
// directory on the way searched; X_OK a file of root's needs an x bit
int access(char *path, int mode) {
    int r;
    if (NO_PATH(path)) return fail(ENOENT);
    if ((r = ufaccess(path, mode & 7)) >= 0) return 0;
    return fail(r < -1 ? 0 - r : ENOENT);
}

// the kernel's record (ST_*) as a struct stat
static void stat_fill(struct stat *s, long *st) {
    memset((char *)s, 0, sizeof(struct stat));
    s->st_mode = st[ST_MODE];
    // the size whole, from its two words (ST_SIZE_LO, ST_SIZE_HI): past 2 GB
    // on a disk of a kernel with C4IX_LFS
    if (sizeof(long) == 4) s->st_size = ((off_t)st[ST_SIZE_HI] << 32) | ((off_t)st[ST_SIZE_LO] & 0xFFFFFFFFll);
    else s->st_size = st[ST_SIZE];
    // its times, to the second (memset: no nanoseconds). Where the kernel
    // knows none (a host's file, a machine with no date), the order of
    // changes stands in, as it did before C4IX kept times: a program that
    // compares two files' mtimes still finds the newer
    s->st_mtim.tv_sec = st[ST_WTIME] ? st[ST_WTIME] : st[ST_MTIME];
    // ... and within a second, the order of changes as its nanoseconds: one
    // counter for every file, so two writes in one second still compare
    // as made, as Linux's nanoseconds would
    if (st[ST_WTIME]) s->st_mtim.tv_nsec = (unsigned)st[ST_MTIME] % 1000000000;
    s->st_atim.tv_sec = st[ST_ATIME] ? st[ST_ATIME] : s->st_mtim.tv_sec;
    s->st_ctim.tv_sec = st[ST_CTIME] ? st[ST_CTIME] : s->st_mtim.tv_sec;
    s->st_nlink = st[ST_NLINK];
    s->st_uid = st[ST_UID];
    s->st_gid = st[ST_GID];
    s->st_ino = st[ST_INO];
    s->st_dev = st[ST_DEV];
    s->st_blksize = 512;
    s->st_blocks = (st[ST_SIZE] + 511) / 512;
}

int stat(char *path, struct stat *s) {
    long st[ST_WORDS];
    if (NO_PATH(path) || ustat2(path, st, ST_WORDS) < 0) return fail(path_errno(path));
    stat_fill(s, st);
    if (__c4ix_slash(path) && !S_ISDIR(s->st_mode)) return fail(ENOTDIR);
    return 0;
}

// a symbolic link's own record, not what it names (S_IFLNK, its target's
// length); "LINK/" is what it names, as stat says (POSIX)
int lstat(char *path, struct stat *s) {
    long st[ST_WORDS];
    if (__c4ix_slash(path)) return stat(path, s);
    if (NO_PATH(path) || ulstat2(path, st, ST_WORDS) < 0) return fail(path_errno(path));
    stat_fill(s, st);
    return 0;
}

int fstat(int fd, struct stat *s) {
    long st[ST_WORDS];
    if (ufstat(fd, st, ST_WORDS) < 0) return fail(EBADF);
    stat_fill(s, st);
    return 0;
}

// ---- dirent ----

// opendir reads every entry's name at once, and readdir gives them from
// there: the kernel numbers a directory's entries, and a program that
// removes the entry it just read (rm -r) would otherwise find the next one
// moved up into its place, and skip it. "." and ".." come first, as
// POSIX's readdir gives them (K13); the kernel lists neither, and its
// calls stay so for what reads them directly (ureaddir: C4IX's own tools). The names come many to a call
// (ureaddir2, SYS_READDIR2: whole, up to 255 bytes; plan-longnames M2) and
// sit one after another in NAMES, each with its 0, AT[i] where the i'th
// starts: a name costs its length, not a fixed slot.
enum { RD2_BUF = 4096 };
// D's tables grown to hold one more entry and NL more bytes of name: 0, or -1
static int dir_room(DIR *d, int nl) {
    char *nn, *nd;
    int *na, c;
    if (d->n == d->ncap) {
        c = d->ncap ? d->ncap * 2 : 16;
        na = (int *)malloc(c * sizeof(int));
        nd = malloc(c);
        if (!na || !nd) { if (na) free((char *)na); if (nd) free(nd); return -1; }
        if (d->n) { memcpy((char *)na, (char *)d->at, d->n * sizeof(int)); memcpy(nd, d->dirs, d->n); }
        if (d->at) free((char *)d->at);
        if (d->dirs) free(d->dirs);
        d->at = na; d->dirs = nd; d->ncap = c;
    }
    if (d->used + nl + 1 > d->cap) {
        c = d->cap ? d->cap * 2 : 1024;
        while (c < d->used + nl + 1) c = c * 2;
        if (!(nn = malloc(c))) return -1;
        if (d->used) memcpy(nn, d->names, d->used);
        if (d->names) free(d->names);
        d->names = nn; d->cap = c;
    }
    return 0;
}

// "." or ".." into D, a directory: 0, or -1 for no memory
static int dir_dot(DIR *d, char *nm) {
    int nl;
    nl = strlen(nm);
    if (dir_room(d, nl) < 0) return -1;
    memcpy(d->names + d->used, nm, nl + 1);
    d->at[d->n] = d->used;
    d->dirs[d->n] = 1;
    d->used = d->used + nl + 1;
    ++d->n;
    return 0;
}

DIR *opendir(char *path) {
    DIR *d;
    char *buf, *p;
    long st[4]; int r, nl, k;
    if (NO_PATH(path) || ustat(path, st) < 0) { errno = path_errno(path); return 0; }
    if (st[0] != 1) { errno = ENOTDIR; return 0; }
    if (!(d = (DIR *)malloc(sizeof(DIR)))) { errno = ENOMEM; return 0; }
    memset((char *)d, 0, sizeof(DIR));
    d->fd = -1;
    buf = 0;
    if (!(d->ent = (struct dirent *)malloc(sizeof(struct dirent))) || !(buf = malloc(RD2_BUF))) { closedir(d); errno = ENOMEM; return 0; }
    // a relative PATH with the working directory before it: dirfd, asked
    // for after a chdir, opens this directory, not one of the same name
    // where the caller is by then (perl's chdir(DIRHANDLE), op/chdir.t)
    if (path[0] != '/' && ugetcwd(d->path, PATH_MAX) >= 0 && strlen(d->path) + strlen(path) + 2 <= PATH_MAX) {
        if (strcmp(d->path, "/")) strcat(d->path, "/");
        strcat(d->path, path);
    } else {
        strncpy(d->path, path, PATH_MAX - 1);
        d->path[PATH_MAX - 1] = 0;
    }
    if (dir_dot(d, ".") < 0 || dir_dot(d, "..") < 0) { free(buf); closedir(d); errno = ENOMEM; return 0; }
    k = 0;                             // the kernel's entries, numbered from 0
    while ((r = ureaddir2(d->path, k, buf, RD2_BUF)) > 0) {
        k = k + r;
        p = buf;
        while (r > 0) {
            nl = strlen(p + 1);
            if (dir_room(d, nl) < 0) { free(buf); closedir(d); errno = ENOMEM; return 0; }
            memcpy(d->names + d->used, p + 1, nl + 1);
            d->at[d->n] = d->used;
            d->dirs[d->n] = p[0];      // 1 a directory, 2 a symbolic link, 0 a file
            d->used = d->used + nl + 1;
            ++d->n;
            p = p + nl + 2;
            --r;
        }
    }
    free(buf);
    // its names not the caller's to read (U2: no r on it): EACCES
    if (r < 0 && !k) { closedir(d); errno = 0 - r; return 0; }
    return d;
}

static int dir_type(int k) { return k == 1 ? DT_DIR : k == 2 ? DT_LNK : DT_REG; }

// readdir (libc.h names it __readdir_l): the next entry, its whole name
static struct dirent *dir_next(DIR *d) {
    if (d->index >= d->n) return 0;
    strcpy(d->ent->d_name, d->names + d->at[d->index]);
    d->ent->d_type = dir_type(d->dirs[d->index]);
    d->ent->d_ino = d->index + 1;
    ++d->index;
    return d->ent;
}
struct dirent *readdir(DIR *d) { return dir_next(d); }

// The dirent of programs built before plan-longnames M2, which call
// readdir, scandir and alphasort by those names in /lib/libc.c4s: a
// 64-byte name first. They get the entries whose names fit it, and no
// other: never a name cut short (as the kernel's SYS_READDIR, D2), and
// not "." or "..", which they were written without (K13)
struct __dirent64 {
    char d_name[64];
    int d_type;
    ino_t d_ino;
};
static int dir_isdot(char *s) { return s[0] == '.' && (!s[1] || (s[1] == '.' && !s[2])); }
static struct __dirent64 *dir_next64(DIR *d) {
    struct __dirent64 *o;
    while (d->index < d->n && (strlen(d->names + d->at[d->index]) > 63 || dir_isdot(d->names + d->at[d->index]))) ++d->index;
    if (d->index >= d->n) return 0;
    if (!d->oent && !(d->oent = malloc(sizeof(struct __dirent64)))) { errno = ENOMEM; return 0; }
    o = (struct __dirent64 *)d->oent;
    strcpy(o->d_name, d->names + d->at[d->index]);
    o->d_type = dir_type(d->dirs[d->index]);
    o->d_ino = d->index + 1;
    ++d->index;
    return o;
}

void rewinddir(DIR *d) { d->index = 0; }

int closedir(DIR *d) {
    if (d->fd >= 0) close(d->fd);
    if (d->names) free(d->names);
    if (d->dirs) free(d->dirs);
    if (d->at) free((char *)d->at);
    if (d->ent) free((char *)d->ent);
    if (d->oent) free(d->oent);
    free((char *)d);
    return 0;
}

// a descriptor of D's directory, opened the first time it is asked for
// (fchdir and fstat take it), by the whole path opendir kept; closed with D
int dirfd(DIR *d) {
    if (d->fd < 0) d->fd = open(d->path, O_RDONLY | O_DIRECTORY);
    return d->fd;
}

// PATH's entries that FILTER takes (all, with no FILTER), each a copy,
// sorted by CMP (qsort's, on the pointers) if there is one. A copy is as
// long as its name needs (d_name is last), not a whole struct dirent;
// OLD: the 64-byte dirent's, whole
static int dir_scan(char *path, char ***list, __c4_fnword filter, __c4_fnword cmp, int old) {
    DIR *d;
    char *e, *c, **v, **nv;
    int n, cap, sz;
    if (!(d = opendir(path))) return -1;
    cap = 16;
    if (!(v = (char **)malloc(cap * sizeof(char *)))) { closedir(d); errno = ENOMEM; return -1; }
    n = 0;
    while ((e = old ? (char *)dir_next64(d) : (char *)dir_next(d))) {
        if (filter && !filter(e)) continue;
        if (n == cap) {
            cap = cap * 2;
            if (!(nv = (char **)realloc((char *)v, cap * sizeof(char *)))) break;
            v = nv;
        }
        if (old) sz = sizeof(struct __dirent64);
        else sz = sizeof(struct dirent) - (NAME_MAX + 1) + strlen(((struct dirent *)e)->d_name) + 1;
        if (!(c = malloc(sz))) break;
        memcpy(c, e, sz);
        v[n++] = c;
    }
    if (e) {
        // out of memory: none of it
        while (n) free(v[--n]);
        free((char *)v);
        closedir(d);
        errno = ENOMEM;
        return -1;
    }
    closedir(d);
    if (cmp && n > 1) qsort((char *)v, n, sizeof(char *), cmp);
    *list = v;
    return n;
}
// scandir and alphasort (libc.h names them __scandir_l, __alphasort_l)
int scandir(char *path, struct dirent ***list, __c4_fnword filter, __c4_fnword cmp) { return dir_scan(path, (char ***)list, filter, cmp, 0); }
int alphasort(struct dirent **a, struct dirent **b) { return strcoll((*a)->d_name, (*b)->d_name); }

// ... and by their old names, for the programs built before M2
#undef readdir
#undef scandir
#undef alphasort
struct __dirent64 *readdir(DIR *d) { return dir_next64(d); }
int scandir(char *path, struct __dirent64 ***list, __c4_fnword filter, __c4_fnword cmp) { return dir_scan(path, (char ***)list, filter, cmp, 1); }
int alphasort(struct __dirent64 **a, struct __dirent64 **b) { return strcoll((*a)->d_name, (*b)->d_name); }

// ---- getopt: POSIX's, with "--" and grouped flags ----

char *optarg;
int optind = 1;
int opterr = 1;
int optopt;
static int optpos;

int getopt(int argc, char **argv, char *opts) {
    char *a, *p;
    int c, inorder;
    optarg = 0;
    if (optind == 0) { optind = 1; optpos = 0; }       // glibc's way to start over
    // GNU's '+': no permuting, which this never does; and '-': each
    // argument that is no option comes back in its place, as option 1 with
    // it in optarg (Busybox's ulimit: `ulimit -s 4096` is -s, then 4096)
    inorder = *opts == '-';
    if (*opts == '+' || *opts == '-') ++opts;
    if (optind >= argc) return -1;
    a = argv[optind];
    if (optpos == 0) {
        if (a[0] != '-' || a[1] == 0) {
            if (inorder) { optarg = a; ++optind; return 1; }
            return -1;
        }
        if (a[1] == '-' && a[2] == 0) { ++optind; return -1; }
        optpos = 1;
    }
    c = a[optpos++];
    p = strchr(opts, c);
    if (!p || c == ':') {
        optopt = c;
        if (opterr && opts[0] != ':') fprintf(stderr, "%s: unknown option -- %c\n", argv[0], c);
        if (!a[optpos]) { ++optind; optpos = 0; }
        return '?';
    }
    // GNU's '::': an argument only in the same word, else none
    if (p[1] == ':' && p[2] == ':') {
        if (a[optpos]) optarg = a + optpos;
        ++optind; optpos = 0;
        return c;
    }
    if (p[1] == ':') {
        if (a[optpos]) optarg = a + optpos;
        else if (optind + 1 < argc) { ++optind; optarg = argv[optind]; }
        else {
            optopt = c;
            ++optind; optpos = 0;
            if (opts[0] == ':') return ':';
            if (opterr) fprintf(stderr, "%s: option requires an argument -- %c\n", argv[0], c);
            return '?';
        }
        ++optind; optpos = 0;
        return c;
    }
    if (!a[optpos]) { ++optind; optpos = 0; }
    return c;
}

// --NAME[=VALUE] among LO, or else getopt's
int getopt_long(int argc, char **argv, char *opts, struct option *lo, int *idx) {
    char *a, *eq;
    int i, n, hit, nhit, quiet;
    if (optind == 0) { optind = 1; optpos = 0; }
    if (*opts == '+' || *opts == '-') ++opts;
    quiet = !opterr || opts[0] == ':';
    if (optpos || optind >= argc || !lo) return getopt(argc, argv, opts);
    a = argv[optind];
    if (a[0] != '-' || a[1] != '-' || !a[2]) return getopt(argc, argv, opts);
    a = a + 2;
    eq = strchrnul(a, '=');
    n = eq - a;
    hit = -1; nhit = 0;
    i = 0;
    while (lo[i].name) {
        if (!strncmp(lo[i].name, a, n)) {
            if (strlen(lo[i].name) == n) { hit = i; nhit = 1; break; }
            if (hit < 0) hit = i;
            ++nhit;
        }
        ++i;
    }
    ++optind;
    optarg = 0;
    optopt = 0;
    if (nhit != 1) {
        if (!quiet) fprintf(stderr, "%s: %s option '--%s'\n", argv[0], nhit ? "ambiguous" : "unrecognized", a);
        return '?';
    }
    if (idx) *idx = hit;
    if (*eq) {
        if (lo[hit].has_arg == no_argument) {
            optopt = lo[hit].val;
            if (!quiet) fprintf(stderr, "%s: option '--%s' doesn't allow an argument\n", argv[0], lo[hit].name);
            return '?';
        }
        optarg = eq + 1;
    } else if (lo[hit].has_arg == required_argument) {
        if (optind >= argc) {
            optopt = lo[hit].val;
            if (!quiet) fprintf(stderr, "%s: option '--%s' requires an argument\n", argv[0], lo[hit].name);
            return opts[0] == ':' ? ':' : '?';
        }
        optarg = argv[optind];
        ++optind;
    }
    if (lo[hit].flag) { *lo[hit].flag = lo[hit].val; return 0; }
    return lo[hit].val;
}

// ---- time: C4IX knows how long it has been up, not the date ----

// The calendar from seconds since 1970, by days: Howard Hinnant's
// civil_from_days, which needs nothing but integer division
static struct tm the_tm;
// (into OUT: timegm uses it, and leaves gmtime's own alone, as glibc's does)
struct tm *gmtime_r(time_t *t, struct tm *out) {
    int s, days, z, era, doe, yoe, doy, mp, y;
    s = *t;
    days = s / 86400;
    s = s % 86400;
    if (s < 0) { s = s + 86400; days = days - 1; }
    out->tm_hour = s / 3600;
    out->tm_min = s / 60 % 60;
    out->tm_sec = s % 60;
    out->tm_wday = (days % 7 + 11) % 7;           // 1970-01-01 was a Thursday
    z = days + 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    out->tm_mday = doy - (153 * mp + 2) / 5 + 1;
    out->tm_mon = mp < 10 ? mp + 2 : mp - 10;
    if (out->tm_mon <= 1) y = y + 1;
    out->tm_year = y - 1900;
    // day of the year: days since this year's 1 January
    z = (y - 1) * 365 + (y - 1) / 4 - (y - 1) / 100 + (y - 1) / 400;   // days to it from year 0's
    out->tm_yday = (days + 719162) - z;
    out->tm_isdst = 0;
    return out;
}
struct tm *gmtime(time_t *t) { return gmtime_r(t, &the_tm); }
struct tm *localtime(time_t *t) { return gmtime(t); }

// ... and back: days from civil. Fields out of range count on (a month
// past 11 is the next year's, a 32nd day the next month's), and *TM is
// then made the time's own, wday and yday too, as glibc's timegm does.
// The time zone is UTC, so mktime is timegm
time_t timegm(struct tm *tm) {
    int y, m, era, yoe, doy, doe, days;
    time_t t;
    y = tm->tm_year + 1900 + tm->tm_mon / 12;
    m = tm->tm_mon % 12;
    if (m < 0) { m = m + 12; y = y - 1; }
    m = m + 1;
    if (m <= 2) y = y - 1;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = y - era * 400;
    doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + tm->tm_mday - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + doe - 719468;
    t = days * 86400 + tm->tm_hour * 3600 + tm->tm_min * 60 + tm->tm_sec;
    gmtime_r(&t, tm);
    return t;
}
time_t mktime(struct tm *tm) { return timegm(tm); }

// The date where the machine has one (the kernel's SYS_CLOCK, from the
// host: docs/c4ix-tls.md), else the seconds since the boot, as before
time_t time(time_t *t) {
    int s; long ts[2];
    if (uclock(0, ts) == 0) s = ts[0];
    else s = __time() / 1000;
    if (t) *t = s;
    return s;
}

// Linux's clocks: the realtime ones are the date (the boot's seconds on a
// machine without one); every other the time since the start
int clock_gettime(clockid_t id, struct timespec *tp) {
    long ts[2];
    if (id < 0 || id > CLOCK_BOOTTIME) return fail(EINVAL);
    if ((id != CLOCK_REALTIME && id != CLOCK_REALTIME_COARSE) || uclock(0, ts) < 0) uclock(1, ts);
    if (tp) { tp->tv_sec = ts[0]; tp->tv_nsec = ts[1]; }
    return 0;
}
int clock_getres(clockid_t id, struct timespec *res) {
    if (id < 0 || id > CLOCK_BOOTTIME) return fail(EINVAL);
    if (res) { res->tv_sec = 0; res->tv_nsec = 1000000; }   // a millisecond
    return 0;
}

// The kernel's random bytes (SYS_GETRANDOM, /dev/urandom's): never waits,
// so GRND_NONBLOCK and GRND_RANDOM change nothing
ssize_t getrandom(void *buf, size_t len, unsigned flags) {
    char *p;
    int n, r;
    if (flags & ~(GRND_NONBLOCK | GRND_RANDOM | GRND_INSECURE)) return fail(EINVAL);
    p = (char *)buf;
    n = 0;
    while (n < (int)len) {
        r = ugetrandom(p + n, (int)len - n > 4096 ? 4096 : (int)len - n);
        if (r <= 0) return n ? n : fail(EIO);
        n = n + r;
    }
    return n;
}
// OpenBSD's: at most 256 bytes, all of them or none
int getentropy(void *buf, size_t len) {
    if ((int)len < 0 || (int)len > 256) return fail(EIO);
    return getrandom(buf, len, 0) == (int)len ? 0 : -1;
}

int clock() { return __time(); }
