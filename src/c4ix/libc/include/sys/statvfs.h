// sys/statvfs.h -- a filesystem's size and room (posix.c; btop's B2, S7). A disk's
// (ext2) are the kernel's (SYS_STATFS, as df prints them); anywhere else
// is the RAM filesystem, whose room is the kernel heap's (/proc/meminfo,
// in KB). Counts are of f_frsize-byte blocks, in a word each.

#ifndef __C4IX_SYS_STATVFS_H
#define __C4IX_SYS_STATVFS_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

typedef unsigned long fsblkcnt_t;
typedef unsigned long fsfilcnt_t;

struct statvfs {
    unsigned long f_bsize;      // the block size
    unsigned long f_frsize;     // the unit of the counts: the block size
    fsblkcnt_t f_blocks;        // its size
    fsblkcnt_t f_bfree;         // free
    fsblkcnt_t f_bavail;        // free to anyone (the same: no reserve)
    fsfilcnt_t f_files;         // inodes (a disk's; the RAM's: 0)
    fsfilcnt_t f_ffree;
    fsfilcnt_t f_favail;
    unsigned long f_fsid;       // the disk's device number; 0, the RAM's
    unsigned long f_flag;       // ST_RDONLY
    unsigned long f_namemax;    // the longest name
};
#define ST_RDONLY 1
#define ST_NOSUID 2

// 0, or -1 with errno ENOENT (no PATH) or EBADF. fstatvfs knows a
// directory's filesystem, and a file's not on a disk; a disk's other
// files give ENOSYS (C4IX's stat does not say which disk).
int statvfs(const char *path, struct statvfs *buf);
int fstatvfs(int fd, struct statvfs *buf);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
