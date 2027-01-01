//
// C4IX: kernel-wide declarations.
//
// Every module includes this and nothing else. c4lc preprocesses
// each module itself (its L9 preprocessor; no gcc -E in the build),
// so plain macros and quoted includes are available.
//

#ifndef __C4IX_H
#define __C4IX_H 1

// ---- the kernel's version (configure step 4, 2026-12-22) ----
// MAJOR.MINOR.PATCH, bumped by hand in the commit that changes a kernel
// that is published: PATCH for a fix, MINOR when the system calls grow
// (SYS_TOP: what pkg compares, /proc/version's calls) or programs can see a
// change, MAJOR for what breaks them. The boot's first lines, /proc/version
// (its first line, and version), uname -r and the kernel package's record
// (tools/mkpkg.py reads it here; its --published refuses a kernel image
// that changed under a version already out) say it. 1.0.0 is the first:
// /proc/version had said release 1 since 2026-12-17, and the packages are
// 1-c4.N. 1.1.0 (2026-12-23): #! scripts run (loader.c, loader_shebang).
// 1.1.0 has socketpair too (2026-12-24, SYS_SOCKPAIR, vfs.c "a socketpair"):
// it was not published before it came. The 2026-12-26 set's 1.1.0 had 308
// calls: SYS_FTRUNC64 to SYS_HALTHOLD (plan-2gb) came without a bump.
// 1.2.0 (2026-12-27): SYS_FSTRIM, SYS_FPUNCH (plan-trim), SYS_SIGIGN, and
// SYS_READDIR2 with names up to 255 bytes and paths up to 1023
// (plan-longnames), so 313 calls; on the 64-bit kernel, 32-bit programs
// (plan-compat32) and a user window up to 1 GB.
#define C4IX_VERSION "1.2.0"

// ---- host detection (host.c) ----
// __c4_info() bit values, mirroring c4m.c's C4I_* enum. boot.c refuses
// a host without C4IX_I_C4M. (Plain c4 has no INFO opcode at all -- the
// "returns 0" degraded signal was only true while c4.c carried extended
// opcodes, reverted in 29d6f57 -- so C4IX reaches plain c4 only through
// c4m: c4 -> c4m.c -> C4IX.)
enum {
    C4IX_I_C4   = 0x01,  // ultimately running under plain c4
    C4IX_I_C4M  = 0x02,  // running under c4m
    C4IX_I_HRT  = 0x10,  // high resolution timer
    C4IX_I_SIG  = 0x20,  // signals supported
    C4IX_I_FLT  = 0x40,  // floating point supported
    C4IX_I_PROT = 0x80,  // protected mode available
    C4IX_I_GUI  = 0x4000 // libjs's display is fitted (libjs/guest/gui.h)
};
// The display's ring register (libjs/gui-device.js): where the host
// writes events, into a task's memory. task.c reads it, and clears it
// when the memory goes with a task that never detached.
enum { C4IX_GUI_RING = 0x410 };
// The kernel image as libjs's loader placed it (src/c4bb/sim/devices.js,
// IMG_*): code, data, where the file's data ends and BSS begins, and the
// end. Libjs's alone: C4IX_I_C4MJS.
enum { C4IX_IMG_CODE = 0x1f0, C4IX_IMG_DATA = 0x1f4, C4IX_IMG_BSS = 0x1f8, C4IX_IMG_END = 0x1fc };
// More of the machine, for the boot report (boot.c): the drives, the
// mailbox, the display and the sound card
enum { C4IX_DISK_DRIVE = 0x13c, C4IX_DISK_COUNT = 0x188, C4IX_DISK_RO = 0x18c,
       C4IX_MBOX_BASE = 0x1b4, C4IX_MBOX_LEN = 0x1b8,
       C4IX_GUI_CAPS = 0x400, C4IX_GUI_W = 0x404, C4IX_GUI_H = 0x408,
       // its screens (sys.c, "The display"): the one shown, one forgotten, Alt+Tab
       C4IX_GUI_SCREEN = 0x444, C4IX_GUI_SCRDROP = 0x448, C4IX_GUI_SWITCH = 0x44c, C4IX_GUI_CAP_SCREENS = 16,
       C4IX_I_PIT = 0x800, C4IX_I_MBOX = 0x2000, C4IX_I_SND = 0x8000, C4IX_I_FPU = 0x10000, C4IX_I_DRV = 0x40000 };
// The sound card's RESET (libjs/snd-device.js): every voice and the OPL quiet
enum { C4IX_SND_RESET = 0x4b8 };
// ... and its master volume, bit 8 mute (sys.c: quiet while a game is parked)
enum { C4IX_SND_MASTER = 0x4bc, C4IX_SND_MUTE = 256 };
// The heap's extent and use (c4bb's HEAP_BASE and HEAP_END, libjs's
// HEAP_USED, src/c4bb/sim/devices.js), for the CPU snapshot.
enum { C4IX_HEAP_BASE = 0x144, C4IX_HEAP_END = 0x148, C4IX_HEAP_USED = 0x1c0, C4IX_I_C4MJS = 8 };
// The boot stack (libjs's STACK_BASE, STACK_TOP and STACK_GUARD, same
// file): the megabyte at the top of memory, under the arguments, where the
// machine started the kernel. Once the kernel is off it for good, libjs
// guards it (sched.c, "Off the boot stack"). Libjs's alone: C4IX_I_C4MJS.
enum { C4IX_BOOT_BASE = 0x1e4, C4IX_BOOT_TOP = 0x1e8, C4IX_BOOT_GUARD = 0x1ec };
// Processors (docs/c4ix-smp.md S3): c4mp's C4I_SMP, which libjs reports
// with --cpus. Only libjs has the CPU-local window C4IX needs, 0x800 to
// 0x8FF, where each CPU sees 64 words of its own: its struct cpu at the
// bottom, the shared libraries' data slots above it (loader.c).
enum { C4IX_I_SMP = 0x100, CPU_MAX = 16, CPU_WINDOW = 0x800, CPU_SLOT0 = 24, CPU_SLOTS = 40 };
// libjs's: the CPUs run at once, a thread each, not in turns on one
enum { C4IX_I_PAR = 0x20000 };

// c4m trap machinery numbers (c4m.c enums), used by sched.c on the
// c4m host only.
enum { C4IX_CONF_INTERVAL = 0, C4IX_CONF_HANDLER = 1,
       // c4m's CONF_TRAP_RESTORES_INTERVAL: TLEV restores the interrupt
       // interval from the trap frame, so the mask survives the switch.
       C4IX_CONF_TRAP_RESTORES_INTERVAL = 3 };
enum {
    C4IX_TRAP_ILLOP = 0,        // unknown opcode: the syscall gateway
    C4IX_TRAP_HARD_IRQ = 1,     // cycle interrupt: preemption
    C4IX_TRAP_SOFT_IRQ = 2,     // __c4_trap: cooperative yield
    C4IX_TRAP_SIGNAL = 3,
    C4IX_TRAP_SEGV = 4,
    C4IX_TRAP_OPV = 5,
    C4IX_TRAP_PM = 6            // syscall opcode executed in protected mode
};
// c4m mode register values, assigned into the trap handler's own
// parameter to choose the mode a task resumes in.
enum { C4IX_MODE_UNPROTECTED = 0, C4IX_MODE_PROTECTED = 1 };
// exit status given to a task cancelled by Ctrl-C
enum { C4IX_EXIT_INTERRUPTED = -2 };
// the guarded host opcodes C4IX services on behalf of user tasks
enum {
    C4IX_OP_OPEN = 30, C4IX_OP_READ = 31, C4IX_OP_CLOS = 32,
    C4IX_OP_PRTF = 33, C4IX_OP_MALC = 34, C4IX_OP_FREE = 35,
    C4IX_OP_EXIT = 38, C4IX_OP_PUTC = 39, C4IX_OP_PUTS = 40,
    C4IX_OP_RALC = 41,
    // ITH would take the machine's trap handler, the kernel's: refused
    C4IX_OP_ITH = 44,
    // USLP sleeps the whole machine, so a task gets a sleep of its own
    // SIGH sets the machine's handler, the kernel's: a task gets its own
    C4IX_OP_SIGH = 54,
    C4IX_OP_USLP = 56,
    // INFO is guarded too, and a C4KE program asks for it before it
    // does anything else -- u0's startup and ps both call __c4_info().
    C4IX_OP_INFO = 57
};

