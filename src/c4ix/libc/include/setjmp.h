// setjmp.h -- not yet (src/c4ix/libc/posix.c). setjmp returns 0; a
// longjmp stops the program, saying so. A real one restores the machine's
// pc, sp and bp, a kernel trap's work (docs/busybox-port.md 5). jmp_buf is
// a struct, not an array, so the macros take its address.

#ifndef __C4IX_SETJMP_H
#define __C4IX_SETJMP_H 1

typedef struct __c4ix_jmp { int __w[8]; } jmp_buf;
typedef jmp_buf sigjmp_buf;
int __c4ix_setjmp(jmp_buf *b);
void __c4ix_longjmp(jmp_buf *b, int v);
#define setjmp(b) __c4ix_setjmp(&(b))
#define longjmp(b, v) __c4ix_longjmp(&(b), v)
#define _setjmp(b) __c4ix_setjmp(&(b))
#define _longjmp(b, v) __c4ix_longjmp(&(b), v)
#define sigsetjmp(b, s) __c4ix_setjmp(&(b))
#define siglongjmp(b, v) __c4ix_longjmp(&(b), v)

#endif
