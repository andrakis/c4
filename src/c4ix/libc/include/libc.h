//
// libc.h -- C4IX's C library: everything in one header, which the
// standard names (stdio.h, string.h, ...) include.
//
// A program built against it is compiled with -fno-builtin, so that
// printf, malloc, open and the rest are this library's functions rather
// than the VM's opcodes, and linked with `c4rlink -l libc.c4s`: the
// library is loaded at run time from /lib/libc.c4s (src/c4ix/loader.c),
// one copy per task, so errno and the stdio buffers are each task's own.
//
// What is here is a working subset of C99 and POSIX, written for this
// machine: stdio with buffered FILEs and a full printf, the string and
// ctype functions, malloc with realloc, strtol, qsort, getenv, getopt,
// opendir, and the file calls over C4IX's syscalls (lseek, fstat, link
// and truncate among them), vfork, execve and waitpid, and printf's %f
// %e %g; and BSD sockets over C4IX's network, with poll, select and
// fcntl (net.c and netdb.c: sys/socket.h, netdb.h and the rest); and
// posix.c's signals with handlers, alarm and setitimer, termios over the
// console's raw mode, execvp, readlink, realpath, mkstemp and strftime
// (signal.h, termios.h and the rest). What is not (yet): a locale but C's
// (characters are bytes) and longjmp. docs/c4ix-design.md lists the gaps.
//
// Floating point is math.h's: the math functions, and strtod, strtof and
// atof too, which C puts in stdlib.h. A unit that says float or double
// gets c4lc's float helpers spliced in, which costs every compile of it
// time (half a second on the host, far more inside C4IX), so this header
// says neither, and a unit that wants them includes math.h.
//
// Two departures a C programmer will notice. A function pointer is an
// int here -- c4lc calls any variable -- so qsort and atexit take one.
// And size_t is int, as every word is (unsigned long under -mlp64, below).
// The types that are a signed long on
// LP64 Unix (ssize_t, off_t, time_t ...) are long here too: the same word,
// but at 64 bits an int less an unsigned int is unsigned, in 32 bits, and a
// long less one is a long (docs/c4lc-design.md 14.23). tail seeks to
// `current - off * 65536`, and lost its place while off_t was int.
//
// An LP64 program (c4lc -mlp64 at 64 bits, plan-lp64; c4lc defines
// __c4_lp64__) gets C's forms where they differ: NULL is ((void *)0),
// offsetof an unsigned long, size_t unsigned long, va_list a long * (the
// list is words), jmp_buf of longs. Its int is 4 bytes, its long, pointers
// and the kernel's words 8, and it links against the LP64 copy of this
// library, /lib/lp64/libc.c4s (README.md, "Two copies").
//

#ifndef __C4IX_LIBC_H
#define __C4IX_LIBC_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#if defined(__c4_gcc__)
#ifdef __cplusplus
#define NULL __null
#else
#define NULL ((void *)0)
#endif
#define offsetof(T, m) __builtin_offsetof(T, m)
#elif defined(__c4_lp64__)
#define NULL ((void *)0)
#define offsetof(T, m) ((unsigned long)&((T *)0)->m)
#else
#define NULL 0
// a member's offset; c4lc and c4fc fold it in constants too (M7 B5)
#define offsetof(T, m) ((int)&((T *)0)->m)
#endif
// a function pointer where libc takes one as a word (qsort's, bsearch's,
// scandir's and atexit's): an int, the word, but under -mlp64 a long, so
// all 8 bytes of the address arrive (plan-lp64 L6)
#ifdef __c4_lp64__
#define __c4_fnword long
#else
#define __c4_fnword int
#endif
#define EOF (-1)
#define BUFSIZ 1024
#define FILENAME_MAX 1024   // PATH_MAX
#define L_tmpnam 20         // tmpnam's names: tmp<pid>.<n>
#define L_ctermid 9         // ctermid's name, /dev/tty
#define TMP_MAX 10000
#define PATH_MAX 1024       // a path's longest, its 0 too: the kernel's (c4ix.h; plan-longnames M3)
#define NAME_MAX 255        // a file name's longest, ext2's and Linux's (the kernel's VN_NAME_MAX, its 0 too)
#define LINE_MAX 2048       // POSIX's: what a text utility takes as a line; glibc's value
#define P_tmpdir "/tmp"     // where tmpnam's and mkstemp's names may go
#define IOV_MAX 1024     // limits.h's: an iovec array's longest, as Linux's
#define _POSIX_HOST_NAME_MAX 255
#define HOST_NAME_MAX 64
#define CHARCLASS_NAME_MAX 14   // [[:name:]]'s longest (regex)
#define RE_DUP_MAX 255          // a{n,m}'s largest
#define INT_MAX 2147483647
#define INT_MIN (-2147483647 - 1)
#define SHRT_MAX 32767
#define SHRT_MIN (-32768)
#define USHRT_MAX 65535
#define UINT_MAX 4294967295U
// long is the word: 64 bits where the word is. c4lc and c4fc say which
// in __c4_word__; without it (a gcc -E standing in), 32
#if defined(__c4_word__) && __c4_word__ == 8
#define LONG_MAX 0x7fffffffffffffffL
#define LONG_MIN (-0x7fffffffffffffffL - 1)
#define ULONG_MAX 0xffffffffffffffffUL
#else
#define LONG_MAX 2147483647
#define LONG_MIN (-2147483647 - 1)
#define ULONG_MAX 4294967295U
#endif
#define SSIZE_MAX LONG_MAX
// long long is 64 bits at both word sizes, and so is #if's arithmetic
// (intmax_t), whatever the word
#define LLONG_MAX 0x7fffffffffffffffLL
#define LLONG_MIN (-0x7fffffffffffffffLL - 1)
#define ULLONG_MAX 0xffffffffffffffffULL
#define SCHAR_MAX 127
#define SCHAR_MIN (-128)
#define UCHAR_MAX 255
#define CHAR_MAX 127
#define CHAR_MIN (-128)
#define CHAR_BIT 8
#define RAND_MAX 32767
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

