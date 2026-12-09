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
// (signal.h, termios.h and the rest). What is not (yet): locales, wide
// characters and longjmp. docs/c4ix-design.md lists the gaps.
//
// Floating point is math.h's: the math functions, and strtod, strtof and
// atof too, which C puts in stdlib.h. A unit that says float or double
// gets c4lc's float helpers spliced in, which costs every compile of it
// time (half a second on the host, far more inside C4IX), so this header
// says neither, and a unit that wants them includes math.h.
//
// Two departures a C programmer will notice. A function pointer is an
// int here -- c4lc calls any variable -- so qsort and atexit take one.
// And sizes are int: size_t and ssize_t are int, as every word is.
//

#ifndef __C4IX_LIBC_H
#define __C4IX_LIBC_H 1

#define NULL 0
// a member's offset; c4lc and c4fc fold it in constants too (M7 B5)
#define offsetof(T, m) ((int)&((T *)0)->m)
#define EOF (-1)
#define BUFSIZ 1024
#define FILENAME_MAX 256
#define L_tmpnam 20         // tmpnam's names: tmp<pid>.<n>
#define TMP_MAX 10000
#define PATH_MAX 256
#define IOV_MAX 1024     // limits.h's: an iovec array's longest, as Linux's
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

#ifndef __C4IX_UNSIGNED_SIZE_T
typedef int size_t;
#else
typedef unsigned int size_t;   // musl's units (musl/README): their -1 is "no limit"
#endif
typedef int ptrdiff_t;
typedef int ssize_t;
typedef int off_t;
typedef int pid_t;
typedef int mode_t;
typedef int time_t;
typedef int uid_t;
typedef int gid_t;
typedef int dev_t;
typedef int ino_t;
typedef int nlink_t;
typedef int blksize_t;
typedef int blkcnt_t;
typedef int id_t;
typedef int suseconds_t;
typedef unsigned int useconds_t;

// ---- errno ----
extern int errno;
// each thread's own (docs/c4ix-threads.md): the first thread's is errno
int *__c4ix_errno();
#define errno (*__c4ix_errno())
enum {
    EPERM = 1, ENOENT = 2, ESRCH = 3, EINTR = 4, EIO = 5, EBADF = 9, ECHILD = 10,
    EAGAIN = 11, ENOMEM = 12, EACCES = 13, EEXIST = 17, ENOTDIR = 20, EISDIR = 21,
    EINVAL = 22, EMFILE = 24, ENOSPC = 28, ESPIPE = 29, EROFS = 30, EPIPE = 32,
    ERANGE = 34, ENOSYS = 38, ENOTEMPTY = 39, ENOEXEC = 8, EFAULT = 14, ENOTTY = 25,
    EDOM = 33, ENAMETOOLONG = 36, ENXIO = 6, E2BIG = 7, EXDEV = 18, ENODEV = 19, ENFILE = 23,
    ETXTBSY = 26, EFBIG = 27, EMLINK = 31, ENOLCK = 37, ELOOP = 40, ENOMSG = 42, EOVERFLOW = 75,
    EILSEQ = 84,
    // the network's (net.c), Linux's numbers
    ENOTSOCK = 88, EDESTADDRREQ = 89, EMSGSIZE = 90, ENOPROTOOPT = 92, EPROTONOSUPPORT = 93,
    ESOCKTNOSUPPORT = 94, EOPNOTSUPP = 95, EAFNOSUPPORT = 97, EADDRINUSE = 98, EADDRNOTAVAIL = 99,
    ENETUNREACH = 101, ECONNABORTED = 103, ECONNRESET = 104, EISCONN = 106, ENOTCONN = 107,
    ETIMEDOUT = 110, ECONNREFUSED = 111, EHOSTUNREACH = 113, EALREADY = 114, EINPROGRESS = 115,
    ENOBUFS = 105, ESHUTDOWN = 108, EHOSTDOWN = 112,
    // the rest of Linux's that programs name (Busybox's hush: EBUSY)
    ENOTBLK = 15, EBUSY = 16, EDEADLK = 35, EIDRM = 43, ENOSTR = 60, ENODATA = 61, ETIME = 62, ENOSR = 63, ENOLINK = 67, EPROTO = 71, EMULTIHOP = 72, EBADMSG = 74, EPROTOTYPE = 91, ENETDOWN = 100, ENETRESET = 102, ETOOMANYREFS = 109, ESTALE = 116, EDQUOT = 122, ECANCELED = 125, EOWNERDEAD = 130, ENOTRECOVERABLE = 131
};
#define EDEADLOCK EDEADLK
#define EWOULDBLOCK EAGAIN
#define ENOTSUP EOPNOTSUPP
char *strerror(int e);
void perror(char *s);