// ---- the syscall interface (sys.c) ----
// Userland reaches these through libc4ix (src/c4ix/lib/libc4ix.c),
// never directly: a stub executes custom opcode SYS_* which c4m does
// not know, raising TRAP_ILLOP into the kernel.
enum {
    SYS_BASE = 200,
    SYS_WRITE = 200, SYS_READ = 201, SYS_OPEN = 202, SYS_CLOSE = 203,
    SYS_EXIT = 204, SYS_YIELD = 205, SYS_SPAWN = 206, SYS_WAIT = 207,
    SYS_SBRK = 208, SYS_GETPID = 209,
    // SYS_DUP2's args[2] and SYS_PIPE's args[1] (F4: dup3, pipe2):
    // C4IX_O_CLOEXEC, and for a pipe C4IX_O_NONBLOCK, on what they make
    SYS_DUP = 210, SYS_DUP2 = 211, SYS_PIPE = 212,
    SYS_CYCLES = 213, SYS_TASKINFO = 214,
    SYS_CHDIR = 215, SYS_MKDIR = 216, SYS_GETCWD = 217, SYS_READDIR = 218,
    SYS_KILL = 219,
    SYS_SLEEP = 220, SYS_AVAIL = 221, SYS_INTR = 222, SYS_CLOEXEC = 223,
    SYS_STAT = 224, SYS_UNLINK = 225, SYS_RENAME = 226, SYS_LAZYFILE = 227,
    SYS_STACK = 228, SYS_CPUSTAT = 229,
    SYS_EVWAIT = 230, SYS_DISCARD = 231,
    // POSIX's process and file calls, for Busybox (docs/busybox-port.md §4)
    SYS_VFORK = 232, SYS_EXECVE = 233, SYS_WAITPID = 234, SYS_LSEEK = 235,
    // SYS_ENVIRON: args[0] 0, the task's environment (the kernel's copy,
    // which spawn hands on); 1, set to a copy of vector args[1]
    SYS_FSTAT = 236, SYS_LINK = 237, SYS_FTRUNCATE = 238, SYS_ENVIRON = 239,
    // libjs's display, taken and given back (sys.c, "The display")
    SYS_DISPLAY = 240,
    // a thread of the task's: made, ended, named (task.c task_thread, docs/c4ix-threads.md)
    SYS_THREAD = 241,
    // the CPUs a task may run on (sched.c, sched_affinity)
    SYS_AFFINITY = 242,
    // a task's priority (sched.c, sched_nice)
    SYS_NICE = 243,
    // c4bb's device registers for this task, under the MMU (mmu.c)
    SYS_IOPERM = 244,
    SYS_MAPFROM = 245,
    // a file saved is the host's again (vfs.c, vfs_relazy; persist.c)
    SYS_RELAZY = 246,
    // a descriptor given to a task this one started (sys.c, sys_fdgive)
    SYS_FDGIVE = 247,
    // disks (vfs.c, ext2.c; docs/c4ix-ext2.md): mount and unmount an ext2
    // filesystem, make one, its counts, every change written, a mode
    SYS_MOUNT = 248, SYS_UMOUNT = 249, SYS_MKFS = 250, SYS_STATFS = 251, SYS_SYNC = 252,
    // a file's permission bits (all twelve): args[0] a path, or an fd where
    // args[2] is 1 (fchmod); args[1] the mode
    SYS_CHMOD = 253,
    // the machine off, or restarted (sched.c, sched_halt; shutdown.c)
    SYS_SHUTDOWN = 254,
    // sectors of a disk or partition read or written (blk.c, blk_user):
    // the device, + 256 to write, + 65536 * (the count - 1: to 256); the
    // first sector; a buffer of the count * 512 bytes
    SYS_BLKIO = 255,
    // a position past 2 GB (C4IX_LFS): the descriptor, two words (the
    // offset's low 32 bits, then its high), whence; the new position
    // written back into the two. 0, or -1
    SYS_LSEEK64 = 256,
    // fd, block, out[3]: where a file on a disk keeps its BLOCKth block --
    // out[0] the disk (hdN), out[1] its first sector there, out[2] sectors
    // a block -- 1, 0 for a hole, -1 if not a disk's file (the hypervisor's
    // `vm`: a guest's disk image read and written where it lies). BLOCK
    // with FMAP_RUN (0x40000000) set: for a block there, how many blocks
    // from it lie one after another on the disk, not 1 (a call a run)
    SYS_FMAP = 257,
    // the network (net.c, docs/c4pc-network.md): a socket's fd (args[0] 1
    // UDP, 2 ICMP echo, 3 TCP; args[1] C4IX_O_NONBLOCK, Linux's
    // SOCK_NONBLOCK); its port or ident (0: one chosen), and the address
    // it is bound to at args[2] (0 any: getsockname's); a datagram out
    // ({buf, len, ip, port} at args[1]); the next in ({buf, len, ip, port,
    // deadline} at args[1]: the deadline the machine's ms, 0 none, -1 do
    // not wait; -2 when it passed); the card's counts (op 0), its address
    // (1), a machine's address by its name (2), the sockets (3). TCP (args[0]
    // the fd): a connection to args[1]:args[2] (0, -1, NET_REFUSED,
    // NET_TIMEDOUT; on a socket that does not wait, NET_INPROGRESS while
    // the handshake goes on, asked again once poll says POLL_OUT or
    // POLL_ERR); listening, a backlog of args[1]; the next connection's
    // fd ({ip, port} its peer at args[1], if not 0); no more to send (the FIN)
    SYS_SOCKET = 258, SYS_BIND = 259, SYS_SENDTO = 260, SYS_RECVFROM = 261, SYS_NETCTL = 262,
    SYS_CONNECT = 263, SYS_LISTEN = 264, SYS_ACCEPT = 265, SYS_SHUTSOCK = 266,
    // poll (sys.c): args[1] {fd, events, revents} at args[0], each's
    // revents filled in: how many have some, 0 when args[2] ms passed
    // first (-1: no limit, 0: do not wait); -1 a bad list
    SYS_POLL = 267,
    // wait while a word holds a value, and wake those waiting on it
    // (sys.c sys_futex, docs/c4ix-threads.md)
    SYS_FUTEX = 268,
    // F7 (docs/c4ix-files.md): record locks, args[1] F_GETLK 5, F_SETLK 6,
    // F_SETLKW 7 with args[2] five words {type (F_RDLCK 0, F_WRLCK 1, F_UNLCK
    // 2), 0, start, length (0: to the end), pid}, the start from the file's
    // beginning (libc works out SEEK_CUR and SEEK_END); and FL_FLOCK 100,
    // flock's: args[2] LOCK_SH 1, LOCK_EX 2, LOCK_UN 8, LOCK_NB 4. -errno:
    // EAGAIN (held), EDEADLK, EBADF, EINVAL. SETLKW and a flock without NB
    // wait for the lock, a nap at a time (vfs.c, "locks").
    // fcntl's few (sys.c), Linux's numbers: args[1] F_GETFL 3, F_SETFL 4
    // (O_NONBLOCK and O_APPEND, on the description), F_GETFD 1, F_SETFD 2
    // (FD_CLOEXEC 1: SYS_CLOEXEC's byte), F_DUPFD 0 (the lowest free fd
    // from args[2])
    SYS_FCNTL = 269,
    // a socket's addresses and state (net.c net_sockinfo, BSD's
    // getsockname, getpeername, SO_TYPE and SO_ERROR): args[1] 0 its own
    // {ip, port} into args[2], 1 its peer's (-1: none), 2 its kind, 3 what
    // a connect has come to so far
    SYS_SOCKINFO = 270,
    // alarm and setitimer's ITIMER_REAL (sched.c sched_alarm): SIGALRM to
    // the task args[0] ms from now (0: none, -1: only asked), again every
    // args[1] ms; {ms left, every} it was before into args[2], if given
    SYS_ALARM = 271,
    // readlink: a symbolic link's target (vfs_readlink), or for
    // /proc/self/exe and /proc/N/exe their image's path (sys.c sys_exe),
    // into args[1], at most args[2] bytes, no 0 after; how many, or -1
    SYS_READLINK = 272,
    // fork: a copy of the caller, memory and all, at the same addresses
    // (sched.c sched_fork, mmu.c mmu_fork), which returns from the
    // function that executed the syscall with 0; the parent gets the
    // child's id, or -38 (ENOSYS: no MMU, or a vfork child's or a
    // thread's call), -12 (ENOMEM)
    SYS_FORK = 273,
    // SIGCHLD ignored, or SA_NOCLDWAIT (libc's sigaction): args[0] 1, the
    // caller's children that end are released then, no zombie left to
    // wait for (task_zombify); 0, they wait to be reaped again. Kept
    // across fork, not exec
    SYS_NOCLDWAIT = 274,
    // the working directory: the directory open as fd args[0] (fchdir:
    // Busybox's ftpd hands a child the directory to list as fd 3). 0, or -1
    SYS_FCHDIR = 275,
    // the task's root: the directory args[0] names becomes its "/", which
    // ".." does not climb above, for it and what it starts (chroot:
    // Busybox's ftpd jails a login in its folder). Its cwd stays. 0, or -1
    SYS_CHROOT = 276,
    // the machine's name (sys.c): args[0] 0 reads it into args[1], args[2]
    // bytes, and returns its length; 1 sets it to the args[2] bytes at
    // args[1] (1 to 64 printed characters, no blank); 2 takes
    // /etc/hostname again, unless a name was set (persist, once the root
    // archive is unpacked). -1: too long, no room, or no such one
    SYS_HOSTNAME = 277,
    // random bytes (sys.c rng_read, docs/c4ix-tls.md): args[1] of them,
    // at most GETRANDOM_MAX, into args[0]; how many it gave
    SYS_GETRANDOM = 278,
    // the date or the time since the start (sys.c sys_clock): args[0] 0
    // CLOCK_REALTIME, 1 CLOCK_MONOTONIC, into args[1] a word of seconds and
    // one of nanoseconds; -1 with no date (no world window). args[0] 2
    // sets the date from args[1]'s two words (clock_settime, date -s, sntp:
    // docs/c4ix-files.md, F2); 0, or -1. args[0] 3 sets the image's date
    // to args[1]'s first word (vfs.c vfs_setimgdate; vfsload at boot): once,
    // by root, at most a day past the date; 0, or -1
    SYS_CLOCK = 279,
    // A terminal's size, kept on a pipe as a tty keeps it (the desktop's
    // Terminal sets it on its pipes; ioctl TIOCGWINSZ reads it). args[0]
    // 0: the size on fd args[1], rows << 16 | columns, or -1 for none; 1:
    // set it to args[2] on fd args[1]'s pipe (0, or -1 for no pipe); 2:
    // SIGWINCH to task args[1] and the job it waits on, and that job's
    // (sched_winch_below): how many there were. On the console, 0 and 1
    // are its size, 25 rows of 80 until set (sys.c sys_conwinsz;
    // docs/c4ix-terminal.md)
    SYS_WINSZ = 280,
    // terminals and sessions (console.c, "terminals"; docs/c4ix-ssh.md):
    // args[0] a TTY_* operation, args[1] an fd (a pid for the session
    // ones), args[2] its argument.
    SYS_TTY = 281,
    // a task's command line (sys.c, sys_taskargs): task args[0]'s argv
    // joined by spaces, as it was spawned or exec'd, into args[1], at most
    // args[2] bytes with the 0; its length, or -1 for no such task. A task
    // with none (the kernel's, a vfork child) gives its name.
    SYS_TASKARGS = 282,
    // (283 is free.) Symbolic links (vfs.c; docs/c4ix-files.md): args[1], a path, made a
    // link to the text args[0]; 0, or -errno (EEXIST, ENOENT, ENOSPC ...)
    SYS_SYMLINK = 284,
    // SYS_STAT's record of the entry args[0] names, a link itself and not
    // what it names (lstat): the same words, ST_TYPE 4 for a link
    SYS_LSTAT = 285,
    // args[0] with every link, "." and ".." gone: the path from "/" of what
    // it names, into args[1], at most args[2] bytes with the 0; its length,
    // or -errno (ENOENT, ELOOP, ENOTDIR, ENAMETOOLONG, ERANGE)
    SYS_REALPATH = 286,
    // a file's times (vfs.c vfs_utime; docs/c4ix-files.md, F2): args[0] a
    // path, or an fd when args[2] has 1; args[1] four words, the access
    // time and how to take it, then the modification time and how: UT_SET
    // the seconds given, UT_NOW the date now, UT_OMIT left as it is;
    // args[2] 2 a symbolic link at the end not followed. 0, or -errno
    SYS_UTIME = 287,
    // modes and owners (F3, docs/c4ix-files.md; stored and said, not yet
    // enforced: plan-users' U). The task's umask: args[0] the new one (its
    // low 9 bits), or -1 to leave it; the old one
    SYS_UMASK = 288,
    // a file's owner and group: args[0] a path, or an fd where args[3] has
    // 1; args[1] the uid, args[2] the gid, -1 leaving one as it is; args[3]
    // 2 a symbolic link at the end not followed. 0, or -errno
    SYS_CHOWN = 289,
    // the path from the task's "/" of what fd args[0] is open on (F4: the
    // *at calls' directory, fstatvfs; vfs_vnpath) into args[1], at most
    // args[2] bytes with the 0: its length, or -errno (EBADF; ENOENT for a
    // pipe, a socket, or a file since removed)
    SYS_FDPATH = 290,
    // a FIFO made (F6, mkfifo and mknod): args[0] its path, args[1] its mode,
    // S_IFIFO (4096) and the permission bits (the umask taken off); any other
    // kind of node is EPERM (/dev is the kernel's). 0, or -errno
    SYS_MKNOD = 291,
    // who the task is (sys.c sys_cred, plan-users.md U1): args[0] a CR_*
    // operation. CR_ID: id args[1] (0 real, 1 effective, 2 saved user id,
    // 3-5 the same of the group); CR_GET: the six into args[1]; CR_SETRESUID,
    // CR_SETRESGID: the three at args[1] (-1 keeps one), root's for any
    // value, anyone else's for one of its own three; CR_GETGROUPS: its
    // supplementary groups into args[1], args[2] of room (0: only how many);
    // CR_SETGROUPS: args[2] of them from args[1], root only; CR_SEAT: whose
    // the seat is (U3: the display, the sound card), args[1] the user it is
    // given to, root only, or -1 to ask. -1 refused
    // (EPERM), -22 a bad argument (EINVAL). U starts at 300, leaving room for
    // plan-basics' calls (284-291)
    SYS_CRED = 300,
    // may the task get at a file (vfs.c vfs_access, plan-users.md U2):
    // args[0] a path, args[1] what it wants, ACC_R, ACC_W, ACC_X or-ed (0:
    // only that it is there), args[2] ACC_EFFECTIVE to ask as the effective
    // ids, not the real ones (access's, which a setuid program asks with).
    // 0, or -errno (EACCES, ENOENT ...)
    SYS_ACCESS = 301,
    // mmap and the calls that go with it (mmap.c, plan-mmap.md): args[0] an
    // MM_*, args[1] a record of six words, {addr, len, prot, flags, fd, off}
    // for MM_MAP, {addr, len, prot or flags or advice} for the rest, as
    // libc's mmap, munmap, mprotect, msync and madvise have them (Linux's
    // numbers). MM_MAP: the map's address, or -errno; the rest 0 or -errno
    SYS_MMAN = 302,
    // socketpair (vfs.c, "a socketpair"): SP_MAKE (op, int fds[2], flags):
    // two fds, each the other's peer, C4IX_O_NONBLOCK and C4IX_O_CLOEXEC as
    // pipe2 takes them, 0 or -1; SP_SHUT (op, fd): its write side shut, the
    // peer's reads at end of file, 0 or -1 (EBADF; a fd of no pair: ENOTSOCK
    // to libc); SP_IS (op, fd): 1 a pair's end, 2 one shut for writing, 0 not
    SYS_SOCKPAIR = 303,
    // a file grown to a size in two words, as SYS_LSEEK64 has one (the
    // descriptor, the two words' address): a disk's file to there with no
    // block written, a hole (plan-2gb A5: vm create's sparse images); a
    // size a word holds otherwise as SYS_FTRUNCATE. 0, or -1 (-27 EFBIG:
    // past a word in a file in RAM)
    SYS_FTRUNC64 = 304,
    // fd, first block, blocks: a disk's file's blocks there made where it
    // has none, inside its size, and NOT written -- what the disk had is
    // in them until the caller writes them (the hypervisor, a sparse
    // guest image's MB at a time: plan-2gb A5), so it is root's. How many
    // are there now, or -1, -28 (ENOSPC) when the disk is full
    SYS_FALLOC = 305,
    // fd, block, MAX: how many of a disk's file's blocks from BLOCK are a
    // hole, one after another (MAX at most; 0: BLOCK is there) -- a missing
    // indirect block's range at once, so vm maps a 200 GB sparse image in
    // a few calls, not one a block (plan-2gb A5). Root's, as SYS_FMAP; -1
    SYS_FHOLE = 306,
    // 1: the caller's task holds a shutdown back (sched_halt): it is sent
    // no SIGTERM, and the rest wait for it, 2 minutes at most -- vm's
    // helper, which stops its sparse disk's machine and puts what it holds
    // on the disk (plan-2gb A5). Root's. 0 or 1: is a shutdown under way
    SYS_HALTHOLD = 307,
    // fd of a file or directory on a disk, or -1 for every disk mounted;
    // MODE 0: its free blocks given back to a disk that takes discards
    // (fstrim; plan-trim: a sparse guest image shrinks on VM 0's disk), the
    // blocks sent; 1: blocks no longer given back as they are freed (fstrim
    // alone: tests), 2: given back again, as mounted. Root's. -1 where no
    // disk there takes discards
    SYS_FSTRIM = 308,
    // fd, first block, blocks: a disk's file's blocks there freed, a hole
    // now, its size as it was (vm's helper: what a sparse image's guest
    // gave back, plan-trim). Root's, as SYS_FALLOC. 0, or -1
    SYS_FPUNCH = 309,
    // signal args[0] ignored (SIG_IGN, as POSIX has it): args[1] 1 ignores
    // it, 0 does not, -1 only asks. The old state, 1 or 0, or -22 (EINVAL:
    // no such signal, or SIGKILL). An ignored signal is dropped as it is
    // sent (ck_kill), and stays ignored across fork, spawn and execve, as
    // a handler does not; setting a handler (C4IX_OP_SIGH: libc's
    // sigaction, sh's trap) ends it. libc's SIG_IGN, sh's trap '' SIG
    SYS_SIGIGN = 310,
    // (311: free; plan-trim had kept it for an hv call, which plan-spflush
    // made a record in the hv window instead)
    // path, first entry, buffer, its length: PATH's entries from number
    // INDEX, packed into BUF while they fit, each a byte of its kind (0 a
    // file, 1 a directory, 2 a symbolic link), its whole name (up to 255
    // bytes) and a 0 (vfs_direntries; plan-longnames M2). Their number, 0
    // past the end, or -errno: EACCES (no r on it), ENOENT, ENOTDIR, and
    // ENAMETOOLONG where BUF holds not even the next. SYS_READDIR's are
    // these, less the names that do not fit its 64 bytes
    SYS_READDIR2 = 312,
    SYS_TOP = 313          // one past the last: sched_trap's range check
};
enum { SP_MAKE = 0, SP_SHUT = 1, SP_IS = 2 };
enum { MM_MAP = 0, MM_UNMAP = 1, MM_PROTECT = 2, MM_SYNC = 3, MM_ADVISE = 4 };
enum { ACC_X = 1, ACC_W = 2, ACC_R = 4, ACC_EFFECTIVE = 512 };
enum { CR_ID = 0, CR_GET = 1, CR_SETRESUID = 2, CR_SETRESGID = 3, CR_GETGROUPS = 4, CR_SETGROUPS = 5, CR_SEAT = 6,
       CR_NGROUPS = 32 };
// SYS_TTY's operations. On an fd: whether it is a pty's slave (1) or
// master (2), 0 neither; its termios, TW_WORDS words at args[2] (TW_*), read
// or set; its size, rows << 16 | columns, read or set (SIGWINCH to its
// foreground group when it changes); the master's N (/dev/pts/N); the slave
// locked (args[2] 1) or not (unlockpt); TIOCSCTTY and TIOCNOTTY; its
// foreground group, read or set (tcsetpgrp); its session; its input
// (TCIFLUSH 0), output (1) or both (2) dropped. Sessions: setsid; setpgid
// (args[1] the task, 0 the caller; args[2] the group, 0 its own id); a
// task's group and session (args[1], 0 the caller). The console's keys
// (args[1] an fd on it): 1 raw at the host, which ESC _ T r, n or e ESC \
// asked for, 0 its lines; -1 not the console
enum { TTY_ISTTY = 0, TTY_GETATTR = 1, TTY_SETATTR = 2, TTY_GETWINSZ = 3, TTY_SETWINSZ = 4,
       TTY_PTN = 5, TTY_LOCK = 6, TTY_SCTTY = 7, TTY_NOTTY = 8, TTY_GETPGRP = 9, TTY_SETPGRP = 10,
       TTY_GETSID = 11, TTY_FLUSH = 12, TTY_SETSID = 13, TTY_SETPGID = 14, TTY_PGID = 15, TTY_SID = 16,
       TTY_CONRAW = 17 };
// termios as SYS_TTY passes it, a word each: libc's struct termios, its
// c_cc[32] last
enum { TW_IFLAG = 0, TW_OFLAG = 1, TW_CFLAG = 2, TW_LFLAG = 3, TW_ISPEED = 4, TW_OSPEED = 5,
       TW_CC = 6, TW_WORDS = 38 };
enum { GETRANDOM_MAX = 4096 };
int k_wall(int *ms);               // the date: seconds since 1970 UTC, 0 with none (sys.c)
int k_setwall(int s, int ms);      // ... set to S and MS (SYS_CLOCK 2: clock_settime, sntp)
int rng_read(char *buf, int len);  // LEN random bytes (sys.c): /dev/urandom, SYS_GETRANDOM
int rng_source();                  // 2 a cryptographic source, 1 a weak one, 0 none (/proc/random)
// SYS_POLL's events, Linux's numbers; POLL_MAX entries at most
enum { POLL_IN = 1, POLL_OUT = 4, POLL_ERR = 8, POLL_HUP = 16, POLL_NVAL = 32, POLL_MAX = 64 };
// Shutdown (sched.c): what the kernel task's end does once every task has
// gone, 0 the machine off, 1 restarted -- the kernel's exit code is then
// C4IX_EXIT_REBOOT, which c4pc restarts the PC for (docs/c4pc.md) -- and
// when it began (the machine's ms), 0 while it has not.
enum { C4IX_EXIT_REBOOT = 82 };
extern int sched_halt_how;
extern int sched_halting;
int sched_halt(int how, char *why);
// SYS_DISPLAY's operations, and TAKE's flag (include/display.h)
enum { DISP_TAKE = 0, DISP_STATE = 1, DISP_YIELD = 2, DISP_GIVE = 3, DISP_PIN = 4, DISP_PARKED = 5,
       DISP_RESUME = 6, DISP_INFO = 7, DISP_NOTE = 8,
       DISP_RECLAIM = 9, DISP_YIELDS = 1 };
// What SYS_STAT and SYS_FSTAT write, a word each, as many as the caller
// asks for: SYS_STAT's callers from before M7c ask for none, which is
// the first four.
enum {
    ST_TYPE = 0,           // 1 directory, 2 RAM file, 3 anything else, 4 a symbolic link (SYS_LSTAT's alone)
    ST_SIZE = 1, ST_PROG = 2, ST_MTIME = 3,
    ST_INO = 4,            // the vnode's number: two names of one file share it
    ST_NLINK = 5,          // its names (SYS_LINK)
    ST_MODE = 6,           // a disk's file's own (ext2), or chmod's; else made up: 0755 directories and programs, 0644 the rest
    ST_DEV = 7,            // 1 for the RAM filesystem, 2 for a host file, 0 for the console or a pipe,
                           // 3 for a directory whose entries are still the host's (vfs.c, vfs_lazydir),
                           // 4 for a file or directory on a disk (ext2.c)
    // the size whole, in two words of 32 bits, low then high: a disk's
    // file past 2 GB (C4IX_LFS); ask for ST_WORDS to have them
    ST_SIZE_LO = 8, ST_SIZE_HI = 9,
    // its times, in seconds since 1970 UTC (F2, docs/c4ix-files.md): the
    // last change to its bytes, the last read, the last change to it at
    // all (its name, mode, times); 0 where none is known (a host's file,
    // or a machine with no date). ST_MTIME is the order of changes still
    ST_WTIME = 10, ST_ATIME = 11, ST_CTIME = 12,
    // its owner and group (F3): a disk's inode's, all 32 bits; 0 (root) else
    ST_UID = 13, ST_GID = 14,
    ST_WORDS = 15
};
// SYS_OPEN's args[2] and SYS_MKDIR's args[1]: a mode for what is made,
// with this bit to say there is one (the task's umask taken off it); 0, as
// programs from before F3 pass, makes it as it was (a RAM file's mode made
// up by stat, a disk's 0644 or 0755)
enum { C4IX_MODE_GIVEN = 65536 };
// SYS_UTIME's words: how each time is taken
enum { UT_SET = 0, UT_NOW = 1, UT_OMIT = 2 };
// SYS_WAITPID: options, and the two words it writes (exit code, signal)
enum { C4IX_WNOHANG = 1 };
// taskinfo fills, in order: id, parent, state, privs, nsyscalls,
// ntraps, cycles, then the name packed into the remaining words.
// One task's worth of what utaskinfo reports: eight integers, then the
// name as TASK_NAME_MAX bytes. Sized generously and in WORDS, because
// how many words sixteen bytes is depends on the machine -- at 9 this
// was two words short on a 32-bit host and utaskinfo wrote past the
// caller's array.
// Past the name, at TI_CPU, the CPU running the task (-1 none), and at
// TI_NCPU how many the machine has (docs/c4ix-smp.md S4). At TI_UID and
// TI_EUID its real and effective user (plan-users.md U1).
enum { TASKINFO_WORDS = 24, TI_CPU = 20, TI_NCPU = 21, TI_UID = 22, TI_EUID = 23 };
// ... and at TI_BITS, past the name (16 bytes: words 12 to 19 are free at
// either word), the task's word: 32 for a 32-bit program on the 64-bit
// kernel (plan-compat32), else the machine's; an older kernel leaves it
// as the caller had it
enum { TI_BITS = 19 };
enum { FD_STDIN = 0, FD_STDOUT = 1, FD_STDERR = 2, FD_MAX = 64 };

