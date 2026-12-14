# C4IX users: who a task is, and what it may do

C4IX is gaining real users in steps (the plan is helios `~/gate/plans/plan-users.md`, milestone U):

| step | what | state |
|---|---|---|
| **U1** | each task's user and group ids, kept by the kernel and inherited | **this page** |
| **U2** | file permissions checked: open, exec, unlink, rename, sticky `/tmp`, setuid programs | **this page** (on plan-basics' F3: modes and owners stored) |
| U3 | root-only calls (mount, raw disks, device registers, shutdown ...), signals by owner, the seat | planned |
| U4 | `/etc/group`, `id`, `su`, `passwd`, `login`, `adduser` | planned |
| U5 | doas | planned |
| U6 | non-root SSH logins | planned |
| U7 | console logins (`login on`) | planned |

**Files are checked (U2); the rest is not yet (U3):** a task that is not root may read, write,
run and change only the files its ids allow, but it can still mount disks, reach the device
registers, shut the machine down and signal anyone's tasks until U3.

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
tests that compare `ps -s` see no change. `top` and btop get a user column with U4.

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
  with no mode, or with fopen's 0666, and nothing gives it x afterwards, as Linux's linkers do),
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
- U3: the root-only calls (mount, raw disks, device registers, shutdown, `SYS_LAZYFILE`), signals
  by owner, a not-dumpable task's `/proc/N` and signals from its starter, and the seat.
- A program made on a disk by a tool that gives no mode (cc's output, `cp`) is 0644 there (F3):
  root runs it, anyone else needs a `chmod +x` first. In the RAM such a file has no mode of its
  own and is 0755.
- Nothing tests a `persist` save and boot with users' files yet (F3's modes are kept the same way
  for anyone's file).

**The test.** `make test-c4ix-perm` (test-c4pc runs it too; `src/c4pc/test-c4ix-perm.sh`) runs
`permtest` (`src/c4ix/libc/tests/permtest.c`, expected output `permtest.txt`): root makes files
of its own and of alice's with their modes, then runs itself as alice (1000, groups 1000 and 50)
and as bob (1001), each trying every row of the table above, then root again. In the RAM with the
MMU and without, and on an ext2 disk mounted `-o suid` (then mounted again, debugfs and e2fsck);
a disk mounted nosuid; and `/tmp`, `/root` and `/etc/shadow`'s modes. 32 bits: libc's tests are
not on the 64-bit disk.