// __C4IX_UNSIGNED_SIZE_T: a unit that needs it unsigned, as C has it (musl's,
// whose -1 is "no limit"; glib, PCRE2, vim, mc). A long: the word's width, the
// same to the library's functions, where an unsigned int wraps at 32 bits on
// the 64-bit machine too. Under -mlp64 it is always that: C's size_t at LP64
#if defined(__c4_gcc__)
// gcc: its own types, as its stddef.h and the C++ ABI have them
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#elif !defined(__C4IX_UNSIGNED_SIZE_T) && !defined(__c4_lp64__)
typedef int size_t;
typedef long ptrdiff_t;
#else
typedef unsigned long size_t;
typedef long ptrdiff_t;
#endif
typedef long ssize_t;
// a file's size and place: 64 bits at either word (plan-2gb A4), two words
// at 32 bits, so that a disk's file past 2 GB (c4pc's kernels have
// C4IX_LFS) is seen whole; libjs's kernel, without it, answers to 2 GB
#if defined(__c4_word__) && __c4_word__ == 8
typedef long off_t;
#else
typedef long long off_t;
#endif
typedef off_t off64_t;
typedef off_t loff_t;
// ... and at 32 bits the calls that take one, a struct stat (its st_size)
// or a struct flock have new names: an object compiled against the old
// headers (a word's off_t; before plan-2gb A4, 2026-12-24) does not link
// with this libc ("undefined: lseek"), rather than read a record's fields
// from the wrong places. A program built before carries its old libc and
// runs as it did. mmap's is in sys/mman.h.
#if !(defined(__c4_word__) && __c4_word__ == 8)
#define lseek __c4ix64_lseek
#define pread __c4ix64_pread
#define pwrite __c4ix64_pwrite
#define truncate __c4ix64_truncate
#define ftruncate __c4ix64_ftruncate
#define lockf __c4ix64_lockf
#define stat __c4ix64_stat
#define lstat __c4ix64_lstat
#define fstat __c4ix64_fstat
#define fstatat __c4ix64_fstatat
#define ftello __c4ix64_ftello
#define fseeko __c4ix64_fseeko
#define fcntl __c4ix64_fcntl
#endif
typedef int pid_t;
typedef int mode_t;
typedef long time_t;
typedef int uid_t;
typedef int gid_t;
typedef int dev_t;
typedef int ino_t;
typedef int nlink_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef int id_t;
typedef long suseconds_t;
typedef unsigned int useconds_t;

// ---- errno ----
extern int errno;
// each thread's own (docs/c4ix-threads.md): the first thread's is errno
int *__c4ix_errno();
#define errno (*__c4ix_errno())
// POSIX's codes, Linux's numbers, as macros: #if sees them (vim asks
// #ifdef EINTR), as it does the mode bits below
#define EPERM            1
#define ENOENT           2
#define ESRCH            3
#define EINTR            4
#define EIO              5
#define EBADF            9
#define ECHILD           10
#define EAGAIN           11
#define ENOMEM           12
#define EACCES           13
#define EEXIST           17
#define ENOTDIR          20
#define EISDIR           21
#define EINVAL           22
#define EMFILE           24
#define ENOSPC           28
#define ESPIPE           29
#define EROFS            30
#define EPIPE            32
#define ERANGE           34
#define ENOSYS           38
#define ENOTEMPTY        39
#define ENOEXEC          8
#define EFAULT           14
#define ENOTTY           25
#define EDOM             33
#define ENAMETOOLONG     36
#define ENXIO            6
#define E2BIG            7
#define EXDEV            18
#define ENODEV           19
#define ENFILE           23
#define ETXTBSY          26
#define EFBIG            27
#define EMLINK           31
#define ENOLCK           37
#define ELOOP            40
#define ENOMSG           42
#define EOVERFLOW        75
#define EILSEQ           84
// the network's (net.c), Linux's numbers
#define ENOTSOCK         88
#define EDESTADDRREQ     89
#define EMSGSIZE         90
#define ENOPROTOOPT      92
#define EPROTONOSUPPORT  93
#define ESOCKTNOSUPPORT  94
#define EOPNOTSUPP       95
#define EAFNOSUPPORT     97
#define EADDRINUSE       98
#define EADDRNOTAVAIL    99
#define ENETUNREACH      101
#define ECONNABORTED     103
#define ECONNRESET       104
#define EISCONN          106
#define ENOTCONN         107
#define ETIMEDOUT        110
#define ECONNREFUSED     111
#define EHOSTUNREACH     113
#define EALREADY         114
#define EINPROGRESS      115
#define ENOBUFS          105
#define ESHUTDOWN        108
#define EHOSTDOWN        112
// the rest of Linux's that programs name (Busybox's hush: EBUSY)
#define ENOTBLK          15
#define EBUSY            16
#define EDEADLK          35
#define EIDRM            43
#define ENOSTR           60
#define ENODATA          61
#define ETIME            62
#define ENOSR            63
#define ENOLINK          67
#define EPROTO           71
#define EMULTIHOP        72
#define EBADMSG          74
#define EPROTOTYPE       91
#define ENETDOWN         100
#define ENETRESET        102
#define ETOOMANYREFS     109
#define ESTALE           116
#define EDQUOT           122
#define ECANCELED        125
#define EOWNERDEAD       130
#define ENOTRECOVERABLE  131
#define EDEADLOCK EDEADLK
#define EWOULDBLOCK EAGAIN
#define ENOTSUP EOPNOTSUPP
char *strerror(int e);
// the program's name: the last part of argv[0], set before main
// (posix.c), as the BSDs' libc has it; err.h's messages begin with it.
// Its variable, __progname, is libc's, and declared by no header, as in
// glibc and the BSDs: a program that reads it says extern itself
const char *getprogname(void);
int  strerror_r(int e, char *buf, size_t n);     // POSIX's: 0, or ERANGE
void perror(const char *s);

// ---- fcntl / unistd: C4IX's own flag values ----
#define O_RDONLY     0
#define O_WRONLY     1
#define O_RDWR       2
#define O_ACCMODE    3
#define O_CREAT      256
#define O_TRUNC      512
#define O_NONBLOCK   2048
#define O_APPEND     4096
#define O_EXCL       8192
#define O_NOCTTY     16384    // a terminal opened is not made the caller's own (a pty's)
#define O_DIRECTORY  65536    // libc's alone (open: a directory, or ENOTDIR)
#define O_CLOEXEC    524288
// the fd closed at exec (Linux's number; F4)
// the old names for O_NONBLOCK, System V's and BSD's (nano, ncurses)
#define O_NDELAY O_NONBLOCK
#define FNDELAY  O_NONBLOCK
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
// Linux's number: a symbolic link at the end of the path is not opened
// through (ELOOP), libc's check
#define O_NOFOLLOW   131072
// fcntl's (net.c, over SYS_FCNTL): Linux's numbers. F_GETFL and F_SETFL
// are O_NONBLOCK and O_APPEND, on what the fd and its dups share;
// FD_CLOEXEC is the fd's own
#define F_DUPFD      0
#define F_GETFD      1
#define F_SETFD      2
#define F_GETFL      3
#define F_SETFL      4
#define F_DUPFD_CLOEXEC 1030
#define FD_CLOEXEC   1
// record locks (F7, the kernel's): F_SETLK takes one or says EAGAIN,
// F_SETLKW waits for it (EDEADLK where it never could), F_GETLK finds the
// first in the way; advisory, a process's, let go at any close of the file
#define F_GETLK      5
#define F_SETLK      6
#define F_SETLKW     7
#define F_RDLCK      0
#define F_WRLCK      1
#define F_UNLCK      2
// lockf's (F7)
#define F_ULOCK      0
#define F_LOCK       1
#define F_TLOCK      2
#define F_TEST       3
int  lockf(int fd, int cmd, off_t len);
struct flock { short l_type; short l_whence; off_t l_start; off_t l_len; int l_pid; };