int  sys_dispatch(int num, int *args);   // args[0]=first, args[1]=second...
// The running task parked on VN (a read's wait), POS for the vnode's
// readable test; 1 in a trap, which runs the syscall again when it wakes
int  sys_block(struct vnode *vn, int pos);
int  sys_nap(int ms);                    // ... asleep MS ms, and the syscall again
int  sys_write(int fd, char *buf, int len);
int  sys_read(int fd, char *buf, int len);
int  sys_open(char *path, int flags);
int  sys_open2(char *path, int flags, int mode);   // ... MODE for what O_CREAT makes (F3), -1 none
char *sys_exe(char *path);               // /proc/self/exe, /proc/N/exe: the image's path, else 0
int  task_mem(struct task *t);           // the bytes it holds (sched.c)
int  sys_close(int fd);
int  sys_dup(int fd);
int  sys_dup2(int oldfd, int newfd);
int  sys_pipe(int *fds);                 // fds[0] read end, fds[1] write end
int  sys_pipe2(int *fds, int flags);     // ... C4IX_O_NONBLOCK, C4IX_O_CLOEXEC (F4)
int  sys_taskinfo(int index, int *out);  // 1 if that slot exists
int  sys_chdir(char *path);
int  sys_mkdir(char *path);
int  sys_getcwd(char *buf, int len);
int  sys_readdir(char *path, int index, char *name);  // <0 end, else isdir
void sys_pmviolation(int op, int *sp, int *returnpc, int *a);
int  sys_waittask(struct task *t, int id);   // T waits for task ID: SYS_WAIT's, C4KE's CK_AWAIT_PID's
void sys_display_drop(int id);
void sys_display_freed(int lo, int hi);   // without the MMU: a put-away screen's ring there is gone
void sys_display_tick();               // each ms, while disp_armed (sched_tick): Alt+Tab
extern int disp_armed;

// Set when a syscall could not complete because the calling task had
// to block. The trap handler rewinds the saved pc by one word so the
// task re-executes the syscall opcode when it wakes -- the arguments
// are still on its stack, so the call simply happens again.
extern int sys_restart;
extern int task_init_env;     // boot is creating init: TERM=c4ix (task.c)

// ---- the VFS (vfs.c) ----
//
// The classic three layers, because they are what dup2 and pipes
// need: a VNODE is the thing (console, RAM file, host file, pipe);
// an open FILE description holds the flags and the seek position;
// an FD is an index in a per-task table pointing at a description.
// dup2 makes two fds share one description -- and therefore one
// position -- while two separate opens of the same file get
// independent positions. Spawned tasks inherit the table, which is
// what makes redirection work: set fd 1 up, spawn, restore.
// VN_LINK is a second name for a RAM file (SYS_LINK): an entry in a
// directory that holds no bytes, only the file it names. A path that
// ends at one resolves to its file; the file keeps its first name.
// VN_PROC is a read-only file whose bytes the kernel makes when it is
// read: /proc/uptime (vfs.c, vfs_proc).
enum {
    VN_CONSOLE = 1, VN_RAMFILE = 2, VN_HOSTFILE = 3, VN_PIPE = 4,
    VN_DIR = 5, VN_LINK = 6, VN_PROC = 7,
    VN_SOCK = 8,               // a socket (net.c): host is its slot there
    VN_NULL = 9,               // /dev/null: reads end at once, writes go nowhere
    VN_RANDOM = 10,            // /dev/urandom, /dev/random: the kernel's random bytes (sys.c rng_read); writes go nowhere
    // pseudo-terminals (console.c, "terminals"): /dev/ptmx, which makes a
    // pair when opened; a pair's master, which has no name; and its slave,
    // /dev/pts/N. host is the pair's N.
    VN_PTMX = 11, VN_PTM = 12, VN_PTS = 13,
    // a symbolic link: data and size its target, a path (vfs_symlink;
    // docs/c4ix-files.md). Walks follow it (vfs_walk3)
    VN_SYMLINK = 14,
    // /dev's others (F5, docs/c4ix-files.md): /dev/zero, reads zeros and
    // takes writes; /dev/full, reads zeros and refuses writes (ENOSPC);
    // /dev/stdin, /dev/stdout and /dev/stderr, the task's fd host (0, 1, 2)
    // opened again (sys.c sys_open, which does /dev/fd/N so too)
    VN_ZERO = 15, VN_FULL = 16, VN_FDREF = 17,
    // a named pipe (F6): a name in a directory, on the RAM or a disk; target
    // the pipe its opens share while any is open (vfs_fifo_open), whose own
    // target points back
    VN_FIFO = 18
};
// A name: up to VN_NAME_MAX - 1 bytes (255, ext2's and Linux's). A vnode
// keeps one that fits VN_SNAME bytes (its 0 too) in itself, and a longer
// one in a block of its own (vfs.c vn_setname; plan-longnames M1): the
// root archive's names are 15 bytes or fewer, nearly all, and none is
// past 51. SYS_READDIR's buffer is VN_OLDNAME bytes, as it always was
// (64): it numbers only the names that fit there. A path: up to PATH_MAX
// - 1 bytes (1023, plan-longnames M3), four levels of the longest names;
// a symbolic link's target too. The kernel's buffers of one are on the
// stack a call runs on -- a CPU's trap stack (MMU_KSTACK, 256 KB), the
// task's own without the MMU, the kernel task's (KMEM_STACK_BYTES, 64
// KB) -- two or three at most on any call's way.
enum { VN_NAME_MAX = 256, VN_SNAME = 32, VN_OLDNAME = 64, PATH_MAX = 1024 };
// open() flags. The low two bits match the host's O_RDONLY/WRONLY/
// RDWR so they can be passed straight through for host files.
enum {
    C4IX_O_RDONLY = 0, C4IX_O_WRONLY = 1, C4IX_O_RDWR = 2,
    C4IX_O_CREAT = 256, C4IX_O_TRUNC = 512,
    // Linux's value. A task that opens a host file non-blocking means
    // it, and sys_open has to pass the bit through: a read on a
    // blocking host fd calls the host read() directly (vfs.c) and
    // stops the WHOLE VM, not just the caller.
    C4IX_O_NONBLOCK = 2048,
    // every write lands at the end; and with O_CREAT, fail if it exists.
    // libc's values (libc.h), so its open() passes them straight through.
    C4IX_O_APPEND = 4096, C4IX_O_EXCL = 8192,
    // a terminal opened is not made the caller's controlling one (libc's too)
    C4IX_O_NOCTTY = 16384,
    // a symbolic link as the last path component is refused (ELOOP), as
    // Linux does; libc's value (libc.h O_NOFOLLOW). sys_open2 enforces it
    // in the VFS so the look and the open are one atomic step.
    C4IX_O_NOFOLLOW = 131072,
    // the fd made is closed at exec (F4: Linux's number; SYS_CLOEXEC's byte)
    C4IX_O_CLOEXEC = 524288
};

// File positions and sizes (docs/c4ix-lfs.md): 64 bits where C4IX_LFS is
// defined, the word where it is not. Where the word is 64 bits (the
// native c4m build) long long IS the word, and the Makefile defines it
// there for nothing; on a 32-bit build (libjs, c4pc) a long long is two
// words and a helper call an operation, so the default there is the
// word: files to 2 GB, and a disk's bigger one is 2 GB less a byte.
// C4IX_WORD8 says the word is 64 bits (b4ke's $(WORD), src/c4ix/BUILD.B4K;
// the Makefile's C4IX_CFLAGS): then it is on, as the Makefile has it, so
// that C4IX rebuilding itself on the 64-bit word makes the kernel make made
// (docs/c4pc-64.md). Where the compiler says its word is 64 bits
// (__c4_word__, c4lc's and c4sc's), C4IX_LFS means C4IX_WORD8 whether the
// build said so or not: else the C4OFF_* macros below would take a c4off
// for two ints, each 8 bytes (an open file's position read with the field
// after it: no /proc file was made, and c4si found no disk).
#if defined(C4IX_LFS) && !defined(C4IX_WORD8) && defined(__c4_word__)
#if __c4_word__ == 8
#define C4IX_WORD8 1
#endif
#endif
#ifdef C4IX_WORD8
#ifndef C4IX_LFS
#define C4IX_LFS 1
#endif
#endif
#ifdef C4IX_LFS
#define c4off long long
#else
#define c4off int
#endif
// a position as a word, where a word holds it: 2 GB less a byte at most
// on a 32-bit build (stat's ST_SIZE, a RAM file's size)
#define C4OFF_WORD(v) ((sizeof(int) == 4 && (v) > 0x7FFFFFFF) ? 0x7FFFFFFF : (int)(v))
// A position X (a variable or a field) that is 0 to 2^31 - 1, and its
// value as an int, read and set by its words: with C4IX_LFS on a 32-bit
// word a c4off is two, and each operation on one a call of c4lc's long
// long helpers -- a dozen in each read made 256-byte reads 47% slower
// (plan-2gb A2). Files and places under 2 GB, nearly all, go on in ints.
#if defined(C4IX_LFS) && !defined(C4IX_WORD8)
#define C4OFF_SMALL(x) (((int *)&(x))[1] == 0 && ((int *)&(x))[0] >= 0)
#define C4OFF_LO(x) (((int *)&(x))[0])
#define C4OFF_SETLO(x, v) (((int *)&(x))[0] = (v))
// X moved on by N (N >= 0): in its low word while it stays under 2 GB
#define C4OFF_ADD(x, n) do { if (C4OFF_SMALL(x) && C4OFF_LO(x) <= 0x7FFFFFFF - (n)) C4OFF_SETLO(x, C4OFF_LO(x) + (n)); else (x) = (x) + (n); } while (0)
#else
// a c4off is one word (the 64-bit word, or an int without C4IX_LFS): the
// plain operations, which cost nothing more
#ifdef C4IX_LFS
#define C4OFF_SMALL(x) ((x) >= 0 && (x) <= 0x7FFFFFFF)
#else
#define C4OFF_SMALL(x) ((x) >= 0)
#endif
#define C4OFF_LO(x) ((int)(x))
#define C4OFF_SETLO(x, v) ((x) = (v))
#define C4OFF_ADD(x, n) ((x) = (x) + (n))
#endif

struct vnode {
    int type;                  // VN_*
    int refs;                  // open descriptions pointing here
    char *data;                // RAMFILE/PIPE storage
    int size;                  // bytes of data valid
    c4off e2size;              // a disk's file's whole size (ext2): size is what a word holds of it
    int cap;                   // bytes allocated
    int rpos;                  // PIPE: where the next read starts (data a ring: vfs.c, "a pipe's bytes")
    int host;                  // HOSTFILE: the host descriptor
    int waiters;               // PIPE: the first task blocked reading it, or writing it (struct task *: sched_pipewake)
    int writers;               // descriptions still open for write (a PIPE's end of file)
    struct vnode *next;        // sibling in the parent directory
    struct vnode *child;        // VN_DIR: first entry
    struct vnode *parent;       // VN_DIR: enclosing directory
    char *name;                 // one component, not a path: SNAME, or a block (vn_setname)
    char sname[VN_SNAME];
    // A lazy RAM file (SYS_LAZYFILE): its bytes are still on the host,
    // under this name, and size is already right. Where the host reads a
    // span of a file (vfs_spans), a read or a load takes what it asks for
    // from there; a small file read is read in whole and kept, and so is
    // any file something writes to or wants in place (vfs_getdata).
    // Elsewhere the first use reads it in.
    // A directory with a hostname has entries on the host, under that
    // prefix, not yet made (vfs_lazydir).
    char *hostname;
    int lazy;
    // Its bytes are still the host's: lazy, or read in and not changed
    // since (vfs_touch ends it). The copy in RAM is then a cache, which
    // vfs_reclaim drops, least recently used first, when memory is short;
    // the file is lazy again. Not while it is open for writing (writers
    // counts those descriptions, for every kind of vnode), or held: a
    // caller has its bytes in place (vfs_getdata).
    int backed;
    int held;
    struct vnode *cnext;        // the cache: filled backed files, most recently used first
    struct vnode *cprev;
    int sig;                    // a lazy file's C4R signature, once looked at: 1 not a program, 2 a program
    // When it last changed, as a place in the order of changes rather
    // than a time (vfs_touch): b4ke compares two, nothing else does. A
    // file still on the host is 0, older than anything made here.
    int mtime;
    int ino;                    // its number, for stat: one per vnode, never reused
    // Links (SYS_LINK). A VN_LINK entry's target is its file, and lnext
    // the file's next link. A file's links is its first link and nlinks
    // how many it has, so stat's nlink is one more.
    struct vnode *target;
    struct vnode *links;
    struct vnode *lnext;
    int nlinks;
    // On a disk (ext2.c; docs/c4ix-ext2.md 3): its filesystem and inode.
    // A directory not yet listed from its entries (e2unlisted) is listed
    // when it is first looked in; a file is lazy until read, as a host's
    // is, and written back when its last writer closes it (e2dirty).
    struct e2fs *e2;
    int e2ino, e2unlisted, e2dirty;
    // A disk's file the disk gave more than one name when it was listed: in
    // vfs.c's index of them by inode (e2ix set, e2ixnext the next of its
    // chain), so its other names, listed later, are links to this vnode
    // (e2_dirlist) -- one vnode an inode, as one made by link() is
    int e2ix;
    struct vnode *e2ixnext;
    // Its mode's permission bits, with 4096 set where it has one of its
    // own (a disk's, or chmod's); 0: the default, which stat makes up
    int mode;
    int winsz;                  // PIPE: a terminal's size, rows << 16 | columns (SYS_WINSZ); 0 none
    // its times, seconds since 1970 UTC, 0 unknown (stat's ST_WTIME, ST_ATIME,
    // ST_CTIME): its bytes changed, it was read from the start, it changed at all
    int wsec, asec, csec;
    int uid, gid;               // its owner and group (F3; chown, a disk's inode's)
    int fifow;                  // a FIFO's pipe: a writer has opened it (its readers wait till then)
    int spair;                  // PIPE: one way of a socketpair (stat's S_IFSOCK)
    // /proc's per-process entries (F8, vfs.c "/proc/N"): what it is (PX_*),
    // with host the process's id (and rpos an fd/N's N); 0 anything else
    int procx;
    int mmaps;                  // shared maps of it (mmap.c): its reads and writes look at them
    int ranext;                 // a disk's file: where its last read ended (vfs.c's read-ahead), -1 none
    // A file whose last name went (unlink, a rename over it) while it was
    // open or held: nameless, read and written through its descriptors
    // as before, until the last of them closes (vn_release: POSIX's
    // unlink). On a disk its inode waits on the orphan list (ext2_orphan)
    int orphan;
};
enum { PX_PIDDIR = 1, PX_FDDIR = 2, PX_STAT = 3, PX_STATUS = 4, PX_CMDLINE = 5,
       PX_EXE = 6, PX_CWD = 7, PX_FD = 8, PX_SELF = 9, PX_MAPS = 10 };

