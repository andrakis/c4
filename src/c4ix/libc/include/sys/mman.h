// sys/mman.h -- mmap and the calls that go with it (posix.c, the kernel's
// SYS_MMAN: src/c4ix/mmap.c, plan-mmap.md). Linux's numbers.
//
// Where C4IX's differ from Linux's: MAP_FIXED only over the caller's own
// maps or free addresses (an address is the whole machine's, under the
// MMU's window), a shared map of a file at the one address its pages have,
// and a hint without it is not followed; PROT_EXEC is ENOTSUP; past a file's end
// reads as zeros, not SIGBUS. Without the MMU, or with no window, a map is
// made whole at the call and what is stored in a shared one reaches the file
// at msync, munmap, exit, fsync and before a read() of it: another process
// sees it once it is there (docs/c4ix-mmu.md, "mmap").

#ifndef __C4IX_SYS_MMAN_H
#define __C4IX_SYS_MMAN_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "../libc.h"

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_SHARED_VALIDATE 3
#define MAP_TYPE 15
#define MAP_FIXED 16
#define MAP_ANONYMOUS 32
#define MAP_ANON MAP_ANONYMOUS
#define MAP_GROWSDOWN 256
#define MAP_DENYWRITE 2048
#define MAP_EXECUTABLE 4096
#define MAP_LOCKED 8192
#define MAP_NORESERVE 16384
#define MAP_POPULATE 32768
#define MAP_NONBLOCK 65536
#define MAP_STACK 131072
#define MAP_HUGETLB 262144
#define MAP_FIXED_NOREPLACE 1048576
#define MAP_FAILED ((void *)-1)
#define MS_ASYNC 1
#define MS_INVALIDATE 2
#define MS_SYNC 4
#define MADV_NORMAL 0
#define MADV_RANDOM 1
#define MADV_SEQUENTIAL 2
#define MADV_WILLNEED 3
#define MADV_DONTNEED 4
#define MADV_FREE 8
#define POSIX_MADV_NORMAL 0
#define POSIX_MADV_RANDOM 1
#define POSIX_MADV_SEQUENTIAL 2
#define POSIX_MADV_WILLNEED 3
#define POSIX_MADV_DONTNEED 4
#define MCL_CURRENT 1
#define MCL_FUTURE 2

// its OFFSET an off_t: a new name at 32 bits, as libc.h's lseek's (plan-2gb A4)
#if !(defined(__c4_word__) && __c4_word__ == 8)
#define mmap __c4ix64_mmap
#endif
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int   munmap(void *addr, size_t len);
// shm_open: NAME ("/name", one component) is /tmp/.shm.name, a RAM file as
// Linux's tmpfs /dev/shm is; mmap it MAP_SHARED to share it. PostgreSQL's
// dynamic shared memory (dsm_impl_posix, study-mariadb.md)
int   shm_open(const char *name, int oflag, int mode);
int   shm_unlink(const char *name);
int   mprotect(void *addr, size_t len, int prot);
int   msync(void *addr, size_t len, int flags);
int   madvise(void *addr, size_t len, int advice);
int   posix_madvise(void *addr, size_t len, int advice);
int   mlock(const void *addr, size_t len);       // 0: nothing is pinned, nothing needs to be
int   munlock(const void *addr, size_t len);
int   mlockall(int flags);
int   munlockall();

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
