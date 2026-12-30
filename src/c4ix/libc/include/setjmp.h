// setjmp.h -- setjmp and longjmp on the c4 VM (src/c4ix/libc/posix.c):
// setjmp keeps its frame, and longjmp returns through it again by two
// LEVs. jmp_buf is a struct, not an array, so the macros take its address;
// three of its words are used: under -mlp64, where an int is 4 bytes, they
// are longs. For gcc it is an array of one such struct,
// as C code expects (it lets a jmp_buf decay to a pointer: PostgreSQL's
// psql keeps one in a void *), and decays to the struct's address: what
// c4lc's callers give libc's setjmp and longjmp through the macros' &(b)
// (plan-gccpkg P4).
//
// c4lc takes setjmp anywhere a statement may have it (plan-perl P1,
// c4lc-design 14.52): where it is not the whole condition of an if or a
// switch, nor a whole expression statement (`r = setjmp(b)`, perl's
// JMPENV_PUSH), c4lc hoists it into an if of its own, and the value comes
// from __c4ix_jmpval, which reads what longjmp kept in the jmp_buf: the
// VM keeps a statement's stack across the call, and by the time longjmp
// comes back that has been written over. Not in a loop's condition, nor an
// initializer. Locals changed after setjmp are as they were last stored.
//
// The words: 0-2 the frame setjmp keeps, 3 longjmp's value, 4 sigsetjmp's
// mark that 5-6 hold its signal mask.

#ifndef __C4IX_SETJMP_H
#define __C4IX_SETJMP_H 1
#if defined(__cplusplus) && defined(__c4_gcc__)
extern "C" {
#endif

#if defined(__c4_gcc__)
typedef struct __c4ix_jmp { long __w[8]; } jmp_buf[1];
#else
typedef struct __c4ix_jmp { long __w[8]; } jmp_buf;
#endif
typedef jmp_buf sigjmp_buf;
#ifdef __c4_gcc__
// gcc: setjmp and longjmp are functions by those names (posix.c; libgcc's
// c4sjlj.S where there is no libc), as C++'s <csetjmp> wants them, and
// setjmp returns twice, so nothing is kept across it that a longjmp makes
// stale (plan-gccpkg G3; the VM keeps every local in memory anyway)
int setjmp(jmp_buf b) __attribute__((returns_twice));
void longjmp(jmp_buf b, int v) __attribute__((noreturn));
int __c4ix_setjmp(jmp_buf *b) __attribute__((returns_twice));
void __c4ix_longjmp(jmp_buf *b, int v) __attribute__((noreturn));
void __c4ix_sjmask(jmp_buf *b, int save);       // sigsetjmp: the mask kept if SAVE
void __c4ix_siglongjmp(jmp_buf *b, int v) __attribute__((noreturn));
#define _setjmp(b) setjmp(b)
#define _longjmp(b, v) longjmp(b, v)
#define sigsetjmp(b, s) (__c4ix_sjmask(&(b), (s)), setjmp(b))
#define siglongjmp(b, v) __c4ix_siglongjmp(&(b), v)
#else
int __c4ix_setjmp(jmp_buf *b);
void __c4ix_longjmp(jmp_buf *b, int v);
int __c4ix_jmpval(jmp_buf *b);                  // what longjmp gave (c4lc's hoisted setjmp)
void __c4ix_sjmask(jmp_buf *b, int save);       // sigsetjmp: the mask kept if SAVE
void __c4ix_siglongjmp(jmp_buf *b, int v);      // longjmp, and the mask back if kept
#define setjmp(b) __c4ix_setjmp(&(b))
#define longjmp(b, v) __c4ix_longjmp(&(b), v)
#define _setjmp(b) __c4ix_setjmp(&(b))
#define _longjmp(b, v) __c4ix_longjmp(&(b), v)
#define sigsetjmp(b, s) (__c4ix_sjmask(&(b), (s)), __c4ix_setjmp(&(b)))
#define siglongjmp(b, v) __c4ix_siglongjmp(&(b), v)
#endif

#if defined(__cplusplus) && defined(__c4_gcc__)
}
#endif
#endif