int  open(const char *path, int flags, ...);
int  fcntl(int fd, int cmd, ...);
int  creat(const char *path, int mode);
int  close(int fd);
#ifndef __c4_gcc__
ssize_t read(int fd, char *buf, int n);
ssize_t write(int fd, const char *buf, int n);     // libc4ix's
#else
ssize_t read(int fd, void *buf, size_t n);
ssize_t write(int fd, const void *buf, size_t n);
#endif
off_t lseek(int fd, off_t off, int whence);
ssize_t pread(int fd, void *buf, size_t n, off_t off);     // at OFF, the position kept (lseek and back)
ssize_t pwrite(int fd, const void *buf, size_t n, off_t off);
int  dup(int fd);
int  dup2(int fd, int to);
int  pipe(int *fds);
int  unlink(const char *path);
int  remove(const char *path);
int  rmdir(const char *path);
int  mkdir(const char *path, int mode);
int  rename(const char *from, const char *to);
char *tmpnam(char *s);
int  chdir(const char *path);
char *getcwd(char *buf, int n);
int  getpid();
int  isatty(int fd);
// posix.c's: a password read with the echo off, after PROMPT on stderr; 0 at end of input
char *getpass(const char *prompt);
// the modes access takes, asked of the kernel as the real ids (plan-users.md
// U2); eaccess and euidaccess ask as the effective ones
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
int  access(const char *path, int mode);
int  eaccess(const char *path, int mode);
int  euidaccess(const char *path, int mode);
unsigned int sleep(unsigned int s);
int  usleep(int us);
void _exit(int code);
void _Exit(int code);          // C99's _exit (stdlib.c)
#ifndef __c4_gcc__
int  link(const char *path, const char *newpath);
#else
int  link(const char *path, const char *newpath);
#endif
int  truncate(const char *path, off_t len);
int  ftruncate(int fd, off_t len);
// posix.c's: the task's user and group ids are the kernel's (SYS_CRED,
// plan-users.md U1), and so are sessions and process groups (setsid,
// setpgid, tcsetpgrp), for its ptys
int  getppid();
int  getuid();
int  getpagesize();
int  geteuid();
int  getgid();
int  getegid();
int  setuid(int id);       // POSIX's: root sets all three ids, anyone else the effective one
int  seteuid(int id);
int  setgid(int id);
int  setegid(int id);
int  setreuid(int r, int e);
int  setregid(int r, int e);
int  setresuid(int r, int e, int s);   // -1 keeps one
int  setresgid(int r, int e, int s);
int  getresuid(int *r, int *e, int *s);
int  getresgid(int *r, int *e, int *s);
int  setgroups(int n, const int *list);      // root's
int  setseat(int uid);                 // the seat's owner (U7): root only
int  getseat(void);                    // whose the display and sound are
int  initgroups(const char *user, int group);
int  setsid();
int  getsid(int pid);
int  setpgid(int pid, int pg);
int  getpgrp();
int  getpgid(int pid);
int  tcgetpgrp(int fd);
int  tcsetpgrp(int fd, int pg);
// pseudo-terminals (posix.c; openpty, forkpty and login_tty are pty.h's)
int  posix_openpt(int flags);
int  grantpt(int fd);
int  unlockpt(int fd);
char *ptsname(int fd);
int  ptsname_r(int fd, char *buf, int n);
int  chroot(const char *path);    // EPERM
int  fchdir(int fd);        // the kernel's: into the directory FD is open on
// symbolic links (docs/c4ix-files.md): one made; a link's target, no 0
// after (EINVAL: not a link; /proc/self/exe and /proc/N/exe read as links
// to the task's program). The *at forms take AT_FDCWD, or any DIRFD with
// an absolute PATH
int  symlink(const char *target, const char *path);
int  symlinkat(const char *target, int dirfd, const char *path);
ssize_t readlink(const char *path, char *buf, int n);
ssize_t readlinkat(int dirfd, const char *path, char *buf, int n);
int  pause();
unsigned int alarm(unsigned int s);
char *ttyname(int fd);
int  ttyname_r(int fd, char *buf, int n);
// the login's name: $LOGNAME, which login and sshd set, else the user's
// (users.c), else 0
char *getlogin();
int   getlogin_r(char *buf, size_t n);   // 0, or ERANGE / the errno
// the machine's name (netdb.c; netdb.h has them too): unistd.h's, as POSIX has it
int  gethostname(char *name, size_t len);
int  sethostname(const char *name, size_t len);
int  killpg(int pg, int sig);       // kill(-PG): PG's every task
// The system's limits (posix.c), by glibc's numbers, as macros: #ifdef
// sees them (glib asks #ifdef _SC_NPROCESSORS_ONLN). sysconf answers
// these, and -1 (EINVAL) for any other; CHILD_MAX is -1 alone, "no
// limit". pathconf and fpathconf answer the same for every file
#define _SC_ARG_MAX           0
#define _SC_CHILD_MAX         1
#define _SC_CLK_TCK           2      // times()'s: 100
#define _SC_NGROUPS_MAX       3
#define _SC_OPEN_MAX          4      // a task's descriptors, 64
#define _SC_STREAM_MAX        5
#define _SC_VERSION           29     // 200809
#define _SC_PAGESIZE          30     // 4096
#define _SC_PAGE_SIZE         30
#define _SC_LINE_MAX          43
#define _SC_RE_DUP_MAX        44     // RE_DUP_MAX
#define _SC_IOV_MAX           60     // IOV_MAX
#define _SC_GETGR_R_SIZE_MAX  69
#define _SC_GETPW_R_SIZE_MAX  70
#define _SC_LOGIN_NAME_MAX    71
#define _SC_TTY_NAME_MAX      72
#define _SC_NPROCESSORS_CONF  83     // the machine's processors
#define _SC_NPROCESSORS_ONLN  84
#define _SC_HOST_NAME_MAX     180
#define _PC_MAX_CANON         1      // a terminal's line: 255
#define _PC_MAX_INPUT         2
#define _PC_NAME_MAX          3      // NAME_MAX
#define _PC_PATH_MAX          4      // PATH_MAX
#define _PC_PIPE_BUF          5      // 4096: a write up to this goes into a pipe in one piece
#define _PC_CHOWN_RESTRICTED  6      // 1
#define _PC_NO_TRUNC          7      // 1: a longer name is refused, not cut
#define _PC_VDISABLE          8      // 0, which turns a c_cc character off
long sysconf(int name);
long pathconf(const char *path, int name);
long fpathconf(int fd, int name);
// confstr: _CS_PATH alone (glibc's number), the folders the standard
// tools are in, "/bin:/usr/bin" (paths.h's _PATH_DEFPATH): make finds its
// sh by it. The string's size with its 0, of which LEN bytes at most go
// into BUF, cut and ended; 0 and EINVAL for any other name
#define _CS_PATH              0
size_t confstr(int name, char *buf, size_t len);

