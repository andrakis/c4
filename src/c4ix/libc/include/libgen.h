// libgen.h -- dirname and basename, POSIX's (string.c): each may write
// into the path it is given, and returns a pointer into it, or "." or "/"
// (Busybox's libbb.h includes this, and calls its own
// bb_get_last_path_component; Dropbear calls basename)

#ifndef __C4IX_LIBGEN_H
#define __C4IX_LIBGEN_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif
#include "libc.h"
char *basename(char *path);
char *dirname(char *path);
#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
