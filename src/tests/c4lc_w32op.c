// c4lc_w32op.c -- LW LWU SW SXW (95-98, docs/c4-32bit-access.md): the
// 4-byte loads, store and sign extension of plan-lp64, which c4lc does not
// emit yet. Each W_*() below is __c4_opcode(M + op, ...), M 0x5733A000:
// c4lc writes
//   IMM M+op; PSH; <args, each then PSH>; OPCD; ADJ n+1
// and tools/opsub.py puts the opcode itself in its place (the image runs it
// as one instruction; nothing else in it changes). gcc's are the same
// operations in C, and wrote the goldens: c4lc-w32op-64.txt from gcc,
// c4lc-w32op-32.txt from gcc -m32 (at a 32-bit word LW and LWU are LI, SW
// is SI and SXW does nothing). Every alignment 0-7 of a 4-byte value, bit
// 31 set and clear, SW's neighbours and a, SXW around 2^31 and of negative
// words, and a value across a 4096-byte edge.
//
// Built for C4IX (-DW32OP_C4IX, src/c4pc/tests/test-c4ix-w32op.sh) it also
// takes one argument, a fault to take where nothing is mapped: lw (a load
// in an unmapped page), lwx (a load across the edge into one), swx (a
// store across it); it prints "fault <what>: before" and must not get to
// "after".
#ifndef __c4_word__
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#endif
#ifdef W32OP_C4IX
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#endif

#ifdef __c4_word__
// the marker M, 0x5733A000, plus the opcode: one literal, which plain
// c4lc writes as one IMM (it does not fold M + 95)
#define W_LW(p)    __c4_opcode(1462968415, (p))
#define W_LWU(p)   __c4_opcode(1462968416, (p))
#define W_SW(p, v) __c4_opcode(1462968417, (p), (v))
#define W_SXW(v)   __c4_opcode(1462968418, (v))
#else
long W_LW(char *p) { int v; memcpy(&v, p, 4); return v; }
long W_LWU(char *p) { unsigned v; memcpy(&v, p, 4); return (long)v; }
long W_SW(char *p, long v) { int w; w = (int)v; memcpy(p, &w, 4); return v; }
long W_SXW(long v) { return (long)(int)v; }
#endif

char buf[64];
long vals[16];
int nvals;

void add(long v) { vals[nvals] = v; nvals = nvals + 1; }

// the 12 bytes around a store, as hex
void window(char *p) {
  int k;
  for (k = -4; k < 8; k++) printf("%02x", p[k] & 255);
}

int main(int argc, char **argv) {
  int i, k, bad;
  long v, r, b31, hi;
  char *p, *q, *page;

  for (i = 0; i < 64; i++) buf[i] = i * 37 + 11;
  // loads at every alignment (buf + 16 + 3i, i 0-7: each offset mod 4
  // twice): bytes with bit 7 set and clear, so the top byte (bit 31) is both
  for (i = 0; i < 8; i++) {
    p = buf + 16 + i * 3;
    printf("ld %d: LW %ld LWU %ld\n", i, W_LW(p), W_LWU(p));
  }

  // the values: around 2^31 and 2^32, negative words, and (at 64 bits)
  // ones with bits past 32
  b31 = (long)1 << 16 << 15;
  hi = ((long)1 << 16 << 16) * 4660;
  add(0); add(1); add(-1); add(b31 - 1); add(b31); add(b31 + 1);
  add(b31 + b31 - 1); add(b31 + b31); add(b31 + b31 + 5); add(-b31); add(-b31 - 1);
  add(((long)35243 << 16) | 52719); add(hi + 305419896); add(hi - 1); add(-hi - b31 - 7);
  add(((long)4660 << 16) | 22136);

  // SXW
  for (i = 0; i < nvals; i++) printf("sxw %ld: %ld\n", vals[i], W_SXW(vals[i]));

  // SW at every alignment: the four bytes, a unchanged, the bytes beside
  // them untouched; then LW and LWU read them back
  for (i = 0; i < nvals; i++) {
    k = i & 7;
    memset(buf, 170, 64);
    p = buf + 24 + k;
    r = W_SW(p, vals[i]);
    printf("sw +%d %ld: a %s, ", k, vals[i], r == vals[i] ? "kept" : "CHANGED");
    window(p);
    printf(", LW %ld LWU %ld\n", W_LW(p), W_LWU(p));
  }

  // across a 4096-byte edge (a page's, under an MMU)
  q = malloc(3 * 4096);
  page = (char *)((((long)q + 4095) / 4096) * 4096);
  bad = 0;
  for (k = 1; k < 4; k++) {
    p = page + 4096 - k;
    for (i = -4; i < 8; i++) p[i] = i * 29 + k;
    v = W_LW(p); r = W_LWU(p);
    printf("edge -%d: LW %ld LWU %ld", k, v, r);
    W_SW(p, vals[11] + k);
    printf(", SW then LW %ld: ", W_LW(p));
    window(p);
    printf("\n");
  }

#ifdef W32OP_C4IX
  if (argc > 1) {
    // a page mapped and then not: the load in it, the load and the store
    // across into it from the page below, which stays mapped
    q = mmap(0, 2 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (q == MAP_FAILED || munmap(q + 4096, 4096)) { printf("fault %s: no mapping\n", argv[1]); return 1; }
    printf("fault %s: before\n", argv[1]);
    fflush(stdout);
    if (!strcmp(argv[1], "lw")) v = W_LW(q + 4096 + 100);
    else if (!strcmp(argv[1], "lwx")) v = W_LW(q + 4094);
    else if (!strcmp(argv[1], "swx")) v = W_SW(q + 4093, 1234567);
    printf("fault %s: after %ld\n", argv[1], v);
    return 2;
  }
#endif
  printf("w32op: done\n");
  return 0;
}
