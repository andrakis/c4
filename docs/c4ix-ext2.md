# C4IX on a disk: a block device, ext2 in the kernel, file modes

Status, 2026-11-23: sections 1 to 4 are built, and 5's modes are kept and
shown but not yet enforced; 6 and 7 are to come.

| status | what |
|---|---|
| done | the block device (blk.js, c4pc's dev.c; `--disk FILE.img` on cli.js and c4pc-host, a PC's IDE disks on c4pc), the kernel's blk.c and /proc/disks |
| done | ext2 in the kernel (ext2.c): read and write, 1, 2 and 4 KB blocks, indirect blocks to triple, directories, links, rename, a mode; mkfs |
| done | mounted into the VFS (vfs.c): `mount hdN DIR`, `mount -r`, `umount`, /proc/mounts, `df`, `mkfs`, `chmod`; every disk unmounted clean at shutdown |
| *measured* | a disk Linux's mke2fs made (1 KB and 4 KB blocks) and one C4IX's mkfs made: listed, read, written (mkdir, cp, cp -r, mv, rm, chmod) and unmounted, and `e2fsck -fn` finds nothing wrong with any; debugfs reads the copies back byte for byte. On c4pc-host with and without the MMU and on 4 threads, on libjs's cli.js, and on c4pc64.elf in QEMU with an IDE disk |
| done | MBR partitions as devices (blk.c: hd0p1 ...), and `c4si`, the installer (docs/c4ix-install.md; `install` until 2026-12-20): the system on the disk, / its ext2 (`--root`) |
| done | a disk's file past 1 MB written to the disk as it is written (vfs.c `e2_spill`, `e2_write_through`; ext2.c `ext2_pwrite`), so one bigger than the memory can be: an 18 MB copy on a 64 MB machine |
| done | mmap of a disk's file (7): plan-mmap.md, docs/c4ix-mmu.md "mmap" |
| not yet | modes enforced (read-only, execute bits), `ls -l`; /dev/hdN; the page's disk; / on the disk (6) |


C4IX's files are RAM (src/c4ix/vfs.c). What lasts is persist's tars on
host drive 1 (src/c4ix/user/persist.c), and the boot disk and a CD are
host drives it reads but never writes. This is the plan for a filesystem
C4IX keeps itself, on a disk, written as it changes: ext2, the second
extended filesystem, which Linux, GRUB and e2fsprogs all know, so the
disk is never a mystery (mke2fs makes one, e2fsck checks what C4IX
wrote, debugfs and a loop mount show it).

## 1. A block device

A machine's disks, as sectors: a window of registers at 0x540, between
the MMU's (0x500) and the CPU-local window (0x800). The kernel's alone:
a user task does not reach it (its IOPM has no bit for it).