// ---- processes: vfork and exec, as a machine without an MMU has them ----
// vfork's child shares the parent's memory until it calls execve or
// _exit -- never exit, whose atexit and stdio flushing are the parent's
// -- and must not return from the function that called vfork. The
// parent waits until it has.
int  vfork();
// fork: with C4IX's MMU, a copy of this process, memory and all, which
// goes on from the call with 0 while the parent has its id; without it,
// -1 and ENOSYS
int  fork();
int  execve(const char *path, char **argv, char **envp);
int  execv(const char *path, char **argv);      // with this task's environment
int  execvp(const char *file, char **argv);     // FILE along $PATH
int  execl(const char *path, const char *arg0, ...);  // ... and the arguments listed, up to a 0
int  execlp(const char *file, const char *arg0, ...);
int  execle(const char *path, const char *arg0, ...); // the environment after the 0
int  waitpid(int pid, int *status, int options);
// BSD's: waitpid(-1 or PID), and no usage to give: *RU all 0 (posix.c)
struct rusage;
int  wait3(int *status, int options, struct rusage *ru);
int  wait4(int pid, int *status, int options, struct rusage *ru);
int  wait(int *status);
#define WNOHANG      1
#define WUNTRACED    2
#define WEXITSTATUS(s) (((s) >> 8) & 255)
#define WTERMSIG(s)    ((s) & 127)
#define WIFEXITED(s)   (WTERMSIG(s) == 0)
#define WIFSIGNALED(s) (WTERMSIG(s) != 0)
#define WIFSTOPPED(s)  0
#define WSTOPSIG(s)    WEXITSTATUS(s)      // (nothing stops here: WIFSTOPPED is 0)
#define WCOREDUMP(s)   0                   // C4IX writes no core files
#define WIFCONTINUED(s) 0

// a time to the nanosecond (time.h's; struct stat's times are these)
struct timespec { time_t tv_sec; long tv_nsec; };

// stat: what C4IX can say about a file. Modes are the kernel's: a disk's
// file's own, or made up (0755 for directories and programs, 0644 for
// files); uid and gid are 0. The times are timespecs, as POSIX 2008 has
// them, and st_mtime and the rest name their seconds, as glibc's do. The
// kernel keeps a file's mtime alone, to the second: it is all three, and
// tv_nsec is 0. (Since the editors' E2, 2026-12-11: a program built
// before then reads the fields after st_size from the wrong places, and
// must be built again.)
struct stat {
    int st_mode;
    off_t st_size;
    struct timespec st_mtim;
    int st_nlink;
    int st_ino;         // the same for two names of one file (link)
    int st_dev;         // 1, the RAM filesystem; 2, a host file; 0, the console or a pipe
    int st_uid;
    int st_gid;
    int st_rdev;
    struct timespec st_atim;
    struct timespec st_ctim;
    blksize_t st_blksize;
    blkcnt_t st_blocks;      // 512-byte blocks
};
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec
// a mode's bits, POSIX's values, as macros: #if sees them (Busybox's
// mode_string.c checks them so). C4IX makes directories, files, the
// console's character device and pipes; the rest are named for programs.
#define S_IFMT   61440    // 0170000
#define S_IFSOCK 49152    // 0140000
#define S_IFLNK  40960    // 0120000
#define S_IFREG  32768    // 0100000
#define S_IFBLK  24576    // 0060000
#define S_IFDIR  16384    // 0040000
#define S_IFCHR  8192     // 0020000
#define S_IFIFO  4096     // 0010000
#define S_ISUID  2048     // 04000
#define S_ISGID  1024     // 02000
#define S_ISVTX  512      // 01000
#define S_IRWXU  448      // 0700
#define S_IRUSR  256
#define S_IWUSR  128
#define S_IXUSR  64
#define S_IRWXG  56       // 070
#define S_IRGRP  32
#define S_IWGRP  16
#define S_IXGRP  8
#define S_IRWXO  7
#define S_IROTH  4
#define S_IWOTH  2
#define S_IXOTH  1
// the old names, which code from DOS days uses
#define S_IREAD  S_IRUSR
#define S_IWRITE S_IWUSR
#define S_IEXEC  S_IXUSR
#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
int  stat(const char *path, struct stat *st);
int  lstat(const char *path, struct stat *st);   // a symbolic link's own record (S_IFLNK)
int  fstat(int fd, struct stat *st);
// Setting a file's times (posix.c, the kernel's SYS_UTIME; docs/c4ix-files.md):
// its access and modification times; its change time is now. TIMES may be
// 0 (both now), and a tv_nsec may be UTIME_NOW or UTIME_OMIT (Linux's).
// utimensat's DIRFD is AT_FDCWD, or any when PATH is absolute; FLAGS is 0
// or AT_SYMLINK_NOFOLLOW (the link itself)
#define UTIME_NOW  1073741823     // (1 << 30) - 1
#define UTIME_OMIT 1073741822     // (1 << 30) - 2
#define AT_FDCWD (-100)
#define AT_SYMLINK_NOFOLLOW 256
// the *at calls' other flags (Linux's): unlinkat a directory, linkat
// following a link, fstatat of DIRFD itself with "", faccessat's ids
#define AT_REMOVEDIR 512
#define AT_EACCESS 512
#define AT_SYMLINK_FOLLOW 1024
#define AT_EMPTY_PATH 4096
// The *at calls (posix.c, F4): PATH from the directory DIRFD is open on
// (SYS_FDPATH), or as it is when absolute or DIRFD is AT_FDCWD
int  openat(int dirfd, const char *path, int flags, ...);
int  fstatat(int dirfd, const char *path, struct stat *st, int flags);
int  unlinkat(int dirfd, const char *path, int flags);
int  mkdirat(int dirfd, const char *path, mode_t mode);
int  renameat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath);
int  linkat(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags);
int  faccessat(int dirfd, const char *path, int mode, int flags);
int  fchmodat(int dirfd, const char *path, mode_t mode, int flags);
// dup2 and pipe with flags (F4): O_CLOEXEC, and a pipe's O_NONBLOCK
int  mkfifoat(int dirfd, const char *path, mode_t mode);     // F6
int  dup3(int oldfd, int newfd, int flags);
int  pipe2(int *fds, int flags);
int  futimens(int fd, struct timespec *times);
int  utimensat(int dirfd, const char *path, struct timespec *times, int flags);

