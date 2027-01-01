//
// libc4ix: the C4IX userland C library.
//
// Programs include this and link against libc4ix.c4l. Nothing here
// touches a host opcode: printf is a library over write(fd), and
// write is a syscall. That is the whole point of the boundary --
// the kernel decides where fd 1 goes, so redirection is possible.
//

#ifndef __C4IX_USER_H
#define __C4IX_USER_H 1

// Syscall numbers, shared with the kernel (src/c4ix/c4ix.h).
enum {
    SYS_WRITE = 200, SYS_READ = 201, SYS_OPEN = 202, SYS_CLOSE = 203,
    SYS_EXIT = 204, SYS_YIELD = 205, SYS_SPAWN = 206, SYS_WAIT = 207,
    SYS_SBRK = 208, SYS_GETPID = 209,
    SYS_DUP = 210, SYS_DUP2 = 211, SYS_PIPE = 212,
    SYS_CYCLES = 213, SYS_TASKINFO = 214,
    SYS_CHDIR = 215, SYS_MKDIR = 216, SYS_GETCWD = 217, SYS_READDIR = 218,
    SYS_KILL = 219, SYS_SLEEP = 220,
    SYS_AVAIL = 221, SYS_INTR = 222, SYS_CLOEXEC = 223,
    SYS_STAT = 224, SYS_UNLINK = 225, SYS_RENAME = 226, SYS_LAZYFILE = 227,
    SYS_STACK = 228, SYS_CPUSTAT = 229, SYS_EVWAIT = 230, SYS_DISCARD = 231,
    SYS_VFORK = 232, SYS_EXECVE = 233, SYS_WAITPID = 234, SYS_LSEEK = 235,
    SYS_FSTAT = 236, SYS_LINK = 237, SYS_FTRUNCATE = 238, SYS_ENVIRON = 239,
    SYS_DISPLAY = 240, SYS_AFFINITY = 242, SYS_NICE = 243, SYS_IOPERM = 244, SYS_MAPFROM = 245, SYS_RELAZY = 246,
    SYS_FDGIVE = 247, SYS_LSEEK64 = 256, SYS_FORK = 273, SYS_NOCLDWAIT = 274, SYS_FCHDIR = 275, SYS_CHROOT = 276,
    SYS_HOSTNAME = 277, SYS_GETRANDOM = 278, SYS_CLOCK = 279, SYS_WINSZ = 280, SYS_TTY = 281, SYS_TASKARGS = 282,
    SYS_READLINK = 272, SYS_SYMLINK = 284, SYS_LSTAT = 285, SYS_REALPATH = 286, SYS_UTIME = 287,
    SYS_UMASK = 288, SYS_CHOWN = 289, SYS_FDPATH = 290, SYS_MKNOD = 291,
    SYS_CRED = 300, SYS_ACCESS = 301, SYS_MMAN = 302, SYS_FTRUNC64 = 304, SYS_FALLOC = 305, SYS_FHOLE = 306, SYS_HALTHOLD = 307,
    SYS_FSTRIM = 308, SYS_FPUNCH = 309, SYS_SIGIGN = 310, SYS_READDIR2 = 312
};
// SYS_MMAN's operations (c4ix.h; plan-mmap.md)
enum { MM_MAP = 0, MM_UNMAP = 1, MM_PROTECT = 2, MM_SYNC = 3, MM_ADVISE = 4 };
// SYS_CRED's operations (c4ix.h; plan-users.md U1)
enum { CR_ID = 0, CR_GET = 1, CR_SETRESUID = 2, CR_SETRESGID = 3, CR_GETGROUPS = 4, CR_SETGROUPS = 5, CR_SEAT = 6,
       CR_NGROUPS = 32 };