// ---- fcntl / unistd: C4IX's own flag values ----
enum { O_RDONLY = 0, O_WRONLY = 1, O_RDWR = 2, O_ACCMODE = 3,
       O_CREAT = 256, O_TRUNC = 512, O_NONBLOCK = 2048, O_APPEND = 4096, O_EXCL = 8192,
       O_NOCTTY = 16384,        // a terminal opened is not made the caller's own (a pty's)
       O_DIRECTORY = 65536 };   // libc's alone (open: a directory, or ENOTDIR)
enum { STDIN_FILENO = 0, STDOUT_FILENO = 1, STDERR_FILENO = 2 };
// Linux's number; C4IX has no links to follow, so it changes nothing
enum { O_NOFOLLOW = 131072 };
// fcntl's (net.c, over SYS_FCNTL): Linux's numbers. F_GETFL and F_SETFL
// are O_NONBLOCK and O_APPEND, on what the fd and its dups share;
// FD_CLOEXEC is the fd's own
enum { F_DUPFD = 0, F_GETFD = 1, F_SETFD = 2, F_GETFL = 3, F_SETFL = 4, F_DUPFD_CLOEXEC = 1030,
       FD_CLOEXEC = 1 };
// record locks (passwd's /etc/shadow): F_SETLK and F_SETLKW take, F_GETLK
// finds none -- C4IX's tools that write those files run one at a time
enum { F_GETLK = 5, F_SETLK = 6, F_SETLKW = 7, F_RDLCK = 0, F_WRLCK = 1, F_UNLCK = 2 };
struct flock { short l_type; short l_whence; int l_start; int l_len; int l_pid; };

int  open(char *path, int flags, ...);
int  fcntl(int fd, int cmd, ...);
int  creat(char *path, int mode);
int  close(int fd);
int  read(int fd, char *buf, int n);
int  write(int fd, char *buf, int n);     // libc4ix's
int  lseek(int fd, int off, int whence);
int  dup(int fd);
int  dup2(int fd, int to);
int  pipe(int *fds);
int  unlink(char *path);
int  remove(char *path);
int  rmdir(char *path);
int  mkdir(char *path, int mode);
int  rename(char *from, char *to);
char *tmpnam(char *s);
int  chdir(char *path);
char *getcwd(char *buf, int n);
int  getpid();
int  isatty(int fd);
// posix.c's: a password read with the echo off, after PROMPT on stderr; 0 at end of input
char *getpass(char *prompt);
// the modes access takes; C4IX answers whether the file is there,
// whatever is asked
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
int  access(char *path, int mode);
unsigned int sleep(unsigned int s);
int  usleep(int us);
void _exit(int code);
int  link(char *path, char *newpath);
int  truncate(char *path, int len);
int  ftruncate(int fd, int len);
// posix.c's: C4IX has no users -- everyone is root. Sessions and process
// groups are the kernel's (setsid, setpgid, tcsetpgrp), for its ptys
int  getppid();
int  getuid();
int  getpagesize();
int  geteuid();
int  getgid();
int  getegid();
int  setuid(int id);       // 0 only, else EPERM; and the next three
int  seteuid(int id);
int  setgid(int id);
int  setegid(int id);
int  setgroups(int n, int *list);
int  initgroups(char *user, int group);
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
int  chroot(char *path);    // EPERM
int  fchdir(int fd);        // ENOSYS
int  symlink(char *target, char *path);    // EPERM: there are no links
// /proc/self/exe and /proc/N/exe, which name the task's program; else EINVAL
int  readlink(char *path, char *buf, int n);
int  pause();
unsigned int alarm(unsigned int s);
char *ttyname(int fd);
int  ttyname_r(int fd, char *buf, int n);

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
int  execve(char *path, char **argv, char **envp);
int  execv(char *path, char **argv);      // with this task's environment
int  execvp(char *file, char **argv);     // FILE along $PATH
int  waitpid(int pid, int *status, int options);
int  wait(int *status);
enum { WNOHANG = 1, WUNTRACED = 2 };
#define WEXITSTATUS(s) (((s) >> 8) & 255)
#define WTERMSIG(s)    ((s) & 127)
#define WIFEXITED(s)   (WTERMSIG(s) == 0)
#define WIFSIGNALED(s) (WTERMSIG(s) != 0)
#define WIFSTOPPED(s)  0

