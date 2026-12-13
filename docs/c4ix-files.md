# C4IX's Unix file features

This page lists what C4IX has of a Unix system's file calls, and how each
one works. The plan behind it is helios `~/gate/plans/plan-basics.md`,
written 2026-12-13. The user approved steps F1–F5 of it. F6–F8 (FIFOs,
locks, `/proc/N`) and real users (plan-ssh's U, `plan-users.md`) are not
built yet.

The filesystems involved:
- **RAM**: `/`, `/tmp`, and the unpacked root archive (vfs.c).
- **disk**: ext2, a mounted disk or the system's own (ext2.c,
  docs/c4ix-ext2.md).
- **host**: lazy host files and directories (libjs's drive, `cli.js -w`, c4m).
- **`/proc` and `/dev`**: vnodes the kernel makes.

## What there is

| feature | state | step |
|---|---|---|
| symbolic links: `symlink`, `readlink`, `lstat`, `O_NOFOLLOW`, `realpath`, `ln -s` | RAM and disk (below) | F1, done |
| hard links: `link`, `ln` | RAM (`VN_LINK`) and disk (`ext2_link`); not directories | before F1 |
| real file times, `utime` and friends, `touch` | planned: mtime is still the order of changes | F2 |
| modes on create, `umask`, `fchmod`, `chown` stored | planned: create modes are 0644/0755 | F3 |
| permission checks, users | not here: plan-ssh's U | U |
| `O_CLOEXEC`, `dup3`, `pipe2`, the `*at` calls, `fstatvfs` on a disk's file | planned | F4 |
| `/dev/zero`, `/dev/full`, `/dev/tty` everywhere, `/dev/fd/N` | planned; `/dev/tty` and `/dev/stdin` are partly there (sys.c `sys_open`) | F5 |
| `truncate`, `ftruncate`, `fsync`, `rename`, `getcwd`, `dup2`, sessions | there | — |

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
- **Length:** a path longer than `PATH_MAX` (256) after a target is put
  in fails with `ENAMETOOLONG`.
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

- **Ownership:** `lchown` is still a stub. Owners come with F3.
- **Times:** a link's time is still the order of changes. Real times come
  with F2.
- **Hard links:** a hard link to a link, made with `link()`, follows it.
- **Trailing `/`:** a path ending in `/` after a link at its end does not
  follow the link. Linux's `lstat("link/")` would.