struct file {
    struct vnode *vn;
    int flags;
    c4off pos;                 // seek position (shared across dup2): 64 bits with C4IX_LFS
    int refs;                  // fds pointing at this description
    // a socketpair's end (vfs.c, "a socketpair"): the pipe its writes go to,
    // its peer's vn, held as a writer holds it; vn is read as an O_RDONLY
    // description's is. 0 for anything else, and once SP_SHUT shuts it
    struct vnode *wvn;
};
// where F's writes go: a socketpair's other pipe, or what it is open on
#define F_WVN(f) ((f)->wvn ? (f)->wvn : (f)->vn)

void         vfs_init();
// Names are resolved a component at a time from CWD (or from the
// root when the path starts with '/'), which is what makes "." and
// ".." mean anything and what a flat namespace could never support.
#define VN_END(vn) (((vn)->lazy && (vn)->e2) ? (vn)->e2size : (c4off)(vn)->size)
struct vnode *vfs_lookup(char *path);
struct vnode *vfs_lookup2(char *path);   // ... a symbolic link at the end not followed
int          vfs_lookup_err(char *path); // why PATH names nothing (ENOENT, ELOOP, ENOTDIR ...); 0 if it does
struct vnode *vfs_ramfile(char *path);   // find or create the file
struct vnode *vfs_mkdir(char *path);
int          vfs_stat(char *path, int *out, int n);   // the first N ST_* words; -1 if no such path
void         vn_stat(struct vnode *vn, int *out, int n);   // the same, of an open file's vnode
void         vfs_touch(struct vnode *vn);        // it changed: give it the next mtime
int          vfs_link(char *path, char *newpath);   // a second name for a RAM file
int          vfs_truncate(struct vnode *vn, int len);  // a RAM file cut, or grown with zeros, to LEN
int          vfs_grow64(struct vnode *vn, c4off size); // a disk's file grown to SIZE, a hole (SYS_FTRUNC64)
int          vfs_falloc(struct vnode *vn, int first, int n);   // its blocks made, not written (SYS_FALLOC)
int          vfs_hole_run(struct vnode *vn, int lbn, int max); // its holes, what waits written first (SYS_FHOLE)
int          vfs_punch(struct vnode *vn, int first, int n);    // its blocks freed, a hole (SYS_FPUNCH)
int          vfs_fstrim(struct e2fs *fs, int mode);            // a disk's free blocks given back, 0 every disk's (SYS_FSTRIM)
int          vfs_wb_held(struct e2fs *fs);   // the blocks FS's write-behind runs keep back (balloc, ext2_room)
int          vfs_unlink(char *path);
// symbolic links: PATH made a link to TARGET; the target of the link PATH
// names; lstat; the path from "/" of what PATH names. -errno when they fail
int          vfs_symlink(char *target, char *path);
int          vfs_readlink(char *path, char *buf, int len);
int          vfs_lstat(char *path, int *out, int n);
int          vfs_realpath(char *path, char *buf, int len);
int          vfs_vnpath(struct vnode *vn, char *buf, int len);   // ... of VN (SYS_FDPATH)
// the times of the file PATH names, or VN's (SYS_UTIME: TV's four words).
// 0, or -errno
int          vfs_utime(struct vnode *vn, char *path, int *tv, int nofollow);
// The owner and group a task's new files get (F3): its effective ids,
// CRED(t)'s euid and egid (plan-users' U1); and its umask (task.c)
int task_fsuid(struct task *t);
int task_fsgid(struct task *t);
int task_umask(struct task *t);
// F3: a file made with MODE (the umask off already); a directory so; VN's
// mode (fchmod); the owner and group of VN or PATH (-1 leaves one): 0 or -errno
struct vnode *vfs_ramfile_mode(char *path, int mode);
// F6: a FIFO made at PATH with MODE's permission bits (0, or -errno); one
// opened by task T (an fd, -1, -6 ENXIO, or sys_nap's while a writer waits
// for a reader)
int          vfs_mkfifo(char *path, int mode);
// F7: a record lock (fcntl's: W five words) or flock's (OP) on F's file;
// what task T holds on VN let go (its close)
int          vfs_lock(struct task *t, struct file *f, int cmd, int *w);
int          vfs_flock(struct task *t, struct file *f, int op);
void         vfs_unlock_task(struct task *t, struct vnode *vn);
int          vfs_fifo_open(struct task *t, struct vnode *fv, int flags);
struct vnode *vfs_mkdir_mode(char *path, int mode);
int          vfs_chmod_vn(struct vnode *vn, int mode);
int          vfs_chown(struct vnode *vn, char *path, int uid, int gid, int nofollow);
// Permissions (plan-users.md U2, docs/c4ix-users.md): VN's twelve mode
// bits as stat says them; may the running task have WANT of VN (ACC_R,
// ACC_W, ACC_X), as its effective ids; may it change VN's times or mode
// (its owner, or root); PATH's access(2) with the real ids (ACC_EFFECTIVE
// in WANT: the effective), 0 or -errno; why the last walk failed (a VE_*,
// 13 EACCES where a directory could not be searched or written)
int          vn_perm(struct vnode *vn);
int          vfs_may(struct vnode *vn, int want);
extern int   vfs_kernel;   // set: the walk is the kernel's own, as root's
int          vfs_owns(struct vnode *vn);
int          vfs_access(char *path, int want);
int          vfs_procok(struct task *t);   // may the task see /proc/N's links of T (exe, cwd, fd/N: U3)
int          vfs_walkerr();
int          vfs_preaderr();   // why the last vfs_pread was -1: 12 no memory, 5 the disk or the host
// a disk mounted with nosuid (SYS_MOUNT's args[2] 2): its setuid and setgid
// bits do nothing at exec. 1 for FS's
int          vfs_nosuid(struct e2fs *fs);
// PATH's entry may be opened with FLAGS (SYS_OPEN's) by the running task: 0,
// or -13 (EACCES)
int          vfs_open_ok(struct vnode *vn, int flags);
// PATH moved to NEWPATH on its filesystem, what is there replaced; a NEWPATH
// with no '/' is a name in PATH's directory. 0, or -errno (EXDEV: another)
int          vfs_rename(char *path, char *newpath);
int          vfs_lazyfile(char *path, char *host, int size);
int          vfs_relazy(char *path, char *host, int stamp);
void         mmu_counts(int *c);   // /proc/meminfo's, ten: user frames, swap, the heap's biggest block (mmu.c)
int          mmu_room(int *run);   // ... the KB of addresses left in the caller's space, and of its longest run (mmu.c)
int          mmu_room(int *run);   // ... the KB of addresses left in the caller's space, and of its longest run (mmu.c)
int          vfs_fill(struct vnode *vn);         // read a lazy file's bytes in; 1 if it has them
int          vfs_pread(struct vnode *vn, char *buf, c4off pos, int len);   // a RAM file's bytes at POS, wherever they are
extern int   vfs_spans;                          // the host reads a span of a file: "NAME@OFF+LEN"
// Memory for the kernel: malloc, and when it has none, files' cached
// bytes dropped (vfs_reclaim) until it has. vfs_trim drops them while
// memory is short (7/8 of the heap in use, where the host says).
char        *vfs_malloc(int n);
int          vfs_reclaim(int want);              // the bytes it freed
extern struct vnode *vfs_ctail;
int          vfs_trim_slow();
#define vfs_trim() (vfs_ctail ? vfs_trim_slow() : 0)
extern int   vfs_ncached, vfs_cachedbytes, vfs_dropped;   // the cache, and files dropped from it
int          vfs_put(char *path, char *buf, int len);   // C4KE OP_VFS_PUT
struct vnode *vfs_klog();                                // /var/log/kernel, held by the kernel
int          vfs_logc(struct vnode *vn, int c, int max); // one byte on its end, up to MAX: 0 if it had no room
// C4KE OP_VFS_GET: the file's own bytes. HOLD, if not 0, gets the vnode,
// which keeps them until vfs_unhold; without, they are kept for good.
char        *vfs_getdata(char *path, int *plen, struct vnode **hold);
void         vfs_unhold(struct vnode *vn);
int          vfs_nfiles();                              // C4KE OP_VFS_COUNT: files in the cwd
char        *vfs_fname(int i);                          // C4KE OP_VFS_NAME
struct vnode *vfs_root();
struct vnode *vfs_cwd();
int          vfs_chdir(char *path);
int          vfs_chroot(char *path);                     // the task's "/" (SYS_CHROOT)
struct vnode *vfs_troot();                               // the task's "/": its chroot's, or the system's
int          vfs_isdir(struct vnode *vn);
// Directory listing, one entry at a time: index-based so userland
// gets a stable interface without seeing kernel pointers.
int          vfs_direntry(struct vnode *dir, int index, char *name, int *isdir, int max);
int          vfs_direntries(struct vnode *dir, int index, char *buf, int len);   // many, packed (SYS_READDIR2)
struct vnode *vfs_pipe();
// A pipe holds PIPE_CAP bytes at most, Linux's 64 KB; a write of PIPE_ATOM
// (PIPE_BUF) or fewer goes in whole. A writer waiting for room is blocked
// on the pipe with block_pos PIPE_WRITER (vfs.c, "a pipe's bytes")
enum { PIPE_CAP = 65536, PIPE_ATOM = 4096, PIPE_WRITER = -1 };
int          vfs_pipewrite(struct file *f, char *buf, int len, int over);   // bytes taken; 0 no room; -1 no reader
int          vfs_pipereaders(struct vnode *vn);       // has it a reader
int          vfs_piperoom(struct vnode *vn);          // bytes it has room for
int          vfs_pipeok(struct vnode *vn);            // a writer waiting goes on: PIPE_ATOM of room, or no reader
struct vnode *vn_hostfile(int host);
int          vfs_fmay(struct file *f, int wr);                       // was it opened to be read, or written
int          vfs_read(struct file *f, char *buf, int len);
int          vfs_write(struct file *f, char *buf, int len);
// a description of VN made, and one more reference to one, and one let go
// of, for what the kernel keeps open itself (a map's file: mmap.c). vfs_fclose
// is -1 where a disk's file it wrote could not be written back
struct file *vfs_fopen(struct vnode *vn, int flags);
void         vfs_fref(struct file *f);
int          vfs_fclose(struct file *f);
// A file on a disk (an ext2 one): its writes may go to the disk; and
// those writes' metadata not committed while this is set (sys.c's steps
// of one write but the last), then committed
int          vfs_on_disk(struct file *f);
// A file whose reads go to a device: a lazy one, still on a disk or a drive
int          vfs_from_device(struct file *f);
// ... a disk's file still on the disk, too big to be kept once read: its
// next run read into a kernel buffer, or started there (ext2_aread: *SLOT)
int          vfs_aread_ok(struct file *f);
int          vfs_aread(struct file *f, char *buf, int len, int *slot);
// a task's chain of steps (sys.c) let go of: its commands waited for
void         sys_steps_end(struct task *t);
extern int   vfs_nocommit;
void         vfs_commit_file(struct file *f);
int          vfs_readable(struct vnode *vn, int pos);  // 1 = read won't block
int          vfs_pollev(struct file *f);   // POLL_* true of it (SYS_POLL)
void         vfs_dump(char *name);       // kernel-side: print a RAM file
int          vfs_size(char *name);       // bytes stored, -1 if absent

struct file *fd_get(struct task *t, int fd);
int          fd_install(struct task *t, struct file *f);
int          fd_open_vnode(struct task *t, struct vnode *vn, int flags);
int          vfs_sockpair(struct task *t, int *fds, int flags);   // SP_MAKE: 0, or -1
int          vfs_sockshut(struct file *f);                        // SP_SHUT: 0, or -1 for no pair's end
int          fd_room(struct task *t);    // 1: an fd free
int          fd_open_sock(struct task *t, int s, int flags);   // -23 ENFILE, -24 EMFILE: S not closed
int          fd_close(struct task *t, int fd);
int          fd_dup2(struct task *t, int oldfd, int newfd);
int          fd_give(struct task *from, int oldfd, struct task *to, int newfd);
void         fd_init_console(struct task *t);
void         fd_clone(struct task *dst, struct task *src);
void         fd_clone_all(struct task *dst, struct task *src);   // vfork: close-on-exec fds too
void         fd_closeall(struct task *t);
void         fd_close_on_exec(struct task *t);

int   host_detect();
int   host_info();
int   task_info();   // host_info() as a task sees it: plus C4I_TRAPH
int   host_has(int bit);
void  hostname_boot();   // sys.c: the machine's name, once / is there
void  hostname_changed(); // ... asked again if it is the hypervisor's (net.c: vm rename)

