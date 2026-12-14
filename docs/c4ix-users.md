# C4IX users: who a task is

C4IX is gaining real users in steps (the plan is helios `~/gate/plans/plan-users.md`, milestone U):

| step | what | state |
|---|---|---|
| **U1** | each task's user and group ids, kept by the kernel and inherited | **this page** |
| U2 | file permissions checked: open, exec, unlink, rename, sticky `/tmp`, setuid programs | planned (needs plan-basics' F3: modes and owners stored) |
| U3 | root-only calls (mount, raw disks, device registers, shutdown ...), signals by owner, the seat | planned |
| U4 | `/etc/group`, `id`, `su`, `passwd`, `login`, `adduser` | planned |
| U5 | doas | planned |
| U6 | non-root SSH logins | planned |
| U7 | console logins (`login on`) | planned |

**Until U2 and U3 land, nothing is enforced:** a task that is not root can still do everything root
can. U1 only keeps the ids, so programs see the truth and later steps have something to check.

## The ids (U1)

Every task has, in `struct task` (`c4ix.h`):
- `ruid`, `euid`, `suid`: its real, effective and saved user ids;
- `rgid`, `egid`, `sgid`: the same for its group;
- `ngroups` and `groups[32]`: its supplementary groups.

**Where they come from:**
- A task the kernel makes (idle, init, the kernel's own) is root: uid 0, gid 0, groups `{0}`.
- A spawned task, a vfork child, a fork child and a thread start with their creator's
  (`task_credcopy`). `execve` keeps them. (Setuid and setgid programs come with U2.)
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
