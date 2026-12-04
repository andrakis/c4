// inttypes.h -- printf's and scanf's words for stdint.h's types, and
// strtoimax over strtoll

#ifndef __C4IX_INTTYPES_H
#define __C4IX_INTTYPES_H 1
#include "libc.h"
#include <stdint.h>

#define PRId8 "d"
#define PRId16 "d"
#define PRId32 "d"
#define PRId64 "lld"
#define PRIi32 "i"
#define PRIi64 "lli"
#define PRIu8 "u"
#define PRIu16 "u"
#define PRIu32 "u"
#define PRIu64 "llu"
#define PRIx8 "x"
#define PRIx16 "x"
#define PRIx32 "x"
#define PRIx64 "llx"
#define PRIX32 "X"
#define PRIX64 "llX"
#define PRIo32 "o"
#define PRIo64 "llo"
#define PRIdMAX "lld"
#define PRIuMAX "llu"
#define PRIxMAX "llx"
#define PRIdPTR "ld"
#define PRIuPTR "lu"
#define PRIxPTR "lx"
#define SCNd32 "d"
#define SCNu32 "u"
#define SCNx32 "x"
#define strtoimax(s, e, b) strtoll(s, e, b)
#define strtoumax(s, e, b) strtoull(s, e, b)

#endif
