// strings.h: C4IX's libc keeps its whole interface in libc.h; and BSD's
// names for strchr and strrchr (string.c), which libc.h declares too for
// a program that asks (_DEFAULT_SOURCE), as glibc's string.h does
#include "libc.h"
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
char *index(const char *s, int c);
char *rindex(const char *s, int c);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