// stat: what C4IX can say about a file. The first four are where they
// always were. Modes are made up, the VFS having none: 0755 for
// directories and programs, 0644 for files; uid and gid are 0.
struct stat {
    int st_mode;
    int st_size;
    int st_mtime;
    int st_nlink;
    int st_ino;         // the same for two names of one file (link)
    int st_dev;         // 1, the RAM filesystem; 2, a host file; 0, the console or a pipe
    int st_uid;
    int st_gid;
    int st_rdev;
    int st_atime;
    int st_ctime;
    int st_blksize;
    int st_blocks;      // 512-byte blocks
};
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
int  stat(char *path, struct stat *st);
int  lstat(char *path, struct stat *st);   // stat: there are no symbolic links
int  fstat(int fd, struct stat *st);

// ---- string ----
int   strlen(char *s);
int   strnlen(char *s, int n);
int   strcmp(char *a, char *b);
int   strncmp(char *a, char *b, int n);
int   strcasecmp(char *a, char *b);
int   strncasecmp(char *a, char *b, int n);
char *strcpy(char *d, char *s);
char *strncpy(char *d, char *s, int n);
char *strcat(char *d, char *s);
char *strncat(char *d, char *s, int n);
char *strchr(char *s, int c);
char *strrchr(char *s, int c);
char *strstr(char *h, char *n);
char *strdup(char *s);
char *strndup(char *s, int n);
int   strspn(char *s, char *accept);
int   strcspn(char *s, char *reject);
char *strpbrk(char *s, char *accept);
char *strtok(char *s, char *delim);
char *strtok_r(char *s, char *delim, char **save);
char *memcpy(char *d, char *s, int n);
char *memmove(char *d, char *s, int n);
char *memset(char *d, int c, int n);
int   memcmp(char *a, char *b, int n);
char *memchr(char *s, int c, int n);
char *strchrnul(char *s, int c);
// the C locale's collation: bytes, as strcmp
int   strcoll(char *a, char *b);
int   strxfrm(char *d, char *s, int n);
char *stpcpy(char *d, char *s);
char *stpncpy(char *d, char *s, int n);
char *mempcpy(char *d, char *s, int n);
char *strsep(char **sp, char *delim);
char *strcasestr(char *h, char *n);

// ---- ctype ----
int isalpha(int c); int isdigit(int c); int isalnum(int c); int isspace(int c);
int isupper(int c); int islower(int c); int isxdigit(int c); int isprint(int c);
int ispunct(int c); int iscntrl(int c); int isgraph(int c); int isblank(int c);
int toupper(int c); int tolower(int c);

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
int mbtowc(wchar_t *wc, char *s, int n);
int mbrtowc(wchar_t *wc, char *s, int n, mbstate_t *ps);
int mblen(char *s, int n);
int mbrlen(char *s, int n, mbstate_t *ps);
int mbsinit(mbstate_t *ps);
int wctomb(char *s, wchar_t wc);
int wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
wint_t btowc(int c);
int wctob(wint_t c);
int mbstowcs(wchar_t *ws, char *s, int n);
int wcstombs(char *s, wchar_t *ws, int n);
int wcslen(wchar_t *s);
int wcscmp(wchar_t *a, wchar_t *b);
wchar_t *wcschr(wchar_t *s, wchar_t c);
wchar_t *wcscpy(wchar_t *d, wchar_t *s);
int iswalnum(wint_t c); int iswalpha(wint_t c); int iswblank(wint_t c); int iswcntrl(wint_t c);
int iswdigit(wint_t c); int iswgraph(wint_t c); int iswlower(wint_t c); int iswprint(wint_t c);
int iswpunct(wint_t c); int iswspace(wint_t c); int iswupper(wint_t c); int iswxdigit(wint_t c);
wint_t towlower(wint_t c);
wint_t towupper(wint_t c);
wctype_t wctype(char *name);
int iswctype(wint_t c, wctype_t t);
wctrans_t wctrans(char *name);
wint_t towctrans(wint_t c, wctrans_t t);

// ---- files: modes, owners, nodes (posix.c). chmod is the kernel's;
// there are no owners (everyone is root), so chown changes nothing; umask
// is kept and nothing yet reads it; mknod and mkfifo are ENOSYS ----
int  chmod(char *path, mode_t mode);
mode_t umask(mode_t mask);
int  chown(char *path, uid_t uid, gid_t gid);
int  lchown(char *path, uid_t uid, gid_t gid);
int  fchown(int fd, uid_t uid, gid_t gid);
int  fchmod(int fd, mode_t mode);
void sync();
int  fsync(int fd);
int  fdatasync(int fd);
int  mknod(char *path, mode_t mode, dev_t dev);
int  mkfifo(char *path, mode_t mode);
// the groups: root's alone, 0
int  getgroups(int n, gid_t *list);

