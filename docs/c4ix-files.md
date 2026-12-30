# C4IX's Unix file features

This page lists what C4IX has of a Unix system's file calls, and how each
one works. The plan behind it is helios `~/gate/plans/plan-basics.md`,
written 2026-12-13. The user approved steps F1–F5 of it. F6–F8 (FIFOs,
locks, `/proc/N`) and real users (plan-ssh's U, `plan-users.md`) are not
built yet.

The filesystems involved:
- **RAM**: `/`, `/tmp`, and the unpacked root archive (vfs.c): since
  2026-12-18 the minimal one, headers and libraries (docs/c4ix-design.md).
- **disk**: ext2, a mounted disk or the system's own (ext2.c,
  docs/c4ix-ext2.md).
- **host**: lazy host files and directories (libjs's drive, `cli.js -w`, c4m).
- **`/proc` and `/dev`**: vnodes the kernel makes.

## What there is

| feature | state | step |
|---|---|---|
| symbolic links: `symlink`, `readlink`, `lstat`, `O_NOFOLLOW`, `realpath`, `ln -s` | RAM and disk (below) | F1, done |
| hard links: `link`, `ln` | RAM (`VN_LINK`) and disk (`ext2_link`); not directories | before F1 |
| real file times, `utime` and friends, `touch`; the date from the network (`sntp`), `date -s` | RAM and disk (below) | F2, done |
| modes on create, `umask`, `fchmod`, `chown`; stored and said | RAM and disk (below) | F3, done |
| permission checks, users | not here: plan-ssh's U | U |
| `O_CLOEXEC`, `dup3`, `pipe2`, the `*at` calls, `fstatvfs` on a disk's file | there (below) | F4, done |
| `/dev/zero`, `/dev/full`, `/dev/stdin`, `/dev/stdout`, `/dev/stderr`, `/dev/fd/N` | there (below) | F5, done |
| pipes hold 64 KB: a writer ahead waits, `O_NONBLOCK`'s EAGAIN, EPIPE with no reader, `PIPE_BUF` whole | the kernel's (below) | 2026-12-23 |
| `socketpair`: AF_UNIX SOCK_STREAM pairs, both ways, `shutdown`, `send`/`recv` | the kernel's two pipes (below) | 2026-12-24 |
| FIFOs: `mkfifo`, `mknod(S_IFIFO)` | RAM and disk (below) | F6, done |
| advisory locks: `fcntl` record locks, `flock`, `lockf` | the kernel's (below) | F7, done |
| `/proc/N` (`stat`, `status`, `cmdline`, `exe`, `cwd`, `fd/`), `/proc/self` | made as they are looked at (below) | F8, done |
| `truncate`, `ftruncate`, `fsync`, `rename`, `getcwd`, `dup2`, sessions | there | — |
| `mmap` of files, `msync`, `pread`, `pwrite`; a map's changes in what `read()` reads, and `write()`'s in the map; `/proc/N/maps` | under the MMU's window a page at a time, a shared file one object for every process; else made at the call (docs/c4ix-mmu.md, "mmap") | plan-mmap M1-M3 |

## /proc/N (F8, 2026-12-13)

**What there is.** `/proc` has a directory for each process, `/proc/N`
(not for each thread: a thread is its leader's), and `/proc/self`, a link
to the caller's.

**How they are made** (vfs.c "/proc/N"):
- Looking in `/proc` makes the new processes' directories, and lets go of
  those of processes that have ended once nothing is in them.
- `/proc/N/fd` gets an entry for each open fd as it is looked in; a closed
  fd's entry is not listed.
- A link's target is made each time it is followed or read.

**Each `/proc/N` holds:**

| | |
|---|---|
| `stat` | Linux's line: pid, (name), state (R, S, D for a vfork parent, Z), parent, group, session, ..., user and system time in ticks of 1/100 s (from cycles, at the measured pace), nice, threads, start time, memory and pages, then 0s |
| `status` | `Name`, `State`, `Tgid`, `Pid`, `PPid`, `Uid` and `Gid` (0 until plan-users), `VmSize`, `VmRSS`, `Threads` |
| `cmdline` | its argv, a 0 after each (the kernel keeps them joined by spaces, so an argument with a space in it reads as two) |
| `exe` | a link to its program |
| `cwd` | a link to its working directory |
| `fd/N` | a link for each fd open: a named file's path, else `pipe:[INO]`, `socket:[INO]`, `/dev/console` |

C4IX's own `ps` and `top` still use `SYS_TASKINFO` and `SYS_CPUSTAT`.

**Busybox** gains `ps`, `pidof`, `pgrep` and `pkill`, which read `/proc`
as on Linux.

**Tests.**
- **unixtest:** `/proc/self` is the caller; its `stat`'s pid, its
  `cmdline` and `exe`; `fd/0` is a link.
- **test-c4ix-procpid** (in test-c4pc), at 32 and 64 bits:
  - `ls /proc` lists the processes;
  - Busybox's `ps` shows the shell;
  - a background `spin` is found by `pgrep` and `pidof` and ended by
    `pkill`;
  - `/proc/self/fd` lists the standard three.

## Locks (F7, 2026-12-13)

**What they stop.** Locks are advisory, as Unix's are: a lock stops only
another lock, never a read or a write.

**Two kinds**, kept apart as on Linux:
- **fcntl's record locks:** a range of a file each, owned by the process
  (its file table's task), and let go when it closes any descriptor of
  the file.
- **flock's:** the whole file, owned by the open description, and let go
  when its last descriptor closes.

A read (shared) lock shares with other read locks; a write (exclusive)
lock shares with nothing.

**The kernel** (vfs.c "locks") keeps one list for the machine: locks are
rare. `SYS_FCNTL` takes `F_GETLK` 5, `F_SETLK` 6 and `F_SETLKW` 7, with five
words (type, 0, start, length, pid), and `FL_FLOCK` 100 with flock's op.
- A lock in the way gives `F_SETLK` EAGAIN, and `flock` with `LOCK_NB`
  EWOULDBLOCK.
- `F_SETLKW`, and `flock` without `LOCK_NB`, wait for it, a nap at a time.
- EDEADLK where the lock's owner is itself waiting for this task.
- `F_GETLK` gives the first lock in the way, and its owner's pid.

**libc.** `fcntl` works out `SEEK_CUR` and `SEEK_END`. `flock` and `lockf`
are the kernel's.

**Busybox** gains `flock`.

**Tests.**
- **unixtest:** a parent's write lock is in a child's way (EAGAIN, and
  `F_GETLK` names the parent), and not once let go; a flock lock is of
  another kind.
- **test-c4ix-locks** (in test-c4pc), at 32 and 64 bits: a Busybox
  `flock` holder, waiting on a FIFO, keeps `flock -n` and `flock -s -n`
  out; when it ends, the lock goes with it.

## Pipes (2026-12-23)

**How much a pipe holds.** A pipe, and a FIFO's pipe, holds 64 KB
(`PIPE_CAP`, c4ix.h), as Linux's does by default. Before 2026-12-23 a pipe
grew with every write. So a writer that outran its reader grew the pipe
until the machine had no memory left, and then its `write()` failed. The
swap test's `mmaptest bigrace` hit this: it wrote a 48 MB map into a pipe
on a 32 MB machine. `cat bigfile | slowfilter` could hit it too.

**A write to a pipe** (vfs.c "a pipe's bytes"; sys.c `sys_pipesteps`):
- **Room for all of it:** the write takes it all at once.
- **`PIPE_BUF` bytes (4096) or fewer:** all of them go in or none do, so two
  writers' lines never mix. Without room for all of them, the writer waits.
- **More than `PIPE_BUF`:** the write takes what there is room for, and the
  writer waits for the rest. The call returns once all of it is in, so a
  blocking write is never short.
- **`O_NONBLOCK`:** the write takes what there is room for (all or nothing
  up to `PIPE_BUF`). With no room it is -1, and libc says EAGAIN.
- **No reader left:** -1, and libc says EPIPE, as Linux does. C4IX sends no
  SIGPIPE, so a program that ignores write errors keeps going. A writer that
  was waiting when the last reader closed gets the count of what it wrote
  before that, and EPIPE on its next write.

**Waiting.** A writer waits on the pipe's own list, as a reader does, with
`block_pos` set to `PIPE_WRITER`. It restarts the call for what is left: its
buffer and length move on in its own arguments, as a disk file's write
steps do. It wakes when a read (or `SYS_DISCARD`) brings the free space to
4096 bytes, or when the last reader closes. Every waiting writer went to
sleep with less than 4096 bytes free, so that one wake is all it needs.

**What reports on a pipe:**
- `poll`'s `POLLOUT` on the write end means 4096 bytes are free, as on
  Linux. With no reader left it is `POLLOUT | POLLERR`, as before.
- `SYS_AVAIL` and `FIONREAD` count the bytes waiting, as before.

**The ring.** A pipe's bytes are a ring buffer. It starts at 256 bytes and
doubles as needed up to 64 KB, so a pipe that carries a line or two uses
little memory.

**c4m's own output opcodes** (`PUTC`, `PUTS`, `PRTF`) run again from the
start when they must wait, so they cannot stop halfway. When stdout is a
pipe with less than 4096 bytes free, the opcode waits *before* it writes
anything (`sys_outroom`). Once it starts, its whole output goes in, even
past 64 KB. So a pipe can go over 64 KB by one opcode's output at most. A
ring that grew past 64 KB this way is freed when the pipe empties.

**The desktop's Terminals.** A Terminal writes keys and pastes into its
program's stdin pipe. Its own end is `O_NONBLOCK` (term.c, `put`). If it
blocked, a program that does not read its input (a game busy drawing a
frame, or a shell running `sleep` during a paste) would freeze the whole
desktop. What does not fit in the pipe waits in the Terminal's own queue,
up to 1 MB, and goes when the program reads. While anything is queued, the
desktop wakes at least every 50 ms to send more.

**Tests.**
- **pipetest** (`src/c4ix/libc/tests/pipetest.c`) checks each of these
  cases, and its output must match `pipetest.txt`, which is what the same
  program prints under Linux:
  - an empty pipe takes 65536 bytes, and then a writer with `O_NONBLOCK`
    gets EAGAIN; `poll` and `FIONREAD` agree;
  - a write of 8192 with 4096 free takes 4096;
  - EPIPE with no reader, and a FIFO behaves the same;
  - a writer far ahead of a slow reader waits with 64 KB in the pipe, and
    every one of its writes is whole;
  - two writers' 4096-byte records are never mixed;
  - a waiting writer gets EPIPE when the reader goes;
  - a `poll` for `POLLOUT` wakes when a read makes room.
- **test-c4ix-pipe** (in test-c4pc) runs pipetest at 32 and 64 bits,
  without the MMU (no `fork`, so only the cases without a child) and with
  it, on one processor and on two. test-c4ix-pipe32 (in `make check`) runs
  the 32-bit half only. test-c4ix-pipejs runs it under libjs's cli.js.

## Socket pairs (2026-12-24, kernel 1.1.0)

`socketpair(AF_UNIX, SOCK_STREAM, 0, sv)` gives two connected ends,
`sv[0]` and `sv[1]`. What one end writes, the other reads, both ways.
curl's multi handle wakes itself through one (plan-curl), and Busybox
wget's `https://` hands one to its TLS helper. `SOCK_NONBLOCK` and
`SOCK_CLOEXEC` may be or'd into the type, as for `socket()`.

**In the kernel** (vfs.c "a socketpair", `SYS_SOCKPAIR`), a pair is two
pipes, one each way: end A reads pipe 1 and writes pipe 2, and end B reads
pipe 2 and writes pipe 1. Each end is one open description, so `dup`,
`fork` and `exec` share it as they share any other. A description has a
second vnode for its writes (`struct file`'s `wvn`). It holds its own pipe
as a reader does and its peer's pipe as a writer does, so a pipe's counts of
readers and writers already say the rest:
- **The peer closes:** this end reads what was left, then end of file.
  Its writes say EPIPE.
- **`shutdown(fd, SHUT_WR)`:** the end lets go of its peer's pipe, so the
  peer reads end of file. The shut end still reads, and its writes say
  EPIPE. `SHUT_RD` changes nothing: what comes can still be read, as on a
  TCP socket here.
- **How much it holds:** a pipe's 64 KB each way, `PIPE_BUF` whole, and
  `O_NONBLOCK`'s EAGAIN, all as for a pipe ("Pipes" above). Linux holds
  more, depending on its socket memory accounting.

**`poll`:** POLLIN when there is something to read, or nothing more will
come. POLLOUT when the peer's pipe has 4096 bytes of room. POLLHUP when
both ways are over: the peer has closed, or both ends have shut for
writing. Linux says the same.

**`fstat`** says `S_IFSOCK`, and `/proc/N/fd/M` says `socket:[N]`.

**libc** (net.c): `send` and `recv` on an end are `write` and `read`.
`MSG_DONTWAIT` makes that one call not wait, and `MSG_NOSIGNAL` changes
nothing, since C4IX sends no SIGPIPE. `SO_RCVTIMEO` and `SO_SNDTIMEO` are
honoured, `SO_TYPE` is `SOCK_STREAM`, and `getsockname` and `getpeername`
give AF_UNIX with no name (length 2, as Linux). `bind` says EINVAL and
`connect` EISCONN. libc asks the kernel whether an fd is a pair's end
(`SP_IS`), so the answer survives an `exec`.

**Not here:** AF_UNIX sockets with names (`bind` or `connect` to a path),
datagram and packet pairs (`SOCK_DGRAM` and `SOCK_SEQPACKET` say
EOPNOTSUPP), and passing descriptors or credentials (`SCM_RIGHTS`).

**The test:** `make test-c4ix-socketpair` (test-c4pc runs it too) runs
`sptest` (src/c4ix/libc/tests/sptest.c) against what the same program
prints under Linux (sptest.txt). It runs at 32 and 64 bits: without the MMU
(no fork), and with it on one processor and on two.
`test-c4ix-socketpair32` runs it at 32 bits alone, and
`test-c4ix-socketpairjs` under libjs.

## FIFOs (F6, 2026-12-13)

**What a FIFO is here.** A FIFO (`VN_FIFO`) is a name. Its opens share
one pipe while any of them is open:
- the first open makes the pipe, and the last close lets it go;
- the next open makes another, since a FIFO's bytes do not outlast its
  opens.

**Opening one** (`vfs_fifo_open`):
- A reader's open returns at once. Its reads wait until a writer has
  opened (`fifow`), then see the end once every writer has gone.
- A writer's open waits for a reader, a nap at a time.
- A writer that would not wait (`O_NONBLOCK`) gets ENXIO when there is no
  reader.

**On a disk** a FIFO is an inode with no blocks and file type 5, as Linux
makes one. It survives a remount, and e2fsck is happy with it.

**The calls.** `SYS_MKNOD` 291 makes one (S_IFIFO only: `/dev` is the
kernel's, so any other node is EPERM); the umask comes off its mode.
libc's `mkfifo`, `mkfifoat` and `mknod(S_IFIFO)` use it.

**Tools.**
- `mkfifo [-m MODE]` is new. `ls -l` shows `p`.
- `persist` keeps a FIFO as one (tar typeflag `6`) and never reads it;
  `tar` makes them.
- `cp` will not read one: `cp -r` makes another, and plain `cp` says why
  it won't.
- The Files app shows a FIFO as "FIFO" and does not open it (that would
  wait for a writer).
- Busybox gains `mkfifo`.

**Tests.**
- **test-c4ix-fifo** (in test-c4pc), at 32 and 64 bits:
  - a reader started in the background gets the line the shell's `>`
    writes, in the RAM and on a disk;
  - Busybox's `mkfifo` and `cat` do the same;
  - the disk's FIFO is still a FIFO after a new mount (debugfs), `rm`
    takes one, and e2fsck passes.
- **unixtest:** ENXIO for a writer that won't wait, and the bytes through
  once both ends are open.

## `/dev` (F5, 2026-12-13)

| | |
|---|---|
| `/dev/null` | reads end at once, writes go nowhere (before) |
| `/dev/zero` (`VN_ZERO`) | reads zeros, takes writes |
| `/dev/full` (`VN_FULL`) | reads zeros, refuses writes: libc says ENOSPC |
| `/dev/urandom`, `/dev/random` | the kernel's random bytes (TLS0, before) |
| `/dev/stdout`, `/dev/stderr` (`VN_FDREF`) | the task's fd 1 or 2 opened again |
| `/dev/fd/N` | the task's fd N opened again (`sys_open` knows the name; `/dev/fd` itself lists nothing) |
| `/dev/stdin` | a task's fd 0 where it is a pipe or a Terminal; on the console, the host's, as before (C4KE's programs read their keys there without waiting) |
| `/dev/tty` | the controlling terminal: a pty's, or the console for a task on it (fd 0, 1 or 2 the console: the host's, as before); with neither, no terminal (ENXIO, as Linux), never stdin |
| `/dev/ptmx`, `/dev/pts/N` | the pseudo-terminals (S1, before) |

"Opened again" is what Linux's `/dev/fd/N` does: a new description of what
the fd is open on (a file from its start, or the same pipe, terminal or
socket), with the access the open asks for. An fd that is not open gives
EBADF. `/dev/zero`, `/dev/full` and the `/dev/fd` names are never truncated
by `O_TRUNC`.

Tests: unixtest reads zeros from `/dev/zero` and `/dev/full`, has
`/dev/full` refuse a write with ENOSPC, writes through `/dev/stdout` and
`/dev/fd/1` (its lines are in the golden), and finds `/dev/fd/40` not open.

## Descriptors and the `*at` calls (F4, 2026-12-13)

**The kernel.**
- `SYS_FDPATH` 290 gives the path, from the task's `/`, of what an fd is
  open on (`vfs_vnpath`, the same names `realpath` walks back through).
  A pipe or a socket has none (ENOENT).
- `O_CLOEXEC` (524288, Linux's) on `SYS_OPEN` sets the new fd's
  close-on-exec byte in the same call.
- `SYS_DUP2`'s third argument and `SYS_PIPE`'s second are `dup3`'s and
  `pipe2`'s flags: `O_CLOEXEC`, and for a pipe `O_NONBLOCK` on both ends.

**libc.**
- **The `*at` calls:** `openat`, `fstatat` (with `AT_SYMLINK_NOFOLLOW`, and
  `AT_EMPTY_PATH`), `unlinkat` (with `AT_REMOVEDIR`), `mkdirat`,
  `renameat`, `linkat`, `symlinkat`, `readlinkat`, `faccessat`,
  `fchmodat`, `fchownat` and `utimensat`. They take a path from the
  directory `DIRFD` is open on (`SYS_FDPATH`), or as it is when it is
  absolute or `DIRFD` is `AT_FDCWD`.
  - Two directory fds (`renameat`, `linkat`) each give their own path.
  - A directory renamed while open is found at its new name. One removed
    while open is not found at all (Linux's would still work).
- `dup3` and `pipe2` are the kernel's flags; `dup3` of an fd onto itself
  is EINVAL.
- `fstatvfs` gives any file's disk, not a directory's alone (S7's ENOSYS).

**Tests.**
- **unixtest:** each `*at` call from a directory's fd, and `O_CLOEXEC`,
  `dup3` and `pipe2(O_NONBLOCK | O_CLOEXEC)`.
- **test-c4ix-modes:** `fstatvfs` of a disk's file gives the disk's counts,
  as `statvfs` does (`unixtest statvfs PATH`).

## Modes and owners (F3, 2026-12-13)

**What it covers.** Everyone is still root, and nothing checks a mode or
an owner: plan-users' **U** does that next, on top of this step. F3 keeps
modes and owners, and says them, so that `ls -l`, sftp, scp and Busybox
see the truth.

**The kernel.**
- **umask:** a task's `umask` (`umaskx`, kept XOR 022 so a new task's 0
  is 022) is inherited by what it starts and by `fork` and `vfork`, and
  kept across `exec`. `SYS_UMASK` 288 sets it and gives the old one.
- **Modes on create:** `SYS_OPEN`'s third argument and `SYS_MKDIR`'s
  second are the mode for what they make, with `C4IX_MODE_GIVEN`
  (65536). The task's umask is taken off it.
  - Programs from before pass 0, and get what they got: on a disk, 0644
    or 0755; in the RAM, the mode stat makes up (0755 for a program).
- **fchmod:** `SYS_CHMOD` with 1 in its third argument takes an fd. A
  mode keeps all twelve bits, setuid, setgid and sticky included.
- **Owners:** a vnode has a `uid` and a `gid`. A new file's are its
  task's `task_fsuid` and `task_fsgid`, root's until U gives tasks ids
  of their own (`CRED(t)`). A disk's file has its inode's, all 32 bits
  (the low halves, and the high ones Linux keeps in `osd2`).
- **chown:** `SYS_CHOWN` 289 (a path or an fd, uid, gid, flags) sets
  them, -1 leaving one, with flag 2 not following a link. It takes a
  fourth argument (libc4ix's `__c4ix_syscall4`). It stamps the change
  time and counts as a change, so `persist` keeps it.
- **stat:** `ST_UID` 13 and `ST_GID` 14; `ST_WORDS` is now 15.

**libc.**
- `open`'s and `creat`'s mode, and `mkdir`'s, are passed on: `mkstemp`
  makes 0600.
- `umask` is the kernel's.
- `fchmod`, `chown`, `fchown`, `lchown` and `fchownat` (with `AT_FDCWD`
  until F4) are real.
- `st_uid` and `st_gid` are the file's.

**Tools.**
- The shell has `umask [MODE]`.
- `ls -l` shows the owner and group (their numbers) and the setuid,
  setgid and sticky letters (`s`, `S`, `t`, `T`).
- `persist` keeps each file's and directory's mode, owner and group in
  its tar header, and sets them again at boot where they are not the
  default. That costs nothing for the root archive's 0644 files.
- `tar` sets the modes its archive has.
- Busybox gains `chmod`, `chown` and `chgrp`.

**Tests.**
- **test-c4ix-modes** (`make test-c4ix-modes`; test-c4pc runs it too), at
  32 and 64 bits, on a disk and in the RAM:
  - the umask, 022 and 077, on what Busybox's `touch` and `mkdir` make;
  - the shell's `>` as before;
  - setuid and sticky;
  - `chown` with big ids, `chgrp`, and `chown -h` of a link;
  - a second mount, debugfs and e2fsck.
- **unixtest:** umask, a created file's and directory's modes, `fchmod`,
  `fchown`, and `chown` with -1.
- **test-lazy-root:** `persist` keeps a mode.

## File times, and the date (F2, 2026-12-13)

**Why the dates were 1970.** A vnode's `mtime` was never a time. It is a
counter that every create and every write advances: the order of changes.
`b4ke` uses it to know what is stale, and `persist` uses it to know what
changed since its last save. libc gave that counter as `st_mtime`, so every
file read as a few seconds after 1 January 1970. WinSCP, psftp and
`ls -l` all showed that.

**The kernel.** A vnode now keeps three times as well, in seconds since
1970 UTC: `wsec`, its bytes changed; `asec`, it was read; `csec`, it changed
at all. 0 means not known.
- A create or a write stamps `wsec` and `csec` with the date (`k_wall`). On
  a machine with no date they stay 0.
- A read from a file's start stamps `asec`, in the RAM. On a disk, an
  inode's atime is written only by `utime` (as Linux's `noatime` does),
  since a write for every read would cost too much here.
- `chmod` and `utime` stamp `csec`.
- **Disks:** a disk's file takes its inode's three times when its
  directory is listed. ext2 already wrote the date into the inodes it
  changed (`e2_now`).
- **Host files:** a host's lazy file has no known time of its own (0). The
  root archive's files carry the image's date (below) in their headers,
  which the unpack sets.
- `ST_MTIME` keeps its meaning, the order of changes. `stat` gives the
  times in new words, `ST_WTIME` 10, `ST_ATIME` 11 and `ST_CTIME` 12;
  `ST_WORDS` is now 13.
- `SYS_UTIME` 287 (path or fd, `{atime, how, mtime, how}`, flags) sets them.
  Each one is given, now, or left. It works on a disk's inode too. It
  counts as a change in the order of changes, so `persist` keeps it.
- `SYS_CLOCK` with 2 sets the date (`k_setwall`) over what the world
  window said, or where it says nothing.
- **The image's date** (`SYS_CLOCK` with 3, 2026-12-14). Every system file
  that vfsload leaves on the host (`/bin`, `/etc`, `/usr/games`) is lazy, so
  it has no time of its own. Until this was added, each one listed as 1970.
  - **The date** is when the root archive's contents last changed.
    `src/c4bb/tests/image-date.sh` reads `$SOURCE_DATE_EPOCH` if it is set;
    otherwise it takes the time of the last commit that touched the
    archive's sources; outside git it gives 0.
  - It is not HEAD's commit time. That would change the archive's bytes at
    every commit, and with them its id (`c4ix-root.tgz.id`), which `persist`
    compares with the copy it keeps on drive 1.
  - **The builds** (build-images.sh, disk64.sh) set it as the root
    archive's tar mtimes, and write it beside the archive as
    `c4ix-root.tgz.date` (vfsload reads the one beside the first archive
    it hands persist, which is `c4ix-root.tgz` for init `--dev` too).
  - **At boot,** vfsload reads that file before it makes any lazy file, and
    gives the date to the kernel with `uclock(3, {date, 0})`.
  - **stat** gives the date as all three times (`ST_WTIME`, `ST_ATIME`,
    `ST_CTIME`) of any file whose `wsec` is 0: a host's lazy file, or a
    file written on a machine with no date. `ST_MTIME`, the order of
    changes, is unchanged, so b4ke and persist are not affected.
  - **The rules** (vfs.c `vfs_setimgdate`):
    - It is set once: the first call that is accepted wins, and later
      calls fail.
    - Only root (effective uid 0) may set it.
    - It must be between 0 and a day past the date. A machine with no
      date has nothing to measure "a day past" by, so there any date of
      0 or more is taken.
    - A refused call returns -1.
  - **An older image** has no `.date` file. Nothing is set, and files with
    no time of their own read as before.

**libc.** `st_mtime`, `st_atime` and `st_ctime` are the real times.
- Where a time is not known, the order of changes stands in, as before.
  A program comparing two files still finds the newer one.
- Within a second, `st_mtim.tv_nsec` is the order of changes. It is one
  counter for every file, so two writes in one second still compare in
  the order they were made, as Linux's nanoseconds would.
- `utime`, `utimes`, `lutimes`, `futimes`, `utimensat` and `futimens` set
  times, with `UTIME_NOW` and `UTIME_OMIT`.
- `clock_settime`, `settimeofday` and `stime` set the date.

**The date from the network: `sntp`.** It is an SNTP client (RFC 4330):
one request to UDP port 123, three tries of 2 s, and the answer taken half
the round trip later than it says.
- `sntp SERVER` says the server's time and how far this machine's is from
  it. `sntp -s` sets the date from it.
- Dates run to 2106 (2026-12-23): NTP's seconds less 1970's, unsigned,
  count on through NTP's era rollover in 2036, and are held in a `long`,
  positive past 2038 at 64 bits (an `int` of them took its sign from bit
  31 there: c4lc-design 14.27). At 32 bits the clock is a 32-bit word and
  ends in 2038. `sntp -t NTPSECONDS [-s]` takes NTPSECONDS for a server's
  answer, with no network: a check of the arithmetic.
- The server comes from `/etc/ntp.conf`'s `server NAME[:PORT]` line, or is
  `pool.ntp.org`.
- **At boot:** init runs `sntp -b` on every machine with a network. It sets
  the date where the machine has none (most hosts give one through the world
  window, TLS0: libjs's page and node, c4pc-host, a PC's RTC, VMware's host
  time), and tries again for 30 s while the network comes up (DHCP's lease).
- An `always` line in `/etc/ntp.conf` makes `-b` set the date even where
  there is one: a PC whose RTC keeps local time (Hyper-V's does), or a VM that
  drifted. (Until 2026-12-26 init ran `sntp -b` only on a machine with no
  date, so `always` did nothing on a PC.)
- **Every so often:** `sntp -p SECONDS` sets the date now, then again every
  SECONDS (10 to 86400), quietly, trying again while there is no answer. It
  runs in a task of its own (`sntp -P` is the same in the foreground), so it
  goes on after the shell or SSH session that started it ends; `busybox
  pkill sntp` stops it. `sntp -p 3600` in `/etc/rc` keeps a clock that
  drifts right, and one that lost the time its VM was saved (Hyper-V's
  Save) right within the hour.
- With no network or no answer, the date stays as it was. Files written on
  a machine without a date have no time of their own (0), so stat gives
  them the image's date. libc's nanoseconds, the order of changes, still
  put them after the system's files.

**Tools.**
- `touch [-c] [-a|-m] [-d DATE|-r FILE] FILE...` is new. A DATE is
  `@SECS`, `YYYY-MM-DD` or `YYYY-MM-DD HH:MM[:SS]`, in UTC.
- `ls -l` shows when a file changed: `Dec 13 14:02`, the year for a date
  more than six months away, `-` where it is not known.
- `date -s DATE` sets the date.
- `persist` keeps each file's time in its tar header and sets it again at
  boot. `tar`'s extraction sets the times its archive has.
- Busybox gains `touch` and `stat`. Its `ls -l`, `cp -p` and ftpd's
  listings see the times through libc. sftp-server's do too (S7), so
  WinSCP and psftp show the real dates. A `put -p` (SETSTAT) keeps the
  file's time through `utimes`.

**Tests.**
- **test-c4ix-times** (`make test-c4ix-times`; test-c4pc runs it too),
  at 32 bits and 64:
  - a file Linux dated 2001 on a disk reads so;
  - a file written now has the date now, in its inode too (debugfs);
  - `touch -d`, `-r`, `@SECS` and `-c`, and Busybox's `touch -d`;
  - after a new mount, the disk's times are what C4IX set;
  - `date -s`, then e2fsck;
  - `/bin/sh`, one of the system's lazy files, has the image's date
    (`c4ix-root.tgz.date` on the disk it boots).
- **test-c4pc-sftp**, on VM 0 and on b, at c4pc.elf and c4pc64.elf:
  - a file put now lists as today's;
  - `put -p` of a file dated 2001 lists as `Feb  3  2001`;
  - `ls -l /bin/sh` shows the date in `c4ix-root.tgz.date` on the booted
    disk, not 1970.
- **test-c4pc-outside** (QEMU's network) runs `sntp` against an SNTP
  server on the host, which answers with a fixed date: `sntp` says it,
  `sntp -s` sets it, `sntp -p 10` sets it at once and again within 10 s
  of its being set wrong (and nothing more once stopped), and `sntp -b`
  with `always` in `/etc/ntp.conf` does
  too.
- **test-c4ix-tail** runs `sntp -t` at 32 and 64 bits: 2024, 2038-01-19
  03:14:08, 2040 and 2100 said, and `sntp -t -s` setting 2040 at 64 bits
  (2030 at 32), which `date +%s` gives back.
- **test-lazy-root:** `persist` keeps a file's time across a boot.

## Symbolic links (F1, 2026-12-13)

### The kernel

**The vnode.** A link is a `VN_SYMLINK` vnode. It keeps its target, a
path, in `data` and `size`, the way a RAM file keeps its bytes. Nothing
checks the target when the link is made: it may name nothing, or not yet.

**The walk** (vfs.c `vfs_walk3`). The walk goes a component at a time, as
before. When it meets a link it puts the link's target in its place and
goes on from there:
- a target that starts with `/` from the task's root (its chroot's);
- any other target from the link's own directory.

The rest of the path, after the link, is kept behind the target in a
buffer of two halves, which the walk takes turns writing. The buffer is
made the first time a walk meets a link, so a walk with no links costs
nothing more.
- **Limit:** 40 links in one walk, as Linux allows. Past that the walk
  fails with `ELOOP`.
- **Length:** a path of `PATH_MAX` (1024, its 0 too; plan-longnames M3)
  bytes or more fails with `ENAMETOOLONG`, as given and after a target is
  put in. A link's target is as long at most: a disk's link to a longer
  one (Linux's go to 4095) reads as `ENAMETOOLONG`, and so does a walk
  through it.
- **Not a directory:** a name looked up in a file now fails with
  `ENOTDIR`. Before, a create there made an entry under the file.

**`..` is physical.** Once a link is followed, the walk is in the real
directory, and `..` is that directory's parent. `cd` through a link and
`getcwd` gives the real path, as `pwd -P` does on Linux.

**Which calls follow a link at the end of a path:**
- They follow it: `open` (and `O_CREAT` through a link that names nothing
  makes what it names), `stat`, `chdir`, `chroot`, `exec`, `link`'s
  target, `chmod`, `mount`.
- They take the link itself: `lstat`, `readlink`, `unlink`, `rename` (at
  both ends), `symlink`'s own name, and `mkdir`'s look for what is there.
  `O_CREAT|O_EXCL` fails with `EEXIST` when any link is there.

**Where links can be:**
- **RAM:** anywhere a file can be, but not in `/proc` or `/dev`.
- **Disk:** an ext2 symbolic link, as Linux makes one (ext2.c
  `ext2_symlink`). A target under 60 bytes is a *fast* link, kept in the
  inode's block pointers; a longer one is a *slow* link, with a block of
  its own. The directory entry's file type is 7.
  - When a directory is listed, a disk's links are read in whole
    (`e2_backed`). The targets are short, and Linux-made links read the
    same way.
  - `link` and `rename` now give an entry its inode's real file type. They
    gave 1 (a file) to anything that was not a directory, which e2fsck
    would have called wrong for a link.
- **Host directories:** links the host has are followed by the host, as
  before. A link made in a host directory is a RAM entry there, like a
  file made there.

**The syscalls** (c4ix.h). The numbers are kept free for the plan; 283 is
free.

| | |
|---|---|
| `SYS_SYMLINK` 284 (target, path) | 0, or -errno: `EEXIST`, `ENOENT`, `ENOTDIR`, `ELOOP`, `ENOSPC`, `EROFS`, `EPERM` (in `/proc` or `/dev`) |
| `SYS_LSTAT` 285 (path, out, n) | `SYS_STAT`'s words for the link itself: `ST_TYPE` 4, `ST_MODE` `S_IFLNK\|0777`, `ST_SIZE` the target's length |
| `SYS_REALPATH` 286 (path, buf, len) | the path from `/` of what PATH names, every link followed: its length, or -errno |
| `SYS_READLINK` 272 | now reads any link, then `/proc/self/exe` and `/proc/N/exe` as before; it returns -errno (`EINVAL` for what is not a link) |
| `SYS_READDIR` 218 | an index with `RD_KINDS` (0x40000000) set gives 2 for a link. Without it a link is a 0, as programs from before links expect (`ls` used to print any non-zero as a directory) |

### libc

`symlink`, `symlinkat` and `readlinkat` (`AT_FDCWD`, or an absolute path,
until F4), `readlink`, and `lstat` are the kernel's.
- `realpath` is `SYS_REALPATH`. It was text only, with no links to follow.
- `O_NOFOLLOW` gives `ELOOP` when there is a link at the end.
- `readdir`'s `d_type` is `DT_LNK` for a link.
- `stat`, `lstat` and `open` take their errno from the walk (`ELOOP`,
  `ENOTDIR`, `ENAMETOOLONG`) rather than always saying `ENOENT`.

The bare machine's libc (bare.c) has no links: `symlink` gives `EPERM`,
and `lstat` is `stat`.

### Tools

- **`ln [-s] [-f] [-n] TARGET... NAME|DIR`** (new): makes hard links and
  symbolic ones.
- **`ls`**: `-l` (new) shows the type and mode letters, the link count, the
  size, and `NAME -> TARGET` for a link. Plain `ls` marks a link with `@`.
- **`cp -P`** copies a link as a link. `cp -r` does too, as GNU's `cp -R`
  does, so a link to a directory is never gone into and a loop cannot make
  the copy run for ever. `-a` is `-rP`.
- **The shell's `rm -r`** removes a link itself and leaves the directory it
  names. Inside a tree, links were already removed as files.
- **`tar`** (libarc's `arc_untar`) makes the links in an archive (typeflag
  `2`).
- **`persist`** keeps a link as a link (a ustar typeflag `2` entry, the
  target in its linkname), with its own stamp, and makes it again at boot.
  - A link whose target is over 100 bytes is not kept, and persist says so.
  - An older persist skips such entries, so a drive saved now still boots
    on an older system, without its links.
  - A link that names nothing is not taken for a deleted file.
- **The Files app** shows a link with an arrow on its icon, and the type
  "Link" or "Link to Folder". A link to a folder opens like a folder.
  Delete removes the link itself, never the folder it names.
- **Busybox** has `ln`, `readlink` (with `-f`) and `realpath` too, in
  `/usr/busybox/bin`. Its `ls -l`, `cp`, `mv` and `rm` see links through
  libc.

### Tests

- **unixtest** (`src/c4ix/libc/tests/unixtest.txt`), which test-libjs and
  test-c4ix-smp compare line by line, checks these in the RAM:
  - made and read;
  - followed, relative and absolute, to a directory, through a chain;
  - `lstat` against `stat`;
  - a link that names nothing, and a loop;
  - `O_NOFOLLOW`, `O_EXCL`, and `O_CREAT` through a link;
  - `rename` and `unlink` of a link;
  - `realpath`, and readdir's `d_type`.
- **test-c4ix-links** (`make test-c4ix-links`; test-c4pc runs it too) runs
  at 32 bits (`c4pc-host`) and at 64 (`c4pc-host64w`). It uses a disk
  that mke2fs made with Linux's own fast, slow, directory and absolute
  links, and checks:
  - C4IX's fast and slow links, a file made through a link, a hard link,
    a link that names nothing, and a loop;
  - `ln -f`, `mv`, `rm -r` and `cp -r`;
  - Busybox's `ln`, `readlink`, `realpath` and `ls -l`;
  - a link in the RAM to the disk;
  - a second mount, then debugfs and `e2fsck -fn`.

### Limits

- **Hard links:** a hard link to a link, made with `link()`, follows it.
- **Trailing `/`:** a path ending in `/` after a link at its end does not
  follow the link. Linux's `lstat("link/")` would.
