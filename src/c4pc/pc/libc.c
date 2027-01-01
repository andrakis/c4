/* libc.c -- the little C library c4pc needs on a bare PC: string and
 * memory functions, a malloc over the memory the bootloader reported,
 * and qsort. */
#include "../c4pc.h"
#include "../clib.h"

void *memcpy(void *d, const void *s, size_t n) {
  u8 *a = d; const u8 *b = s;
  if (!(((uintptr_t)a | (uintptr_t)b) & 3)) {
    size_t w = n >> 2;
    __asm__ volatile("rep movsl" : "+D"(a), "+S"(b), "+c"(w) : : "memory");
    n &= 3;
  }
  __asm__ volatile("rep movsb" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
  return d;
}
void *memmove(void *d, const void *s, size_t n) {
  u8 *a = d; const u8 *b = s;
  if (a == b || !n) return d;
  if (a < b || a >= b + n) return memcpy(d, s, n);
  a += n - 1; b += n - 1;
  __asm__ volatile("std; rep movsb; cld" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
  return d;
}
void *memset(void *d, int c, size_t n) {
  u8 *a = d;
  if (!((uintptr_t)a & 3) && n >= 16) {
    u32 v = (u8)c; v |= v << 8; v |= v << 16;
    size_t w = n >> 2;
    __asm__ volatile("rep stosl" : "+D"(a), "+c"(w) : "a"(v) : "memory");
    n &= 3;
  }
  __asm__ volatile("rep stosb" : "+D"(a), "+c"(n) : "a"(c) : "memory");
  return d;
}
int memcmp(const void *x, const void *y, size_t n) {
  const u8 *a = x, *b = y;
  for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return a[i] - b[i];
  return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) {
  while (*a && *a == *b) a++, b++;
  return (u8)*a - (u8)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i] || !a[i]) return (u8)a[i] - (u8)b[i];
  }
  return 0;
}
char *strchr(const char *s, int c) {
  for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; }
}
char *strrchr(const char *s, int c) {
  const char *r = 0;
  for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; }
}

/* ---- malloc: first fit over a free list, with boundary tags so that a
 * freed block merges with its neighbours. A block is a header word (its
 * size, bit 0 set while in use), the payload, and a footer word the same.
 * The memory is regions, each with a used word at either end, so that no
 * merge crosses one's edge: the loader's below 4 GB (pc_malloc_init), and
 * on the x86-64 builds the RAM above 4 GB (pc_malloc_add, pc.c), in
 * regions of under 2 GB, as a block's size is 32 bits. Two free lists:
 * below 4 GB, malloc's -- the drivers hand the devices 32-bit addresses
 * (DMA buffers, rings), the processors' stacks are reached from 16-bit
 * code (ap.c) -- and above, which only malloc_high takes from (the
 * machines' arenas: xmalloc_arena), before the low memory. */
typedef struct fb { u32 size; u32 pad; struct fb *next, *prev; } fb;
static fb *free_head[2];
u32 pc_heap_free_bytes;                 /* free below 4 GB */
uint64_t pc_heap_high_bytes;            /* ... and above it */

#define HDR 8
#define FTR 8
#define MINB 32
static int high(const void *p) { return (uint64_t)(uintptr_t)p >> 32 != 0; }
static u32 *footer(fb *b) { return (u32 *)((u8 *)b + (b->size & ~7u) - FTR); }
static void list_add(fb *b) { fb **h = &free_head[high(b)]; b->next = *h; b->prev = 0; if (*h) (*h)->prev = b; *h = b; }
static void list_del(fb *b) {
  if (b->prev) b->prev->next = b->next; else free_head[high(b)] = b->next;
  if (b->next) b->next->prev = b->prev;
}
static void set_block(fb *b, u32 size, int used) { b->size = size | (u32)used; *footer(b) = size | (u32)used; }
static void count(fb *b, i64 d) { if (high(b)) pc_heap_high_bytes += (uint64_t)d; else pc_heap_free_bytes += (u32)d; }

static void region(void *lo, void *hi) {
  u8 *a = (u8 *)(((uintptr_t)lo + 15) & ~(uintptr_t)15), *z = (u8 *)((uintptr_t)hi & ~(uintptr_t)15);
  if (z <= a + 64) return;
  /* a used word at each end stops the merging */
  *(u32 *)a = 1; a += 8;
  z -= 8; *(u32 *)z = 1; ((u32 *)z)[1] = 1;
  fb *b = (fb *)a;
  set_block(b, (u32)(z - a), 0);
  list_add(b);
  count(b, b->size);
}
void pc_malloc_init(void *lo, void *hi) { region(lo, hi); }
static volatile int mlk;
static void mlock(void);
static void munlock(void);
/* LO..HI, more memory (pc.c: above 4 GB, mapped), under 2 GB */
void pc_malloc_add(void *lo, void *hi) { mlock(); region(lo, hi); munlock(); }