// ---- stdlib ----
char *malloc(int n);
char *calloc(int n, int size);
char *realloc(char *p, int n);
void  free(char *p);
void  exit(int code);
int   atexit(int fn);
void  abort();
int   abs(int v);
int   labs(int v);
int   atoi(char *s);
int   atol(char *s);
int   strtol(char *s, char **end, int base);
unsigned int strtoul(char *s, char **end, int base);
void  qsort(char *base, int n, int size, int cmp);
char *bsearch(char *key, char *base, int n, int size, int cmp);
char *getenv(char *name);
int   setenv(char *name, char *value, int overwrite);
int   unsetenv(char *name);
int   putenv(char *s);          // NAME=VALUE itself (kept), or NAME alone, out
int   clearenv();
// environ: NAME=VALUE each, ending in 0 (stdlib.c). A shared library hands
// programs functions, not data: so `extern char **environ;` is a
// declaration of this, and environ an lvalue as POSIX's is.
char ***__c4ix_environ();
#define environ (*__c4ix_environ())
int   system(char *cmd);
int   rand();
void  srand(unsigned int seed);
long long strtoll(char *s, char **end, int base);
unsigned long long strtoull(char *s, char **end, int base);
long long atoll(char *s);
char *realpath(char *path, char *out);
int   mkstemp(char *tmpl);
int   mallopt(int param, int value);       // accepted, and nothing done

// ---- stdio ----
typedef struct __c4ix_file {
    int fd;
    int flags;          // __F_* below
    char *buf;
    int pos;            // read: next byte; write: bytes waiting
    int len;            // read: bytes in buf
    int ungot;          // -1, or the byte ungetc gave back
    int lk, lkown, lkdep;   // threads: the lock, whose (its block), how deep (stdio.c)
} FILE;
// __F_DIRTY: buf holds output not yet written, pos bytes of it. Otherwise it
// holds what was read ahead, if anything: one or the other, for "r+" and the rest
enum { __F_READ = 1, __F_WRITE = 2, __F_EOF = 4, __F_ERR = 8, __F_LINE = 16, __F_UNBUF = 32, __F_OWNBUF = 64, __F_DIRTY = 128 };
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

FILE *fopen(char *path, char *mode);
FILE *fdopen(int fd, char *mode);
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
int   fputs(char *s, FILE *f);
int   puts(char *s);
int   fread(char *p, int size, int n, FILE *f);
int   fwrite(char *p, int size, int n, FILE *f);
int   feof(FILE *f);
int   ferror(FILE *f);
void  clearerr(FILE *f);
int   fileno(FILE *f);
int   setvbuf(FILE *f, char *buf, int mode, int size);
enum { _IOFBF = 0, _IOLBF = 1, _IONBF = 2 };
int   getline(char **line, int *cap, FILE *f);
long  ftell(FILE *f);
int   fseek(FILE *f, long off, int whence);
void  rewind(FILE *f);
int   sscanf(char *s, char *fmt, ...);
int   fscanf(FILE *f, char *fmt, ...);
int   scanf(char *fmt, ...);
int   vsscanf(char *s, char *fmt, int *ap);
int   vfscanf(FILE *f, char *fmt, int *ap);
int   vscanf(char *fmt, int *ap);

int printf(char *fmt, ...);
int fprintf(FILE *f, char *fmt, ...);
int sprintf(char *s, char *fmt, ...);
int snprintf(char *s, int n, char *fmt, ...);
int vprintf(char *fmt, int *ap);
int vfprintf(FILE *f, char *fmt, int *ap);
int vsprintf(char *s, char *fmt, int *ap);
int vsnprintf(char *s, int n, char *fmt, int *ap);
int dprintf(int fd, char *fmt, ...);
int vasprintf(char **out, char *fmt, int *ap);
int asprintf(char **out, char *fmt, ...);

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
#endif

// ---- getopt ----
extern char *optarg;
extern int optind, opterr, optopt;
int getopt(int argc, char **argv, char *opts);
// GNU's: --name, --name=value and --name value, a name shortened as far as
// it is not ambiguous. optind = 0 starts over, as glibc has it; OPTS may
// start with + or -, which are taken as read (no arguments are permuted)
struct option {
    char *name;
    int has_arg;
    int *flag;          // 0: getopt_long returns val; else *flag = val, and 0
    int val;
};
enum { no_argument = 0, required_argument = 1, optional_argument = 2 };
int getopt_long(int argc, char **argv, char *opts, struct option *lo, int *idx);

