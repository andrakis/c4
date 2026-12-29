// c4lc_llbool.c -- a long long made a _Bool without a cast (c4lc-design
// 14.35): 0 or 1 by both its words, at an assignment, a compound one, an
// initializer, a return and a prototyped argument, as a cast already did.
// PostgreSQL 17's no-SIMD search (port/simd.h) stores a 64-bit mask in a
// bool that way. gcc wrote the golden (c4lc-llbool.txt).
typedef unsigned long long u64;
typedef long long s64;
_Bool ret(u64 v) { return v; }
_Bool ret_s(s64 v) { return v; }
int take(_Bool b) { return b; }
struct holder { _Bool b; int n; };
u64 bcast(unsigned char c) { return ~(u64) 0 / 0xFF * c; }
// port/simd.h's vector8_has_le, as PostgreSQL 17 writes it without SIMD
_Bool has_le(u64 v, unsigned char c) {
  _Bool result = 0;
  if ((s64) v >= 0 && c < 0x80)
    result = (v - bcast(c + 1)) & ~v & bcast(0x80);
  return result;
}
int main() {
  u64 hi = 0x0000008000000000ULL, lo = 0x80ULL, z = 0, top = 0x8000000000000000ULL;
  s64 neg = -1, big = (s64) 1 << 40;
  _Bool a = hi, b = lo, c = z, d = top, e = neg, f = big;
  _Bool g;
  struct holder h;
  int n = 0;
  printf("init: %d %d %d %d %d %d\n", a, b, c, d, e, f);
  g = hi; printf("assign hi: %d\n", g);
  g = z; printf("assign 0: %d\n", g);
  g = top; printf("assign top bit: %d\n", g);
  h.b = hi; h.n = 7; printf("member: %d %d\n", h.b, h.n);
  g = 0; g |= hi; printf("or-assign: %d\n", g);
  printf("return: %d %d %d %d\n", ret(hi), ret(z), ret_s(neg), ret_s(0));
  printf("argument: %d %d\n", take(hi), take(z));
  printf("has_le: %d %d %d\n", has_le(0x6766656463226261ULL, 31), has_le(0x6766650163226261ULL, 31), has_le(0x2020202020202020ULL, 31));
  if (hi) n = n + 1;
  if (!z) n = n + 2;
  printf("truth: %d\n", n);
  printf("sizeof(_Bool): %d\n", (int) sizeof(_Bool));
  return 0;
}