/* A small block (under SMALL) first fit among the free ones under BIG;
 * else, and for the rest, the best fit: the smallest free block that holds
 * it. Until 2027-01-01 every block was first fit, and a guest's arena's
 * hole, free again after its halt, was nibbled by the small things taken
 * meanwhile (the list's head is the block freed last), so that the next
 * arena of its size no longer fitted there (pc/hv.c start, pc_room) */
enum { SMALL = 16u << 20, BIG = 128u << 20 };
static void *malloc_(size_t n, int h) {
  if (n > 0x7fffff00u) return 0;
  u32 need = ((u32)n + HDR + FTR + 15) & ~15u;
  if (need < MINB) need = MINB;
  fb *b = 0;
  if (need < SMALL) for (b = free_head[h]; b; b = b->next) if (b->size >= need && b->size < BIG) break;
  if (!b) { fb *best = 0; for (fb *c = free_head[h]; c; c = c->next) if (c->size >= need && (!best || c->size < best->size)) best = c; b = best; }
  if (b) {
    list_del(b);
    u32 rest = b->size - need;
    if (rest >= MINB) {
      fb *r = (fb *)((u8 *)b + need);
      set_block(r, rest, 0);
      list_add(r);
      set_block(b, need, 1);
    } else set_block(b, b->size, 1);
    count(b, -(i64)(b->size & ~7u));
    return (u8 *)b + HDR;
  }
  return 0;
}
static void free_(void *p) {
  if (!p) return;
  fb *b = (fb *)((u8 *)p - HDR);
  u32 size = b->size & ~7u;
  count(b, size);
  /* the next block (a region's end is a used word) */
  fb *n = (fb *)((u8 *)b + size);
  if (!(n->size & 1)) { list_del(n); size += n->size; }
  /* the previous: its footer is the word before this header (a region's
   * start is a used word) */
  u32 pf = *((u32 *)b - 2);
  if (!(pf & 1)) {
    fb *pb = (fb *)((u8 *)b - (pf & ~7u));
    list_del(pb);
    size += pb->size;
    b = pb;
  }
  set_block(b, size, 0);
  list_add(b);
}
/* the processors share it (ap.c, par.c): a lock */
static void mlock(void) { while (__atomic_exchange_n(&mlk, 1, __ATOMIC_ACQUIRE)) while (__atomic_load_n(&mlk, __ATOMIC_RELAXED)) __builtin_ia32_pause(); }
static void munlock(void) { __atomic_store_n(&mlk, 0, __ATOMIC_RELEASE); }
/* each block taken or given back is told to the hypervisor's sections
 * (pc/soft.h): a failed request gives back what it took; and a test may
 * make one fail (soft_inject) */
#include "soft.h"
void *malloc(size_t n) { if (soft_inject()) return 0; mlock(); void *p = malloc_(n, 0); munlock(); if (p) soft_took(p); return p; }
void free(void *p) { if (!p) return; soft_gave(p); mlock(); free_(p); munlock(); }
/* above 4 GB where there is room, else below */
void *malloc_high(size_t n) { if (soft_inject()) return 0; mlock(); void *p = malloc_(n, 1); if (!p) p = malloc_(n, 0); munlock(); if (p) soft_took(p); return p; }
/* a machine's arena (engine.c machine_new): zeroed, above 4 GB first.
 * With pc_arena_soft set (pc/hv.c's start of a guest) none is 0, for the
 * start to refuse: a guest that does not fit never stops the PC */
int pc_arena_soft;
/* an arena taken ahead, first, before anything small (pc/hv.c start: its
 * drives, its machine), and handed to the next xmalloc_arena of its size */
static void *ahead; static size_t ahead_n;
int pc_arena_ahead(size_t n) {
  if (ahead) { free(ahead); ahead = 0; }
  if (!(ahead = malloc_high(n))) return 0;
  ahead_n = n;
  return 1;
}
void pc_arena_drop(void) { if (ahead) { free(ahead); ahead = 0; } }
void *xmalloc_arena(size_t n) {
  void *p = 0;
  if (ahead && ahead_n == (n ? n : 1)) { p = ahead; ahead = 0; }
  if (!p) p = malloc_high(n ? n : 1);
  if (!p && pc_arena_soft) return 0;
  if (!p) plat_fatal("c4pc: out of host memory");
  memset(p, 0, n);
  return p;
}
/* the largest block free above 4 GB (H 1) or below it (H 0), payload bytes */
static u32 largest(int h) {
  u32 big = 0;
  mlock();
  for (fb *b = free_head[h]; b; b = b->next) if (b->size > big) big = b->size;
  munlock();
  return big > HDR + FTR ? big - HDR - FTR : 0;
}
u32 pc_heap_high_largest(void) { return largest(1); }
u32 pc_heap_low_largest(void) { return largest(0); }
/* ... without the lock, a bounded walk: the PC stopping, or the tick (hv.c's
 * trace), when the lock may be held by a processor that never lets go */