// ---- string ----
#ifndef __c4_gcc__
int   strlen(const char *s);
int   strnlen(const char *s, int n);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, int n);
int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, int n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, int n);
char *strcat(char *d, const char *s);
char *strncat(char *d, const char *s, int n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
char *strndup(const char *s, int n);
int   strspn(const char *s, const char *accept);
int   strcspn(const char *s, const char *reject);
char *strpbrk(const char *s, const char *accept);
char *strsignal(int sig);       // "Interrupt", "Segmentation fault" (posix.c)
char *strtok(char *s, const char *delim);
char *strtok_r(char *s, const char *delim, char **save);
char *memcpy(char *d, const char *s, int n);
char *memmove(char *d, const char *s, int n);
char *memset(char *d, int c, int n);
int   memcmp(const char *a, const char *b, int n);
char *memchr(const char *s, int c, int n);
char *strchrnul(const char *s, int c);
// the C locale's collation: bytes, as strcmp
int   strcoll(const char *a, const char *b);
int   strxfrm(char *d, const char *s, int n);
char *stpcpy(char *d, const char *s);
char *stpncpy(char *d, const char *s, int n);
char *mempcpy(char *d, const char *s, int n);
char *strsep(char **sp, const char *delim);
char *strcasestr(const char *h, const char *n);
char *memmem(const char *h, int hn, const char *n, int nn);   // N's NN bytes in H's HN, or 0
int   strverscmp(const char *a, const char *b);   // GNU's: digits as numbers, "a9" before "a10" (musl's)
#else
size_t strlen(const char *s);
size_t strnlen(const char *s, size_t n);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, size_t n);
int   strcasecmp(const char *a, const char *b);
int   strncasecmp(const char *a, const char *b, size_t n);
char *strcpy(char *d, const char *s);
char *strncpy(char *d, const char *s, size_t n);
char *strcat(char *d, const char *s);
char *strncat(char *d, const char *s, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *h, const char *n);
char *strdup(const char *s);
char *strndup(const char *s, size_t n);
size_t strspn(const char *s, const char *accept);
size_t strcspn(const char *s, const char *reject);
char *strpbrk(const char *s, const char *accept);
char *strsignal(int sig);
char *strtok(char *s, const char *delim);
char *strtok_r(char *s, const char *delim, char **save);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
void *memchr(const void *s, int c, size_t n);
char *strchrnul(const char *s, int c);
int   strcoll(const char *a, const char *b);
size_t strxfrm(char *d, const char *s, size_t n);
char *stpcpy(char *d, const char *s);
char *stpncpy(char *d, const char *s, size_t n);
void *mempcpy(void *d, const void *s, size_t n);
char *strsep(char **sp, const char *delim);
char *strcasestr(const char *h, const char *n);
void *memmem(const void *h, size_t hn, const void *n, size_t nn);
int   strverscmp(const char *a, const char *b);
#endif

// ---- ctype ----
int isalpha(int c); int isdigit(int c); int isalnum(int c); int isspace(int c);
int isupper(int c); int islower(int c); int isxdigit(int c); int isprint(int c);
int ispunct(int c); int iscntrl(int c); int isgraph(int c); int isblank(int c);
int toupper(int c); int tolower(int c);
int isascii(int c);         // 0 to 127

// ---- wide characters (wchar.c): the C locale's, a byte each ----
#ifndef __cplusplus           // C++ has wchar_t built in (c4cxx makes it long)
typedef int wchar_t;
#endif
typedef int wint_t;
typedef int wctype_t;
typedef int wctrans_t;
typedef struct { int __state; } mbstate_t;
#define WEOF (-1)
#define MB_CUR_MAX 1
#ifndef MB_LEN_MAX
#define MB_LEN_MAX 4
#endif
int mbtowc(wchar_t *wc, const char *s, int n);
int mbrtowc(wchar_t *wc, const char *s, int n, mbstate_t *ps);
int mblen(const char *s, int n);
int mbrlen(const char *s, int n, mbstate_t *ps);
int mbsinit(const mbstate_t *ps);
int wctomb(char *s, wchar_t wc);
int wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
wint_t btowc(int c);
int wctob(wint_t c);
int mbstowcs(wchar_t *ws, const char *s, int n);
int wcstombs(char *s, const wchar_t *ws, int n);
int wcslen(const wchar_t *s);
int wcscmp(const wchar_t *a, const wchar_t *b);
wchar_t *wcschr(const wchar_t *s, wchar_t c);
wchar_t *wcscpy(wchar_t *d, const wchar_t *s);
int iswalnum(wint_t c); int iswalpha(wint_t c); int iswblank(wint_t c); int iswcntrl(wint_t c);
int iswdigit(wint_t c); int iswgraph(wint_t c); int iswlower(wint_t c); int iswprint(wint_t c);
int iswpunct(wint_t c); int iswspace(wint_t c); int iswupper(wint_t c); int iswxdigit(wint_t c);
wint_t towlower(wint_t c);
wint_t towupper(wint_t c);
wctype_t wctype(const char *name);
int iswctype(wint_t c, wctype_t t);
wctrans_t wctrans(const char *name);
wint_t towctrans(wint_t c, wctrans_t t);

// ---- locale_t (POSIX 2008, wchar.c): the C locale, the only one ----
// newlocale takes "C", "POSIX", "" and C.UTF-8's names, the categories any;
// every locale_t is the C one, and each *_l function is its plain one.
// PostgreSQL's pg_locale.c and its regex code use them (study-mariadb.md, L4)
typedef struct __c4ix_locale *locale_t;
#define LC_GLOBAL_LOCALE ((locale_t) -1)
locale_t newlocale(int mask, const char *name, locale_t base);   // 0 and ENOENT for any other
locale_t duplocale(locale_t l);
void     freelocale(locale_t l);
locale_t uselocale(locale_t l);                            // LC_GLOBAL_LOCALE: the C one
int isalpha_l(int c, locale_t l); int isdigit_l(int c, locale_t l); int isalnum_l(int c, locale_t l);
int isspace_l(int c, locale_t l); int isupper_l(int c, locale_t l); int islower_l(int c, locale_t l);
int isxdigit_l(int c, locale_t l); int isprint_l(int c, locale_t l); int ispunct_l(int c, locale_t l);
int iscntrl_l(int c, locale_t l); int isgraph_l(int c, locale_t l); int isblank_l(int c, locale_t l);
int toupper_l(int c, locale_t l); int tolower_l(int c, locale_t l);
int iswalnum_l(wint_t c, locale_t l); int iswalpha_l(wint_t c, locale_t l); int iswblank_l(wint_t c, locale_t l);
int iswcntrl_l(wint_t c, locale_t l); int iswdigit_l(wint_t c, locale_t l); int iswgraph_l(wint_t c, locale_t l);
int iswlower_l(wint_t c, locale_t l); int iswprint_l(wint_t c, locale_t l); int iswpunct_l(wint_t c, locale_t l);
int iswspace_l(wint_t c, locale_t l); int iswupper_l(wint_t c, locale_t l); int iswxdigit_l(wint_t c, locale_t l);
wint_t towlower_l(wint_t c, locale_t l);
wint_t towupper_l(wint_t c, locale_t l);
int strcoll_l(const char *a, const char *b, locale_t l);
int strxfrm_l(char *d, const char *s, int n, locale_t l);
int wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l);
int mbstowcs_l(wchar_t *ws, char *s, int n, locale_t l);
int wcstombs_l(char *s, wchar_t *ws, int n, locale_t l);
// the columns a character takes on a terminal (musl's, after Unicode's
// tables): 0 to 255 as this locale has them -- 1 if printable (iswprint),
// 0 for the 0, else -1, as glibc's C locale says -- and the rest as
// Unicode does, 0, 1 or 2, for the UTF-8 to come. wcswidth: the sum of N
// at most, -1 if one is not printable
int wcwidth(wchar_t wc);
int wcswidth(const wchar_t *s, int n);

// ---- files: modes, owners, nodes (posix.c). chmod and fchmod are the
// kernel's; chown, fchown, lchown and fchownat keep a file's owner and
// group; umask is the kernel's, taken off what open and mkdir make (F3,
// docs/c4ix-files.md): stored and said by stat, not yet checked
// (plan-users). mknod and mkfifo are ENOSYS ----
int  chmod(const char *path, mode_t mode);
mode_t umask(mode_t mask);
int  chown(const char *path, uid_t uid, gid_t gid);
int  lchown(const char *path, uid_t uid, gid_t gid);
int  fchownat(int dirfd, const char *path, uid_t uid, gid_t gid, int flags);
int  fchown(int fd, uid_t uid, gid_t gid);
int  fchmod(int fd, mode_t mode);
void sync();
int  fsync(int fd);
int  fdatasync(int fd);
int  mknod(const char *path, mode_t mode, dev_t dev);
int  mkfifo(const char *path, mode_t mode);
// the supplementary groups (SYS_CRED): how many with N 0
int  getgroups(int n, gid_t *list);