// ---- disks (docs/c4ix-ext2.md) ----
// The block devices: libjs/blk.js and c4pc's, the window at 0x540 (blk.c)
enum { C4IX_I_BLK = 0x200000 };
// ---- the network (net.c, docs/c4pc-network.md): c4pc's c4net card ----
// the PC's processor has long mode (c4pc's C4I_LM): /proc/cpuinfo's "lm"
enum { C4IX_I_LM = 0x8000000 };
enum { C4IX_I_NET = 0x1000000, NET_AGAIN = -3, NET_TIMEDOUT = -2, NET_REFUSED = -4, NET_INPROGRESS = -5, NET_RESET = -6 };
extern int net_up;
extern int net_ms;
extern int net_tcp;                    // TCP sockets in use: net_tick runs for their timers
void net_init();
void net_tick(int now);                // each ms, from the scheduler's trap
int  net_socket(int kind);             // a slot, or -1
void net_close(int s);
int  net_readable(int s);
int  net_bind(int s, int port, int ip);
int  net_sendto(int s, int *w);
int  net_recvfrom(int s, int *w);      // NET_AGAIN: none yet
int  net_read(int s, char *buf, int len);
int  net_write(int s, char *buf, int len);   // TCP: NET_AGAIN while the send ring is full
int  net_avail(int s);
int  net_pollev(int s);                // POLL_* true of it: SYS_POLL
int  net_room(int s);                  // TCP: bytes its send ring has room for
int  net_connect(int s, int ip, int port);   // NET_AGAIN while the handshake goes on
int  net_listen(int s, int backlog);
int  net_accept(int s, int *w);              // a slot; NET_AGAIN none yet
void net_requeue(int l, int s);              // an accepted S with no fd: back on L's queue
int  net_shutdown(int s);
int  net_sockinfo(int s, int op, int *out);  // SYS_SOCKINFO
int  net_ctl(int op, int a, int b);
void sched_netgen();                   // a socket's state changed: SYS_EVWAIT's pipes looked at again
struct vnode *vfs_socket(int s);
// A device: a disk (0 to 7: hd0 ... hd7) or a partition of one (8 + 4 * D
// + P - 1: hdDpP, its MBR's primary P), numbered from its own first sector
int  blk_count();                     // the disks
int  blk_valid(int dev);
int  blk_disk(int dev);               // the disk it is, or is on; -1 if none
int  blk_part(int disk, int p);       // partition P (1 to 4) of DISK's number
int  blk_sectors(int dev);
int  blk_start(int dev);              // a partition's first sector on its disk
int  blk_type(int dev);               // a partition's MBR type
int  blk_flags(int dev);              // 1 read-only, 2 removable
int  blk_read(int dev, int lba, int n, char *buf);    // 0, or -1
int  blk_write(int dev, int lba, int n, char *buf);
int  blk_flush(int dev);
int  blk_can_discard(int dev);        // 1: its disk takes discards (c4pc's BLK_F_DISCARD: plan-trim)
int  blk_discard(int dev, int lba, int n);   // N sectors at LBA no longer needed: 0 (nothing sent where it cannot), or -1
int  blk_user(int dev, int lba, int count, char *buf, int write);   // SYS_BLKIO
// Commands that do not wait (c4pc): whether the machine has them; one
// started in a slot for the running task (it holding at most MAX): the
// slot, or -1 (then do it the plain way); a slot's: 0 busy, 1 done, -1
// failed, the slot freed when it is not busy (WAIT: until then); and task
// T's: the done ones freed, how many are busy still
int  blk_async();
int  blk_astart(int dev, int lba, int n, char *buf, int write, int max);
int  blk_run(int dev);                // the sectors one command may move there: 256, or 2048 (1 MB)
int  blk_adone(int slot, int wait);
int  blk_aheld(int t, int wait, int *failed);
char *blk_name(int dev, char *out);   // hd0, hd0p1
char *blk_nm(int dev);                // ... in a buffer of its own
// /proc/diskstats' text into P, BLK_STAT_MAX bytes at most: a disk a line,
// "hd0 READS SECTORS WRITES SECTORS", the commands each way since boot
enum { BLK_STAT_MAX = 8 * 100 + 200 };
int  blk_stat_text(char *p);
int  blk_parse(char *name);           // hd0, hd0p1: the number, or -1
void blk_banner();
int  blk_model(int disk, char *out, int max);   // what DISK is (c4pc's BLK_CMD 9): its length, -1 none
// ext2, on one (ext2.c). Inodes by number; names one component
struct e2fs;
struct e2fs *ext2_mount(int dev, int ro);
int  ext2_umount(struct e2fs *fs);
int  ext2_sync(struct e2fs *fs);
int  ext2_commit(struct e2fs *fs);    // the superblock, where its counts changed; within 250 ms (plan-editors-speed)
int  ext2_commit_now(struct e2fs *fs); // ... at once
void ext2_commit_owed();               // the commits that wait, made
extern int ext2_commit_due;            // the ms by which a commit that waits is made; 0 none
void vfs_e2_tick();                    // ... made now (sched.c's idle loop, each syscall)
int  ext2_mkfs(int dev, int bsize, char *label);
int  ext2_read(struct e2fs *fs, int ino, char *buf, c4off pos, int len);
int  ext2_read32(struct e2fs *fs, int ino, char *buf, int pos, int len);   // the same at a place under 2 GB, in ints
// the next run of the file's at POS (to 128 KB) into the kernel's BUF, or
// started there as a command that does not wait (*SLOT, else -1): the count
int ext2_aread(struct e2fs *fs, int ino, char *buf, c4off pos, int len, int *slot);
extern int ext2_awrite;      // ext2_pwrite's runs as commands that do not wait (a write's steps)
c4off ext2_size(struct e2fs *fs, int ino);   // a file's whole size: past 4 GB with C4IX_LFS
int  ext2_pwrite(struct e2fs *fs, int ino, char *buf, c4off pos, int len);   // LEN bytes at POS, on the disk
int  ext2_write(struct e2fs *fs, int ino, char *buf, int len);      // the whole file
void vfs_e2_wrote(struct e2fs *fs, int ino);   // ext2 writes INO's bytes: vfs.c's read-ahead windows of it go
int  ext2_room(struct e2fs *fs, int ino, int bytes);   // 1 if the disk has the blocks for INO to be BYTES long
int  ext2_grow(struct e2fs *fs, int ino, c4off size);   // its size made SIZE where more, no block written
int  ext2_falloc(struct e2fs *fs, int ino, int lbn, int n);   // blocks LBN.. made, not written: how many, -28 full
int  ext2_hole_run(struct e2fs *fs, int ino, int lbn, int max);   // how many from LBN are a hole (SYS_FHOLE)
int  ext2_trim(struct e2fs *fs);      // every free block given back to a disk that takes discards (SYS_FSTRIM): blocks, or -1
int  ext2_trim_online(struct e2fs *fs, int on);
int  ext2_punch(struct e2fs *fs, int ino, int lbn, int n);   // blocks LBN.. freed, a hole (SYS_FPUNCH)   // blocks given back as freed (1, as mounted) or only by fstrim (0)
int  ext2_dir_next(struct e2fs *fs, int dir, int *pos, char *name, int *ino, int *isdir);
int  ext2_lookup(struct e2fs *fs, int dir, char *name);
int  ext2_create(struct e2fs *fs, int dir, char *name, int mode);
int  ext2_mkdir(struct e2fs *fs, int dir, char *name, int mode);
int  ext2_unlink(struct e2fs *fs, int dir, char *name);
int  ext2_link(struct e2fs *fs, int dir, char *name, int ino);
int  ext2_symlink(struct e2fs *fs, int dir, char *name, char *target, int len);   // its inode, or 0
int  ext2_mkfifo(struct e2fs *fs, int dir, char *name, int mode);                   // ... and so a FIFO (F6)
int  ext2_rename(struct e2fs *fs, int olddir, char *oldname, int newdir, char *newname);
int  ext2_rename2(struct e2fs *fs, int olddir, char *oldname, int newdir, char *newname, int keep);
int  ext2_orphan(struct e2fs *fs, int dir, char *name);
void ext2_orphan_drop(struct e2fs *fs, int ino);
int  ext2_chmod(struct e2fs *fs, int ino, int mode);
int  ext2_stat(struct e2fs *fs, int ino, int *out);   // mode, size, links, uid, gid, mtime, atime, ctime
int  ext2_utime(struct e2fs *fs, int ino, int atime, int mtime);   // -1 leaves one as it is
int  ext2_chown(struct e2fs *fs, int ino, int uid, int gid);       // ... and so does this
void ext2_statfs(struct e2fs *fs, int *out);          // block size, blocks, free, inodes, free, read-only
char *ext2_label(struct e2fs *fs);
int  ext2_dev(struct e2fs *fs);
int  ext2_fmap(struct e2fs *fs, int ino, int lbn, int *spb);   // the fs block of a file's LBNth, 0 a hole
int  ext2_fmap_run(struct e2fs *fs, int ino, int lbn, int max, int *spb, int *run);   // ... and *RUN: how many from it lie in a row
int  ext2_ro(struct e2fs *fs);
// the VFS's side (vfs.c)
int  vfs_mount(int dev, char *path, int ro);
int  vfs_mount_sub(int dev, char *sub, char *path, int ro);   // SUB, a directory on DEV, at PATH
// / on a disk (init --root): DEV's ext2 behind the root directory, the
// RAM's /proc and /tmp kept in front; vfs_rootdev the device, else -1
int  vfs_mount_root(int dev);
extern int vfs_rootdev;
int  vfs_umount(char *path);
int  vfs_statfs(char *path, int *out);    // ext2_statfs's, and the device; -1 if not on a disk
int  vfs_sync();
extern int vfs_wb_due;         // the ms by which writes held back (vfs.c's write-behind) must be on the disk; 0 none
void vfs_wb_tick();            // ... written now, and committed
void vfs_keep_big(struct vnode *vn, int max);  // a disk's file up to MAX kept in RAM while there is room (plan-editors-speed)
void vfs_umount_all();                 // at shutdown: every disk written and marked clean
int  vfs_chmod(char *path, int mode);
char *host_name();
char *host_program();  // the program that is the machine: "c4pc 1.1.0", "libjs"; 0 under native c4m (host.c)

// ---- console (console.c) ----
// All kernel output goes through here; the only opcode used is PUTC,
// which every host implements. kprintf lines are atomic: the body
// runs inside sched_lock, so preemption never interleaves them.
void con_init();
void con_wake();           // let the next poll reach the host again
int con_poll();            // 1 if a console read would not block
int con_read(char *buf, int len);
int kputc(int c);
void con_logopen();        // /var/log/kernel exists now: the console is logged to it
void con_booted();         // boot is over: tasks' console output is no longer logged
void con_write_task(char *buf, int len);  // a task's bytes to the console
void con_task_gone(int id);   // task id has died: the raw keys it asked for go back
int  con_intr_key(int id, int reading);    // a Ctrl-C as a key, for task id's line editor (ESC _ T e); 1 if it took it
void con_intr_echo();         // a Ctrl-C that interrupts a job, shown: ^C and a new line
// Pseudo-terminals (console.c, "terminals"; docs/c4ix-ssh.md)
int  tty_openpt(struct task *t, int flags);              // /dev/ptmx: a pair, the master's fd
int  tty_openslave(struct task *t, struct vnode *vn, int flags);   // /dev/pts/N
struct vnode *tty_cttyvn(struct task *t);               // /dev/tty: its controlling terminal, or 0
void tty_closed(struct vnode *vn);                       // a side's last description gone (vn_release)
int  tty_write(struct vnode *vn, char *buf, int len);    // vfs_write's: in through the discipline, or out
int  tty_take(struct vnode *vn, char *buf, int len);     // vfs_read's, once it would not wait
int  tty_readable(struct vnode *vn, int pos);            // POS a VTIME deadline, 0 none
int  tty_sysread(struct task *t, int fd, char *buf, int len);   // SYS_READ's: waits as VMIN and VTIME say
int  tty_room(struct vnode *vn);                         // a write would not wait
int  tty_pollev(struct file *f);
int  tty_avail(struct vnode *vn);                        // SYS_AVAIL's
int  tty_sys(struct task *t, int op, int a, int b);      // SYS_TTY
int  tty_killpg(int g, int sig);                         // kill(-G, SIG)
int  tty_sigsession(int sid, int sig);
void tty_task_gone(struct task *t);                      // it is dying (task_zombify)
int kputs(char *s);
int kprintf(char *fmt, ...);
// a task's printf (sys.c's sys_vprintf), with the formatter kprintf has:
// FLEN bytes of FMT, ARGC words of ARGV, out to FD
int kformat_fd(int fd, char *fmt, int flen, int *argv, int argc);
// The kernel log (console.c): every line the kernel says, stamped with
// the machine's time, in a ring that dmesg reads through /proc/kmsg.
// klog's lines go there, and to the console too while the boot goes on
// libjs (klog_boot: the page and cli.js, as Linux's boot does; -q keeps
// them in the log) and always when the kernel was booted with -v
// (klog_verbose); kprintf's go to both.
int klog(char *fmt, ...);
extern int klog_verbose;
extern int klog_boot;
extern int klog_cpms;          // cycles in a machine millisecond, once klog_calibrate has measured
int klog_calibrate();
extern int klog_cal_windows;   // the windows it measured, the fastest kept
extern int klog_cal_steady;    // ... and whether its three fastest agreed
extern int klog_cal_read_ns;   // ... and what a read of the clock cost, in ns
int klog_copy(char *dst);      // the log into DST, KLOG_MAX bytes at least; its length
enum { KLOG_MAX = 65536 };
int con_is_booting();          // init has not started the shell yet
extern int vfs_nlazy, vfs_lazybytes;   // what the boot left on the host (SYS_LAZYFILE)
extern int vfs_imgdate;                // the image's date: stat's for a file with no time of its own
int vfs_setimgdate(int euid, int s);   // ... set (SYS_CLOCK 3): once, by root; 0, or -1
void boot_report();            // the machine, into the kernel log (boot.c)
void boot_done();              // the boot is over: how long it took (boot.c)
extern int boot_lastid;        // the last task the boot made: its tasks' exits are logged

// ---- varargs (va.c) ----
// The stock stdarg.h keeps its va area in per-unit statics. Statics
// never merge across objects, so a cross-module variadic call would
// push on the caller's counter and pop the callee's. C4IX therefore
// owns ONE va area, in va.c, reached through extern functions.
#define va_list int *
#define va_arg(AP, TYPE)   (AP = AP + 1, *((TYPE *) (AP - 1)))
#define va_start(AP, LAST) (AP = *(&LAST - 1), va_arg(AP, int))
#define va_end(AP)         (AP = AP - 1, __c4ix_va_adj(1 + va_arg(AP, int)))
int *__c4cc_make_va(int count);  // compiler-inserted at variadic call sites
void __c4ix_va_adj(int n);

// ---- SL4B (sl4b.c) ----
// Slab allocator for fixed-size kernel objects: caches hand out
// objects from malloc'd slabs, frees thread back onto a freelist.
enum { SL4B_NAME_MAX = 16 };

struct sl4b_slab {
    struct sl4b_slab *next;
    // (only while sl4b_tidy has them: its free objects, and which)
    int nfree;
    int free[2];
};

struct sl4b_cache {
    int objsize;               // bytes, rounded up to words
    int perslab;               // objects added per slab grow
    struct sl4b_slab *slabs;
    int *freelist;             // threaded through the free objects
    int nallocs;
    int nfrees;
    int nslabs;
    int nspilled;              // ... of them out of the arena, the heap's: what sl4b_tidy can give back
    int moves;                 // a live object may be copied elsewhere (sl4b_tidy, and it is the MMU's region records)
    struct sl4b_cache *next;   // all-caches list, for sl4b_stats
    char name[SL4B_NAME_MAX];
};

struct sl4b_cache *sl4b_cache_create(char *name, int objsize, int perslab);
char *sl4b_alloc(struct sl4b_cache *c);
void  sl4b_free(struct sl4b_cache *c, char *obj);
void  sl4b_stats();
int   sl4b_tidy();             // slabs out of the arena given back, what is in them moved first: 1 if there is more to do
int   sl4b_spilled();          // slabs out of the arena now

// ---- the kernel arena (sl4b.c) ----
// What the kernel keeps for as long as it runs -- the slabs and their
// caches, the kernel task's and the idle tasks' stacks, the shared
// libraries' books -- is carved from one block taken at boot, before
// anything a program could have: on libjs, the heap's lowest addresses,
// directly after the kernel image. A program that writes past the end of
// its block runs upwards, into other programs' memory and then the boot
// stack's guard, and never into a task struct or an idle task's frames.
// Nothing carved is given back (kmem_free leaves it be). Past the end,
// kmem_alloc takes from the heap and counts it (kmem_spills).
// KMEM_STACK_BYTES: the kernel task's stack, and each idle task's.
// KMEM_SLAB_BYTES: room for slabs and books, a few times what the desktop uses.
enum { KMEM_STACK_BYTES = 65536, KMEM_SLAB_BYTES = 524288 };
extern int kmem_base, kmem_end, kmem_brk, kmem_spills;
void  kmem_init(int ncpu);
char *kmem_alloc(int bytes);
void  kmem_free(char *p);

// ---- tasks (task.c) ----
// Tasks live on a malloc'd singly linked list -- no fixed table.
// Structs come from an SL4B cache, stacks from malloc (256KB each on a
// 32-bit host).
// task_next() wraps from the tail back to the head: that round-robin
// walk is the loop the scheduler context-switches along.
enum { TASK_NAME_MAX = 16 };
// 256KB on a 32-bit host, C4KE's TASK_STACK_SIZE: C4IX runs C4KE's
// programs. c4sc compiling the larger kernel modules overran 64KB under
// C4KE first (docs/task-memory.md) and then here, where it wrote over
// the heap and took every task down. That was a c4lc bug, g:resolvecode
// recursing once per instruction (29cbac9); c4sc now needs 11KB at most.
// The lowest C4IX_STACK_GUARD words are poison (sched_forge), checked
// at every switch, so an overrun now kills the task that did it.
enum { C4IX_STACK_WORDS = 65536, C4IX_STACK_GUARD = 64, C4IX_STACK_POISON = 0x57415348 };
// A bigger stack for one spawn: SYS_STACK sets it per spawning task (b4ke's
// $(STACK)), and sys.c hands it to sched_forge through this, for one call.
// Up to C4IX_STACK_MAX bytes.
enum { C4IX_STACK_MAX = 16777216 };
extern int sched_next_stack_words;
// TS_WAITING = blocked on another task (wait); TS_BLOCKED = blocked
// on a vnode (an empty pipe); TS_SLEEPING = blocked on the clock.
// All three are woken by the scheduler when their condition clears.
// TS_VFORK = a vfork parent, parked until its child (wait_for) execs or
// exits, because until then the child is using its memory.
enum {
    TS_READY = 1, TS_RUNNING = 2, TS_ZOMBIE = 3,
    TS_WAITING = 4, TS_BLOCKED = 5, TS_SLEEPING = 6, TS_VFORK = 7
};
// Privilege level. PRIV_USER tasks resume in c4m's protected mode:
// host syscall opcodes trap to the kernel instead of executing, so
// all their IO goes through sys.c whether they ask nicely (libc4ix
// syscalls) or not (a raw printf gets emulated onto the fd layer).
// Plain c4 has no protected mode; everything runs PRIV_KERNEL there
// and the boundary is a convention rather than an enforcement.
enum { PRIV_KERNEL = 0, PRIV_USER = 1 };
// How a suspended task's context is saved (sched.c):
//   SV_NONE   running, or the adopted boot context (nothing saved)
//   SV_FRAME  a (frame, saved_bp, saved_pc) triple for the LEV path;
//             fresh tasks are forged in this form
//   SV_REGS   full (a, bp, sp, pc) captured by the c4m trap handler
enum { SV_NONE = 0, SV_FRAME = 1, SV_REGS = 2 };

