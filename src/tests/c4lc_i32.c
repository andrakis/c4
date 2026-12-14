// c4lc_i32.c -- int32_t is exactly 32 bits at both word sizes (c4lc-design
// 14.19): at 64 bits c4lc's __c4_int32 keeps a word sign-extended, so a
// result that leaves the range wraps as gcc -fwrapv's does, a uint32's
// bits read through an int32 pointer are negative when the top one is
// set, and a wider value converted to it (cast, assignment, argument,
// return) is cut to 32 bits. sntrup761's constant-time helpers are written
// on all three. gcc -fwrapv wrote the golden (c4lc-i32.txt); any word size.
#ifndef __c4_word__
#include <stdio.h>
#endif
#ifdef __c4_int32__
typedef __c4_int32 i32;
#else
typedef int i32;
#endif
typedef unsigned int u32;
typedef long long i64;

int sum;
int mix(int v) {
#ifdef TRACE
  printf("%d\n", v);
#endif
  sum = (sum * 33 + (v & 0xFFFF) + ((v >> 16) & 0xFFFF) * 7) & 0xFFFFFF; return v; }

i32 g, ga[8];
u32 ua[8];
struct s { char c; i32 x; short h; i32 y; } gs;

i32 neg_mask(i32 x) { x >>= 26; x >>= 5; return x; }
i32 smaller_mask(i32 x, i32 y) {
  i32 r = x ^ y;
  i32 z = x - y;
  z ^= r & (z ^ x);
  return neg_mask(z);
}
void minmax(i32 *p, i32 *q) {
  i32 x = *p, y = *q;
  i64 r = (i64)y ^ (i64)x;
  i64 z = (i64)y - (i64)x;
  z ^= r & (z ^ y);
  z = neg_mask(z);
  z &= r;
  x ^= z;
  y ^= z;
  *p = x;
  *q = y;
}
i32 ret(i64 v) { return v; }
i32 add(i32 a, i32 b) { return a + b; }
int top(i32 v) { return v < 0; }

int main() {
  i32 x, y, *p; i64 w; short s; u32 u; int i, j; struct s ls;
  static const i32 K = 0x40000000 * 2;
  // arithmetic that leaves the range wraps
  x = 0x7fffffff; mix(x + 1 < 0); mix(x + 1); mix(x * 2); mix(x * x);
  x = -0x7fffffff - 1; mix(x - 1); mix(-x); mix(x * -1); mix(x == -x);
  x = 1; mix(x << 31); mix((x << 31) >> 31); mix(x << 32 - 1);
  x = 123456789; y = 987654321; mix(x * y); mix(x + y + y); mix(x - y - y - y);
  x = 46341; mix(x * x); mix(top(x * x));
  // ++, --, compound assignment
  x = 0x7fffffff; mix(++x); mix(x); x = 0x7fffffff; mix(x++); mix(x);
  x = -0x7fffffff - 1; mix(--x); mix(x); x = -0x7fffffff - 1; mix(x--); mix(x);
  x = 0x40000000; x += x; mix(x); x *= 3; mix(x); x <<= 1; mix(x); x -= 0x7fffffff; mix(x);
  g = 0x7fffffff; ++g; mix(g); g += 5; mix(g);
  ga[3] = 0x7fffffff; ga[3]++; mix(ga[3]); ga[3] *= 7; mix(ga[3]);
  gs.x = 0x7fffffff; gs.x += 1; mix(gs.x); gs.y = gs.x - 1; mix(gs.y);
  ls.x = -5; ls.x *= 0x40000000; mix(ls.x);
  p = &ga[5]; *p = 0x7fffffff; *p += 1; mix(*p); (*p)--; mix(*p);
  // conversions to it from wider values cut to 32 bits
  w = 0x123456789LL; x = w; mix(x); mix((i32)w); mix(ret(w)); mix(add(0x7fffffff, 1));
  w = 0xffffffffLL; x = w; mix(x); mix(x == -1);
  u = 0x80000000u; x = u; mix(x); mix(x < 0); mix((i32)u >> 4);
  u = 0xdeadbeefu; mix((i32)u); mix((i32)(u + u));
  // a uint32's bits read through an int32 pointer
  for (i = 0; i < 8; i++) ua[i] = (u32)i * 0x30000001u;
  for (i = 0; i < 8; i++) mix(((i32 *)ua)[i]);
  for (i = 0; i < 8; i++) mix(((i32 *)ua)[i] < 0);
  // narrower types meet it in 32 bits, as C's int; unsigned takes it over
  s = 30000; x = 0x7fff0000; mix(x + s); mix(s * x);
  x = -1; u = 1; mix(x < u); mix(x + u); mix(x > 0u);
  // compares and shifts stay right across the sign
  x = -7; y = 3; mix(x < y); mix(x >> 1); mix(x / y); mix(x % y); mix(x & y); mix(x | y); mix(x ^ y); mix(~x);
  // sntrup761's constant-time helpers
  for (i = 0; i < 40; i++) {
    x = (i32)(0x9e3779b9u * (u32)i);
    y = (i32)(0x7f4a7c15u * (u32)(i + 3));
    if (i & 1) y = x + (i % 5) - 2;
    mix(neg_mask(x)); mix(smaller_mask(x, y)); mix(smaller_mask(y, x));
    minmax(&x, &y); mix(x); mix(y); mix(x <= y);
  }
  for (i = 0; i < 8; i++) for (j = i + 1; j < 8; j++) minmax(&((i32 *)ua)[i], &((i32 *)ua)[j]);
  for (i = 0; i < 8; i++) mix(((i32 *)ua)[i]);
  // a constant expression folds to the same
  mix(K); mix(K == -0x7fffffff - 1);
  x = K; mix(x - 1);
  printf("i32 %d\n", sum);
  return 0;
}