// ---- stdlib ----
#ifndef __c4_gcc__
char *malloc(int n);
char *calloc(int n, int size);
char *realloc(char *p, int n);
#else
void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
#endif
// blocks on a multiple of ALIGN bytes, a power of two (posix_memalign: of
// the word too); free and realloc take them, but a realloc that moves one
// gives a plain block
int  posix_memalign(void **out, size_t align, size_t n);     // 0, EINVAL or ENOMEM
void *aligned_alloc(size_t align, size_t n);
void *memalign(size_t align, size_t n);
#ifndef __c4_gcc__
void  free(char *p);
#else
void  free(void *p);
#endif
void  exit(int code);
#ifndef __c4_gcc__
int   atexit(__c4_fnword fn);
#else
int   atexit(void (*fn)(void));
#endif
void  abort();
int   abs(int v);
long  labs(long v);
long long llabs(long long v);
// div, ldiv and lldiv: the quotient, toward 0, and the remainder at once
typedef struct { int quot, rem; } div_t;
typedef struct { long quot, rem; } ldiv_t;
typedef struct { long long quot, rem; } lldiv_t;
div_t div(int n, int d);
ldiv_t ldiv(long n, long d);
lldiv_t lldiv(long long n, long long d);
#ifndef __c4_gcc__
int   atoi(const char *s);
long  atol(const char *s);            // long: as int, cut to 32 bits under -mlp64
long  strtol(const char *s, char **end, int base);     // long, as C has it (was int)
unsigned long strtoul(const char *s, char **end, int base);
void  qsort(char *base, int n, int size, __c4_fnword cmp);
char *bsearch(const char *key, const char *base, int n, int size, __c4_fnword cmp);
char *getenv(const char *name);
int   setenv(const char *name, const char *value, int overwrite);
int   unsetenv(const char *name);
#else
int   atoi(const char *s);
long  atol(const char *s);
long  strtol(const char *s, char **end, int base);
unsigned long strtoul(const char *s, char **end, int base);
void  qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
void *bsearch(const void *key, const void *base, size_t n, size_t size,
              int (*cmp)(const void *, const void *));
char *getenv(const char *name);
int   setenv(const char *name, const char *value, int overwrite);
int   unsetenv(const char *name);
#endif
int   putenv(char *s);          // NAME=VALUE itself (kept), or NAME alone, out
int   clearenv();
// environ: NAME=VALUE each, ending in 0 (stdlib.c), libc's own copy of
// what execve gave, set before main. getenv and the rest work on it, and
// execv passes it: a program may change its strings or set it to a vector
// of its own, and they follow. (The loader gives a program libc's globals
// as it does stdin: each task its own.)
extern char **environ;
char ***__c4ix_environ();       // &environ, for programs built before it was one
int   system(const char *cmd);
int   rand();
void  srand(unsigned int seed);
// POSIX's random, glibc's generator (stdlib.c): the same numbers as
// glibc's for the same seed, 0 to 2^31-1; srandom(1) until seeded.
// initstate and setstate take glibc's 128-byte state; other sizes are
// that size's start
long  random(void);
void  srandom(unsigned int seed);
char *initstate(unsigned int seed, char *state, size_t n);
char *setstate(char *state);
long long strtoll(const char *s, char **end, int base);
unsigned long long strtoull(const char *s, char **end, int base);
long long atoll(const char *s);
char *realpath(const char *path, char *out);
int   mkstemp(char *tmpl);
int  mkostemp(char *tmpl, int flags);    // ... opened with FLAGS too (O_APPEND, O_CLOEXEC)
char *mkdtemp(char *tmpl);               // a directory, mode 0700: TMPL, or 0
int   mkstemps(char *tmpl, int suffixlen);   // its XXXXXX before SUFFIXLEN bytes
char *mktemp(char *tmpl);                // a name nobody has, made nothing: TMPL ("" if none)
int   mallopt(int param, int value);       // accepted, and nothing done

// ---- varargs, as libc4ix does them (c4ix_user.h) ----
// c4lc gathers a variadic call's arguments into a list of words, its count
// first (__c4cc_make_va), and hands the function its address in the slot
// after its last named argument
// (the functions' declarations are at the end, where they always were: an
// object lists what it calls in the order its unit declares them)
#if !defined(va_start) && !defined(__c4_gcc__)
#define __C4IX_LIBC_VA 1
#ifdef __c4_lp64__
// LP64: the list is still words, a long each; an int's (or a char's, a
// short's, an unsigned's) is its low four bytes, as c4lc pushed it
// sign-extended or masked, and nothing is two words
#define va_list long *
#define va_arg(AP, TYPE)   (*((TYPE *) (AP = AP + 1, AP - 1)))
#define va_start(AP, LAST) (AP = *((long **)&LAST - 1), va_arg(AP, long))
#else
#define va_list int *
// a long long or a double on a 32-bit machine is two words of the list, the
// high one first
#define va_arg(AP, TYPE)   (*((TYPE *) (sizeof(TYPE) == 2 * sizeof(int) ? __c4ix_vawide(&(AP)) : (AP = AP + 1, AP - 1))))
#define va_start(AP, LAST) (AP = *((int **)&LAST - 1), va_arg(AP, int))   // (LAST may be a double)
#endif
#define va_end(AP)         ((void)0)   // its list goes with the call it was made for (libc4ix.c)
#define va_copy(D, S)      (D = S)
#endif

// ---- stdio ----
typedef struct __c4ix_file {
    int fd;
    int flags;          // __F_* below
    char *buf;
    int pos;            // read: next byte; write: bytes waiting
    int len;            // read: bytes in buf
    int ungot;          // -1, or the byte ungetc gave back
    long lk, lkown; int lkdep;   // threads: the lock, whose (its block), how deep (stdio.c)
} FILE;
// __F_DIRTY: buf holds output not yet written, pos bytes of it. Otherwise it
// holds what was read ahead, if anything: one or the other, for "r+" and the rest
enum { __F_READ = 1, __F_WRITE = 2, __F_EOF = 4, __F_ERR = 8, __F_LINE = 16, __F_UNBUF = 32, __F_OWNBUF = 64, __F_DIRTY = 128 };
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;
// ... and where they are, for a shared library built -fpic, which may use
// another library's functions but not its globals (loader.c): compiled with
// -D __C4IX_SHLIB it says stdin and means libc's, through these (libncurses)
FILE **__c4ix_stdin();
FILE **__c4ix_stdout();
FILE **__c4ix_stderr();
#ifdef __C4IX_SHLIB
#define stdin (*__c4ix_stdin())
#define stdout (*__c4ix_stdout())
#define stderr (*__c4ix_stderr())
#endif

