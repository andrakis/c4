// setjmp.h -- setjmp and longjmp on the c4 VM (src/c4ix/libc/posix.c):
// setjmp keeps its frame, and longjmp returns through it again by two
// LEVs. jmp_buf is a struct, not an array, so the macros take its address;
// three of its words are used: under -mlp64, where an int is 4 bytes, they
// are longs.
//
// Use setjmp only where C allows it: the whole condition of an if, a while
// or a switch, or one side of a comparison with a constant. Not
// `r = setjmp(b)`: the VM keeps r's address on its stack across the call,
// and by the time longjmp comes back that slot has been written over.
// Locals changed after setjmp are as they were last stored.

#ifndef __C4IX_SETJMP_H
#define __C4IX_SETJMP_H 1

#ifdef __c4_lp64__
typedef struct __c4ix_jmp { long __w[8]; } jmp_buf;
#else
typedef struct __c4ix_jmp { int __w[8]; } jmp_buf;
#endif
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
