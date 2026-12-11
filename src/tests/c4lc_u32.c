// c4lc_u32.c -- unsigned int wraps at 2^32 at both word sizes (c4lc-design
// 14.1): the VALUES of ++x, --x, x++, x-- and the compound assignments, on
// globals, locals, array elements, struct members and through pointers,
// where they wrap. At 64 bits ++x of 0xFFFFFFFF once stored 0 but gave
// 2^32, and libtomcrypt's ChaCha (0 == ++a[12]) never carried into a[13].
// gcc wrote the golden (c4lc-u32.txt); any word size.
unsigned g, ga[16];
struct s { char c; unsigned u; short h; unsigned v; } gs;
int usum;
int umix(int v) { usum = (usum * 33 + v) & 0xFFFFFF; return v; }
int top(unsigned v) { return v >> 16; }
int is0(unsigned long w) { return w == 0; }
unsigned bump(unsigned *p) { return ++*p; }
// ChaCha's block counter, as libtomcrypt's chacha_crypt steps it
int carry(unsigned *in) {
  if (0 == ++in[12] && 0 == ++in[13]) return 1;
  return 0;
}
int main() {
  unsigned x, y, *p; unsigned long w; int i, n; struct s ls;
  g = 0xFFFFFFFFu; umix(++g == 0); umix(g == 0); umix(top(g));
  g = 0; umix(--g == 0xFFFFFFFFu); umix(top(--g)); umix(g & 0xFFFF);
  g = 0xFFFFFFFFu; umix(g++ == 0xFFFFFFFFu); umix(g == 0);
  g = 0; umix(g-- == 0); umix(g == 0xFFFFFFFFu); umix(top(g));
  x = 0xFFFFFFFFu; umix(++x == 0); umix(x == 0); umix(top(++x));
  x = 0; umix(--x == 0xFFFFFFFFu); umix(top(x)); umix(x-- == 0xFFFFFFFFu); umix(x & 0xFFFF);
  x = 0xFFFFFFFFu; umix(x++ == 0xFFFFFFFFu); umix(x == 0); umix(x-- == 0); umix(top(x));
  x = 0xFFFFFFFFu; w = ++x; umix(is0(w));
  x = 0xFFFFFFFFu; umix(is0(++x)); umix((++x) / 2 == 0); umix((--x) % 7);
  x = 0xFFFFFFFFu; umix((int)(++x == 0)); umix(++x < 2); umix(0 < --x);
  ga[12] = 0xFFFFFFFFu; ga[13] = 5; umix(carry(ga)); umix(ga[12] == 0); umix(ga[13]);
  ga[12] = 0xFFFFFFFFu; ga[13] = 0xFFFFFFFFu; umix(carry(ga)); umix(ga[13] == 0);
  ga[12] = 7; ga[13] = 9; umix(carry(ga)); umix(ga[12]); umix(ga[13]);
  for (i = 0; i < 16; i++) ga[i] = 0xFFFFFFFFu - i;
  for (i = 0; i < 16; i++) { umix(++ga[i] == 0); umix(top(ga[i]--)); umix(--ga[i] & 0xFF); }
  p = ga + 3; *p = 0xFFFFFFFFu; umix(++*p == 0); umix((*p)-- == 0); umix(--(*p) >> 24);
  *p = 0xFFFFFFFFu; umix(bump(p) == 0); umix(bump(p)); umix(*p);
  gs.u = 0xFFFFFFFFu; gs.v = 0; gs.c = 3; gs.h = -2;
  umix(++gs.u == 0); umix(--gs.v == 0xFFFFFFFFu); umix(gs.c); umix(gs.h); umix(top(gs.v));
  umix(gs.u++ == 0); umix(gs.v++ == 0xFFFFFFFFu); umix(gs.u); umix(gs.v);
  ls.u = 0xFFFFFFFFu; ls.v = 1; umix(++ls.u == 0); umix(--ls.v == 0); umix(--ls.v == 0xFFFFFFFFu);
  x = 0xFFFFFFFFu; umix((x += 1) == 0); umix(x);
  x = 0; umix((x -= 1) == 0xFFFFFFFFu); umix(top(x));
  x = 0x80000000u; umix((x <<= 1) == 0); x = 0xC0000001u; umix(top(x <<= 1)); umix(x & 0xFF);
  x = 0x10000; umix((x *= 0x10000) == 0); x = 0x10001; umix(top(x *= 0xFFFF));
  x = 5; umix((x |= -1) == 0xFFFFFFFFu); umix((x ^= 0xFFFF0000u) == 0xFFFF);
  x = 0xFFFFFFF0u; umix((x += 0x20) == 0x10); umix((x -= 0x11) == 0xFFFFFFFFu);
  ga[2] = 0xFFFFFFFFu; umix((ga[2] += 2) == 1); umix((ga[2] -= 3) == 0xFFFFFFFEu);
  n = 0; for (x = 0xFFFFFFF0u; ++x != 0 && n < 99; ) n++; umix(n);
  n = 0; for (x = 0xFFFFFFF0u; x++ != 0; ) n++; umix(n); umix(x);
  n = 0; x = 3; while (--x) n++; umix(n); umix(x);
  n = 0; x = 0; do n++; while (--x > 0xFFFFFFF0u); umix(n); umix(x & 0xFF);
  y = 0xFFFFFFFFu; x = ++y + 5; umix(x); y = 0xFFFFFFFFu; x = (++y) * 3 + 1; umix(x);
  y = 0xFFFFFFFFu; umix((int)(++y ? 1 : 2)); umix(!++y);
  printf("usum %d\n", usum);
  return 0;
}