#ifndef __c4_gcc__
FILE *fopen(const char *path, const char *mode);
FILE *freopen(const char *path, const char *mode, FILE *f);   // F on another file, its descriptor kept
FILE *fdopen(int fd, const char *mode);
#else
FILE *fopen(const char *path, const char *mode);
FILE *freopen(const char *path, const char *mode, FILE *f);
FILE *fdopen(int fd, const char *mode);
#endif
FILE *tmpfile();                        // "w+", a file nobody can name, gone at its last close (posix.c)
char *ctermid(char *s);                 // the controlling terminal's name, /dev/tty, in S or its own buffer (posix.c)
// CMD run by /bin/sh -c, its output to read ("r") or its input to write ("w"),
// and waited for: pclose gives its status as waitpid does (posix.c)
#ifndef __c4_gcc__
FILE *popen(const char *cmd, const char *mode);
#else
FILE *popen(const char *cmd, const char *mode);
#endif
int  pclose(FILE *f);
int   fclose(FILE *f);
int   fflush(FILE *f);
int   fgetc(FILE *f);
int   getc(FILE *f);
int   getchar();
int   ungetc(int c, FILE *f);
char *fgets(char *s, int n, FILE *f);
int   fputc(int c, FILE *f);
int   putc(int c, FILE *f);
int   putchar(int c);
#ifndef __c4_gcc__
int   fputs(const char *s, FILE *f);
int   puts(const char *s);
int   fread(char *p, int size, int n, FILE *f);
int   fwrite(const char *p, int size, int n, FILE *f);
#else
int   fputs(const char *s, FILE *f);
int   puts(const char *s);
size_t fread(void *p, size_t size, size_t n, FILE *f);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
#endif
int   feof(FILE *f);
int   ferror(FILE *f);
void  clearerr(FILE *f);
// SVID's, a word: an int's bytes (stdio.c); EOF at the end, as glibc's
int   getw(FILE *f);
int   putw(int w, FILE *f);
int   fileno(FILE *f);
int   setvbuf(FILE *f, char *buf, int mode, int size);
void  setbuf(FILE *f, char *buf);         // BUF (BUFSIZ bytes) fully buffers it; 0: none
#define _IOFBF       0
#define _IOLBF       1
#define _IONBF       2
int   getline(char **line, int *cap, FILE *f);
int   getdelim(char **line, int *cap, int delim, FILE *f);
long  ftell(FILE *f);
int   fseek(FILE *f, long off, int whence);
off_t ftello(FILE *f);          // ftell and fseek with an off_t: past 2 GB too (ftell's long says -1 there)
int   fseeko(FILE *f, off_t off, int whence);
// C's place in a FILE, and getting there again: ftello's and fseeko's
// offset (one locale, a byte a character: no conversion state to keep)
typedef struct __c4ix_fpos { off_t __pos; } fpos_t;
int   fgetpos(FILE *f, fpos_t *pos);
int   fsetpos(FILE *f, const fpos_t *pos);
void  rewind(FILE *f);
#ifndef __c4_gcc__
int   sscanf(const char *s, const char *fmt, ...);
int   fscanf(FILE *f, const char *fmt, ...);
int   scanf(const char *fmt, ...);
int   vsscanf(const char *s, const char *fmt, va_list ap);
int   vfscanf(FILE *f, const char *fmt, va_list ap);
int   vscanf(const char *fmt, va_list ap);

int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *s, const char *fmt, ...);
int snprintf(char *s, int n, const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int vsprintf(char *s, const char *fmt, va_list ap);
int vsnprintf(char *s, int n, const char *fmt, va_list ap);
int dprintf(int fd, const char *fmt, ...);
int vasprintf(char **out, const char *fmt, va_list ap);
int asprintf(char **out, const char *fmt, ...);
#else
int   sscanf(const char *s, const char *fmt, ...);
int   fscanf(FILE *f, const char *fmt, ...);
int   scanf(const char *fmt, ...);
int   vsscanf(const char *s, const char *fmt, __builtin_va_list ap);
int   vfscanf(FILE *f, const char *fmt, __builtin_va_list ap);
int   vscanf(const char *fmt, __builtin_va_list ap);

int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *s, const char *fmt, ...);
int snprintf(char *s, size_t n, const char *fmt, ...);
int vprintf(const char *fmt, __builtin_va_list ap);
int vfprintf(FILE *f, const char *fmt, __builtin_va_list ap);
int vsprintf(char *s, const char *fmt, __builtin_va_list ap);
int vsnprintf(char *s, size_t n, const char *fmt, __builtin_va_list ap);
int dprintf(int fd, const char *fmt, ...);
int vasprintf(char **out, const char *fmt, __builtin_va_list ap);
int asprintf(char **out, const char *fmt, ...);
#endif

// ... the _unlocked names, which are the same: a FILE is one task's
#ifndef getc_unlocked
#define getc_unlocked(f)        getc(f)
#define getchar_unlocked()      getchar()
#define putc_unlocked(c, f)     putc(c, f)
#define putchar_unlocked(c)     putchar(c)
#define fgetc_unlocked(f)       fgetc(f)
#define fputc_unlocked(c, f)    fputc(c, f)
#define fgets_unlocked(s, n, f) fgets(s, n, f)
#define fputs_unlocked(s, f)    fputs(s, f)
#define fread_unlocked(p, s, n, f)  fread(p, s, n, f)
#define fwrite_unlocked(p, s, n, f) fwrite(p, s, n, f)
#define fflush_unlocked(f)      fflush(f)
#define feof_unlocked(f)        feof(f)
#define ferror_unlocked(f)      ferror(f)
#define clearerr_unlocked(f)    clearerr(f)
#define fileno_unlocked(f)      fileno(f)
#define flockfile(f)            ((void)(f))
#define funlockfile(f)          ((void)(f))
#endif

// ---- getopt ----
extern char *optarg;
extern int optind, opterr, optopt;
#ifndef __c4_gcc__
int getopt(int argc, char **argv, const char *opts);
#else
// POSIX's prototype, as ports that bring their own getopt declare it
int getopt(int argc, char * const *argv, const char *opts);
#endif
// GNU's: --name, --name=value and --name value, a name shortened as far as
// it is not ambiguous. optind = 0 starts over, as glibc has it; OPTS may
// start with + or -, which are taken as read (no arguments are permuted)
struct option {
    char *name;
    int has_arg;
    int *flag;          // 0: getopt_long returns val; else *flag = val, and 0
    int val;
};
#define no_argument  0
#define required_argument 1
#define optional_argument 2
#ifndef __c4_gcc__
int getopt_long(int argc, char **argv, const char *opts, const struct option *lo, int *idx);
#else
int getopt_long(int argc, char * const *argv, const char *opts, const struct option *lo, int *idx);
#endif