// ---- dirent ----
struct dirent {
    char d_name[64];
    int d_type;         // DT_DIR or DT_REG
    ino_t d_ino;        // POSIX's serial number: no inode numbers reach libc, so the
                        // entry's place in the directory from 1, never 0 (last, so
                        // programs built before it read the others where they were)
};
enum { DT_UNKNOWN = 0, DT_FIFO = 1, DT_CHR = 2, DT_DIR = 4, DT_BLK = 6, DT_REG = 8, DT_LNK = 10, DT_SOCK = 12, DT_WHT = 14 };
// A directory's entries as opendir found them: removing one while reading
// (rm -r) skips none of the rest. C4IX's directories have no . or ..
typedef struct __c4ix_dir {
    struct dirent *ent;     // what readdir returns, refilled each call
    int index;              // the next of them to give
    char path[256];
    char *names;            // each entry's name, 64 bytes each
    char *dirs;             // ... and whether it is a directory
    int n;
} DIR;
DIR *opendir(char *path);
struct dirent *readdir(DIR *d);
void rewinddir(DIR *d);
int closedir(DIR *d);

// ---- time ----
time_t time(time_t *t);
// the calendar, in UTC: C4IX keeps no time zone, so localtime is gmtime
struct tm {
    int tm_sec, tm_min, tm_hour;        // 0-60, 0-59, 0-23
    int tm_mday, tm_mon, tm_year;       // 1-31, 0-11, years since 1900
    int tm_wday, tm_yday, tm_isdst;     // 0-6 from Sunday, 0-365, 0
};
struct tm *gmtime(time_t *t);
struct tm *localtime(time_t *t);
time_t mktime(struct tm *tm);
#ifndef __C4IX_CLOCK_T
#define __C4IX_CLOCK_T 1
typedef long clock_t;     // time.h's, as sys/times.h's
#endif
int clock();
enum { CLOCKS_PER_SEC = 1000 };
struct tm *gmtime_r(time_t *t, struct tm *out);
struct tm *localtime_r(time_t *t, struct tm *out);
int strftime(char *s, int max, char *fmt, struct tm *tm);
// "Thu Jan  1 00:00:00 1970\n", as C has it (in a buffer of the library's)
char *asctime(struct tm *tm);
char *ctime(time_t *t);
struct timespec { time_t tv_sec; long tv_nsec; };
int nanosleep(struct timespec *req, struct timespec *rem);
// Linux's clock numbers. CLOCK_REALTIME is the date where the machine has
// one (docs/c4ix-tls.md), and time() with it; else the seconds since the
// boot, as every other clock here is
typedef int clockid_t;
enum { CLOCK_REALTIME = 0, CLOCK_MONOTONIC = 1, CLOCK_PROCESS_CPUTIME_ID = 2, CLOCK_THREAD_CPUTIME_ID = 3,
       CLOCK_MONOTONIC_RAW = 4, CLOCK_REALTIME_COARSE = 5, CLOCK_MONOTONIC_COARSE = 6, CLOCK_BOOTTIME = 7 };
int clock_gettime(clockid_t id, struct timespec *tp);
int clock_getres(clockid_t id, struct timespec *res);
// random bytes, the kernel's (sys/random.h; /dev/urandom has the same)
enum { GRND_NONBLOCK = 1, GRND_RANDOM = 2, GRND_INSECURE = 4 };
ssize_t getrandom(void *buf, size_t len, unsigned flags);
int getentropy(void *buf, size_t len);

// ---- varargs, as libc4ix does them (c4ix_user.h) ----
#ifndef va_start
#define va_list int *
#define va_arg(AP, TYPE)   (AP = AP + 1, *((TYPE *) (AP - 1)))
#define va_start(AP, LAST) (AP = *(&LAST - 1), va_arg(AP, int))
#define va_end(AP)         (AP = AP - 1, __c4ix_uva_adj(1 + va_arg(AP, int)))
#define va_copy(D, S)      (D = S)
int *__c4cc_make_va(int count);
void __c4ix_uva_adj(int n);
#endif

#define assert(e) ((e) ? 0 : __assert_fail(#e, "", 0))
int __assert_fail(char *e, char *file, int line);

#endif // __C4IX_LIBC_H
