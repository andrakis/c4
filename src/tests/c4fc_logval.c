/* c4fc_logval.c -- && and || are 1 or 0 where their value is used, in c4fc
   as in c4lc (docs/c4lc-design.md 14.42); gcc's golden. No long long or
   floats, which c4fc has not; no headers: printf is the engine's. */
struct term { unsigned short eOperator; int x; };
static unsigned char aStartOp[8] = { 0, 0, 2, 3, 4, 5, 6, 7 };
int calls;
int f1(int v) { calls = calls + 1; return v; }
int retand(char *p, int n) { return p && n; }
int retor(char *p, int n) { return p || n; }
int seekop(struct term *pRangeStart, int nEq, int bRev) {
  int startEq; int start_constraints;
  startEq = !pRangeStart || pRangeStart->eOperator & (8|32);
  start_constraints = pRangeStart || nEq>0;
  return aStartOp[(start_constraints<<2) + (startEq<<1) + bRev];
}
int main() {
  char *s; char *z; int n; int m; int i; int t; struct term tm;
  s = "x"; z = 0; n = 5; m = 0; tm.eOperator = 16;
  printf("ptr: %d %d %d %d\n", s && 5, s || 0, !s || 7, z || n);
  printf("int: %d %d %d %d %d\n", n && 9, n || m, m || n, m && n, (n && 3) + (m || 4));
  i = n && s; t = z || s;
  printf("assign: %d %d\n", i, t);
  printf("ret: %d %d %d %d\n", retand(s, 9), retand(z, 9), retor(z, 6), retor(s, 0));
  printf("const: %d %d %d %d %d %d\n", 1 && n, 0 || n, 5 || n, 0 && n, 1 && 7, 0 || 0);
  calls = 0; i = f1(0) && f1(3); t = f1(4) || f1(5);
  printf("short: %d %d calls %d\n", i, t, calls);
  calls = 0; if (f1(2) && f1(0)) calls = calls + 100; if (f1(3) || f1(7)) calls = calls + 10;
  printf("tests: calls %d\n", calls);
  printf("seek: %d %d %d %d\n", seekop(&tm, 0, 0), seekop(&tm, 0, 1), seekop(0, 0, 0), seekop(0, 2, 1));
  z = "-la";
  if (1 && z && z[0] == '-') printf("ftpd %c\n", z[1]);
  if (1 && 0) printf("never\n");
  printf("nest: %d %d %d\n", n && (m || 8), (n || m) && (s || z), !(n && m) + (s && (n || 0)));
  i = 0; while (s && i < 3) i = i + 1;
  printf("loop %d, cond %d %d\n", i, (s && n) ? 70 : 80, (z || m) ? 70 : 80);
  return 0;
}
