// c4lc_nsgaps.c -- what NetSurf's sources asked of c4lc that it lacked
// (plan-netsurf, the ns1 probe of 2026-12-19): a chain of designators
// (utils/idna_props.h), a VLA whose inner size varies (desktop/frames.c),
// a parameter of function type (libnsfb's plot/generic.c), an attribute
// after a function's declarator (libnsfb's NSFB_SURFACE_DEF) and data past
// the 256 KB c4lc's buffer once held (libutf8proc's tables); and __func__
// in a static local's initializer (libnslog's NSLOG); and a parameter of a
// char array typedef's type (libcss's list markers, test-netsurf). gcc wrote the
// golden (c4lc-nsgaps.txt); the same at any word size: counts are printed,
// not bytes, since c4's int is the word.

// ---- data before and after a buffer's growth ----
int before[4] = { 1, 2, 3, 4 };
char big[300000] = "big";
int after[3] = { 7, 8, 9 };
char *tail = "tail";
char *bigp = big + 299999;

// ---- designator chains ----
typedef struct idna_table {
  int start;
  int end;
  union p { int property; int jt; } p;
} idna_table;
idna_table idna[] = {
  { 0x0000, 0x002C, .p.property = 3 },
  { 0x002D, 0x002D, .p.jt = 5 },
  { 0x002E, 0x002F, .p.property = 3 },
};
struct pt { int x, y; };
struct box { struct pt lo, hi; int tag; };
struct box b1 = { .lo.x = 1, .lo.y = 2, .hi.y = 4, .tag = 9 };
struct box b2 = { .tag = 6, .hi.x = 3, .hi.y = 5 };
struct vec { int v[4]; int n; };
struct vec v1 = { .v[2] = 7, .v[0] = 1, .n = 3 };
struct pt row[3] = { [1].y = 8, [2].x = 9 };

// ---- a parameter of function type ----
static int twice(int a) { return 2 * a; }
static int apply(int x, int (fn)(int a)) { return fn(x); }
static int apply2(int x, int fn(int)) { return fn(fn(x)); }
static int ellipse_like(int cx, int cy, void (ellipsefn)(int *, int, int), int *acc) {
  ellipsefn(acc, cx, cy);
  ellipsefn(acc, cy, cx);
  return *acc;
}
static void addxy(int *acc, int x, int y) { *acc = *acc * 10 + x + y; }

// ---- an attribute after a function's declarator ----
int registered = 0;
static void ram_register(void) __attribute__((constructor));
void ram_register(void) { registered += 1; }
static void fb_register(void) __attribute__((constructor));
static void fb_register(void) { registered += 10; }

// ---- a VLA whose inner size varies ----
int frames(int cols, int rows) {
  int widths[cols][rows];
  int heights[cols][rows];
  int c, r, t = 0;
  for (c = 0; c < cols; c++)
    for (r = 0; r < rows; r++) { widths[c][r] = c * 100 + r; heights[c][r] = c + r; }
  for (c = 0; c < cols; c++)
    for (r = 0; r < rows; r++) t += widths[c][r] - heights[c][r];
  printf("frames %d x %d: %d, ", cols, rows, t);
  printf("count %d, a row %d\n", (int)(sizeof(widths) / sizeof(int)), (int)(sizeof(widths[0]) / sizeof(int)));
  return widths[cols - 1][rows - 1];
}
int fixedrows(int rows) {
  int g[3][rows], i, j, t = 0;
  int *p;
  for (i = 0; i < 3; i++) for (j = 0; j < rows; j++) g[i][j] = i * 10 + j;
  p = g[1];
  for (j = 0; j < rows; j++) t += p[j];
  return t;
}
int loops(int n) {
  int k, s = 0;
  for (k = 1; k <= n; k++) {
    int w = k % 30 + 1;
    int m[w][w];
    m[w - 1][w - 1] = k;
    m[0][w - 1] = 1;
    s += m[w - 1][w - 1] + m[0][w - 1];
  }
  return s;
}

// ---- __func__ in a static local's initializer ----
struct logctx { char *fn; int fnlen; int line; };
int logged(void) {
  static struct logctx c = { __PRETTY_FUNCTION__, sizeof(__PRETTY_FUNCTION__) - 1, 3 };
  static char *name = __func__;
  static char *other = __FUNCTION__;
  printf("logged: %s %d %d, ", c.fn, c.fnlen, c.line);
  printf("%s %s\n", name, other);
  return c.fnlen;
}

// ---- a parameter of a char array typedef's type ----
// libcss's format_list_style.c: typedef char symbol_t[8], and copy_symbol's
// const symbol_t parameter, a pointer to char as C has it; c4lc made it a
// pointer to the whole row (its element, char, is type 0)
typedef char nsym_t[8];
static const nsym_t nsyms[] = { "0", "1", "2", "ab" };
static int nsym_pick(const nsym_t s) { return s[0] * 100 + s[1]; }
static int nsym_kr(s) nsym_t s; { return *(s + 1); }
static int nsym_ptr(const char *s) { return s[1]; }
static int nsym_local(void) {
  nsym_t loc;
  loc[0] = 'x'; loc[1] = 'y'; loc[2] = 0;
  return nsym_pick(loc) + (int)sizeof(loc);
}

int main() {
  int i, s = 0, acc = 0;
  printf("data: %d %d %d %d, ", before[0], before[1], before[2], before[3]);
  printf("%s %d %d, ", big, big[3], big[299999]);
  printf("%d %d %d, %s, %d\n", after[0], after[1], after[2], tail, (int)(bigp - big));
  for (i = 0; i < 300000; i += 1000) big[i] = (i / 1000) % 100;
  for (i = 0; i < 300000; i += 1000) s += big[i];
  printf("big sum %d count %d\n", s, (int)sizeof(big));
  for (i = 0; i < 3; i++) printf("idna %d: %d %d %d\n", i, idna[i].start, idna[i].end, idna[i].p.property);
  printf("b1 %d %d %d ", b1.lo.x, b1.lo.y, b1.hi.x); printf("%d %d\n", b1.hi.y, b1.tag);
  printf("b2 %d %d %d ", b2.lo.x, b2.lo.y, b2.hi.x); printf("%d %d\n", b2.hi.y, b2.tag);
  printf("v1 %d %d %d ", v1.v[0], v1.v[1], v1.v[2]); printf("%d %d\n", v1.v[3], v1.n);
  printf("row %d %d %d ", row[0].x, row[0].y, row[1].x); printf("%d %d %d\n", row[1].y, row[2].x, row[2].y);
  printf("apply %d %d %d\n", apply(4, twice), apply2(3, twice), ellipse_like(1, 2, addxy, &acc));
  printf("constructors %d\n", registered);
  printf("last %d\n", frames(4, 3));
  printf("last %d\n", frames(2, 7));
  printf("fixedrows %d\n", fixedrows(5));
  printf("loops %d\n", loops(3000));
  printf("logged %d\n", logged());
  printf("charrows %d %d %d %d ", nsym_pick(nsyms[1]), nsym_pick(nsyms[3]), nsym_kr("pq"), nsym_ptr(nsyms[3]));
  printf("%d %d\n", nsym_local(), (int)(sizeof(nsyms) / sizeof(nsyms[0])));
  return 0;
}
