// malloc.h -- not C's, but where DOS's and Windows' compilers (and glibc)
// declare malloc and the rest: old code includes it for them (Blood's
// engine and MACT, Duke's). They are stdlib.h's here.
#ifndef C4IX_MALLOC_H
#define C4IX_MALLOC_H
#include <stdlib.h>
// mallopt's (posix.c), which C4IX's allocator takes and ignores
#define M_TRIM_THRESHOLD (-1)
#define M_TOP_PAD (-2)
#define M_MMAP_THRESHOLD (-3)
#define M_MMAP_MAX (-4)
#endif