struct task {
    int  id;
    int  state;                // TS_*
    int  entry;                // function address, called via a variable
    int  exitcode;
    struct task *next;         // list order = creation order
    int  sv;                   // SV_*
    int  sv_a;                 // SV_REGS: a
    int  sv_bp;                // SV_REGS: bp    SV_FRAME: saved bp value
    int  sv_sp;                // SV_REGS: sp    SV_FRAME: frame address
    int  sv_pc;                // SV_REGS: pc    SV_FRAME: saved pc value
    int  stack;                // malloc'd stack base, 0 for the kernel task
    int  stack_words;          // its size, C4IX_STACK_WORDS unless SYS_STACK asked
    int  img_bytes;            // what its image took to load: code, data, lists, library data
    int  spawn_stack;          // SYS_STACK: bytes for the tasks this one spawns, 0 default
    int  img_code;             // loaded .c4r segments to free on reap,
    int  img_data;             //   0 for kernel-code tasks
    int  img_cons;             // int * : constructors this task must run
    int  img_ncons;            //   before main, in its OWN context
    int  img_des;              // int * : destructors, run in reverse
    int  img_ndes;             //   after main returns
    int  img_libs;             // int * : shared libraries' code, data and slot, in threes
    int  img_nlibs;            //   (loader.c), freed with the task
    int  privs;                // PRIV_*
    int  nsyscalls;            // syscalls serviced, for the X2 report
    int  wait_for;             // TS_WAITING: the task id being waited on
    int  wait_result;          // exit code delivered when the wait completes
    struct vnode *block_vn;    // TS_BLOCKED: the vnode being waited on
    int  block_pos;            // position the blocked read wants data past
    int  fds[FD_MAX];          // struct file *, 0 where the fd is closed
    char fdcloexec[FD_MAX];    // 1: this fd is not inherited on spawn (SYS_CLOEXEC); a byte
                               //   each, so 64 fds cost a task 576 bytes, not 1024
    struct vnode *cwd;         // working directory, inherited on spawn
    struct vnode *root;        // its "/" (chroot), inherited as cwd is; 0: the system's
    // its umask (SYS_UMASK, F3) XOR 022: 0, a new task's with no parent's,
    // is 022; inherited as cwd is, kept across exec (task_umask)
    int  umaskx;
    int  lockdepth;            // preemption-mask depth, saved across switches
    int  parent;               // task id that spawned this one
    // Cycles (sched.c, "accounting"): what the task ran itself, outside
    // the trap handler, and what the handler spent on its behalf -- its
    // syscalls, preemption ticks and switches, which System Monitor shows
    // as System. 64 bits, since one C4IX build passes 2^31 several times
    // over. A trap adds into the int accumulators, and they are folded
    // into the totals before they could overflow and whenever the
    // totals are read, so the hot path does no long long arithmetic.
    long long ucycles;
    long long kcycles;
    int  uacc;                 // not yet in ucycles
    int  kacc;                 // not yet in kcycles
    int  ntraps;               // traps taken on its behalf
    // SYS_EVWAIT: what besides the clock ends this task's sleep -- 1, an
    // event in the GUI ring at ev_ring; 2, data or end of file on a pipe
    // it reads (sched_events); 4, what it polls for (SYS_POLL: sys.c's
    // table, sys_pollready)
    int  ev_wait;
    int  ev_ring;
    // The queue it is on (sched.c), which says where its state says it should be
    struct task *qnext;
    struct task *qprev;
    int  q;
    // C4KE compatibility state (c4ke.c). Zero for every task that
    // never uses it -- sl4b_alloc memsets, so this costs nothing to
    // carry and nothing to initialise.
    int  ck_sigh;              // int * : CK_SIG_MAX triples, 0 = never used
    int  ck_sigpend;           // pending signal count, so the fast path is one test
    int  ck_spare;             // was ck_excl, C4KE's exclusive section (c4ke.c: nothing now); kept, the task's size in x5-c4m.txt
    int  ck_wake;              // TS_SLEEPING: __time() value to wake at
    int  al_at;                // SYS_ALARM: __time() value of its SIGALRM, 0 none (sched_alarm)
    int  al_every;             // ... and again every so many ms after, 0 once
    int  exe;                  // char *: its image's absolute path, the kernel's (sys_abspath), 0 a vfork child's or a thread's
    int  cmdline;              // char *: its argv joined by spaces, the kernel's (task_set_cmdline), 0 none (SYS_TASKARGS)
    int  born;                 // __time() when it was made
    int  argv_vec;             // char ** owned by this task, 0 if not owned
    int  argv_data;            // char *  backing store for the above
    int  ublocks;              // int * : its SYS_SBRK / malloc blocks (task_ualloc), freed with it
    int  umaps;                // struct umap * : its maps (mmap.c), a root task's: a thread's are its leader's
    // The environment SYS_EXECVE gave it, "NAME=VALUE" strings ending in
    // 0, the kernel's copy (SYS_ENVIRON); a spawned child gets a copy.
    int  env_vec;
    int  env_data;
    // vfork (sched_vfork). A child's vfparent is the parent whose image,
    // library data and heap it borrows until it execs or exits: its
    // img_libs are the parent's, and nothing of them is its to free.
    struct task *vfparent;
    int  wait_posix;           // TS_WAITING in SYS_WAITPID: woken to run it again
    int  posix;                // has used vfork or waitpid: its zombies wait for it
    int  killsig;              // the signal that killed it, 0 if it exited
    // Processors (sched.c). oncpu is 1 + the CPU that may still be on its
    // stack: the one running it, or the one that switched it out until
    // that CPU has left the trap it did it in. Until then no other CPU
    // resumes it and nothing frees it. cpuidle is 1 + the CPU whose idle
    // task it is, 0 for every other task. cpumask is the CPUs it may
    // run on, bit k for CPU k, 0 for any (pin, SYS_AFFINITY); a child
    // starts with its parent's.
    int  oncpu;
    int  cpuidle;
    int  cpumask;
    // Priority (sched.c, "nice"): -10, most favoured, to 10, 0 for most.
    // woke is set when a sleep or a wait ends, and cleared when the task
    // next runs: only then may it preempt a less favoured one.
    int  nice;
    int  woke;
    // Under the MMU (mmu.c): the regions of memory it owns, the chunk its
    // small blocks are being cut from, and its slabs of each size
    int  urgns;
    int  uchunk;
    int  uslab[8];
    int  iopm;                 // what of page 0 it asked for (SYS_IOPERM)
    int  ckabi;                // has made a C4KE call: a C4KE program
    int  mmdir;                // its page directory: its address space (0 until it needs one)
    char name[TASK_NAME_MAX];
    // Load control (mmu.c, mmu_balance): held, it is not run while paging
    // is most of what the machine does -- the machine ms it was held, 0
    // if it is not; and when it was last let go
    int  held;
    int  letgo;
    int  tflags;               // TF_*: what is true of it, kept as it changes
    int  fdtop;                // one past the highest fd it has had: what a walk of fds needs see
    int  evgen;                // SYS_EVWAIT: sched_pipegen when its pipes were last looked at
    // A read or write of a disk's file served a step a trap (sys.c,
    // sys_steps): the bytes its steps have moved so far, and where the next
    // step's buffer starts (a call that is not that one's next step starts afresh)
    int  stepdone;
    int  stepnext;
    // ... a command of the disk's that failed among them (blk_aheld), and a
    // read's buffer (sys_rsteps: two runs of the file in flight at a time)
    int  stepfail;
    char *stepbuf;
    // Threads (task_thread): a leader's count of its threads not yet freed,
    // which keeps its memory (task_busy); a thread's word of its own for
    // libc (SYS_THREAD 4, loader_switch); and a thread ending alone
    // (its uthread_exit), not taking its group with it
    int  nthreads;
    int  tls;
    int  thread_alone;
    // plan-compat32: a 32-bit program on the 64-bit kernel, its words 4
    // bytes (its image's, loader.c mod_read32): user mode is the 32-bit
    // engine's (MMU_WMODE, mmu_switch), its calls are read in 4-byte words
    // (sys.c sys_dispatch32)
    int  w32;
    int  env32;                // ... and its environment's vector in 4-byte words, made when it asks (SYS_ENVIRON)
    // SYS_FUTEX: the word it waits on (wait_for FX_WAIT)
    int  fx_addr;
    // Its session and process group (console.c, "terminals"): its parent's
    // to start with; 0 none, which for the group is its own id
    int  sid;
    int  pgid;
    int  lkwait;               // the lock owner this task waits for (F7: vfs_lock's EDEADLK), 0 none
    // Who it is (sys.c sys_cred, plan-users.md U1): its real, effective and
    // saved user and group ids, and its supplementary groups. 0, root, with
    // root's group, for every task the kernel makes; a child's are its
    // parent's (task_credcopy), and exec keeps them. A thread's are its
    // leader's (CRED), as POSIX has one set of ids a process.
    int  ruid, euid, suid;
    int  rgid, egid, sgid;
    int  ngroups;
    int  groups[CR_NGROUPS];
    int  mmvs;                 // under the MMU, its space's books (mmu.c struct vspace): with mmdir
    int  mmload;               // ... the space what the kernel makes for a task is made in meanwhile (mmu_load_into)
};
// a task's wait_for while it waits on a futex: no task's id
enum { FX_WAIT = -1000 };
// ... and its ev_wait while that wait has a limit (asleep on the clock's queue, not the poll one)
enum { EV_FUTEX = 8 };
// the TLS slot (loader.c): the running task's tls, a word user mode reads
int loader_tls_slot();

// What the hot paths ask of a task, answered from one word, kept where the
// fields change (TF_SET, TF_CLR) instead of read field by field at each test.
// state is not in it: it changes at every switch, and costs a compare where it
// is wanted. TF_NOPAGE is for the two states it takes rarely.
enum {
    TF_USER = 1,               // privs is PRIV_USER
    TF_VFCHILD = 2,            // vfparent: a vfork child, in its parent's memory
    TF_GUI = 4,                // ev_ring: it has a window on the display
    TF_FAV = 8,                // nice < 0
    TF_SIG = 16,               // killsig or ck_sigpend: a signal to take
    TF_HELD = 32,              // held (mmu.c)
    TF_NOPAGE = 64,            // TS_ZOMBIE or TS_VFORK: its pages stay
    TF_PINNED = 128,           // cpumask: only some CPUs may run it
    TF_PINSOFT = 256,          // ... CPU 0 by default, not asked for: its children do not inherit it
    TF_PARKED = 512,           // a game Alt+Tab put in the background: not run (sys.c, "The display")
    TF_THREAD = 1024,          // a thread: vfparent is its group's leader, whose memory and descriptors it uses
    TF_NOCLDWAIT = 2048,       // SIGCHLD ignored (SYS_NOCLDWAIT): its children leave no zombies
    TF_LENT = 8192,            // memory of its own is lent to another task (SYS_MAPFROM)
    TF_HALTHOLD = 16384,       // holds a shutdown back (SYS_HALTHOLD): no SIGTERM, waited for
    TF_NODUMP = 4096,          // a setuid or setgid program's, until it execs again: no SYS_MAPFROM into it but root's
    TF_SHED = 32768            // a zombie whose memory is given back already (task_shed): its struct alone waits
};
#define TF_SET(t, b) ((t)->tflags = (t)->tflags | (b))
#define TF_CLR(t, b) ((t)->tflags = (t)->tflags & ~(b))
#define TF_PUT(t, b, on) ((on) ? TF_SET(t, b) : TF_CLR(t, b))
// whose descriptors and cwd a task uses: a thread its leader's (task_thread)
#define FDT(t) (((t)->tflags & TF_THREAD) ? (struct task *)(t)->vfparent : (t))
// ... and whose ids (plan-users.md U1): the same
#define CRED(t) (((t)->tflags & TF_THREAD) ? (struct task *)(t)->vfparent : (t))
// ... ck_sigpend has gone to 0: no signal left, unless it is dying of one
#define TF_UNSIG(t) ((t)->killsig || (t)->ck_sigpend ? 0 : TF_CLR(t, TF_SIG))
// May its pages go out? (mmu.c, with the region's own flag)
#define TF_PAGEOK(t) (((t)->tflags & (TF_USER | TF_VFCHILD | TF_THREAD | TF_NOPAGE)) == TF_USER)
// May it be held? (mmu.c)
#define TF_HOLDOK(t) (((t)->tflags & (TF_USER | TF_VFCHILD | TF_THREAD | TF_GUI | TF_FAV | TF_SIG | TF_HELD)) == TF_USER && ((t)->state == TS_READY || (t)->state == TS_RUNNING))

// What SYS_CPUSTAT copies out (sched_cpustat): a header, then one record
// per task, all taken in one trap so that every number describes the
// same instant. Userland's copy is in c4ix_user.h.
struct cpustat {
    int ntasks;                // records that follow, at most the caller's max
    int ms;                    // __time() when it was taken
    int napms;                 // machine ms the idle loop has slept, since boot
    int idle;                  // the idle task's id: its cycles are idle time
    long long gone_user;       // the cycles of tasks already reaped
    long long gone_kernel;
    int heap;                  // the machine's heap, bytes; 0 if the host does not say
    int heapused;              // ... and the bytes of it in use
    // Processors (docs/c4ix-smp.md S4): how many, 1 unless SMP; and for
    // each, its idle task's id, the machine ms it has parked or napped,
    // and its cycles since boot -- busy, every task but its idle task's
    // and the kernel's work for them, and idle, its idle task's
    int ncpu;
    int idles[CPU_MAX];
    int cnap[CPU_MAX];
    long long cbusy[CPU_MAX];
    long long cidle[CPU_MAX];
    int cpms;                  // cycles in a machine ms (klog_cpms), 0 if not measured
    int total;                 // tasks there are: more than ntasks if max was too few
};
struct cpustat_task {
    int id, parent, state, privs, nsyscalls;
    long long user;            // cycles it ran outside the trap handler
    long long kernel;          // cycles the handler spent on it
    int mem;                   // bytes it holds: image, stack, library data, allocations
    int cpu;                   // the CPU running it, -1 if none is
    int start;                 // __time() when it was made
    int tgid;                  // a thread's leader's id; its own id otherwise
    char name[TASK_NAME_MAX];
};

// The list head is shared extern data (c4lc L8 extern-data support:
// references resolve through symbol patches at link time).
extern struct task *task_head;
extern int task_last_syscalls;   // syscalls made by the last reaped task

struct task *task_create(char *name, int entry, int argc, int argv);
struct task *task_adopt(char *name);
// A vfork child of P: a stack of its own, P's descriptors (close-on-exec
// ones too), directory, environment and libraries. Its registers are
// sched_vfork's to set.
struct task *task_vchild(struct task *p);
// fork's child of P (sched_fork): P's memory copied (mmu_fork), its own
// stack among it, and the rest as a vfork child's; it goes on from BP's
// caller (the trap's frame, as sched_vfork has it). 0 if there was not
// the memory.
struct task *task_fork(struct task *p, int bp);
struct task *task_thread(struct task *p, int start, int arg);
void         task_credcopy(struct task *t, struct task *p);   // T's ids and groups P's (plan-users.md U1)
// setuid and setgid at exec (plan-users.md U2): the program's mode bits
// (-1 none), owner and group
void         task_execids(struct task *t, int m, int u, int g);
// what one task may do to another (plan-users.md U3; task.c): is T root (the
// kernel's own too); may S send SIG to T (kill's rule; 0: only look); may S
// see into T (its memory, its descriptors); the seat's user, whose programs
// have the display and the sound card beside root's
int          task_isroot(struct task *t);
int          task_maysig(struct task *s, struct task *t, int sig);
int          task_maywait(struct task *s, struct task *t);
int          task_mayinto(struct task *s, struct task *t);
extern int   seat_uid;
void         task_unlink(struct task *t);
void         task_release(struct task *t);
void         task_reap();      // free tasks released while they ran
int          task_reap_orphans();          // zombies nobody waits on
int          task_ghost(int id, int *pcode);  // exit code of a reaped task
// A child of PARENT (PID, or any for -1) that the idle sweep reaped
// before PARENT's waitpid came: its id, code and signal, collected once
int          task_ghost_child(int parent, int pid, int *pcode, int *psig);
// Copy N strings (N < 0: up to a null pointer) into one block of
// kernel memory: *PVEC the vector, null-terminated, *PDATA the bytes.
// The count, or -1 out of memory.
int          task_strvec(char **v, int n, int *pvec, int *pdata);
void         task_drop_image(struct task *t);   // execve: free its image, libraries and heap
void         task_unborrow(struct task *t);     // a vfork child is done with its parent's memory
struct task *task_get(int id);
enum { NET_DEV_MAX = 640 };
int net_dev_text(char *p);       // /proc/net/dev (net.c)
void task_set_cmdline(struct task *t, int argc, char **argv);   // T's command line (cmdline) from ARGV, the kernel's to read
int sched_affinity(int id, int mask);
void sched_softpin(struct task *t);
int sched_nice(int id, int nice);
#define task_first() task_head
#define task_next(t) ((t)->next ? (t)->next : task_head)
int          task_count();
void         task_shutdown();
// A userland task's memory (SYS_SBRK, and malloc behind protected mode):
// kernel malloc blocks, each on its task's ublocks list behind a header,
// and all freed with the task (task_destroy). task_ufree takes back one,
// or plainly frees a pointer that is not such a block.
int          task_ualloc(struct task *t, int bytes);
void         task_ufree(int p);
int          task_urealloc(struct task *t, int p, int bytes);
int          task_umem(struct task *t);   // the bytes of its blocks, headers too