u32 pc_heap_largest_nolock(int h) {
  u32 big = 0, n = 0;
  for (fb *b = free_head[h]; b && n < 100000; b = b->next, n++) if (b->size > big) big = b->size;
  return big > HDR + FTR ? big - HDR - FTR : 0;
}
/* room for an arena of BYTES, SPARE more left below 4 GB for c4pc: 1.
 * One block must hold it: until 2027-01-01 the free memory below 4 GB all
 * told was asked, and a hypervisor whose guests had started and stopped
 * all day had that in holes none of which held the arena -- machine_new's
 * then stopped the PC ("out of host memory"). start() takes the arena
 * itself next, before anything else (pc_arena_ahead) */
int pc_room(u32 bytes, u32 spare) {
  if (pc_heap_high_largest() >= bytes) return 1;
  return pc_heap_low_largest() >= bytes && (uint64_t)pc_heap_free_bytes >= (uint64_t)bytes + spare;
}
void *calloc(size_t n, size_t k) {
  size_t t = n * k;
  void *p = malloc(t);
  if (p) memset(p, 0, t);
  return p;
}
void *realloc(void *p, size_t n) {
  if (!p) return malloc(n);
  fb *b = (fb *)((u8 *)p - HDR);
  size_t have = (b->size & ~7u) - HDR - FTR;
  if (n <= have) return p;
  void *q = malloc(n);
  if (!q) return 0;
  memcpy(q, p, have);
  free(p);
  return q;
}

/* heapsort: in place, no recursion */
static void swapb(u8 *a, u8 *b, size_t n) { while (n--) { u8 t = *a; *a++ = *b; *b++ = t; } }
void qsort(void *base, size_t n, size_t sz, int (*cmp)(const void *, const void *)) {
  u8 *v = base;
  if (n < 2) return;
  for (size_t start = n / 2; start-- > 0;) {
    size_t root = start;
    for (;;) {
      size_t c = 2 * root + 1;
      if (c >= n) break;
      if (c + 1 < n && cmp(v + c * sz, v + (c + 1) * sz) < 0) c++;
      if (cmp(v + root * sz, v + c * sz) >= 0) break;
      swapb(v + root * sz, v + c * sz, sz); root = c;
    }
  }
  for (size_t end = n - 1; end > 0; end--) {
    swapb(v, v + end * sz, sz);
    size_t root = 0;
    for (;;) {
      size_t c = 2 * root + 1;
      if (c >= end) break;
      if (c + 1 < end && cmp(v + c * sz, v + (c + 1) * sz) < 0) c++;
      if (cmp(v + root * sz, v + c * sz) >= 0) break;
      swapb(v + root * sz, v + c * sz, sz); root = c;
    }
  }
}

/* 64-bit division, which gcc leaves to libgcc on i386. Not libgcc's own:
 * Ubuntu builds it with CET, and DOSBox's cores know no ENDBR32. A
 * divisor that fits in 32 bits (every one c4pc has) is two DIVs. */
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
  if (!(d >> 32)) {
    u32 dd = (u32)d, hi = (u32)(n >> 32), lo = (u32)n, qhi, qlo, r;
    if (!dd) { if (rem) *rem = 0; return 0; }
    qhi = hi / dd; r = hi % dd;
    __asm__("divl %4" : "=a"(qlo), "=d"(r) : "a"(lo), "d"(r), "rm"(dd));
    if (rem) *rem = r;
    return (uint64_t)qhi << 32 | qlo;
  }
  uint64_t q = 0, r = 0;
  for (int i = 63; i >= 0; i--) {
    r = r << 1 | ((n >> i) & 1);
    if (r >= d) { r -= d; q |= 1ull << i; }
  }
  if (rem) *rem = r;
  return q;
}
uint64_t __udivdi3(uint64_t n, uint64_t d) { return udivmod64(n, d, 0); }
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; udivmod64(n, d, &r); return r; }
int64_t __divdi3(int64_t n, int64_t d) {
  int neg = (n < 0) != (d < 0);
  uint64_t q = udivmod64(n < 0 ? 0 - (uint64_t)n : (uint64_t)n, d < 0 ? 0 - (uint64_t)d : (uint64_t)d, 0);
  return neg ? (int64_t)(0 - q) : (int64_t)q;
}
int64_t __moddi3(int64_t n, int64_t d) {
  uint64_t r;
  udivmod64(n < 0 ? 0 - (uint64_t)n : (uint64_t)n, d < 0 ? 0 - (uint64_t)d : (uint64_t)d, &r);
  return n < 0 ? (int64_t)(0 - r) : (int64_t)r;
}
int64_t __divmoddi4(int64_t n, int64_t d, int64_t *rem) {
  int64_t q = __divdi3(n, d);
  if (rem) *rem = n - q * d;
  return q;
}
