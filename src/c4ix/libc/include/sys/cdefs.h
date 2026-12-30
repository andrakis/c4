// sys/cdefs.h -- the BSDs' and glibc's declaration macros, for programs
// written against them (bsd-games' include/sys/cdefs.h adds its __RCSID
// and __COPYRIGHT to these). C4IX's compiler is C's, with no C++ and no
// gcc attributes to ask for: the declarations are as written, and the
// attribute macros are nothing.

#ifndef __C4IX_SYS_CDEFS_H
#define __C4IX_SYS_CDEFS_H 1
#define __BEGIN_DECLS
#define __END_DECLS
#define __THROW
#define __P(args)          args
#define __CONCAT(x, y)     x ## y
#define __STRING(x)        #x
#define __dead
#define __pure
#define __unused
#define __printflike(f, a)
#define __nonnull(args)
#endif
