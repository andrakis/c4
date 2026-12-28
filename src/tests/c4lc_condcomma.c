// c4lc_condcomma.c -- a comma expression as ?:'s middle operand (c4lc-design
// 14.36): C's grammar has `logical-OR-expression ? expression :
// conditional-expression`, so `c ? f(), 1 : 0` is (f(), 1) when c holds.
// PostgreSQL's pgstat_should_count_relation and INSTR_TIME_SET_CURRENT_LAZY
// and SQLite's putVarint32 are written so. gcc wrote the golden
// (c4lc-condcomma.txt).
int calls;
int note(int v) { calls = calls + 1; return v; }
struct rel { int info; int enabled; };
// PostgreSQL 17's pgstat.h macro, its expression (test-c4lc-vla compiles
// without -conforming, which expands no function-like macro)
int should_count(struct rel *r) { return r->info != 0 ? 1 : (r->enabled ? note(1), r->info = 5, 1 : 0); }
// SQLite's putVarint32, its expression
int put32(unsigned char *A, unsigned B) { return (unsigned char) ((B < (unsigned) 0x80) ? (*A = (unsigned char) B), 1 : note(9)); }
int main() {
  struct rel a, b, c;
  unsigned char buf[4];
  int x = 0, y, n, r1, r2, r3;
  a.info = 1; a.enabled = 0;
  b.info = 0; b.enabled = 1;
  c.info = 0; c.enabled = 0;
  r1 = should_count(&a);
  r2 = should_count(&b);
  r3 = should_count(&c);
  printf("counted: %d %d %d, b.info %d, calls %d\n", r1, r2, r3, b.info, calls);
  n = put32(buf, 0x41);
  printf("put32 small: %d %d, calls %d\n", n, buf[0], calls);
  n = put32(buf, 0x400);
  printf("put32 big: %d, calls %d\n", n, calls);
  y = 1 ? x = 3, x + 4 : 0;
  printf("assign in the middle: %d %d\n", x, y);
  y = 0 ? note(1), 2 : 3;
  printf("not taken: %d, calls %d\n", y, calls);
  y = 1 ? 1 ? 5, 6 : 7 : 8;
  printf("nested: %d\n", y);
  return 0;
}
