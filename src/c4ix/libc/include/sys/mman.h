// sys/mman.h -- mmap, which C4IX does not have (src/c4ix/libc/posix.c):
// it fails with ENOMEM, so callers take their other path.

#ifndef __C4IX_SYS_MMAN_H
#define __C4IX_SYS_MMAN_H 1
#include "../libc.h"

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FIXED 16
#define MAP_ANONYMOUS 32
#define MAP_ANON MAP_ANONYMOUS
#define MAP_FAILED ((char *)-1)
char *mmap(char *addr, int len, int prot, int flags, int fd, int off);
int munmap(char *addr, int len);

#endif