| address | name | |
|---|---|---|
| 0x540 | BLK_COUNT | r: block devices fitted |
| 0x544 | BLK_SEL | r/w: the selected one, from 0 |
| 0x548 | BLK_SECTORS | r: its 512-byte sectors |
| 0x54c | BLK_FLAGS | r: 1 read-only, 2 removable, 0x100 commands of 1 MB, 0x200 discards (BLK_CMD 4) |
| 0x550 | BLK_LBA | w: the first sector of the next command |
| 0x554 | BLK_NSECT | w: how many |
| 0x558 | BLK_ADDR | w: where in memory (the kernel's: physical) |
| 0x55c | BLK_CMD | w: 1 read, 2 write, 3 flush, 4 discard; r: 0 done, -1 failed |

INFO says the window is there with C4I_BLK (0x200000). A command is
synchronous: the write to BLK_CMD returns when the sectors have moved.

- **c4pc on a PC**: each IDE disk that is not the store (pc/store.c) is
  one, by ATA PIO (LBA28, then LBA48 past 128 GB). The store keeps its
  disk for persist until ext2 replaces it (section 6).
- **c4pc-host and cli.js**: `--disk FILE.img`, a disk image, read and
  written in place.
- **The web page**: later (an image kept in IndexedDB, written back as
  it changes).

The kernel's side (blk.c): the devices, and a cache of blocks in the
heap, least recently used first, written through.

**Discard** (plan-trim, 2026-12-26). BLK_CMD 4 says BLK_NSECT sectors at
BLK_LBA are no longer needed, to a device whose BLK_FLAGS has 0x200: on
c4pc a sparse image of a hypervisor's guest (docs/c4pc-hypervisor.md),
whose blocks then go back to VM 0's disk; a device with a `discard` hook
(c4pc.h's blkdev) in general. It is a command that waits, so it is
ordered after every command queued before it and before every one after.
A kernel looks for the flag first (blk_discard), so an older machine is
never sent one, and an older kernel never sends one. ext2 notes the blocks
bfree frees (runs, 256 a mount) and sends them at the commit, after the
bitmaps and inodes are on the disk, each block still free in its bitmap.
`fstrim [-v] [DIR]` (SYS_FSTRIM) sends every free block of a disk: what
was freed before, or not noted; `fstrim --off DIR` stops the sending as
blocks are freed (tests), `--on` starts it again.

## 2. ext2 in the kernel

ext2.c, revision 1 as mke2fs makes it with `-t ext2`: 1, 2 or 4 KB
blocks, block groups with their bitmaps and inode tables, inodes of 128
or 256 bytes, direct blocks and single, double and triple indirect
ones, linked-list directories (no htree: read as linear, which htree
directories still are), symlinks fast and slow. No journal (that is
ext3), no extents (ext4). Features C4IX does not know make it refuse
the disk, or mount it read-only where they are read-only compatible.

Extended attributes in a block of their own (an inode's `i_file_acl`)
are kept, not read. Linux makes them, and `mke2fs -d` copies each
file's own: on an NFS share, every file has a `system.nfs4_acl`. When
the inode goes (unlink, rmdir, a rename over it), its attribute block
is freed, or its count of the inodes that share it drops (ea_drop, as
Linux's ext2_xattr_delete_inode). The check at mount marks the block
used, and a fast symlink is one with no blocks but that one. Before
2026-12-14 the block was left marked used when its inode went: e2fsck
found "block bitmap differences" on every test-c4pc that Argus sent to
talos, which runs it in helios's tree over NFS.

- Read: the superblock and group descriptors at mount, an inode, its
  blocks, a directory's entries, a lookup.
- Write: blocks and inodes allocated from the bitmaps (near the parent's
  group), the counts in the group descriptors and the superblock kept,
  a directory entry added (in a block with room, else a new block) and
  removed (merged into the one before), truncate, unlink, link, rename,
  mkdir and rmdir, the mtime and ctime set from the clock.
- Consistency: every change is on the disk within 250 ms of the operation
  that made it (ext2_commit, after each of the VFS's, waits E2_COMMIT_MS
  so that what the operations of a moment change is written once; sync,
  fsync, an unmount, the write-behind's runs and a punch commit at once):
  a file's own blocks as they are written, then at the commit the
  bitmaps, then the other metadata, each run of adjacent blocks one
  command, so a block is marked used before anything on the disk points
  at it, and a machine stopped part way leaves a disk e2fsck repairs. A
  block freed since the last commit is not made again until the next
  (the disk may still have it in a file), and a block put out of the
  cache meanwhile goes after its bitmaps. plan-editors-speed (item 3,
  2026-12-28): closing mc's viewer was 50 one-block writes and is 14,
  five small files made 41 and make 11; a machine killed in the middle
  of writing leaves what e2fsck -fn finds clean, its counts aside. The
  superblock's counts are written at most once a second (and at sync and
  unmount); it is marked not clean while mounted (s_state), clean at
  unmount, so a disk never unmounted is checked.
- Cost (2026-11-24): the metadata cache was written through, so each
  block a write made wrote its bitmap, its group's descriptors and its
  indirect block again, and balloc searched the bitmap from its start
  for every block. `vm mkdisk` of 64 MB made 52,264 disk commands (267
  MB for 64) and ran 940 M instructions; with the cache written back at
  the commit, balloc starting from the block after its last, and runs of
  128 KB, 825 commands (67 MB) and 190 M (c4pc-host -s's "disks:" line;
  ~/i386probe/e2bench.sh on helios). Copying /bin twice: 9,060 commands
  to 1,496. `install` (c4si now) is still 2.6 G instructions for its 221 MB, the
  CPU's more than the disk's: not yet profiled.
- mkfs: `mkfs hd0` (src/c4ix/user/mkfs.c, the kernel's ext2_mkfs through
  SYS_MKFS), so that a blank disk in a VM can be made one without Linux:
  rev 1, 128-byte inodes, an inode for every 8 KB, sparse superblock
  backups, filetype in directory entries, a root and lost+found.

## 3. Into the VFS

(2026-11-23: what is written is the RAM's until its last writer closes it
only up to 1 MB. A file that grows past that is written out and let go
of, and from then on, as for a disk's file not in RAM, each write goes to
the disk at once: docs/c4ix-install.md, "Big files".)

A mounted ext2 is a directory whose vnodes are backed by the disk, as a
host directory's are backed by the host (vfs_lazydir, vfs_lazyfile), and
the VFS's machinery for those carries over:

- A vnode gets a backing: the filesystem and the inode number. A
  directory is listed from its entries when it is first looked in
  (vfs_dirlist's way); a file is lazy until it is read, and then read in
  whole (vfs_fill) or, a big one, a range at a time (vfs_span_read's
  way), and kept as a cache the memory can take back (backed).
- A write makes the file RAM's (vn_unback), as now, and it goes to the
  disk when the last writer closes it, and at sync: the inode's blocks
  rewritten, grown or cut to the new size. A big file being written is
  RAM's until then.
- A file's length is `size` while it is in RAM and `e2size` while it is
  only on the disk (VN_END). When memory is short and the cache lets a
  file go, vn_drop copies one to the other. Until 2026-12-16 it did not:
  a file made or changed since the boot then had the length it had when
  the disk was listed, 0 for a new one. It read as empty or cut short,
  and `>>` wrote over its start on the disk. A file that the disk cannot
  read stays on the disk, and the read fails; it used to become an empty
  file in RAM. `make test-c4ix-dropped` holds both (in test-c4pc too).
- mkdir, unlink, rmdir, rename and link in a mounted directory are made
  on the disk at once, and in the vnode tree.
- One vnode an inode (2026-12-25). A file the disk gives two names (a
  hard link made before the boot, or by another system) was two vnodes,
  one an entry: a file grown or cut by one name kept its old size by the
  other, and what a writer of one held in RAM the other read as the
  disk's old bytes. Now a file with more than one name on the disk goes
  into an index by its inode when it is listed, and each of its other
  names, as its directory is listed, is a link to it, as link() makes
  one: one size, one copy in RAM, one write-back. A name unlinked while
  its file is open, with its other name in a directory not looked in
  yet, leaves the file nameless till that name is listed or the file is
  closed. stat's link count is the inode's. FIFOs and symbolic links with
  two names are still two vnodes. `test-c4ix-diskspeed` holds it.
- A file open with no name (2026-12-31, plan-perl P5). unlink of a file's
  last name while it is open, or its bytes held, and a rename over it,
  were refused with EBUSY: Perl's temporary files, which it unlinks
  while it has them open, and `perl -i`, which renames its new file over
  the one it is reading, failed. Now the name goes and the file stays,
  an orphan with no name, read and written through its descriptors till
  the last of them closes (vfs.c vn_orphan, vn_orphan_gone), in the RAM
  and on a disk; fstat's link count is 0. On a disk the inode keeps its
  blocks with no links, on the superblock's list of orphans as ext3
  keeps it (`s_last_orphan`, each inode's dtime the next: ext2_orphan),
  and is freed at the last close (ext2_orphan_drop). What changes in RAM
  is not written to it. A machine stopped with one open: the check at
  the next mount frees what has no links, and a clean mount (an unmount
  that was forced) frees what the list holds. An open directory still
  cannot go. `test-c4ix-openunlink` holds it.
- Times (2026-12-13, docs/c4ix-files.md F2): a disk's file has its
  inode's mtime, atime and ctime (ext2_stat's last three words), and utime
  writes them (ext2_utime). ext2 stamped what it changed with the date
  already (e2_now); now stat says so.
- Symbolic links (2026-12-13, docs/c4ix-files.md): `symlink` makes an
  ext2 link, fast (its target in the inode, under 60 bytes) or slow (a
  block of its own), file type 7, as Linux makes them (ext2_symlink). A
  directory's links are read in whole when it is listed, and the walk
  follows them. link and rename give an entry its inode's own file type
  (they gave a link a file's 1, which e2fsck calls wrong).
- rename (`SYS_RENAME`, vfs_rename) moves an entry anywhere on its own
  disk -- ext2_rename moves a directory's `..` and the link counts -- and
  replaces a file, or an empty directory, at the new path. To another
  filesystem or across a mount it says EXDEV, and the shell's `mv`, as
  Busybox's, copies instead and removes what it copied: between the RAM
  and a disk, and between two disks (src/c4pc/tests/test-c4ix-mv.sh, which runs
  both mvs).
- Names: up to 255 bytes, as ext2 and Linux allow (`VN_NAME_MAX`, its 0
  too; plan-longnames). A vnode keeps a name of up to 31 bytes in itself
  and a longer one in a block of its own (vfs.c `vn_setname`). A longer
  name than 255 is refused with ENAMETOOLONG when it is made or looked up,
  in the RAM and on a disk, never cut to fit. `SYS_READDIR`, whose buffer
  is 64 bytes, numbers only the names that fit it: a program built for it
  sees a directory without its longer names, and never a name cut short.
  `SYS_READDIR2` gives every name whole, many to a call, and libc's
  opendir reads with it: `NAME_MAX` is 255 and `d_name` 256 bytes. A
  program built before that calls `readdir`, `scandir` and `alphasort` in
  /lib/libc.c4s by those names and gets the 64-byte dirent it was built
  for, with the names that fit it; libc.h names the new ones
  `__readdir_l`, `__scandir_l`, `__alphasort_l`. A path is up to 1023
  bytes (`PATH_MAX`, M3): four levels of the longest names; /proc/mounts
  is as long as its mount points' paths. Before M0 such names were cut to 63 bytes: two that began alike became
  one, and the cut name matched neither on the disk
  (src/c4pc/tests/test-c4ix-longnames.sh).
- stat gives the inode's mode, size, links and number, and a device of
  its own (4), which persist does not go into: the disk is its own
  persistence.
- Mounting: `mount hd0 /mnt/disk` (mount.c, the CD's mount, taught
  ext2; SYS_MOUNT), `umount` writes what is dirty and marks the disk
  clean (SYS_UMOUNT), and so does the kernel's shutdown for every disk
  still mounted. Not yet: at boot, an fstab on the disk or the kernel's
  command line mounting it at /home, or at / (section 6).

What a user task asks of the kernel: SYS_MOUNT (248: disk, path,
read-only), SYS_UMOUNT (249: path), SYS_MKFS (250: disk, block size,
label), SYS_STATFS (251: path, seven words: block size, blocks, free,
inodes, free, read-only, disk), SYS_SYNC (252), SYS_CHMOD (253: path,
mode).

Found on the way: a file read a range at a time must not have the disk
read straight into the caller's buffer (under the MMU a user task's
address is not memory's): ext2_read reads into the kernel's own and
copies.

## 4. Devices as files

/dev/hd0, /dev/hd1 ...: a block device read and written as a file, for
dd. Not yet: mkfs is the kernel's instead (SYS_MKFS), and /proc/disks
lists the devices. A device file past 2 GB wants 64-bit positions, which
a kernel built with C4IX_LFS has (docs/c4ix-lfs.md): the native 64-bit
build's, and a 32-bit one's where it is asked for.

## 5. Modes

(2026-12-13, F3: what is below is now so for modes and owners, each
inode's mode, uid and gid kept, its uid and gid's high halves too, and
chown writing them; but nothing is enforced yet, not even the write and
execute bits: plan-users' U checks them. docs/c4ix-files.md.)

Every vnode gets a mode (the permission bits and the type, as ext2 keeps
them), a uid and a gid. RAM files get 0644 (0755 a program, 0755 a
directory), as stat says now; an ext2 file has its inode's. chmod (a
syscall, and /bin/chmod), stat's ST_MODE from the vnode, `ls -l`. What
is enforced, while C4IX has one user (uid 0): a file without a write bit
for anyone is read-only (EACCES, as root on Linux is not, deliberately:
it is how a file is protected here), and a program runs only with an
execute bit. Users and groups (uid, gid checked, /etc/passwd) come later,
when C4IX has logins.

## 6. Installed: the system on the disk

Built (2026-11-23): `install`, `c4si` since 2026-12-20 (docs/c4ix-install.md), writes GRUB and a
partition table, makes the disk one ext2 partition and copies the whole
running system onto it, c4pc and the kernel into its /boot. Booted from
the disk, init mounts it at / (`--root hd0p1`, vfs.c `vfs_mount_root`):
nothing unpacked, nothing in RAM that is not in use, every change on the
disk; /proc, /tmp and /var/log stay the RAM's. The kernel reads MBR partitions
(blk.c: hdDpP). A file bigger than 1 MB written to a disk goes to the
disk as it is written, not into RAM (section 3). persist and the store
are for the CD boot and the browser only, as planned.

The plan was: `install /dev/hd0` (c4si now; a program, and the desktop's): a partition table, an
ext2 partition, the system copied on (the boot disk's files, the root
archive unpacked once), and GRUB written to the disk (its boot sector,
its core image after it, built with ext2 support), with a grub.cfg that
loads c4pc from the disk by path. Booted from the disk, C4IX's / is the
ext2 partition: nothing unpacked at boot, nothing in RAM that is not in
use, every change on the disk as it is made. persist and the store are
then for the CD boot and the browser only.

## 7. Files mapped into memory

mmap of a file (mmap.c; docs/c4ix-mmu.md, "mmap"): the file's bytes read
into the map with `vfs_pread` -- under the MMU's window a page at a time,
at the fault that first touches it, else when the map is made -- a disk's
file's from the disk where it is not in RAM; a shared map's changed pages
written back with `vfs_write`, as a write is, so a disk's big file is
written through (`e2_write_through`) and a small one when the description
made for the write-back closes. A disk's read at a fault holds the kernel
lock for as long as it takes.

## Order

1. The block device: c4pc's IDE disks and images, cli.js's images, the
   kernel's blk.c, /dev/hdN. Tested with images mke2fs makes.
2. ext2 read: mount an image Linux made (mke2fs -d), list and read it,
   against what is in it.
3. ext2 write, and mkfs: every change checked by e2fsck -fn afterwards,
   and the files read back by debugfs.
4. Modes and chmod.
5. Install, and booting from the disk.
6. mmap.