// SYS_ACCESS's wants (plan-users.md U2): or-ed; ACC_EFFECTIVE asks as the
// effective ids (eaccess), not the real (access)
enum { ACC_X = 1, ACC_W = 2, ACC_R = 4, ACC_EFFECTIVE = 512 };
// F3 (docs/c4ix-files.md): uopen3's and umkdir2's MODE carries this, to say
// there is one (the task's umask is taken off it); uchown's FLAGS: UT_FD,
// UT_NOFOLLOW, as uutime's
enum { UMODE_GIVEN = 65536 };
// uutime's words, for each of the two times (access, then modification):
// the seconds given, the date now, or left as it is; FLAGS 1 PATH is an fd
// ((char *)fd), 2 a symbolic link at the end not followed
enum { UT_SET = 0, UT_NOW = 1, UT_OMIT = 2, UT_FD = 1, UT_NOFOLLOW = 2 };
// A terminal's size as ioctl gives it, libc's numbers and struct
// (sys/ioctl.h has the same, behind the same guard)
#ifndef __C4IX_WINSIZE
#define __C4IX_WINSIZE 1
enum { TIOCGWINSZ = 21523 };
#define TIOCGWINSZ TIOCGWINSZ
struct winsize { unsigned short ws_row; unsigned short ws_col; unsigned short ws_xpixel; unsigned short ws_ypixel; };
#endif
// libjs's display, taken from the desktop and given back (include/display.h)
#ifndef __C4IX_DISPLAY_H
#define __C4IX_DISPLAY_H 1
enum { DISP_TAKE = 0, DISP_STATE = 1, DISP_YIELD = 2, DISP_GIVE = 3, DISP_PARKED = 5, DISP_RESUME = 6,
       DISP_INFO = 7, DISP_NOTE = 8, DISP_RECLAIM = 9, DISP_YIELDS = 1 };
int  udisplay(int op, int flags);
int  udisplay_take(int flags);
void udisplay_give();
#endif
// What ustat2 and ufstat fill, a word each (the kernel's ST_* record).
// ST_TYPE: 1 a directory, 2 a file, 3 anything else, 4 a symbolic link
// (ulstat2's alone: the others follow links)
// ST_SIZE_LO and ST_SIZE_HI: the size whole, 32 bits each, for a disk's
// file past 2 GB (a kernel built with C4IX_LFS: docs/c4ix-lfs.md); ask
// for ST_WORDS to have them
// ST_WTIME, ST_ATIME, ST_CTIME: its times, seconds since 1970 UTC, 0 where
// not known (docs/c4ix-files.md); ST_MTIME is the order of changes
enum { ST_TYPE = 0, ST_SIZE = 1, ST_PROG = 2, ST_MTIME = 3, ST_INO = 4,
       ST_NLINK = 5, ST_MODE = 6, ST_DEV = 7, ST_SIZE_LO = 8, ST_SIZE_HI = 9,
       ST_WTIME = 10, ST_ATIME = 11, ST_CTIME = 12, ST_UID = 13, ST_GID = 14, ST_WORDS = 15 };
enum { UWNOHANG = 1 };
// taskinfo record, in order: id, parent, state, privs, nsyscalls,
// ntraps, cycles, then a 16-byte name
// One task's worth of what utaskinfo reports: eight integers, then the
// name as TASK_NAME_MAX bytes. Sized generously and in WORDS, because
// how many words sixteen bytes is depends on the machine -- at 9 this
// was two words short on a 32-bit host and utaskinfo wrote past the
// caller's array. Past the name, at TI_CPU, the CPU running the task (-1
// none) and at TI_NCPU the machine's CPUs (docs/c4ix-smp.md S4); at TI_UID
// and TI_EUID its real and effective user (plan-users.md U1).
enum { TASKINFO_WORDS = 24, TI_CPU = 20, TI_NCPU = 21, TI_UID = 22, TI_EUID = 23 };
// ... and at TI_BITS, past the name (16 bytes: words 12 to 19 are free at
// either word), the task's word: 32 for a 32-bit program on the 64-bit
// kernel (plan-compat32), else the machine's; an older kernel leaves it
// as the caller had it
enum { TI_BITS = 19 };
enum { TS_READY = 1, TS_RUNNING = 2, TS_ZOMBIE = 3, TS_WAITING = 4, TS_BLOCKED = 5, TS_SLEEPING = 6, TS_VFORK = 7 };
enum { STDIN = 0, STDOUT = 1, STDERR = 2 };
// open() flags; the low two bits match the host's.
// (O_RDWR a macro, as libc.h has it: a program may include both)
enum {
    O_RD = 0, O_WR = 1,
    O_CREATE = 256, O_TRUNCATE = 512
};
#define O_RDWR 2
// a symbolic link as the last path component is refused (ELOOP); the kernel
// enforces it in the VFS. A macro, libc.h's value and Linux's, as O_RDWR is:
// a program may include both
#define O_NOFOLLOW 131072