// ---- C4KE compatibility (c4ke.c) ----
//
// C4KE's userland reaches its kernel through custom opcodes >= 128
// that no VM implements, so they arrive as TRAP_ILLOP exactly like
// C4IX's own SYS_* gateway. Only OP_REQUEST_SYMBOL is a fixed number;
// every other service is looked up BY NAME at program start (u0.h's
// __u0_ops_init), so C4IX is free to assign whatever numbers it
// likes. These are they.
enum {
    CK_BASE = 128,
    CK_REQUEST_SYMBOL = 128,   // fixed by include/u0.h
    CK_C4INFO = 129, CK_TIME = 130, CK_SCHEDULE = 131,
    CK_AWAIT_MESSAGE = 132, CK_AWAIT_PID = 133,
    CK_KERN_TASKS_EXPORT = 134, CK_KERN_TASKS_EXPORT_UPDATE = 135,
    CK_KERN_TASKS_EXPORT_FREE = 136, CK_KERN_TASKS_RUNNING = 137,
    CK_USER_START_C4R = 138, CK_KERN_TASK_CURRENT_ID = 139,
    CK_KERN_TASK_RUNNING = 140, CK_KERN_TASK_COUNT = 141,
    CK_TASK_FINISH = 142, CK_TASK_FOCUS = 143, CK_TASK_EXIT = 144,
    CK_USER_SIGNAL = 145, CK_USER_KILL = 146, CK_USER_SLEEP = 147,
    CK_USER_PID = 148, CK_USER_PARENT = 149,
    CK_CURRENTTASK_UPDATE_NAME = 150, CK_DEBUG_KERNELSTATE = 151,
    CK_KERN_REQUEST_EXCLUSIVE = 152, CK_KERN_RELEASE_EXCLUSIVE = 153,
    CK_TASK_CYCLES = 154, CK_HALT = 155,
    // C4KE's kernel RAM filesystem, over C4IX's VFS: how c4cc, c4rlink
    // and c4lc write what they build (docs/c4ix-desktop.md, part three)
    CK_VFS_PUT = 156, CK_VFS_GET = 157, CK_VFS_UNLINK = 158,
    CK_VFS_COUNT = 159, CK_VFS_NAME = 160,
    CK_TOP = 161               // one past the last (sched_trap's range check)
};

// C4KE ABI constants. These MUST match include/u0.h -- they are read
// straight out of a shared buffer by an unmodified C4KE binary.
//
// The task-table export: a three-word header followed by a fixed
// number of fixed-size records. ps walks records 0 .. KTI_USED-1 and
// treats a ZERO STATE as an empty slot, so every live record must
// have STATE_LOADED set.
enum { CK_KTI_COUNT = 0, CK_KTI_USED = 1, CK_KTI_LIST = 2, CK_KTI__Sz = 3 };
enum {
    CK_KTE_STATE = 0, CK_KTE_WAITSTATE = 1, CK_KTE_ID = 2,
    CK_KTE_PARENT = 3, CK_KTE_NAME = 4, CK_KTE_NAMELEN = 5,
    CK_KTE_PRIORITY = 6, CK_KTE_PRIVS = 7, CK_KTE_NICE = 8,
    // CYCLES_HI is billions: C4KE keeps the count in two words because
    // one overflows at 2^31 and printed a negative number of cycles
    // (c4ke.c's kernel_add_cycles). The layout has to match include/u0.h
    // exactly -- this is C4KE's ABI, being spoken by a different kernel.
    CK_KTE_CYCLES = 9, CK_KTE_CYCLES_HI = 10, CK_KTE_TIMEMS = 11,
    CK_KTE_TRAPS = 12, CK_KTE_STACK = 13, CK_KTE_ALLOC = 14,
    CK_KTE__Sz = 15
};
// Bit flags, tested with & by ps -- not small integers like TS_*.
enum {
    CK_STATE_UNLOADED = 0x0, CK_STATE_LOADED = 0x1,
    CK_STATE_RUNNING = 0x2, CK_STATE_WAITING = 0x4,
    CK_STATE_TRAPPED = 0x8, CK_STATE_ETHEREAL = 0x10,
    CK_STATE_ZOMBIE = 0x20
};
enum {
    CK_WSTATE_NONE = 0, CK_WSTATE_TIME = 1, CK_WSTATE_PID = 2,
    CK_WSTATE_SYSCALL = 3, CK_WSTATE_MESSAGE = 4
};
// C4KE's table is a fixed 192 slots; C4IX's task list has no maximum,
// so this is purely how many the export can describe at once.
enum { CK_TASK_SLOTS = 128 };
enum { CK_SIG_MAX = 64 };
enum { CK_SIGHUP = 1, CK_SIGINT = 2, CK_SIGQUIT = 3, CK_SIGKILL = 9, CK_SIGUSR1 = 10, CK_SIGPIPE = 13, CK_SIGALRM = 14, CK_SIGTERM = 15, CK_SIGCHLD = 17, CK_SIGWINCH = 28 };
// The machine's TLEV word (libjs's ROM, at TLEV_ADDR): where a signal
// handler returns under the MMU, which lets user mode run nothing else
// of the kernel's
enum { CK_TLEV_ROM = 0x10 };
// u0.h:27 -- note this disagrees with C4IX's own PRIV_*, which is
// PRIV_KERNEL = 0, PRIV_USER = 1. Convert at the boundary.
enum { CK_PRIV_NONE = 0, CK_PRIV_USER = 1, CK_PRIV_KERNEL = 2 };

extern int loader_quiet;   // suppress "not an image" while probing paths
extern int loader_err;     // why c4r_load last failed, SYS_SPAWN's answer:
// ... and SPAWN_ACCES, it is there and the task may not run it (no x bit
// for it, plan-users.md U2)
enum { SPAWN_NOENT = -1, SPAWN_NOMEM = -2, SPAWN_BAD = -3, SPAWN_ACCES = -4 };   // as include/c4ix_user.h
// what the last program c4r_load read is, for setuid and setgid at exec
// (U2): its mode bits (-1: a host file, which has none that count), owner
// and group
extern int loader_xmode, loader_xuid, loader_xgid;

int  ck_dispatch(int num, int *args);
void ck_task_free(struct task *t);   // release compat state on reap
int  ck_argv_copy(struct task *t, int argc, char **argv);   // the task owns a copy of argv
void ck_exec_reset(struct task *t);  // execve: its handlers were the old image's
int  ck_kill(int pid, int sig);      // queue a signal, or apply the default
int  ck_has_handler(struct task *t, int sig);
int  ck_signal(struct task *t, int sig, int handler);   // the old handler
int  ck_sigign(struct task *t, int sig, int how);       // SYS_SIGIGN
void ck_sig_inherit(struct task *t, struct task *p);   // spawn: P's ignored signals T's
// Deliver one pending signal to the task about to resume, by building
// it a trap frame by hand. MODE and INTERVAL are the context it would
// otherwise have resumed with; they go into the frame so the handler's
// return restores them.
void ck_signal_deliver(struct task *t, int *pa, int *pbp, int *psp,
                       int *ppc, int mode, int interval);

// ---- scheduler (sched.c) ----
// Every switch runs in a trap handler (soft trap for yield, cycle
// interrupt for preemption) that rewrites its own parameters; TLEV
// loads them into the VM registers.
int          sched_ncpus();       // the processors C4IX will use
// Run ENTRY(argc, argv) as the kernel task, on a stack of its own, and
// return what it returns: the boot stack is left until then (sched.c)
int          sched_offboot(int entry, int argc, int argv);
void         sched_init(int interval);
void         sched_run();
void         task_state(struct task *t, int s);   // every change of a task's state: it goes where the state says (sched.c)
void         task_unqueue(struct task *t);        // ... off them all, as it leaves the table
void         sched_pipewake(struct vnode *vn);    // data or end of file on a pipe: its readers run again
extern int   sched_rqlost;                        // tasks the watch found off their queues: must stay 0
int          sched_sleep_due(int *pms);   // earliest sleeper deadline, 0 if none
int          sched_alarm(struct task *t, int ms, int every, int *old);   // SYS_ALARM
char        *sys_abspath(char *path);     // a path from the cwd, in the kernel's heap
char        *sys_exe(char *path);         // /proc/self/exe's and /proc/N/exe's image path, else 0
void         sched_forge_argv(struct task *t, int argv);  // pre-start argv patch
void         sched_stop();
void         sched_yield();
void         sched_new_slice();   // the running task's slice restarts
void         sched_setnice(struct task *t, int nice);   // its nice, and the count of those with one
int          sched_busiest();     // the cycles the busiest CPU has run since the last asking (mmu_balance)
// Something may be ready for an idle CPU that was not: smp_kick looks at this
// trap's end, not at the next millisecond's (sched.c). A site that does not say
// costs that millisecond, never a wakeup.
extern int   sched_wake;
int          sched_intr_below(struct task *root);   // a terminal's Ctrl-C
int          sched_winch_below(struct task *root);  // ... and its new size (SYS_WINSZ)
// Preemption masked (nestable). In the trap handler, which nothing
// preempts, that is only the depth; but for the light path, which has not
// got the kernel lock, and outside the handler, which has to mask it.
// Macros, like the others below (docs/c4ix-design.md, "Fast paths"): the
// common case costs no call, and -minline cannot inline across modules.
// They are expressions, and an argument may be evaluated more than once.
int          sched_lock_slow();
int          sched_unlock_slow();
#define sched_lock()   ((sched_intrap && !cpu_self->light) ? ++cpu_self->lockdepth : sched_lock_slow())
#define sched_unlock() ((sched_intrap && !cpu_self->light) ? --cpu_self->lockdepth : sched_unlock_slow())
int          sched_forge(struct task *t, int entry, int argc, int argv);
// SYS_VFORK, from the trap handler, which has the registers (bp is the
// frame of the function that executed the syscall: the child returns
// from it). The child's id, or -1.
int          sched_vfork(int bp);
// SYS_FORK, the same way (the child returns from the function that
// executed the syscall): the child's id, or -errno
int          sched_fork(int bp);
// What each processor keeps for itself (docs/c4ix-smp.md S3). cpu_self
// points at it: at an ordinary struct on one CPU, and at the CPU-local
// window under SMP, the same address on every CPU, through which each
// sees its own copy. It fits below CPU_SLOT0.
struct cpu {
    struct task *cur;          // the running task (sched_current)
    int intrap;                // inside the trap handler: no re-entry (sched_in_trap)
    int lockdepth;             // the running task's preemption mask (sched_lock)
    int id;                    // __c4_cpu_id(), 0 on one CPU
    int resched;               // a service in this trap asked for a switch
    int dying;                 // task_exit outside the handler: die in the next trap
    int dying_code;
    int acct_in;               // __c4_cycles() as this trap began
    int acct_out;              // ... as the last one ended
    int slice0;                // acct_in when the running task's slice began
    int reload;                // SYS_EXECVE: resume the running task from its forged frame
    int stale_stack;           // SYS_EXECVE: the old stack, freed at this CPU's next trap
    struct task *stale_leader; // ... a thread's, in this leader's space, which waits for it (nthreads)
    struct task *prev;         // switched out here; its oncpu is cleared once this CPU is off its stack
    struct task *idle;         // this CPU's idle task
    int bkl_task;              // the running task holds the kernel lock (a kernel task)
    int light;                 // a trap on the light path, without the kernel lock: sched_lock takes it
    int okva;                  // a page the running task may read, checked (UARGS_OK), -1 for none
    int okgen;                 // ... as of this mmu_mapgen
    int stale_owner;           // SYS_EXECVE: whose the stale stack is, by id (a fork's copies share its address)
    int lkop;                  // outside the handler, taking or letting go a lock: a trap now is a nested one (sched.c)
};
extern struct cpu *cpu_self;
extern int smp_ncpu;           // processors in use: 1 unless the host has SMP
void sched_early();            // cpu_self, before anything locks (boot.c)
int  task_busy(struct task *t);   // some CPU may be on its stack: not to be freed yet
int  task_cpu(struct task *t);    // the CPU running it, -1 if none is
int  smp_slot_alloc();         // a library's data slot in the window, 0 if none is left
// A lock: { 1 + the CPU holding it, its holds }, nested per CPU (sched.c)
// In the handler a lock is only the lock, and on one CPU not even that;
// outside it, it masks preemption too (sched.c)
int klock_spin(int *lk);
int klock_let(int *lk);
int klock_take_slow(int *lk);
int klock_drop_slow(int *lk);
#define klock_take(lk) (sched_intrap ? (smp_ncpu < 2 ? 0 : klock_spin(lk)) : klock_take_slow(lk))
#define klock_drop(lk) (sched_intrap ? (smp_ncpu < 2 ? 0 : klock_let(lk)) : klock_drop_slow(lk))
// SYS_EXECVE replaced the running task's context: the trap returns into
// the forged one, and the old stack, still under the handler, is freed
// at the next trap.
#define sched_reload (cpu_self->reload)
#define sched_stale_stack (cpu_self->stale_stack)
#define sched_stale_owner (cpu_self->stale_owner)
#define sched_stale_leader (cpu_self->stale_leader)
// The running task, and whether the trap handler is running (no
// re-entry allowed). Read by every module on every syscall, so they are
// macros rather than calls: -minline cannot inline across modules.
#define sched_cur (cpu_self->cur)
#define sched_intrap (cpu_self->intrap)
#define sched_current() sched_cur
#define sched_in_trap() sched_intrap
extern struct task *task_reaplist;  // released while running, to be freed (task.c)
extern int task_nshed;              // zombies whose memory is to be given back (task.c, task_shed_later)
void task_shed_later(struct task *t);
void mmu_lent_expire();                            // lent regions their owners gave up: out of the borrowers' spaces a second on
extern int mmu_nlent;                              // ... how many wait (mmu.c, mmu_lent_keep)
void task_lend(struct task *t, int va, int n);   // without the MMU: the owner of VA marked lent (TF_LENT)
void         task_exit(int code);
void         task_zombify(struct task *t, int code);  // every death: wakes its waiter
int          sched_events(struct task *t);  // SYS_EVWAIT: has what it waits for come?
void         sched_evmark(struct task *t);  // SYS_POLL: T has looked at its fds
int          sys_pollready(struct task *t, int changed); // SYS_POLL: has what T polls for come? (kernel memory only)
void         sys_pollgone(struct task *t);  // T's poll ended with it (task.c)
extern int   sched_nlive;      // tasks still to finish (sched.c)
extern int   sched_nzombies;
int          task_wait(struct task *t);
extern int   sched_switches;   // context switches since boot
long long    task_cycles(struct task *t);  // everything it has run, both kinds
void         sched_retire(struct task *t); // its cycles to the reaped total
int          sched_cpustat(struct cpustat *h, struct cpustat_task *r, int max);
// /proc/stat's and /proc/loadavg's text into P, SCHED_STAT_MAX and
// SCHED_LOADAVG_MAX bytes at most: their lengths (sched.c,
// docs/c4ix-metrics.md)
enum { SCHED_STAT_MAX = CPU_MAX * 100 + 400, SCHED_LOADAVG_MAX = 80 };
int          sched_stat_text(char *p);
int          sched_loadavg_text(char *p);
int          task_created();      // tasks made since boot, the kernel's own among them (task.c)

// ---- .c4r loader (loader.c) ----
// Constructor and destructor lists are copied out of the image buffer
// and resolved to ABSOLUTE addresses, because the task runs them
// itself: at load time the task does not exist yet, and a constructor
// that asks who it is would be told the spawning task.
struct c4r_image {
    int code;                  // malloc'd code segment (int *)
    int data;                  // malloc'd data segment (char *)
    int entry;                 // absolute entry address
    int cons;                  // malloc'd int[ncons], absolute addresses
    int ncons;
    int des;                   // malloc'd int[ndes], absolute addresses
    int ndes;
    int libs;                  // malloc'd int[3 * nlibs]: each library's code (0 if shared), data, slot
    int nlibs;
    int bytes;                 // all of the above, as the heap counts it (shared code not)
    int w32;                   // a 32-bit program's, on the 64-bit kernel (plan-compat32)
};

int          c4r_load(char *path, struct c4r_image *img);
// plan-compat32: 32-bit programs on the 64-bit kernel, where the machine can
// run them (mmu.c mmu_init: MMU_WMODE takes 32); a task of one's first words
// in its own word (mmu.c mmu_compat_start); its calls (sys.c)
extern int mmu_compat;
int          mmu_compat_start(struct task *t);
void         mmu_wmode(struct task *t);         // its word for this CPU's user mode
int          sys_dispatch32(int num, int u);
void         task_env32_drop(struct task *t);   // that vector gone with the environment's (task.c)
int          loader_shebang(char **path, int *argc, char ***argv, char **blk);   // a #! script's interpreter and arguments (loader.c)
void         c4r_unload(struct c4r_image *img);   // free all of it
void         loader_switch(struct task *t);       // point -fpic libraries at t's data
struct task *task_spawn(char *path, int argc, int argv);
struct task *task_spawn_priv(char *path, int argc, int argv, int privs);

