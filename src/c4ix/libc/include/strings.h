// strings.h: C4IX's libc keeps its whole interface in libc.h; and BSD's
// names for strchr and strrchr (string.c), which libc.h declares too for
// a program that asks (_DEFAULT_SOURCE), as glibc's string.h does
#include "libc.h"
char *index(char *s, int c);
char *rindex(char *s, int c);
