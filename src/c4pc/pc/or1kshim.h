/* or1kshim.h -- force-included (gcc -include) when c4or1k's sources
 * (src/c4or1k) are compiled into c4pc's kernels, in native.h's place (plan
 * B, ~/gate/plans/plan-or1k-c4pc.md, B1). There is no C library under
 * them there: these are the calls they make, which the Makefile's objcopy
 * --prefix-symbols=or1k_ turns into or1k_malloc, or1k_printf, ... and
 * pc/hvor1k.c defines, on c4pc's own (clib.h) and its clock. The same
 * prefix keeps c4or1k's names (net_poll, cpu_reset, ram, r) apart from
 * c4pc's. */
#include <stddef.h>
#include <stdint.h>

void *malloc(size_t n);
void free(void *p);
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
int printf(const char *fmt, ...);
int putchar(int c);
int open(const char *path, int flags, ...);
int read(int fd, void *buf, size_t n);
int close(int fd);
void exit(int status) __attribute__((noreturn));

long hv_time_ms(void);            /* __time(): ms, the real clock */
long hv_cycles(void);             /* __c4_cycles(): console.c's poll gate (no stdin here) */
#define __time() hv_time_ms()
#define __c4_cycles() hv_cycles()
#define __c4_termraw(on) 0
#define __c4_usleep(us) ((void)0)

/* the PC has an FPU (c4pc.elf's i486 is built for the x87) */
#define C4OR1K_NATIVE_FLOAT 1
