// sys/statvfs.h -- a disk's counts (POSIX), from C4IX's SYS_STATFS: the
// filesystem a path is on, ext2's block size, blocks and free blocks,
// inodes and free inodes, and whether it is read-only. / in memory, and
// anything else not on a disk, has none: statvfs says ENOSYS.
#ifndef _SYS_STATVFS_H
#define _SYS_STATVFS_H 1
typedef unsigned long fsblkcnt_t;
typedef unsigned long fsfilcnt_t;
struct statvfs {
    unsigned long f_bsize, f_frsize;
    fsblkcnt_t f_blocks, f_bfree, f_bavail;
    fsfilcnt_t f_files, f_ffree, f_favail;
    unsigned long f_fsid, f_flag, f_namemax;
};
#define ST_RDONLY 1
#define ST_NOSUID 2
int statvfs(char *path, struct statvfs *buf);
int fstatvfs(int fd, struct statvfs *buf);
#endif
