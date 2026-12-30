# Linux for Linux-on-OpenRISC guests

c4pc's Linux guests (pc/hvor1k.c) and c4or1k (src/c4or1k) run jor1k's
machine. This folder builds that machine's kernel ourselves, from named
sources, so that what ships comes with its source.

## What it is

Mainline Linux **5.8**, built by **jor1k's own 2020 recipe**: the `linux`
target of the Makefile in jor1k's `or1k-toolchain` (s-macke/jor1k-toolchain,
August 2020). The recipe's steps, in order:

1. `make ARCH=openrisc defconfig`
2. Four seds: the touchscreen and RTC drivers lose `depends on ARCH_LPC32XX`
   (`#`); HZ_100's default HZ becomes 50; random.c's `random:` notices are
   commented out.
3. Copy in three files from this folder: `CONFIG_LINUX` as `.config`
   (then `c4pc.config`'s lines after it: c4pc's own, below),
   `or1ksim.dts` as `arch/openrisc/boot/dts`, and `opencores-kbd.c` as
   `drivers/input/keyboard`.
4. Apply `dummy_sound.diff` and `move_protection_fault_new2.patch`, restore
   `mm/fault.c`, then apply `linux-ptrace-peekuser.diff` and
   `linux-ptrace-headers.diff`.
5. Build: `make ARCH=openrisc CROSS_COMPILE=or1k-linux-musl-`, then
   `objcopy -O binary vmlinux vmlinux.bin`.

The seven files here are the recipe's own, unchanged. `build.sh` runs the
steps.

**c4pc's own lines** (`c4pc.config`, since 2026-12-31): appended to
`CONFIG_LINUX` before `olddefconfig`, so that the recipe's file stays as it is.
There is one: `CONFIG_SYSVIPC=y`, System V IPC (shmget, semget, msgget), which
PostgreSQL and other Unix software need (plan-or1kpg Q1, the user's choice). It
adds IPC code and no device, so the machine is the same.

| | |
|---|---|
| Source | `linux-5.8.tar.xz` from https://cdn.kernel.org/pub/linux/kernel/v5.x/, sha256 in `SHA256SUMS` (it matches kernel.org's sha256sums.asc) |
| Compiler | the or1k-linux-musl gcc 4.9.1 toolchain the guests' programs were built with (gcc 4.9.1, GNU ld 2.25) |
| Version | `Linux version 5.8.0 (c4pc@c4pc) (or1k-linux-musl-gcc (GCC) 4.9.1, GNU ld (GNU Binutils) 2.25) #1 Sun Aug 2 14:19:28 PDT 2020` |

The build's user, host and time are fixed, so two builds give the same bytes.
Built twice on Debian 13 (penguin), vmlinux.bin's sha256 was
`9c9665466c2122cd484f029619cbc6ec764b0fb3bc518183e1b860feb77391cf` both times
(before c4pc.config, the recipe alone gave `5ffa32f9...` (5ffa32f944b1da6252f1e7dc91d9a100a48dc844d21fe021fbf4eed84f221065), c4pc-18e2ed59's kernel).

It boots on c4or1k to the shell in 2.6 s (natively, 64-bit host). It passes
every step of test-c4pc-or1k (b1-b7). Its filesystems are jor1k's earlier
kernel's, less FUSE, which this config does not build. Adding FUSE is a later
change to c4pc.config; CONFIG_LINUX itself stays the recipe's, unchanged.

Its device tree is built in (`OPENRISC_BUILTIN_DTB="or1ksim"`):
- RAM is `0x01F00000`. c4or1k's boot.c patches that cell to the machine's
  memory size.
- Devices are at jor1k's addresses.
- The command line puts the root on 9p over virtio, and the console on the
  UART at 0x90000000.

## Building

```
make or1k-kernel        # into .c4pc/or1kkernel, from OR1K_DL (default ../or1k-dl)
bash src/c4pc/or1k/kernel/build.sh linux-5.8.tar.xz or1k-gcc-musl-4.9.1.tbz OUT
```

`make or1k-set`, and so `make c4pc.iso`, runs `make or1k-kernel` first, through
kernel.sh. It needs `OR1K_DL`, a downloads folder: on helios that is
`~/git/or1k-dl`, which penguin and talos share. That folder holds
`linux-5.8.tar.xz`, `or1k-gcc-musl-4.9.1.tbz` (their sha256s are in
`SHA256SUMS` here) and `build/`, a cache with one kernel for each recipe. The
cache is keyed by the sha256 of this folder's files, all but this README.

A worktree whose recipe is in the cache copies its kernel in a second. A
changed recipe builds once, with build.sh: about 4 minutes on 3 processors,
and about 1.7 GB under `$HOME`, never `/tmp`. Build it on penguin, through
c4-lock.

It is the guests' kernel: `make or1k-set` (and so the ISO) takes
`.c4pc/or1kkernel/vmlinux.bin`, and stops if it is not there, rather than
fall back to jor1k's prebuilt kernel, which nothing we publish carries.
- `C4OR1K_KERNEL=jor1k` uses jor1k's kernel instead, for tests only
  (`make test-c4pc-or1k C4OR1K_KERNEL=jor1k`).
- `C4OR1K_KERNEL=FILE` uses another vmlinux.bin.

## Licence

Linux, and every file here except this README and build.sh, is GPL-2.0.
opencores-kbd.c is GPL-2.0-or-later.