// ---- init (init.c) ----
int init_main(int argc, int argv);

// ---- the MMU (mmu.c, docs/c4ix-mmu.md) ----
// libjs's, when its host fits one (C4I_MMU). It translates user mode;
// the kernel runs untranslated. Its registers are each CPU's own.
enum { C4IX_I_MMU = 0x80000 };
enum {
    MMU_CTL = 0x500, MMU_PTBR = 0x504, MMU_KSP = 0x508, MMU_FADDR = 0x50c,
    MMU_FINFO = 0x510, MMU_FPC = 0x514, MMU_INVLPG = 0x518, MMU_FLUSH = 0x51c,
    MMU_IOPM = 0x520, MMU_MISSES = 0x524, MMU_FAULTS = 0x528, MMU_MEMSIZE = 0x52c,
    MMU_UWIN = 0x530, MMU_UDIR = 0x534, MMU_TDIR = 0x538,
    MMU_WMODE = 0x53c          // the running task's word, 32 or 0 (c4pcw64.elf, c4pc-host64w: plan-compat32)
};
// a directory's pages at 64 bits (c4pc's second MMU window, 0x5c0): 2, the
// directory is two pages in one run, 1,024 entries of 2 MB, and the two
// levels reach 2 GB; reads back MMU_DIRMARK | 2 where the machine walks
// them so (an older c4pc's page 0 is memory there, and reads back what was
// written: one page, 1 GB). At reset 1 (mmu.c mmu_dir2)
enum { MMU_DIRPAGES = 0x5c0, MMU_DIRMARK = 0x100 };
// ... three levels at 64 bits (plan-bigva B2, plan-procspace P5): LEVELS 3,
// a directory page of 512 entries of 1 GB over mid tables of 2 MB, 512 GB;
// reads back MMU_DIRMARK | 3 where the machine walks them so. VEND: where
// user addresses end then, a page multiple (c4pc's MMU_VTOP). At reset two
// levels (mmu.c mmu_l3)
enum { MMU_LEVELS = 0x5c4, MMU_VEND = 0x5c8 };
// Where user addresses start: a user page is mapped at its physical
// address plus this, and kernel mode reaches it at either (libjs's user
// window). Memory larger than it keeps the identity map.
enum { MMU_UWIN_BASE = 0x10000000 };   // the window's lowest start
// The most memory a window fits above (mmu.c mmu_wbase): its end by 2 GB,
// as addresses are ints, at 32 bits; by 1 GB at 64, where two levels of
// 512-entry tables reach no further -- with one-page directories: two-page
// ones (MMU_DIRPAGES) reach 2 GB, and then 32 bits' rule holds (mmu.c
// MMU_WLAST). A sizeof c4lc folds, as MMU_DSHIFT
#define MMU_UWIN_LAST (0x70000000 - (sizeof(int) >> 3) * 0x40000000)
// A page table entry's bit the host sets on a page the kernel or a device
// has used, in the space it walked (kernel mode's: UDIR): it never goes to swap
enum { PTE_PIN = 0x200 };
// ... and the bit, in a page's own space's entry (mmu.c, "a page's home"),
// of a page put out to swap: not present, and the host's slot for it in the
// entry's upper 20 bits
enum { PTE_SWAP = 0x400 };
// ... and of a page whose user address other spaces have too, each its own
// frame there, which the host takes from the running task's directory
// (MMU_TDIR). The engines keep it; C4IX no longer marks any (plan-procspace
// P4: a fork's copies are each in their own space alone).
enum { PTE_ALIAS = 0x100 };
// A page; a CPU's stack for the traps that come from user mode
enum { MMU_PAGE = 4096, MMU_KSTACK = 262144 };
// A page table entry: the frame's address and these
enum { PTE_P = 1, PTE_W = 2, PTE_U = 4, PTE_X = 8, PTE_A = 0x20, PTE_D = 0x40 };
// What a fault was (MMU_FINFO)
// DMA: a device's access, at an address the task gave it
enum { MMU_FK_READ = 1, MMU_FK_WRITE = 2, MMU_FK_FETCH = 4, MMU_FK_PRESENT = 8, MMU_FK_SPLIT = 16, MMU_FK_DMA = 32 };
// The signal a page fault kills with, as waitpid reports it
enum { C4IX_SIGSEGV = 11 };
extern int mmu_on;
extern int mmu_uoff;                   // the user window's base, or 0: user addresses are physical
// The debugger's (loader.c): c4ix_dbg's words, filled by c4ix_dbg_init at
// boot, and the functions a debugger stops at when a task's image is in
// place and when a task dies (libjs/dbg-client.mjs)
enum { DBG_MAGIC, DBG_VERSION, DBG_WORD, DBG_CPU_SELF, DBG_CPU_CUR, DBG_CPU_INTRAP, DBG_CPU_ID,
       DBG_TASK_HEAD, DBG_T_NEXT, DBG_T_ID, DBG_T_STATE, DBG_T_NAME, DBG_T_EXE, DBG_T_MMDIR,
       DBG_T_IMG_CODE, DBG_T_IMG_LIBS, DBG_T_IMG_NLIBS, DBG_T_PARENT, DBG_SHLIBS, DBG_SH_PATH,
       DBG_SH_MOD, DBG_SH_NEXT, DBG_MOD_CODE, DBG_MOD_CODELEN, DBG_UOFF, DBG_T_VFPARENT,
       DBG_LOADED, DBG_GONE, DBG_WORDS };                // the task the hook last had
extern int c4ix_dbg[];
void c4ix_dbg_init();
void c4ix_dbg_loaded(struct task *t);
void c4ix_dbg_gone(struct task *t);
int  mmu_uva(int p);                   // a user region's memory as user mode sees it (else P)
int  mmu_phys(int p);                  // ... and as it is in memory
int  mmu_kva(struct task *t, int va);  // the kernel's address of T's map's byte at VA, its page made or brought in (mmap.c; 0: none)
void mmu_init();                       // at boot: tables, and on
extern int sched_bkl[2];               // the kernel lock (sched.c)
#define sched_has_bkl() (smp_ncpu < 2 || sched_bkl[0] == cpu_self->id + 1)   // this CPU holds it
// Where this CPU is, for the TLB's shootdown (mmu.c): each word of
// mmu_inkernel has one writer, its CPU, so one compare-and-swap (a fence)
// is enough; and a flush asked of it
extern int mmu_inkernel[CPU_MAX];
extern int mmu_shoot[CPU_MAX];
int  mmu_trap_flush();
// sched_trap's first thing: a shootdown asked of this CPU
#define mmu_trap_in() (__c4_cas((int)&mmu_inkernel[cpu_self->id], mmu_inkernel[cpu_self->id], 1), mmu_shoot[cpu_self->id] ? mmu_trap_flush() : 0)
// ... and its last, T the task it goes back to
#define mmu_trap_out(t) (__c4_cas((int)&mmu_inkernel[cpu_self->id], mmu_inkernel[cpu_self->id], !(t) || (t)->privs != PRIV_USER), mmu_shoot[cpu_self->id] ? mmu_trap_flush() : 0)
// ... an IPI inside a handler: the flush, if asked
#define mmu_trap_nested() (mmu_shoot[cpu_self->id] ? mmu_trap_flush() : 0)
void mmu_cpu(int k);                   // another CPU, as it starts
int  mmu_map(int *dir, int va, int pa, int n, int flags);
extern int mmu_short;                  // memory is short: allocation takes the kernel lock (sched_light)
// Pages are moving (mmu_still): no CPU takes the light path, and each says
// when it is on it. Under SMP: each word is written by its own CPU.
extern int mmu_moving;
extern int sched_lightcpu[CPU_MAX];
void mmu_fault(struct task *t, int va);   // TRAP_SEGV from a user task: kill it
// What user mode may use of page 0 (MMU_IOPM)
enum { IOPM_ROM = 1, IOPM_DEV = 2, IOPM_GUI = 4, IOPM_SND = 8, IOPM_LOCAL = 16, IOPM_LOCALW = 32 };
// ... every user task's: the ROM, the display, the sound card, reading the window
// A user task's: the display, the sound card, and the CPU-local window to
// read. Not the ROM: a null pointer's read faults (TLEV still runs there).
enum { MMU_IOPM_USER = 4 | 8 | 16 };
int  umalloc_stack(int n);             // umalloc, and a guard page below it
int  mmu_ioperm(struct task *t, int bits);   // SYS_IOPERM
void mmu_iopm(struct task *t);         // page 0 as T's ids have it now, on this CPU (U3)
int  mmu_mapfrom(struct task *t, int va, int n, int pid);   // SYS_MAPFROM: the view's address, or -1
int  mmu_viewat(struct task *t, int va, int n, int on);   // a shared map's view there in T's space (ON 0: gone): 0 where T has its own
// mmap (mmap.c): SYS_MMAN's calls; T's maps written back where WB and they can
// be, and let go of (its exit, execve, reaping); a fork's child given its
// parent's (0: no memory); what a write of VN puts in its shared maps, and
// what a read of it, a cut or a sync has written from them first; /proc/N/maps
int  mm_sys(struct task *t, int op, int *w);
void mm_drop(struct task *t, int wb);
int  mm_fork(struct task *p, struct task *c);
void mm_wrote(struct vnode *vn, c4off pos, char *buf, int n);
void mm_reading(struct vnode *vn, c4off pos, int n);
void mm_truncated(struct vnode *vn, c4off len);
int  mm_sync();
int  mm_maps_text(struct task *t, char *d, int cap);
// ... under the window (plan-mmap.md M2): a page's entry bits from its map
// (0 PROT_NONE, -1 none: a hole), its frame filled at its first use, and a
// map of a file's pages made before a fork; and mmu.c's side: a map's region,
// a page reached by the kernel, made at all, made empty again, its PROT
int  mm_pgflags(struct task *t, int va);
int  mm_pgfill(struct task *t, int va, char *f);  // 0: the file could not be read
int  mm_prefork(struct task *t);
void mm_pgout(int va, char *f);                // ... one of them going out from frame F
int  mm_objspaces(int va, int **d, int max);
// ... and a file's clean pages given back where swap is short, at a trap's
// start (sched.c), at most each MM_SHED_MS: MM_SHED a time, read from the
// file again as they are touched. mmu.c's side: one dropped, its views told
enum { MM_SHED_MS = 10, MM_SHED = 64 };
extern int mm_shedding, mm_shedwhen, mm_drops, mm_reads, mm_faultdrops;
void mm_shed(int now);
int  mm_shednow();                             // ... now, for a fault with no frame (mmu_fault)
int  mm_pgclean(int va, char *f);
int  mmu_objdrop(int va);
int  mmu_swapshort();   // the spaces an object's page may be in (mmu.c's swap and movers)
int  mmu_window();
int  mmu_mapregion(struct task *t, int n);
int  mmu_objregion(int n, int at);
int  mmu_objgrow(int va, int np);
int  mmu_mapsplit(struct task *t, int va);
void mmu_objfree(int va);
void mmu_mapfree(struct task *t, int va);
int  mmu_mapkern(struct task *t, int va);
int  mmu_mapstate(struct task *t, int va);
int  mmu_mapdrop(struct task *t, int va, int n);
void mmu_mapprot(struct task *t, int va, int n, int fl);
// A user task's memory. Without the MMU these are malloc and free.
// umalloc: whole pages, the kernel's until mmu_adopt gives them to the
// task they were made for (its stack, image, arguments); ufree gives such
// a region back, or frees a kernel block. umem_alloc and umem_free: the
// blocks a task asks for (SYS_SBRK, malloc behind protected mode), small
// ones from slabs of its own pages, big ones with no memory until each
// page is used (swap's); umem_free_all, its heap (ALL: everything it
// owns).
// loader.c: the image being loaded is a user task's, relocated to the
// addresses user mode sees (mmu_uva)
extern int loader_uva;
extern int loader_check;   // --relocheck: the host's relocation held to the C's (loader.c reloc_run)
extern int loader_memmax;  // one program's data at most: 256 MB, or half the user window (mmu.c), or --data-max (init.c)
int  umalloc(int n);
int  umalloc_tozone(int p, int n);     // a -fpic library's code moved where every space has it
void ufree(int p);
// A space made before its task (plan-procspace P4): a spawn's, an execve's
// new image's. What the kernel makes for a task while VS is loaded into
// (umalloc) is made in it; T takes it, or nobody does and it is dropped.
// An execve's leftovers go at this CPU's next trap (mmu_retired).
int  mmu_space_new();                  // 0: none (no window, no memory)
int  mmu_load_into(int vs);            // what it was, to put back
void mmu_space_take(struct task *t, int vs);   // T 0: dropped, no task took it
void mmu_retired();
// ... T's region at P (where a fork's copies share the address, the one
// that is T's; T 0: none of those)
void utfree(struct task *t, int p);
// fork's memory: every region of P's copied for C, at the same addresses
// (sched_fork). 0 if there was not the memory: what was copied is C's.
int  mmu_fork(struct task *p, struct task *c);
void umem_share(int p);                // a cached library's code: in every space, never freed
void mmu_adopt(struct task *t);        // what was made for T is T's
void mmu_adopt_env(struct task *t, int *vec, int *data);   // ... a new environment, as T runs (SYS_ENVIRON)
int  umem_alloc(struct task *t, int n);
void umem_free(struct task *t, int p);
int  umem_size(struct task *t, int p);   // what T's block at P holds, or -1
void umem_free_all(struct task *t, int all);
int  umem_bytes(struct task *t);
int  mmu_user_entry(struct task *t);   // a page that runs T's constructors, main and exit
int  mmu_slot();                       // a word user mode may read: a library's data slot
void mmu_switch(struct task *t);       // T is about to run here: its space
void mmu_task_done(struct task *t);    // T is gone: its space too
void mmu_gone();                       // a task is done: blocks of frames emptied into others, one held let go
// A task has gone, and the kernel's own memory may be tidied, at a trap's start and
// at most once a MMU_TIDY_MS (sched_trap): nothing in hand there
enum { MMU_TIDY_MS = 1000 };
extern int mmu_tidying, mmu_tidywhen;
void mmu_tidy();
int  mmu_rmove(char *from, char *to);  // the region record FROM has been copied to TO: everything that names it told
char *umem_block(int n);               // without the MMU: a program's block, from the heap's top where the host can
// Load control: a task held, or let go, each MMU_LOAD_MS (mmu.c)
enum { MMU_LOAD_MS = 250 };
extern int mmu_swapok;                 // the host keeps pages
extern int mmu_lwin;                   // when mmu_balance last looked
void mmu_balance();
void mmu_letgo(struct task *t);        // ... T run again
// malloc for a big kernel buffer: with swap, pages put out to make one
// run of N bytes when the heap has none (a program's image as the loader
// reads it, a file's bytes)
char *mmu_kalloc(int n);
int mmu_mhigh(int n);
// ... and N bytes the kernel keeps for good, which cannot move: as low as can
// be had, programs' pages moved or put out from below if that lowers it
char *mmu_klow(int n);
// Could the running task use the N bytes at P (to write, if W)? And the
// string at S: its length, or -1. Always yes without the MMU.
int  uaccess(int p, int n, int w);
int  uaccessn(int p, int count, int size, int w);   // ... COUNT things of SIZE bytes
int  copyin(char *to, int from, int n);             // N bytes of the task's, into the kernel's: 1, or 0 not its
int  copyout(int to, char *from, int n);
int  mmu_still_has(struct task *t, int p, int n);   // ... are they in T's memory still
int  uspace_read(struct task *t, int va, char *buf, int n);    // another task's memory, by its space (plan-procspace P2)
int  uspace_write(struct task *t, int va, char *buf, int n);
// ... and a syscall's three words of arguments, in the task's stack: a page
// checked once, while the task runs here and nothing anywhere is unmapped
// (mmu_mapgen), for the check is a fifth of what a syscall costs. Only for
// reading: a page that has gone out since is read through the kernel's map.
extern int mmu_mapgen;
int  uaccess_args(int p);
#define UARGS_OK(p) (((p) & ~(MMU_PAGE - 1)) == cpu_self->okva && cpu_self->okgen == mmu_mapgen && ((p) & (MMU_PAGE - 1)) <= MMU_PAGE - 3 * sizeof(int) ? 1 : uaccess_args(p))
int  ustrlen(char *s);
int  ustrnlen(char *s, int max);       // ... as far as MAX
int  ustrcopy(char *d, char *s, int max);   // ... copied: its length, -1 not the task's, -2 too long
int  uveccopy(char **v, int n, int *out);   // N strings (N < 0: up to a null pointer) and their vector, copied
char *ucopy(char *p, int n);           // N bytes at P, copied into the running task's memory

#endif // __C4IX_H
