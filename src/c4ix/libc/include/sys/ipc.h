// sys/ipc.h -- System V IPC's keys and permissions, for its shared memory
// (sys/shm.h). C4IX has no message queues or SysV semaphores: POSIX's
// (semaphore.h) are there.
#ifndef __C4IX_SYS_IPC_H
#define __C4IX_SYS_IPC_H 1
#include "../libc.h"
typedef int key_t;
#define IPC_CREAT  01000
#define IPC_EXCL   02000
#define IPC_NOWAIT 04000
#define IPC_PRIVATE ((key_t) 0)
#define IPC_RMID 0
#define IPC_SET  1
#define IPC_STAT 2
struct ipc_perm { key_t __key; uid_t uid; gid_t gid; uid_t cuid; gid_t cgid; unsigned short mode; unsigned short __seq; };
#endif
