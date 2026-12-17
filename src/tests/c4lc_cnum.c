// c4lc_cnum.c -- under -conforming a literal has C's type, int being 32 bits
// as gcc's is (c4lc-design 14.19): 0x80000000 is unsigned, so dividing it
// is unsigned division (sntrup761's uint32_divmod_uint14), 0xFFFFFFFF + 1
// wraps to 0, -0x80000000 is positive, and a literal past 32 bits is a long
// long on a 32-bit target. Each line's answer is the same under gcc -m32
// and -m64; gcc wrote the golden (c4lc-cnum.txt). Built with -conforming, which
// universal character names want too.
#ifndef __c4_word__
#include <stdio.h>
#endif
int sum;
int mix(int v) {
#ifdef TRACE
  printf("%d\n", v);
#endif
  sum = (sum * 33 + (v & 0xFFFF) + ((v >> 16) & 0xFFFF) * 7) & 0xFFFFFF; return v; }
int mixll(long long v) { mix((int)(v & 0xFFFFFFF)); mix((int)((v >> 28) & 0xFFFFFFF)); return 0; }
unsigned div14(unsigned m) { return 0x80000000 / m; }
// universal character names in a string are its UTF-8 (glib's utf8-misc.c)
int ucn() {
  char *s, *t; int i;
  s = "\u00E4\u20ac\U0001f600z\u0A01c";
  t = "\xc3\xa4\xe2\x82\xac\xf0\x9f\x98\x80z\xe0\xa8\x81" "c";
  for (i = 0; s[i] && s[i] == t[i]; i++) mix(s[i] & 255);
  return s[i] == t[i] ? i : -1;
}
int main() {
  unsigned u; long long w; int i;
  mix(div14(4591)); mix(div14(1531)); mix(div14(3));
  mix(0x80000000 > 0); mix(-0x80000000 > 0); mix(0xFFFFFFFF + 1 == 0);
  mix(0xFFFFFFFF > 0); mix(0x80000000 >> 31); mix(~0xFFFFFFFF == 0);
  mix(0x7FFFFFFF + 0 < 0x80000000); mix(037777777777 > 0);
  u = 0xdeadbeef; mix(u == 0xdeadbeef); mix(u % 0x80000000 == 0x5eadbeef);
  for (i = 0; i < 5; i++) mix((0x80000000 + i) % 4591);
  // past 32 bits: a long long, at 32 bits too
  w = 0x100000000; mixll(w); mixll(w >> 4); mixll(0x123456789 * 3);
  mixll(4294967296 + 1); mixll(3000000000 / 7); mix(3000000000 > 0);
  mixll(0xFFFFFFFFFF / 255); mix(0x100000000 > 0x7FFFFFFF);
  mix(ucn()); mix(sizeof("\u20ac"));
  printf("cnum %d\n", sum);
  return 0;
}