// varargs, libc4ix's own copy (the kernel's lives in its own image). Under
// -mlp64 (plan-lp64) the list is still words, so a long's
#ifdef __c4_lp64__
#define va_list long *
#define va_arg(AP, TYPE)   (AP = AP + 1, *((TYPE *) (AP - 1)))
#define va_start(AP, LAST) (AP = *((long **)&LAST - 1), va_arg(AP, long))
#define va_end(AP)         (AP = AP - 1, __c4ix_uva_adj(1 + va_arg(AP, long)))
long *__c4cc_make_va(long count);
#else
#define va_list int *
#define va_arg(AP, TYPE)   (AP = AP + 1, *((TYPE *) (AP - 1)))
#define va_start(AP, LAST) (AP = *(&LAST - 1), va_arg(AP, int))
#define va_end(AP)         (AP = AP - 1, __c4ix_uva_adj(1 + va_arg(AP, int)))
int *__c4cc_make_va(int count);
#endif
void __c4ix_uva_adj(int n);

// NOTE the u-prefixes. A prototype cannot shadow a c4lc builtin:
// "read", "open", "close", "printf", "malloc", "free" and "exit" are
// OPCODES, and a call to one compiles to the opcode no matter what
// you declared. Naming these uread/uopen/... is what makes them
// syscalls instead. ("write" needs no prefix -- the VM has no such
// opcode, which is the whole reason the kernel must provide it.)
int  write(int fd, char *buf, int len);
int  uread(int fd, char *buf, int len);
int  uopen(char *path, int flags);
int  uclose(int fd);
int  uexit(int code);
int  uyield();
int  spawn(char *path, int argc, char **argv);
// spawn's failures: PATH is not there, there was not the memory to load
// or start it, or it is there and will not load (the kernel's log says
// why: not a .c4r, a library it needs missing, ...), or it is there and
// the caller may not run it (plan-users.md U2). The same in c4ix.h.
enum { SPAWN_NOENT = -1, SPAWN_NOMEM = -2, SPAWN_BAD = -3, SPAWN_ACCES = -4 };
long uwait(int id);
int  udup(int fd);
int  udup2(int oldfd, int newfd);
int  upipe(long *fds);            // fds[0] read end, fds[1] write end
int  ucycles();                  // VM cycles executed since boot
int  utaskinfo(int index, long *out);   // 1 if that task slot exists
int  ucpustat(long *hdr, long *recs, int max);  // cpustat.h: one snapshot of every task
// the CPUs task ID (0: this one) may run on, bit k for CPU k, 0 for any;
// MASK < 0 only asks. The mask it had, or -1 for no such task, -2 for one
// not the caller's to pin (another user's: U3).
int  uaffinity(int id, int mask);
// task ID's (0: this one) priority, -10 the most favoured to 10, 0 for
// most; NICE outside that only asks. Its nice before, or UNICE_NONE for
// no such task, UNICE_PERM for one that is another user's, or a NICE below
// what it has, which is root's to give (U3). Wolf3D, Doom and Tyrian ask for -5.
enum { UNICE_ASK = 99, UNICE_NONE = -100, UNICE_PERM = -101 };
int  unice(int id, int nice);
// c4bb's device registers (UIOPERM_DEV), which under the MMU a task does
// not have unless it asks: persist does, to write drive 1. 0, or -1: they
// are root's (plan-users.md U3), and a task without them that touches one is ended.
enum { UIOPERM_DEV = 2 };
int  uioperm(int bits);
// the effective user id; and is it root's: if not, "ME: only root may WHAT"
// is said and it is 0
int  ugeteuid();
int  uroot(char *me, char *what);
// become user NAME for good, by /etc/passwd: its uid and gid, no other group,
// all three ids, root's way back checked gone (plan-nonroot.md NR1). 0, or -1
int  udropto(char *name);
// N bytes at ADDR, a program's this task started (or one they started),
// readable here too: under the MMU each task's memory is its own, and the
// desktop draws a window's framebuffer from the program's (umapfrom,
// docs/c4ix-mmu.md 9). The address here of ADDR's byte -- not ADDR itself:
// each space has addresses of its own (plan-procspace P4, Q8b) -- or -1 if
// it is not one's. Without the MMU there is nothing to do: ADDR. Every
// program may have something at ADDR, so umapfrom_pid says whose: task PID
// (one this task started, or one they started) or one PID started; the
// bytes must be one program's there. -1 too where PID is not one this task
// started, or has gone. umapfrom: any, where just one has them.
long umapfrom(long addr, int n);
long umapfrom_pid(int pid, long addr, int n);
// Give task pid -- one this task started, or one they started -- this
// task's descriptor fd as its descriptor to, as udup2 would there: what to
// was is closed. The desktop gives a program run in the background from a
// Terminal the pipes of a window of its own so (window.h). to, or -1.
int  ufdgive(int pid, int fd, int to);
// Sleep ms milliseconds, or less: until an event lands in the GUI ring at
// ring (0: none), or, with pipes set, data or end of file on a pipe this
// task reads. 1 if one already had.
int  uevwait(int ms, long *ring, int pipes);
int  uchdir(char *path);
int  umkdir(char *path);
int  ugetcwd(char *buf, int len);
// the machine's name (c4ix.h SYS_HOSTNAME): its length read into BUF, or
// -1; set to LEN bytes of NAME; /etc/hostname taken again (persist)
int  ugethostname(char *buf, int len);
int  usethostname(char *name, int len);
int  ureload_hostname();
// random bytes from the kernel's generator (c4ix.h SYS_GETRANDOM): LEN of
// them, at most 4096, into BUF; how many
int  ugetrandom(char *buf, int len);
// the date (WHICH 0: seconds since 1970 UTC) or the time since the start
// (1), into OUT[0] seconds and OUT[1] nanoseconds: 0, or -1 with no date
// on this machine (c4ix.h SYS_CLOCK). WHICH 3 sets the image's date from
// OUT[0] instead (vfsload): once, by root
int  uclock(int which, long *out);
// A terminal's size (c4ix.h SYS_WINSZ): on fd FD, rows << 16 | columns, or
// -1 where FD is no terminal of the desktop's (a program takes its own
// default then); set on FD's pipe; SIGWINCH to PID and the job it runs
int  uwinsize(int fd);
int  uwinsize_set(int fd, int rows, int cols);
int  uwinch(int pid);
// whether FD is a pty (c4ix.h SYS_TTY): 1 its slave (an ssh login's
// terminal), 2 its master, 0 neither -- the console, a pipe or a file
int  uptykind(int fd);
// a pty's termios (c4ix.h SYS_TTY's TTY_GETATTR, SET 0; TTY_SETATTR, SET 1),
// UTW_WORDS words at W, libc's struct termios a word each (UTW_*, Linux's
// bits): 0, or -1 where FD is no pty
enum { UTW_IFLAG = 0, UTW_OFLAG = 1, UTW_CFLAG = 2, UTW_LFLAG = 3, UTW_CC = 6, UTW_WORDS = 38 };
int  uptyattr(int fd, int set, long *w);
// a pty's size (TTY_GETWINSZ): rows << 16 | columns, 0 if never set; -1 no pty
int  uptysize(int fd);
// the console's keys (TTY_CONRAW), FD on it: 1 raw at the host (ESC _ T r,
// n or e ESC \ asked and the host gave them), 0 its lines; -1 not the
// console, or a kernel from before 2026-12-14
int  uconraw(int fd);
// ioctl's TIOCGWINSZ, as libc's answers it: a pty's size (an ssh login's,
// SYS_TTY), else a desktop Terminal's (uwinsize), into ARG, a struct
// winsize: 0, or -1 for none or another request
int  uioctl(int fd, int req, void *arg);
int  ureaddir(char *path, int index, char *name);   // 1 dir, 0 file, -1 end; NAME 64 bytes, longer names not there
// Names up to 255 bytes (plan-longnames M2; c4ix.h SYS_READDIR2): PATH's
// entries from number INDEX packed into BUF (LEN bytes) while they fit,
// each a kind byte (0 a file, 1 a directory, 2 a symbolic link), its name
// and a 0: how many, 0 past the end, or -errno (-36: BUF holds not even
// the next). udirent: ureaddir with whole names -- entry INDEX alone,
// UREADDIR_KINDS as ureaddir takes it, its name into NAME (UNAME_BUF
// bytes): 1 a directory, 0 a file (2 a link with UREADDIR_KINDS), -13 no
// r on it, -1 past the end or anything else. Its numbering is ureaddir's
// with the long names in their places.
enum { UNAME_BUF = 256 };
// the longest name and path, as libc's NAME_MAX and PATH_MAX (c4ix.h: a
// path's 0 counted, a name's not), for the programs built on this header
enum { C4IX_NAME_MAX = 255, C4IX_PATH_MAX = 1024 };
int  ureaddir2(char *path, int index, char *buf, int len);
int  udirent(char *path, int index, char *name);
int  ukill(int pid, int sig);   // SIGTERM/SIGINT/SIGKILL end a task
int  umsleep(int ms);            // sleep; other tasks run meanwhile
int  uavail(int fd);             // bytes waiting; 0 empty (never blocks), -1 end of file
int  uintr(int pid);             // Ctrl-C for the job running under task pid
int  udiscard(int fd);           // drop what a pipe holds unread, as a tty's input on Ctrl-C
int  ucloexec(int fd, int on);   // 1: spawned children do not inherit fd
int  ustat(char *path, long *out); // out[0] 1 dir, 2 file, 3 other; out[1] bytes; out[2] 1 program;
                                  // out[3] mtime, an order of changes (0 = still on the host); -1 none
