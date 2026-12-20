// c4lc_uint.c -- an unsigned int made an int (c4lc-design 14.27). At 64
// bits c4lc's int is the word and its unsigned int wraps at 2^32, so
// (int)4294967295u was 4294967295, where C with its 32-bit int has -1:
// Busybox's isqrt never left its loop ((int)shift >= 0) and diff hung
// (-serial stored in an int, line_compar's differences of unsigneds). Now
// bit 31 is the sign, in a cast, an assignment, an initializer, a return,
// an argument for an int parameter and a constant cast. gcc wrote the
// golden (c4lc-uint.txt); the same at any word size.
unsigned gu, gv;
int gi;
int gc = (int)4294967295u;
struct line { unsigned serial; unsigned value; } la[3];
int neg(int v) { return v < 0; }
int diff(unsigned a, unsigned b) { return a - b; }
int asint(unsigned u) { return u; }
int same(int v) { return v; }
// line_compar as Busybox's diff had it
int compar(struct line *a, struct line *b) {
  int r = a->value - b->value;
  if (r) return r;
  return a->serial - b->serial;
}
// isqrt's loop: shift goes below 0 made an int
int steps(unsigned shift) {
  int n = 0;
  do { n++; shift -= 2; } while ((int)shift >= 0 && n < 100);
  return n;
}
int main() {
  unsigned x, y; int i, j, c[4];
  x = 4294967295u; i = x; printf("%d\n", i);
  printf("%d\n", (int)x);
  printf("%d\n", (int)4294967295u);
  printf("%d\n", (int)2147483648u);
  printf("%d\n", (int)2147483647u);
  printf("%d\n", gc);
  x = 1; i = -x; printf("%d\n", i);
  c[1] = -x; printf("%d\n", c[1]);
  gi = -x; printf("%d\n", gi);
  printf("%d\n", -x == 4294967295u);
  printf("%d\n", -x < 0);
  printf("%d\n", (int)-x < 0);
  x = 3; y = 5; i = x - y; printf("%d\n", i);
  j = y - x; printf("%d\n", j);
  printf("%d\n", diff(3, 5));
  printf("%d\n", diff(5, 3));
  printf("%d\n", asint(4294967295u));
  printf("%d\n", asint(2147483648u) < 0);
  printf("%d\n", same(x - y));
  printf("%d\n", neg(x - y));
  printf("%d\n", neg(y - x));
  printf("%d\n", (int)(x - y) < 0);
  printf("%d\n", (int)(x - y) >= 0);
  printf("%d\n", x - y < 0);
  printf("%d\n", x - y > 0);
  printf("%d\n", x - y == 4294967294u);
  i = x - y; printf("%d\n", i / 2);
  printf("%d\n", i % 3);
  printf("%d\n", i < 0);
  la[0].serial = 1; la[0].value = 7; la[1].serial = 2; la[1].value = 9;
  printf("%d\n", compar(&la[0], &la[1]) < 0);
  printf("%d\n", compar(&la[1], &la[0]) > 0);
  la[1].value = 7;
  printf("%d\n", compar(&la[0], &la[1]) < 0);
  printf("%d\n", compar(&la[1], &la[0]));
  printf("%d\n", compar(&la[0], &la[0]));
  printf("%d\n", steps(6));
  printf("%d\n", steps(7));
  printf("%d\n", steps(0));
  x = 2147483648u; i = x; printf("%d\n", i < 0);
  i = x >> 1; printf("%d\n", i);
  i = -5; x = i; i = x; printf("%d\n", i);
  x = 123456; i = x; printf("%d\n", i);
  i = x ? -x : 0u; printf("%d\n", i);
  i = 1; x = 4294967295u; i += x; printf("%d\n", i);
  i = 0; x = 1; i -= x; printf("%d\n", i);
  gu = 10; gv = 20; gi = gu - gv; printf("%d\n", gi);
  x = 4294967295u;
  switch ((int)x) { case -1: printf("case -1\n"); break; default: printf("default\n"); }
  i = 0; for (x = 3; (int)x >= 0 && i < 100; x--) i++; printf("%d\n", i);
  return 0;
}
