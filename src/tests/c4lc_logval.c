/* c4lc_logval.c -- && and || are 1 or 0 where their value is used
   (docs/c4lc-design.md 14.42), at both word sizes; gcc's golden.
   No headers: printf is the engine's. */
struct term { unsigned short eOperator; int x; };
static const unsigned char aStartOp[8] = { 0, 0, 2, 3, 4, 5, 6, 7 };
int calls;
int f1(int v) { calls = calls + 1; return v; }
int retand(char *p, int n) { return p && n; }
int retor(char *p, int n) { return p || n; }
int add(int a, int b) { return a * 10 + b; }
/* SQLite 3.55's where.c, the seek opcode for an index range */
int seekop(struct term *pRangeStart, int nEq, int bRev) {
  int startEq, start_constraints;
  startEq = !pRangeStart || pRangeStart->eOperator & (8|32);
  start_constraints = pRangeStart || nEq>0;
  return aStartOp[(start_constraints<<2) + (startEq<<1) + bRev];
}
int main() {
  char *s, *z; int n, m, a[4], i, t; long long big, zero; double d, d0;
  char c; struct term tm, *tp;
  s = "x"; z = 0; n = 5; m = 0; big = 4294967296LL; zero = 0; d = 0.5; d0 = 0.0; c = 'q';
  tm.eOperator = 16; tp = &tm;
  printf("ptr: %d %d %d %d\n", s && 5, s || 0, !s || 7, z || n);
  printf("int: %d %d %d %d %d\n", n && 9, n || m, m || n, m && n, (n && 3) + (m || 4));
  printf("char: %d %d\n", c && 2, c || 0);
  printf("ll: %d %d %d\n", big && 1, zero || big, big && zero);
  printf("fp: %d %d %d\n", d && 3, d0 || 2, d && d0);
  i = n && s; t = z || s;
  printf("assign: %d %d\n", i, t);
  a[0] = 0; a[1] = 11; a[2] = 22; a[3] = 33;
  printf("index: %d %d\n", a[(n && 2) + (s || 1)], a[(s && n) << 1]);
  printf("shift: %d %d\n", (n || m) << 4, (s && c) << 2);
  printf("args: %d %d\n", add(n && 7, s || z), add(z && n, m || 0));
  printf("ret: %d %d %d %d\n", retand(s, 9), retand(z, 9), retor(z, 6), retor(s, 0));
  printf("nest: %d %d %d\n", n && (m || 8), (n || m) && (s || z), !(n && m) + (s && (n || 0)));
  printf("const: %d %d %d %d %d %d\n", 1 && n, 0 || n, 5 || n, 0 && n, 1 && (n > 2), 0 || (n < 2));
  printf("const2: %d %d %d %d\n", 1 && 7, 0 || 9, 1 && 0, 0 || 0);
  if (1 && 0) printf("never\n");
  printf("const3: %d\n", (0 || 4) ? 70 : 80);
  calls = 0; i = f1(0) && f1(3); t = f1(4) || f1(5);
  printf("short: %d %d calls %d\n", i, t, calls);
  calls = 0; if (f1(2) && f1(0)) calls = calls + 100; if (f1(3) || f1(7)) calls = calls + 10;
  printf("tests: calls %d\n", calls);
  calls = 0; n && f1(1); m || f1(2); z && f1(3);
  printf("statements: calls %d\n", calls);
  i = 0; while (s && i < 3) i = i + 1;
  printf("loop %d, cond %d %d\n", i, (s && n) ? 70 : 80, (z || m) ? 70 : 80);
  printf("seek: %d %d %d %d\n", seekop(tp, 0, 0), seekop(tp, 0, 1), seekop(0, 0, 0), seekop(0, 2, 1));
  tm.eOperator = 8;
  printf("seek ge: %d %d\n", seekop(tp, 1, 0), seekop(tp, 1, 1));
  /* busybox ftpd's: a constant, a pointer, then its first char */
  z = "-la";
  if (1 && z && z[0] == '-') printf("ftpd %c\n", z[1]);
  z = 0;
  if (1 && z && z[0] == '-') printf("ftpd never\n");
  return 0;
}