int  uunlink(char *path);         // remove a file, or an empty directory
// PATH moved to NEWPATH, rename(2)'s way: on its own filesystem, what
// NEWPATH names replaced (a file, an empty directory). A NEWPATH with no
// '/' is a name in PATH's directory ("./NAME" the working directory's).
// 0, or -errno: -18 (EXDEV) another filesystem, -22 a directory into
// itself, -39 a directory with things in it, -2 nothing there
int  urename(char *path, char *newpath);
int  ulazyfile(char *path, char *host, int size); // a RAM file read from the host on first use
// PATH, unchanged since STAMP (ustat out[3]), is the host's again at HOST
// (persist save): read from there when wanted, its RAM the kernel's to
// take back. Its stamp stays. 0, or -1: changed, or not a file
int  urelazy(char *path, char *host, int stamp);
int  ustack(int bytes);           // stack size for tasks this one spawns from now on; 0 the default
                                  // (-1: the caller's own stack's size; -2: what its spawns get)
// The POSIX process and file calls (docs/busybox-port.md §4). vfork's
// child shares this task's memory and must leave by uexecve or uexit,
// never by returning from the function that called vfork; the parent
// waits until it has.
int  vfork();
// fork: the child a copy of all this task's memory, under the MMU only
// (docs/c4ix-mmu.md, fork); 0 in the child, its id in the parent, or -errno
// (-38 ENOSYS without the MMU)
int  ufork();
int  usigign(int sig, int how);   // SYS_SIGIGN: 1 ignore, 0 not, -1 ask; the old state, or -errno
int  uexecve(char *path, char **argv, char **envp);   // -1 if it would not load
int  uwaitpid(int pid, long *st, int opts);  // st[0] exit code, st[1] signal; 0 none yet with UWNOHANG
long ulseek(int fd, long off, int whence); // RAM files only; the new position
// a position past 2 GB: POS the offset's two words, low then high (32 bits
// each), the new position written back there; 0, or -1 (docs/c4ix-lfs.md)
int  ulseek64(int fd, long *pos, int whence);
int  ustat2(char *path, long *out, int n);  // the first n words of ST_*
int  ufstat(int fd, long *out, int n);
int  ulink(char *path, char *newpath);     // a second name for a file
// symbolic links (docs/c4ix-files.md): PATH made a link to TARGET (0, or
// -errno); the ST_* words of PATH itself, a link not followed; a link's
// target, LEN bytes at most and no 0 after (how many, or -1); the path
// from "/" of what PATH names, links followed (its length, or -errno)
int  usymlink(char *target, char *path);
// ureaddir's INDEX with this set: a symbolic link is a 2, not a 0
enum { UREADDIR_KINDS = 0x40000000 };
int  ulstat2(char *path, long *out, int n);
int  ureadlink(char *path, char *buf, int len);
int  urealpath(char *path, char *buf, int len);
// a file's times: TV {atime, how, mtime, how} (UT_*); 0, or -errno
int  uutime(char *path, long *tv, int flags);
// the date set: TS {seconds since 1970, nanoseconds}; 0, or -1
int  uclockset(long *ts);
// modes and owners (F3): open, a file O_CREAT makes having MODE (with
// UMODE_GIVEN); mkdir so; the task's umask (-1 asks it alone), the old one;
// a file's mode by fd; its owner and group (-1 leaves one), by path or fd
int  uopen3(char *path, int flags, int mode);
int  umkdir2(char *path, int mode);
// may the task have MODE of PATH (ACC_R, ACC_W, ACC_X; 0 that it is there)
// as its real ids, or its effective ones with ACC_EFFECTIVE (SYS_ACCESS,
// plan-users.md U2): 0, or -errno
int  ufaccess(char *path, int mode);
int  uumask(int mask);
int  uchmod(char *path, int mode);
int  ufchmod(int fd, int mode);
int  uchown(char *path, int uid, int gid, int flags);
// the path of what FD is open on (F4): its length, or -errno
int  ufdpath(int fd, char *buf, int len);
// a FIFO made at PATH (F6): MODE its permission bits; 0, or -errno
int  umkfifo(char *path, int mode);
// S seconds since 1970 UTC as the calendar's: F[0] year, [1] month (1-12),
// [2] day, [3] hour, [4] minute, [5] second, [6] weekday (0 Sunday).
// Unsigned: dates to 2106
void ucivil(int s, int *f);
// a date as text to its seconds since 1970 UTC: "@SECS", "YYYY-MM-DD",
// "YYYY-MM-DD HH:MM", "YYYY-MM-DD HH:MM:SS" (or a T between); -1 if not one
int  uparsedate(char *s);
int  uftruncate(int fd, int len);
char **uenviron();                         // the environment uexecve gave this task, or 0
int  uenviron_set(char **env);             // ... a copy of ENV instead, what spawn hands on from now (-1: no memory)
int *ualloc(int bytes);
int  getpid();

