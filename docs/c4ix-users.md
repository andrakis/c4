# C4IX users: who a task is, and what it may do

C4IX is gaining real users in steps (the plan is plan-users.md, milestone U):

| step | what | state |
|---|---|---|
| **U1** | each task's user and group ids, kept by the kernel and inherited | **this page** |
| **U2** | file permissions checked: open, exec, unlink, rename, sticky `/tmp`, setuid programs | **this page** (on plan-basics' F3: modes and owners stored) |
| **U3** | root-only calls (mount, raw disks, device registers, shutdown ...), signals by owner, `/proc/N`, the seat | **this page** |
| **U4** | `/etc/group`, `id`, `su`, `passwd`, `login`, `adduser`, and names where there were numbers | **this page** |
| **U5** | doas | **this page** |
| **U6** | non-root SSH logins, by password and by key, each as themselves | **done** (`sshd`, [c4ix-ssh.md](c4ix-ssh.md)) |
| **U7** | console logins (`console login on`) | **done** |

**Files are checked (U2), and calls (U3):** a task that is not root may read, write, run and
change only the files its ids allow, may not touch the machine itself (disks, devices, shutdown,
the network's settings), and reaches only its own user's tasks. **Users can be made, and become
themselves, at the shell (U4),** and log in as themselves over SSH (U6) and at the console (U7).

**Without the MMU none of this protects anything:** every task can write all memory, the
kernel's too. The calls refuse the same there, but that is bookkeeping.

## The ids (U1)

Every task has, in `struct task` (`c4ix.h`):
- `ruid`, `euid`, `suid`: its real, effective and saved user ids;
- `rgid`, `egid`, `sgid`: the same for its group;
- `ngroups` and `groups[32]`: its supplementary groups.

**Where they come from:**
- A task the kernel makes (idle, init, the kernel's own) is root: uid 0, gid 0, groups `{0}`.
- A spawned task, a vfork child, a fork child and a thread start with their creator's
  (`task_credcopy`). `execve` keeps them, but for setuid and setgid programs (U2, below).
- A vfork child has its own copy: a `setuid` between `vfork` and `execve` (what `login` and
  Dropbear do) changes the child only.
- A thread's ids are its leader's (`CRED(t)`, beside `FDT(t)`): a thread's `setuid` changes its
  whole process, as POSIX has it.

**Root** is an effective user id of 0, for changing ids as for everything else.

## SYS_CRED (300)

One call, with an operation in `args[0]` (`CR_*` in `c4ix.h` and `c4ix_user.h`):

| operation | arguments | does |
|---|---|---|
| `CR_ID` 0 | `args[1]`: 0 real, 1 effective, 2 saved uid; 3, 4, 5 the gids | returns that id |
| `CR_GET` 1 | `args[1]`: 6 words | the six ids, in that order |
| `CR_SETRESUID` 2, `CR_SETRESGID` 3 | `args[1]`: 3 words, -1 keeps one | root sets any; anyone else only an id it already has as real, effective or saved (Linux's rule) |
| `CR_GETGROUPS` 4 | `args[1]` a buffer of `args[2]` words | the groups, and how many; `args[2]` 0 asks only how many |
| `CR_SETGROUPS` 5 | `args[2]` groups at `args[1]` | root only; at most 32 |

It returns -1 when refused (libc: `EPERM`) and -22 for a bad argument (`EINVAL`). The number is
300, not 283: plan-basics' calls take 284-291, and U's start at 300 to leave room.

`SYS_TASKINFO`'s record carries the real and effective user at `TI_UID` (22) and `TI_EUID` (23).

## libc

`posix.c` now asks the kernel:
- `getuid`, `geteuid`, `getgid`, `getegid`;
- `setuid` and `setgid` (POSIX's: root sets all three ids, anyone else only the effective one,
  to its real or saved id), `seteuid`, `setegid`;
- `setreuid`, `setregid` (Linux's rules), `setresuid`, `setresgid`, `getresuid`, `getresgid`;
- `getgroups`, `setgroups`, and `initgroups` (through `getgrouplist` and `/etc/group`).

A program built with this libc needs a kernel that has `SYS_CRED`: an older kernel treats opcode
300 as illegal and ends the task. The images always carry a kernel and a userland built together.

## ps

`ps` shows a **USER** column (the effective user's name from `/etc/passwd`, else its number) once
some task is not root. While every task is root, its columns are the ones it always had, so the
tests that compare `ps -s` see no change. `top` does the same (U4).

## The test

`credtest` (`src/c4ix/libc/tests/credtest.c`, expected output `credtest.txt`) runs in
test-libjs and test-c4pc, with the MMU and without. Each line says what it checks:
- root's ids and groups at the start; `setgroups` and `getgroups`, and their limits;
- a vfork child that becomes 1000/100 and execs, while its parent stays root;
- a thread's `seteuid` seen by its whole process;
- a non-root process (`credtest drop`): the saved id taken back and then given up, every call
  it may not make refused with `EPERM`, and a `spawn`ed child that has its ids;
- `ps`'s record of each.

## File permissions (U2)

**One check.** `vfs_may(vn, want)` in `vfs.c` answers for every way into a file: the walk, open,
exec and the calls that change a file. `want` is `ACC_R` 4, `ACC_W` 2 and `ACC_X` 1, or-ed.
- **Root** (effective uid 0) may read and write anything and search any directory. It may run
  a file with any x bit, or any C4R program whatever its bits (C4IX's tools make their output
  with no mode, or with fopen's 0666, and nothing gives it x afterwards, as Linux's linkers do;
  Linux refuses root a file with no x bit at all), in the RAM or on a disk,
  or any file with no mode of its own, as before modes were kept (Busybox's shell runs a script
  itself when exec says it is no program).
- **Anyone else** is the file's owner, else in its group (effective or supplementary), else
  other, in Unix's order: the first that fits decides. A file of alice's that is 0070 is closed
  to alice even though her group may.
- **A file's bits** are `vn_perm(vn)`: its own (F3: a disk's inode, chmod's, a mode given at
  create), else the ones stat makes up (directories and programs 0755, files 0644, `/proc`'s
  0444, pipes and terminals 0666). Host files and the root archive's are root's.
- **The kernel's own walks** are root's: `vfs_kernel` set (console.c makes `/dev/pts/N` for
  whoever opened `/dev/ptmx`).

**Where it is asked:**

| call | needs |
|---|---|
| every directory a path goes through | x on it (`vfs_walk3`): `EACCES` otherwise, for `stat` too |
| `open` | r for reading, w for writing or `O_TRUNC`; a host file (not in the VFS) is root's alone to write |
| making an entry: `open(O_CREAT)`, `mkdir`, `symlink`, `mkfifo`, `link`'s new name | w and x on its directory |
| `unlink`, `rmdir`, `rename` (both names) | w and x on the directory; in a **sticky** one (01000) only the entry's owner, the directory's owner or root (`EPERM`); a directory moved to a new parent needs w on itself |
| `link` of someone else's file | read and write on it, and not setuid nor setgid with group x (Linux's `protected_hardlinks`): nobody links `/etc/shadow` or `su` into `/tmp` |
| listing a directory (`SYS_READDIR`, `opendir`) | r on it |
| `chdir`, `fchdir` | x on it |
| `chroot` | root only |
| `chmod`, `fchmod` | its owner or root; an owner not in the file's group loses the setgid bit it asked for |
| `chown`, `fchown`, `lchown` | root for the owner; its owner may give it a group it is in. A file given (by anyone, root too) loses setuid, and setgid where its group may run it |
| `utime` and the rest | a time given: its owner or root (`EPERM`); "now": anyone who may write it too (`EACCES`) |
| a write, or `ftruncate`, by anyone but root | takes setuid off, and setgid where its group may run it |
| `exec`, `spawn`, C4KE's spawn | x on the program (`SPAWN_ACCES` -4, libc `EACCES`; the shell says "permission denied", exit 126) |
| C4KE's `CK_VFS_GET` | r |
| `access`, `faccessat`, `eaccess` | the same check as the **real** ids, every directory on the way searched as them; `AT_EACCESS`, `eaccess` and `euidaccess` as the effective ones (`SYS_ACCESS` 301) |

Descriptors are checked once, at open, as on every Unix: a file opened before a `setuid` stays
open.

**Setuid and setgid at exec** (`task_execids`, from what the loader read, `loader_xmode`):
- 04000 makes the task's effective user id the program file's owner; 02000 with the group's x
  (02010) its effective group id the file's group. The saved ids then become the effective
  ones, as Linux's exec leaves them. A thread that execs makes them its process's.
- Not on a disk mounted **nosuid**: `mount` mounts a disk nosuid unless `-o suid` (a disk made
  elsewhere can hold a setuid-root program). `SYS_MOUNT`'s `args[2]` takes 2 for nosuid beside 1
  for read-only; `/proc/mounts` says `rw,nosuid`. Host files are never setuid.
- A task that changed ids so is **not dumpable** (`TF_NODUMP`) until it, or a task it starts,
  execs a program that does not: `SYS_MAPFROM` into its memory is root's alone, so nobody reads
  `su`'s password buffer. Its children inherit the mark.

**Errors.** The kernel now says why for these calls, as -errno, where it said -1:
`SYS_OPEN` -13 (`EACCES`, beside F6's -6); `SYS_MKDIR`, `SYS_CHDIR`, `SYS_READDIR`,
`SYS_FCHDIR`, `SYS_EXECVE` -13; `SYS_UNLINK` and `SYS_LINK` -2, -13, -16, -17, -18, -39 (and -1
for `EPERM`); `SYS_CHMOD` -13. libc's `open`, `link`, `unlink`, `rmdir`, `mkdir`, `chdir`,
`execve`, `access`, `chmod`, `fchdir`, `chroot` and `opendir` turn them into `errno`.

**The system's own modes:**
- `/tmp` is 01777 from boot (vfs.c): anyone makes files there; only their owner removes them.
- `/root` is 0700 and `/etc/shadow` 0600: a manifest line's value may end in `mode(NNNN)`
  (vfsload's `take_mode`), set once the entries are made, before `persist` lays the last
  session's modes over them.

**Not yet:**
- A program made on a disk by a tool that gives no mode (cc's output, `cp`) is 0644 there (F3):
  root runs it, anyone else needs a `chmod +x` first. In the RAM such a file has no mode of its
  own and is 0755.
- Nothing tests a `persist` save and boot with users' files yet (F3's modes are kept the same way
  for anyone's file).

**The test.** `make test-c4ix-perm` (test-c4pc runs it too; `src/c4pc/tests/test-c4ix-perm.sh`) runs
`permtest` (`src/c4ix/libc/tests/permtest.c`, expected output `permtest.txt`): root makes files
of its own and of alice's with their modes, then runs itself as alice (1000, groups 1000 and 50)
and as bob (1001), each trying every row of the table above, then root again. In the RAM with the
MMU and without, and on an ext2 disk mounted `-o suid` (then mounted again, debugfs and e2fsck);
a disk mounted nosuid; and `/tmp`, `/root` and `/etc/shadow`'s modes. 32 bits: libc's tests are
not on the 64-bit disk.

## Descriptors

**A descriptor does what it was opened for**, whoever holds it, root too: `read` wants one opened
`O_RDONLY` or `O_RDWR`, `write` one opened `O_WRONLY` or `O_RDWR`, and anything else is `EBADF`.
Files, pipes, FIFOs, terminals, sockets and devices alike. `vfs_fmay` (`vfs.c`) says so, in
`vfs_read`, `vfs_aread` and `vfs_write`, which every read and write ends in. The kernel's answer is
the -1 of a descriptor not open, and libc finds out that it is `EBADF` and not `EAGAIN`.

**Opened again** (`/dev/fd/N`, `/dev/stdin`, `/dev/stdout`, `/dev/stderr`; `sys_fdreopen`):
- a file, by its mode and the caller as they are now, whatever N was opened for, as on Linux. So
  somebody handed a descriptor on a file that is not theirs can use it and not open it again.
- a pipe, a terminal, a socket or the console, for no more than N was opened for: the end of a pipe
  that is read is not to be written. (Linux goes by a mode there too, and allows it.) A FIFO's and a
  terminal's own modes are asked as well.
- `/proc/N/fd/M` is a link to the file's path, so it is opened as the path is.

**The console's** 0, 1 and 2 are each for both, as a terminal's are on any Unix.

**The test.** `make test-c4ix-fd` (test-c4pc runs it too) runs `fdtest` against `fdtest.txt`, at 32
bits and at 64, with the MMU and without, in the RAM and on a disk.

## The boundary

**What a program hands the kernel is the program's own, or the call is refused.** With the MMU, every
address, length and string that comes from a program is checked in one place before anything in the
kernel follows it, and that check cannot be left out of a new call by forgetting:

| door | checked by |
|---|---|
| a system call | `sys_argsin` (`sys.c`), at the top of `sys_dispatch`. It has a line for every call, those without a pointer too: a call without one is refused |
| a C4KE call | `ck_argsin` (`c4ke.c`) |
| an opcode of the VM's, served for a protected program (`printf`, `puts`, `open`, `read` ...) | `sys_pmviolation` (`sys.c`) |
| the registers a signal, `vfork` or `fork` finds | `ck_signal_deliver` (`c4ke.c`), `sched_vfork`, `sched_fork` (`sched.c`) |
| a program's file | `mod_read` (`loader.c`): every section, symbol and patch is held against the file and the memory before it is used |

They share a few functions (`mmu.c`, "checking what a task hands the kernel"): `uaccess` (N bytes at
P, to read or to write: fewer than none is refused), `uaccessn` (a count of things, refused where the
bytes would not fit a word), `copyin`, `copyout`, `ustrcopy` and `uveccopy`.

**Copied, not only checked.** A program's other threads run on other processors while a call runs, and
can change what it was given after the check. So the kernel copies the arguments themselves, and
whatever it decides by: paths, a program's arguments and environment, the ids of `setresuid`, the
record of a `sendto`. What it only moves, a read's or a write's bytes, stays where it is, and that
memory cannot go meanwhile: freeing it takes the kernel lock, which the call has (for a program with
threads, or with memory lent to another task; any other program is in the call itself).

What a refused call gives is -1 (`EFAULT` where the call has a way to say so, `ENAMETOOLONG` for a
path over 1,023 bytes). `printf`'s `%s` of somebody else's memory prints `(efault)`. A signal that
cannot be delivered ends the task, as Linux's does.

**Waiting for a task** (`task_maywait`): the caller's child, its thread, or a task of its own user's.
Anybody else's is its parent's to wait for; root may wait for any.

**A terminal is whoever opened it's:** `/dev/pts/N` is 0620, its owner the user who opened `/dev/ptmx`
and its group `tty`, which nobody is in; root's, 0600, when nobody has it. `sshd` gives it to who
logs in. After `su` the terminal is still the first user's by that rule, so a program of the second
user reaches it as `/dev/tty`, or by the descriptors it has.

**`httpd` is `www`** once it has its port, if root started it (`nobody` where `/etc/passwd` has no
`www`, an `/etc` from before plan-nonroot's NR1 kept by upgrades): it serves what anyone on the
machine may read. With no directory given it serves `/var/www`.

**Without the MMU there is no boundary**, as above: these checks are not made.

**What it costs:** about 55 cycles a call, 1% to 4% of the calls measured (6% of `getpid` at 64
bits, the shortest there is); nothing to speak of for a `malloc`.

**The test.** `make test-c4ix-bound` (test-c4pc runs it too) runs `boundtest` against
`boundtest.txt`, at 32 bits and at 64: alice gives the kernel several hundred pointers, lengths,
formats, frames and programs that she should not, and the machine goes on with nothing of root's
changed. On two processors her second thread changes the ids under `setresuid`.

## Calls, tasks and the seat (U3)

**Root's calls.** `sys_refused` (`sys.c`) is asked once, at the top of `sys_dispatch`, and only
for a task whose effective user is not 0: root's path costs one compare.

| call | anyone but root |
|---|---|
| `SYS_MOUNT`, `SYS_UMOUNT`, `SYS_MKFS`, `SYS_BLKIO`, `SYS_FMAP` | -1 |
| `SYS_SHUTDOWN`, `SYS_IOPERM`, `SYS_LAZYFILE`, `SYS_RELAZY` | -1 |
| `SYS_HOSTNAME` to set (1) or take again (2); `SYS_CLOCK` to set (2, 3) | -1; asking is anyone's |
| `SYS_NETCTL` 1 (the address) and 5 (the gateway and DNS) | -1 |
| `SYS_NICE` | a nice as high or higher, for a task of the same user; else -101 (`UNICE_PERM`) |
| `SYS_AFFINITY` | a task of the same user; else -2 |
| `SYS_BIND` to a TCP or UDP port below 1024 | -13 (`EACCES`). A ping socket is anyone's |
| `SYS_CHROOT` | -1 (U2) |
| opening a host drive's file by its name, `1:NAME` or `B:NAME` | -13, but for drive 0 (the boot disk) and `N:.c4pc-drive` (what a drive is) |

- Drive 1 is why the last one is there: `persist` saves changed files on it, `/etc/shadow` among
  them, and a host file has no mode of its own. A drive that root mounts is read through its
  mount, as before.
- `SYS_SYNC`, `SYS_STATFS`, `SYS_TASKINFO`, `SYS_TASKARGS` and `SYS_CPUSTAT` are anyone's.

**Other tasks** (`task.c`):
- **Signals** (`task_maysig`): the sender's real or effective user is the target's real or saved
  one, or it is root; `SIGCONT` also within a session. This is Linux's rule, so whoever runs a
  setuid program can still stop it. It holds for `SYS_KILL` (a group too: those of it that may
  be signalled, `EPERM` if none), `SYS_INTR`, `SYS_WINSZ` 2 and C4KE's kill.
  - `SYS_KILL` says why: -3 `ESRCH`, -1 `EPERM`, -22 `EINVAL`. Signal 0 only asks.
  - The kernel's own signals (a terminal's keys, `SIGCHLD`, `SIGALRM`, shutdown) are not checked.
- **A terminal's foreground group** (`tcsetpgrp`), and the group a task joins (`setpgid`), must
  have a task of the caller's session in it, as POSIX has it. Otherwise a user's Ctrl-C could be
  aimed at root's tasks.
- **Looking into a task** (`task_mayinto`): `SYS_MAPFROM` and `SYS_FDGIVE` reach a task the caller
  started, as before, and now only one of the same user that is not a setuid program. An fd
  given to `su` could take the place of the `/etc/shadow` it has open.

**`/proc/N`** (`proc_own`, `vfs.c`) belongs to N's real user:
- `stat`, `status` and `cmdline` are anyone's to read. `status` gives the real ids now (it said 0).
- `fd/` (0500) and the links `exe`, `cwd` and `fd/M` are that user's and root's.
- **A setuid program's** (not dumpable, U2) is root's, and closed: 0500, its files 0400. `ps` still
  lists it, as `SYS_TASKINFO` is anyone's.

**The devices' registers** (`mmu_iopm`, `mmu.c`) follow a task's ids as they are now, with the MMU:
- the disks, the network card and the hypervisor: a task of root's that asked (`SYS_IOPERM`). One
  that asked and then became another user has them no more;
- the display and the sound card: root, and **the seat's user** (`seat_uid`), by real id;
- the CPU-local window: everyone.

A task that touches a register it may not have is ended, as by any bad pointer.

**The seat** is whoever sits at the machine. It is root's from boot; root gives it with `SYS_CRED`'s
`CR_SEAT` 6 (a user id, or -1 to ask), which U7's console login will do. `SYS_DISPLAY`'s take
follows it too. An SSH user gets neither the screen nor its keys.

**The tools** say it plainly: `mount`, `umount`, `mkfs`, `shutdown`, `reboot`, `c4si` (the installer), `vm`,
`persist`, `hostname NAME`, `date -s`, `sntp`, `ifconfig` to set, `sshd on`, `eject`, `detach` and
`hostcp` answer "only root may ..." (libc4ix's `uroot`), and so do `setup` and `pkg`'s install,
remove, upgrade and update. The desktop says that the screen is another user's. For a user, `df` and `mount` list the RAM and
the mounted disks, but not the host's drives, whose registers are root's.

**The test.** `make test-c4ix-priv` (test-c4pc runs it too) runs `privtest` against `privtest.txt`
with the MMU and without: alice tries each call, on root's task, bob's, her own and a setuid one
she started; then root does the same, and it works. With the MMU it also checks mapped memory,
the registers after a `setuid`, and the seat. Then a disk's raw sectors, and the tools. 32 bits,
as `permtest`.

## Users and their tools (U4)

**To make a user:**

    adduser alice          # asks for a password; -D: none yet, so no login
    adduser alice users    # ... and in a group that is there
    su alice               # root asks nobody's password
    passwd                 # as alice: her own, by the old one
    deluser alice          # her home stays

**The files**, as Linux has them:
- `/etc/passwd` has `root` and `nobody` (65534), and the servers' own users (plan-nonroot NR1): `www`
  80 (httpd, and the code engine's API it runs), `cedb` 81 (the code engine's database server) and
  `ftp` 82 (ftpserver's anonymous logins), each with no shell and no password. People start at
  1000, each with a group of the same number and name.
- `/etc/group`: `root` 0, `adm` 4, `tty` 5, `wheel` 10 (root is in it: doas's group, U5), `www` 80,
  `cedb` 81, `ftp` 82, `users` 100, `nogroup` 65534.
- `/etc/shadow` is 0600 root's, hashes `$5$`. `persist` keeps what changes in all three.

**The tools are Busybox's:**
- `adduser`, `deluser`, `addgroup`, `delgroup`, `chpasswd`, `id`, `whoami`, `groups` and `login` are in
  `/bin/busybox`, with their names in `/bin` (C4IX has none of its own) and `/usr/busybox/bin`.
- **`su` and `passwd` are `/bin/busybox-suid`**, a second Busybox that holds those two and nothing
  else. It is 4755 root's, and the only setuid program there is. It is part of the base system, so a
  machine installed without Busybox has them too (`sshd on` asks for a password by it). `busybox
  passwd` is still there, and is root's to use.
- Two patches (`third_party/busybox/patches`):
  - 0010: `adduser` makes a home 0700, not 02755, and leaves a directory that is there already
    alone (upstream's `adduser -h /tmp bob` gives him `/tmp`).
  - 0011: without the MMU, `su` and `login` refuse any user but root and say why, and `id` adds
    "(no memory protection)". An FTP login is refused the same way.

**A setuid file on the disk and in packages.** The manifest gives it `mode(4755)`. `mkpkg` puts
that mode in the package, `pkg` sets it, and `test-mkpkg` holds every package to having no other.

**Upgrading a system from before U4.** The `pkg` it has (the published 1-c4.1665 too) does not keep
setuid, so after the first upgrade `su` and `passwd` work for root alone until the new `pkg` has
mended them. As root:

```
pkg update
pkg upgrade
pkg repair        # the new base's pkg: /bin/busybox-suid becomes 04755
ls -l /bin/su     # -rwsr-xr-x root
```

Once is enough: the new `pkg` keeps the bit from then on.

**Names.** `ls -l` shows owners and groups by name, or a number no name is for
(`include/c4ix_pw.h`). `ps` and `top` name each task's user once somebody but root runs something.

**The shell:**
- Its prompt names its user where that is not root: `alice@control:/home/alice$`. Root's is
  `c4ix@...$` as it was.
- A login shell (its name starts with `-`: `su -`, `login`, an SSH server) sets `USER`, `LOGNAME` and
  `HOME` from `/etc/passwd` where whoever started it did not.

**FTP.** Busybox's `ftpd` becomes the user who logs in, so a user with a password can log in to a
server root started, and reaches what is hers.

**Logins.** Users other than root log in over SSH, by password or by key, as themselves (U6;
`make test-ssh`). With `console login on`, the console asks for a login at boot (U7;
`make test-c4ix-users`). `login` also works from root's shell (`login -f bob`).

**Automatic login** (plan-nonroot NR2). `console autologin alice` (root's to set; a line
`autologin alice` in `/etc/c4ix.conf`) makes the console's first login of each boot alice's, with
nothing asked: init runs `login -f alice` in place of the first `login:`. Once she logs out, the
console asks (`login:`), as with `console login on`, which the line implies. `console autologin
off` takes it out, `status` says it. It refuses root (root's console is `console login off`), a
user with no shell (`nobody`, the servers' users) and one that is not there. Without the MMU no user
but root may log in, so init says so once and the console is as it would be without the line. A
desktop boot's automatic login is the display's (plan-nonroot NR3): until then, a `--desktop` boot
does not use the line.

**The test.** `make test-c4ix-users` (test-c4pc runs it too) types at C4IX as a person would, at 32
bits, at 64, and without the MMU, the three at once: users made, `su` by root's word and by
password, a wrong one refused, what is root's and another user's refused, `passwd`, `login -f`,
and the user taken off again. Then a package with a setuid file, installed by `pkg`.

## doas (U5)

`doas` runs a command as another user (root unless `-u` says otherwise), after the caller's own
password, where `/etc/doas.conf` permits it. It is OpenDoas (ISC), vendored in
`third_party/opendoas` (its `README.c4` has the version, source and sha256), built by
`tools/doas-build.sh` into `/bin/doas`, 4755 root -- the second setuid program, beside
`busybox-suid`.

    doas id                # as a wheel user: asks her password, runs id as root
    doas -u bob whoami     # ... as bob
    doas -n true           # -n: fail rather than ask for a password

**`/etc/doas.conf`** (`man doas.conf`), 0600 root's, ships one rule:

    permit persist :wheel  # the wheel group may act as anyone, by their own password,
                           # asked again after 5 minutes (plan-nonroot NR5)

A rule may add `nopass` (no password), `cmd PATH` (that one command only), `as USER` (who it runs
as) and `keepenv`. doas refuses to run at all if the config is writable by group or other, or
owned by anyone but root -- which U2's permission checks make real.

**Authentication** is `/etc/shadow` (`getspnam` + `crypt`), no PAM. The password is read from the
terminal only (`/dev/tty` with `RPP_REQUIRE_TTY`, as upstream), so a script cannot pipe one in:
`/dev/tty` is the controlling terminal (a pty's, an ssh login's; or the console, for a task on it)
and, with neither -- the desktop Terminal's pipes, a script run with its output in a file -- opening
it fails (ENXIO, as Linux), and doas says "a tty is required".
doas logs each command it runs and each refusal.

**`persist`** (plan-nonroot NR5): a rule with it asks once, then not again for 5 minutes in the
same login session -- the same shell (its task id and its start time) and session -- and a second
Terminal or SSH login is asked for itself. `doas -L` forgets. `doas -n` (never ask) goes through
where the session has its 5 minutes, as `sudo -n` does (upstream 6.8.2 refuses -n first: the one
change to doas.c). The timestamps are files in `/tmp/.doas`, root's and 0700, which the kernel makes
at boot before any user could; `/tmp` is the RAM's on every C4IX, so a boot starts with none. Each
holds the clock since the boot and the date, and doas refuses one that either of them disagrees with.

**`sudo`** (NR5) is not sudo: it is not setuid, reads no sudoers, and keeps no rules. It turns the
forms of sudo people type into doas's and runs `/bin/doas`, whose rules are `/etc/doas.conf`:

| sudo | doas |
|---|---|
| `sudo CMD ...` | `doas CMD ...` |
| `sudo -u USER CMD ...` | `doas -u USER CMD ...` |
| `sudo -n CMD ...` | `doas -n CMD ...` |
| `sudo -i`, `sudo -s` | `doas -s` |
| `sudo -v` | `doas true` |
| `sudo -k`, `sudo -K` | `doas -L` |

Anything else of sudo's (`-E`, `-l`, `-e`, `-g`, `VAR=VALUE` before the command ...) it refuses by
name rather than half-do it: `sudo: -E is not supported here: C4IX's sudo runs doas`. `sudo -h`
says the table.

**Without the MMU** there are no real users (`su` and `login` refuse anyone but root), so doas has
only root to run it: it is built, but moot.

**The test** is part of `make test-c4ix-users`: a wheel user runs `doas id` as root by her
password, a wrong password is refused, a user not in wheel is refused, a `cmd` rule allows one
command and no other, and a group-writable `doas.conf` is refused. `persist`: not asked again in
that session, asked in another, forgotten by `-L`; `/tmp/.doas` root's 0700. `sudo`: by her
password, `-u bob`, `-k` then `-n` refused, and `-E`, `-l` and `VAR=VALUE` refused by name.

## A user in control (plan-nonroot)

The steps after U make C4IX run by a person who is not root: the servers as their own users, logins
that may be automatic, the desktop as its user, and the administrator's tasks through doas.

**What a user may do today** is held by `make test-c4ix-nonroot` (test-c4pc runs it too;
`src/c4pc/tests/test-c4ix-nonroot.sh`). At 32 and 64 bits, root makes alice, and as alice the test
tries each thing a person in control does: save the session (`persist save`), shut down, `vm`,
`ifconfig`, `pkg`, the installer, `sshd on`, the console's settings, `doas`, `sudo`, the desktop's
settings, a game's save, `/home`, `/var/run`; then alice takes the seat (`login -f`) and starts the
desktop. Each comes out as one line, "works" or what it said, held to `test-c4ix-nonroot.txt`.
That file says what is refused today; each step of plan-nonroot changes its own lines there.

**The servers' own users** (NR1). A server root starts becomes its own user once it has what it
needed of root's, by `udropto(NAME)` (libc4ix: the user's uid and gid from `/etc/passwd`, no other
group, all three ids, and root's way back checked gone):

| server | runs as | when it drops |
|---|---|---|
| `httpd` (and the API's `c4sp`, its child) | `www` | once it has its port |
| `cedb` | `cedb` | before it opens the store or takes its port. It only reads the store, which stays root's (`ceimport` writes it, as root): a broken server cannot change it |
| `c4exporter` | `nobody` | once it has its port: what it reads is anyone's |
| ftpserver's anonymous logins (`-a`) | `ftp` | Busybox's ftpd becomes it for each anonymous login |

Where an older `/etc/passwd` (kept by an upgrade) has no such user, each is `nobody` instead.

**A user's desktop** (NR3). With `autologin alice` (`console autologin alice`), a desktop boot
(`--desktop`) is alice's:
- init starts the machine's own helpers as root: `persist -d 60`, which keeps the changes; then
  `/bin/session -d alice /bin/desktop`, and on the console `top` (unless `--no-top`), then logins
  that do not take the seat (`login -S`).
- `session` (root's alone) gives alice the seat, becomes her as `login` does (her groups, gid and
  uid, `HOME`, `USER`, `LOGNAME`, `SHELL`, `PATH`, her home as the current directory, descriptors
  0-2 only) and runs the desktop; when it ends the seat is root's again. Without the MMU it refuses
  anyone but root, and init's autologin is not done at all.
- The desktop's settings are hers: `~/.config/c4ix/` (`desktop.cfg`, `notepad.cfg`, `ide.cfg`),
  where its first start copies the machine's `/etc` ones once. Root's desktop keeps them in `/etc`,
  as the machine's. `/etc/desktop.apps` (what is installed) stays the machine's.
- **Saving the session.** Saving is root's (drive 1's registers), so `persist save` by anyone else
  asks the daemon: a line into `/var/run/persist` (a FIFO, 0622 root's), and the daemon saves, at
  most once a second, and writes `/var/run/persist.done`, which the asker waits for (`persist:
  saved`). Where no daemon runs it says so. The desktop's Power Off saves this way.
- **Shut Down and Restart** are root's and the seat's: the person at the machine may stop it
  (`SYS_SHUTDOWN` for a real user id that is `seat_uid`), as logind allows; anyone else is told
  `only root, or the person at the machine (its seat), may stop it`.
- **Go > Log Out** ends the session (it is Exit Desktop on root's own desktop).
- **Acting as the administrator** (NR5b). Install C4IX and Upgrade C4IX run `c4si`, which is root's:
  on a user's desktop the desktop asks first. Where `doas -n` would let the user through (root, a
  `nopass` rule, or `persist`'s 5 minutes) it goes on; otherwise a password box ("Installing C4IX
  is the administrator's"), its text as stars and wiped once typed, whose answer the desktop types
  at `doas` on a pty of doas's own, its controlling terminal: doas reads a password from `/dev/tty`
  alone, which no pipe can be. The installer then runs each `c4si` as `doas /bin/c4si ...` on a
  pty of its own too (`desk_admin_spawn`, the Packages window's call): with persist, `doas -n`,
  which the timestamp lets through (it is the desktop's, doas's parent's); where doas asks each time
  (no `persist` in /etc/doas.conf), the password the box took, kept while the installer's window is
  open and wiped when it closes, typed when doas asks. Persist's 5 minutes over part-way, the
  installer's own box asks again and runs that c4si again. A wrong password, or a user not in
  wheel, is told so. (winkit's `wk_passbox`; until 2026-12-31 a rule without persist sent the user
  to a Terminal.)
- Machines and Networks drive the hypervisor's registers, which are root's: on a user's desktop
  they say so (`doas vm ...` works in a Terminal). The VMware clipboard is root's the same way, and
  a user's desktop goes without it.
- **The hypervisor's desktop is root's** (NR8, the user's choice: VM 0 as an appliance). The CD's
  hypervisor entries pass no `--live`, so VM 0's desktop is root's and Machines and Networks work
  there as before. Machines and Networks as root programs of their own, started through doas from a
  user's desktop, are a later plan (plan-machines-split).

**The graphical login** (NR4). A desktop boot that logs in at all -- `console login on`, or
`autologin` -- has `/bin/session -g` on the display, for good: it runs `desktop --greeter`, which
shows a login box and nothing else (no Go menu, no icons, no Terminal), and runs the session of
whoever the box lets in, then the box again once they log out. With `autologin alice` the first
session is hers, asked nothing (once a boot).

The box is not root's. `session -g` runs it as the `greeter` user (uid 83, group 83, no shell, its
password locked; `nobody` on a system upgraded from before, whose `/etc` has no greeter), giving it
the seat so that it may draw, with a pipe each way and nothing else: it cannot read `/etc/shadow`
and can only ask. The box:
- takes a name (a-z, 0-9, `_`, `-`) and a password, shown as stars, and lists the people
  (uid 1000 up with a shell);
- sends them up its pipe to `session` (`try NAME`, then the password's line), wipes the password,
  and shows the answer: `ok` (it ends, and `session` takes the seat back and starts their
  desktop) or `no WHY`;
- asks `session` for Restart and Shut Down.

`session`, root's, does the rest: it checks the password with Busybox's `cryptpw` against
`/etc/shadow`, given it on its standard input, never as an argument (`/proc/N/cmdline` is anyone's
to read), and wipes it once checked; after a wrong one it holds the next try back 2 s, and 3 s more
for each one after it in a row, whatever the box does; it says "Wrong name or password." either
way, and without the MMU lets only root in; it logs each try to `/var/log/auth.log` (0600 root's):
`greeter: refused: NAME`, `greeter: logged in: NAME`.

U7's `/tmp/c4ix-desktop` marker, which had a root console login start the desktop, is gone. A
desktop boot with neither line is root's desktop, as before.

**The test.** `make test-c4ix-session` (test-c4pc runs it too) boots a desktop at 32 and 64 bits
with `autologin alice`, a store and alice's home on an ext2 disk, and checks: the desktop is
alice's and started by `session`, `persist` root's, the console's root login leaves her the seat,
her settings folder is in her home, her `persist save` is done by the daemon, bob's `shutdown` is
refused and hers takes the machine down. Then a `login on` boot: keys typed at the greeter (a wrong
password, then hers a minute later) give alice's desktop; meanwhile `ps` shows the box as
`greeter`, not root; the box drew its refusal; auth.log has both, and the greeter user is uid 83
with no shell and a locked password. In the autologin boot alice (in wheel) opens Go > Install
C4IX... from a drive that says it is c4pc's disc: the desktop's box refuses a wrong password,
takes hers, and doas runs c4si for her.

**The installer's account** (NR6). Both installers ask for the person who uses the machine: the
text one on its own screen ("4. Your account"), the graphical one on its Confirm page: a login name,
a full name (text), the password twice (stars), "log in by itself at boot" and "ask my password
for administrator tasks" (on by default). The password is hashed at once with Busybox's `cryptpw`
(on its standard input) and wiped; the answers carry `user=`, `fullname=`, `pwhash=`,
`autologin=` and `admin=` (docs/c4ix-install.md), written 0600. With a name, c4si writes the new
disk's:
- `/etc/passwd`, `/etc/shadow`, `/etc/group`: the system's own users and groups (below 1000, and
  from 65534) and the person, uid 1000, a group of their own, in `wheel` and `users`. The running
  system's people (the live CD's `live`) are not copied. **Root's password is locked** (`root:*`):
  the person is root by doas.
- `/etc/doas.conf` (0600): `permit persist :wheel`, or `permit nopass :wheel`.
- `/etc/c4ix.conf`: `login on`, and `autologin NAME` where asked.
- `/home/NAME`, theirs and 0700.

An upgrade keeps `/etc/group`, `/etc/doas.conf` and `/etc/c4ix.conf` as it kept `passwd` and
`shadow`. **An upgrade of a disk with root alone** (decision 11; `c4si --probe` says `@people
DISK N`) offers the account too, skippably: given one, c4si adds the person as an install does,
but leaves root's password as it was (the disk's owner may log in by it). A disk with people
already gets none added, and a warning.
`make test-c4pc-install` types an account into each: the text installer's (step 5: pat, logging
in by herself) and the graphical one's (step 7: kim).

**The live system's person** (NR7). The CD's live entries (the desktop's and the text consoles') and
the web page's C4IX pass init `--live`. At each such boot init makes the system's person where /etc
has none yet: `live`, uid 1000, its password locked, its home `/var/live` (0700, RAM: persist
keeps it on the page), `permit nopass live` first in `/etc/doas.conf` (root's by doas with no
password, as on every live CD), and `autologin live` in `/etc/c4ix.conf` unless it names another.
So the live desktop and the text consoles are live's, asked nothing; the installers run c4si
through doas without asking. The images and the packages have no `live`, and c4si does not copy
the running system's people, so an installed disk never has one. Without the MMU the boot is
root's as before (init says why). Not live: the CD's install entries (root's `setup` and
`desktop --install`, as before) and the hypervisor's: VM 0's desktop stays root's (NR8, above).

**Games' saves** (NR9). A game's own folder, `/usr/games/NAME`, is root's (and on the CD and the
page, the host's): a user cannot keep settings or saved games there. So each game's C4IX glue
changes into `c4_gamedir("NAME")` (`src/c4ix/libc/include/c4games.h`, header-only) where it
changed into `/usr/games/NAME`:
- for root, or where there is no `HOME` (the bare machine, C4DOS), the game's own folder, as before;
- for anyone else `~/.local/share/games/NAME`, made and filled once from the game's folder: its
  small files (up to 1 MB: settings, saved games from before) copied, so the game writes them as the
  person's; its data linked; a folder in it (Quake's `id1`, Rise of the Triad's `darkwar`) made and
  filled the same way, one level down. Sources and their papers (`.c`, `.h`, `README`, `LICENSE` and
  the like) are linked however small, and so is a folder that has any: on the CD and the page
  `/usr/games/NAME` is also the game's repository, for the IDE's Code tab. What the game's folder
  gains later is added at the next start; what the person has is never replaced. `C4GAMES_DIR` names
  another place than `/usr/games`.

Doom, Wolfenstein 3D, Rise of the Triad (and its registered `darkwar`), Tyrian, Quake, Duke Nukem 3D,
Shadow Warrior and Blood do so (their forks' `c4` branches). Not changed: the `-home`/`--home`
modes, which play a person's own copy from `/home`, and the BSD games' score files.
`gamedirtest` (in test-c4ix-nonroot) checks c4_gamedir as root and as a user.