// ---- dirent ----
// A name whole, up to NAME_MAX (plan-longnames M2), and last, as Linux's,
// so that scandir's copies are as long as their names. Programs built
// before M2 had a 64-byte d_name first: they call readdir, scandir and
// alphasort by those names in /lib/libc.c4s, and still get that dirent,
// with the entries whose names fit it (libc unix.c). These names are new:
#define readdir __readdir_l
#define scandir __scandir_l
#define alphasort __alphasort_l
struct dirent {
    ino_t d_ino;        // POSIX's serial number: no inode numbers reach libc, so the
                        // entry's place in the directory from 1, never 0
    int d_type;         // DT_DIR, DT_LNK or DT_REG
    char d_name[NAME_MAX + 1];
};
#define DT_UNKNOWN   0
#define DT_FIFO      1
#define DT_CHR       2
#define DT_DIR       4
#define DT_BLK       6
#define DT_REG       8
#define DT_LNK       10
#define DT_SOCK      12
#define DT_WHT       14
// A directory's entries as opendir found them: removing one while reading
// (rm -r) skips none of the rest. C4IX's directories have no . or ..
typedef struct __c4ix_dir {
    struct dirent *ent;     // what readdir returns, refilled each call
    int index;              // the next of them to give
    char path[PATH_MAX];
    char *names;            // the entries' names, one after another, each with its 0
    char *dirs;             // ... each one's kind: 1 a directory, 2 a symbolic link, 0 a file
    int n;
    int fd;                 // dirfd's, opened when asked for (or fdopendir's); else -1
    int *at;                // where the i'th name starts in NAMES
    int used, cap, ncap;    // NAMES's bytes used and got; AT's and DIRS's room
    char *oent;             // the old readdir's entry (64-byte names), once asked for
} DIR;
DIR *opendir(const char *path);
struct dirent *readdir(DIR *d);
void rewinddir(DIR *d);
int closedir(DIR *d);       // and dirfd's descriptor
int dirfd(DIR *d);          // a descriptor of the directory (open's, O_DIRECTORY)
DIR *fdopendir(int fd);     // the directory FD is (fchdir's); the DIR has FD now
// the entries FILTER takes (all, if 0), sorted by CMP, into *LIST, each and
// the list malloc'd; their count, or -1. alphasort: by name, strcoll's order
int scandir(const char *path, struct dirent ***list, __c4_fnword filter, __c4_fnword cmp);
int alphasort(struct dirent **a, struct dirent **b);

// ---- time ----
time_t time(time_t *t);
// the calendar, in UTC: C4IX keeps no time zone, so localtime is gmtime
struct tm {
    int tm_sec, tm_min, tm_hour;        // 0-60, 0-59, 0-23
    int tm_mday, tm_mon, tm_year;       // 1-31, 0-11, years since 1900
    int tm_wday, tm_yday, tm_isdst;     // 0-6 from Sunday, 0-365, 0
};
struct tm *gmtime(const time_t *t);
struct tm *localtime(const time_t *t);
time_t mktime(struct tm *tm);
time_t timegm(struct tm *tm);     // mktime: the time zone is UTC
double difftime(time_t a, time_t b);  // a - b, seconds (math.c: a double)
// the time zone, UTC's: tzset sets nothing, and these say so
extern char *tzname[2];           // "UTC", "UTC"
extern long timezone;             // 0
extern int daylight;              // 0
void tzset();
#ifndef __C4IX_CLOCK_T
#define __C4IX_CLOCK_T 1
typedef long clock_t;     // time.h's, as sys/times.h's
#endif
int clock();
#define CLOCKS_PER_SEC 1000
struct tm *gmtime_r(const time_t *t, struct tm *out);
struct tm *localtime_r(const time_t *t, struct tm *out);
int strftime(char *s, int max, const char *fmt, const struct tm *tm);
// "Thu Jan  1 00:00:00 1970\n", as C has it (in a buffer of the library's)
char *asctime(const struct tm *tm);
char *ctime(const time_t *t);
int nanosleep(const struct timespec *req, struct timespec *rem);
// Linux's clock numbers. CLOCK_REALTIME is the date where the machine has
// one (docs/c4ix-tls.md), and time() with it; else the seconds since the
// boot, as every other clock here is
typedef int clockid_t;
// (macros: glib asks #if defined (CLOCK_MONOTONIC))
#define CLOCK_REALTIME           0
#define CLOCK_MONOTONIC          1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID  3
#define CLOCK_MONOTONIC_RAW      4
#define CLOCK_REALTIME_COARSE    5
#define CLOCK_MONOTONIC_COARSE   6
#define CLOCK_BOOTTIME           7
int clock_gettime(clockid_t id, struct timespec *tp);
int clock_settime(clockid_t id, const struct timespec *tp);   // CLOCK_REALTIME: the date set
int stime(time_t *t);
int clock_getres(clockid_t id, struct timespec *res);
// random bytes, the kernel's (sys/random.h; /dev/urandom has the same)
#define GRND_NONBLOCK 1
#define GRND_RANDOM  2
#define GRND_INSECURE 4
ssize_t getrandom(void *buf, size_t len, unsigned flags);
int getentropy(void *buf, size_t len);

// ---- varargs, as libc4ix does them (c4ix_user.h) ----
#if defined(__c4_gcc__) && !defined(va_start)
// gcc: its builtins, the same list as c4lc's (a pointer to __c4cc_make_va's
// words); gcc's va_arg reads a wider value's words as they are stored
typedef __builtin_va_list va_list;
#define va_start(v, ...) __builtin_va_start(v, 0)
#define va_end(v)        __builtin_va_end(v)
#define va_arg(v, t)     __builtin_va_arg(v, t)
#define va_copy(d, s)    __builtin_va_copy(d, s)
int *__c4cc_make_va(int count);
#endif
// ---- varargs: the functions under the macros (stdio, above) ----
#ifdef __C4IX_LIBC_VA
#ifdef __c4_lp64__
long *__c4cc_make_va(long count);
#else
int *__c4cc_make_va(int count);
int *__c4ix_vawide(int **ap);
#endif
#endif

// assert: nothing, its argument not evaluated, where NDEBUG is defined
// (assert.h decides it again each time it is included, as C says)
#ifdef NDEBUG
#define assert(e) ((void) 0)
#else
#define assert(e) ((e) ? 0 : __assert_fail(#e, "", 0))
#endif
int __assert_fail(char *e, char *file, int line);

// The BSDs' names for the integer types, which glibc gives by default (its
// __USE_MISC, through stdlib.h and sys/types.h): here for a program that
// asks by _DEFAULT_SOURCE, _BSD_SOURCE or _GNU_SOURCE (bsd-games' configure
// gives -D_DEFAULT_SOURCE), so that the ports with names of their own
// (OpenSSH, Dropbear, OpenDoas) see none
#if defined(_DEFAULT_SOURCE) || defined(_BSD_SOURCE) || defined(_GNU_SOURCE)
#ifndef __C4IX_BSD_TYPES
#define __C4IX_BSD_TYPES 1
#include "stdint.h"
typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef long long quad_t;
typedef unsigned long long u_quad_t;
typedef uint8_t u_int8_t;
typedef uint16_t u_int16_t;
typedef uint32_t u_int32_t;
typedef uint64_t u_int64_t;
typedef char *caddr_t;
char *index(const char *s, int c);
char *rindex(const char *s, int c);
#endif
#endif

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif // __C4IX_LIBC_H