int   ustrlen(char *s);
int   ustrcmp(char *a, char *b);
char *ustrcpy(char *dst, char *src);   // returns just past the terminator
// strncmp: A's first N characters against B's, 0 the same
int   ustrncmp(char *a, char *b, int n);
int   ustarts(char *s, char *prefix);  // 1 if S begins with PREFIX
char *ustrcat(char *dst, char *src);   // SRC on DST's end; DST
char *ustpcpy(char *dst, char *src);   // copied; where its terminator is, to go on from
int   uatoi(char *s);                  // a decimal, a sign first if any; to the first non-digit
char *uitoa(int v, char *buf);         // V in decimal into BUF (12 bytes will do); BUF
int   utolower(int c);
int   utoupper(int c);
// DIR/NAME into OUT, MAX bytes at most: one slash between them (none
// added after a DIR that ends in one, as /), none at the end; OUT may be
// DIR. 0, or -1 if it would not fit (OUT is then "")
int   upathjoin(char *out, int max, char *dir, char *name);
// the file at PATH into BUF, MAX - 1 bytes at most and a 0 after them:
// how many, or -1 if it cannot be opened (BUF is then "")
int   uslurp(char *path, char *buf, int max);

int  upadstr(char *s, int width);
int  upadhdr(char *s, int width);   // heading for a right-aligned column
int  upadnum(int v, int width);
int  upadcycles(int v, int width);
int  upadcycles2(int hi, int lo, int width);

int  uputchar(int c);
int  uputs(char *s);
int  uprintf(char *fmt, ...);
int  ufprintf(int fd, char *fmt, ...);

// Threads (docs/c4ix-threads.md): tasks in this program's memory. A
// thread runs FN(ARG) on a stack of STACK bytes (0: the default), and
// ends when FN returns or it calls uthread_exit; uthread_join waits for
// it and gives its value. The first thread's uthread_exit, an exit from
// any, and a fault in any end them all.
int  uthread_create(long fn, long arg, int stack);   // its id, or -1
void uthread_exit(long v);
int  uthread_join(int id, long *ret);
int  uthread_self();
// a mutex, a condition and a once are each a word, 0 to begin with
void umutex_lock(long *m);
int  umutex_trylock(long *m);                   // 0 taken, -1 held
void umutex_unlock(long *m);
void ucond_wait(long *c, long *m);
int  ucond_timedwait(long *c, long *m, int ms);   // at most MS milliseconds: 0 signalled, -1
void ucond_signal(long *c);
void ucond_broadcast(long *c);
void uonce(long *once, long fn);

#endif // __C4IX_USER_H
