// mntent.h -- the mounted filesystems, a line each in MOUNTED (posix.c). C4IX's
// /proc/mounts has its disks; the root, when it is not one of them, is the
// RAM's, and is given first
#ifndef __C4IX_MNTENT_H
#define __C4IX_MNTENT_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"

#define MOUNTED "/proc/mounts"
#define MNTTYPE_IGNORE "ignore"
#define MNTTYPE_SWAP "swap"
#define MNTOPT_RO "ro"
#define MNTOPT_RW "rw"

struct mntent {
    char *mnt_fsname;       // the device
    char *mnt_dir;          // where
    char *mnt_type;         // "ext2", "ramfs"
    char *mnt_opts;         // "rw"
    int mnt_freq;
    int mnt_passno;
};
FILE *setmntent(const char *file, const char *mode);
struct mntent *getmntent(FILE *f);      // its own, till the next call
int endmntent(FILE *f);                 // 1
char *hasmntopt(const struct mntent *m, const char *opt);

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
