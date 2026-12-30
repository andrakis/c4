// sys/shm.h -- System V shared memory (posix.c). A segment is a file in
// /tmp, C4IX's RAM, mapped MAP_SHARED, which C4IX puts at one address in
// every process that maps it: a child's fork has its parent's segments,
// and another process attaches by the id. Kept apart from POSIX's
// (shm_open) under /tmp/.sysvshm.ID. Not kept: shm_nattch (0) and the
// times, which a count across fork would need the kernel for. PostgreSQL's
// interlock segment (study-mariadb.md, gap K2).
#ifndef __C4IX_SYS_SHM_H
#define __C4IX_SYS_SHM_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include <sys/ipc.h>
#include <time.h>
#define SHM_RDONLY 010000
#define SHM_RND    020000
#define SHMLBA     4096
typedef unsigned long shmatt_t;
struct shmid_ds {
    struct ipc_perm shm_perm;
    size_t shm_segsz;
    time_t shm_atime, shm_dtime, shm_ctime;
    pid_t shm_cpid, shm_lpid;
    shmatt_t shm_nattch;
};
int   shmget(key_t key, size_t size, int flag);
void *shmat(int id, const void *addr, int flag);
int   shmdt(const void *addr);
int   shmctl(int id, int cmd, struct shmid_ds *buf);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
