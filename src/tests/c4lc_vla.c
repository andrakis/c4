// c4lc_vla.c -- variable-length arrays and wide strings (c4lc-design
// 14.28): what autoconf's C99 test program asks of a compiler, `int
// dynamic_array[ni.number];` and `.name = L"Test wide string"`, and more.
// A VLA's size is worked out when its declaration runs, sizeof reads it
// then, and its words go back when its block ends, or when the declaration
// runs again: a loop that declares one takes no more stack each time round
// (thousands of rounds of a thousand words here, more than any stack), nor
// does one left by continue, break or goto. L"..." is an array of wchar_t,
// int, one to a byte. gcc wrote the golden (c4lc-vla.txt); the same at any
// word size: counts are printed, not bytes, since c4's int is the word.
typedef int wchar_t;
struct named { int number; wchar_t *name; double average; };
wchar_t *gw = L"global";
wchar_t gwa[8] = L"array";
wchar_t gwb[] = L"sized";
struct named gn = { 7, L"in a global struct", 1.5 };
int sum(int *v, int n) { int s = 0, i; for (i = 0; i < n; i++) s += v[i]; return s; }
int wlen(wchar_t *w) { int n = 0; while (w[n]) n++; return n; }
void wput(wchar_t *w) { while (*w) { printf("%c", *w); w++; } printf("\n"); }
// one VLA a call, sized by the argument: each call's its own
int depth(int n) {
  int v[n + 1], i;
  for (i = 0; i <= n; i++) v[i] = n;
  if (n > 0) return depth(n - 1) + sum(v, n + 1);
  return v[0];
}
// a VLA of rows of a fixed width
int grid(int rows) {
  int g[rows][3], i, j, t = 0;
  for (i = 0; i < rows; i++) for (j = 0; j < 3; j++) g[i][j] = i * 10 + j;
  for (i = 0; i < rows; i++) t += g[i][2];
  return t * 100 + (int)(sizeof(g) / sizeof(g[0]));
}
int main() {
  int n = 5, i, k, total;
  int a[n];
  char c[n * 3];
  for (i = 0; i < n; i++) a[i] = i * i;
  printf("sum %d count %d\n", sum(a, n), (int)(sizeof(a) / sizeof(a[0])));
  for (i = 0; i < n * 3 - 1; i++) c[i] = 'a' + i;
  c[n * 3 - 1] = 0;
  printf("chars %s %d\n", c, (int)sizeof(c));
  // sizeof is the declaration's, not today's n
  n = 2;
  printf("still %d\n", (int)(sizeof(a) / sizeof(a[0])));
  // the C99 test program's way: a struct's member as the size
  {
    struct named ni = { 34, L"Test wide string", 543.34343 };
    ni.number = 58;
    int dynamic_array[ni.number];
    dynamic_array[0] = 'x';
    dynamic_array[ni.number - 1] = 543;
    printf("named %d %d %d\n", dynamic_array[0], dynamic_array[ni.number - 1], wlen(ni.name));
    wput(ni.name);
  }
  // thousands of rounds, each its own: none may keep its words
  total = 0;
  for (k = 0; k < 4000; k++) {
    int big[1000 + k % 7];
    big[0] = k; big[999] = k * 2;
    total += big[999] - big[0];
  }
  printf("rounds %d\n", total);
  // continue past the block's end, and a VLA declared after it in the loop
  total = 0;
  for (k = 0; k < 3000; k++) {
    int w[1000];
    int v[500 + k % 3];
    v[0] = k;
    if (k % 2) continue;
    total += v[0];
    w[0] = 1;
  }
  printf("continued %d\n", total);
  // goto back over the declaration
  k = 0;
  total = 0;
again:
  {
    int g[2000 + k % 5];
    g[1999] = k;
    total += g[1999];
    k++;
    if (k < 3000) goto again;
  }
  printf("again %d\n", total);
  // an outer VLA, its values kept, while an inner one comes and goes
  {
    int keep[64];
    int outer[n + 62];
    for (i = 0; i < 64; i++) { keep[i] = i * 3; outer[i] = i * 7; }
    for (k = 0; k < 2000; k++) {
      int inner[k % 100 + 1];
      inner[k % 100] = -1;
      if (k == 1500) break;
    }
    total = 0;
    for (i = 0; i < 64; i++) total += outer[i] - keep[i];
    printf("kept %d\n", total);
  }
  // a VLA in a nested loop whose outer VLA is declared again each round
  total = 0;
  for (k = 1; k < 400; k++) {
    int o[k % 13 + 1];
    o[0] = k;
    for (i = 0; i < 5; i++) {
      int in[i + 1];
      in[i] = o[0];
      total += in[i] % 7;
    }
    total += o[0] % 3;
  }
  printf("nested %d\n", total);
  printf("depth %d\n", depth(20));
  printf("grid %d\n", grid(6));
  // a pointer to the elements, and &a, where they are
  {
    int m = 4;
    int q[m];
    int *p = q;
    q[3] = 33;
    printf("addr %d %d\n", p[3], (int)((int *)&q == q));
  }
  // wide strings: sizes, elements, joined, in arrays and structs
  {
    wchar_t *w = L"wide";
    wchar_t lw[] = L"local";
    wchar_t lw8[8] = L"pad";
    struct named ln = { 3, L"in a local struct", 2.5 };
    printf("wide %d %d %d\n", (int)(sizeof(L"abc") / sizeof(wchar_t)), wlen(w), w[1]);
    printf("arrays %d %d %d %d\n", (int)(sizeof(lw) / sizeof(lw[0])), wlen(lw), wlen(lw8), lw8[7]);
    printf("joined %d %d\n", wlen(L"ab" "cd"), wlen("ef" L"gh"));
    printf("escapes %d %d %d\n", L"\t"[0], L"\x41"[0], L"\377"[0]);
    printf("char %d\n", L'Z');
    wput(gw); wput(gwa); wput(gwb); wput(gn.name); wput(ln.name); wput(lw); wput(lw8);
    printf("globals %d %d %d\n", (int)(sizeof(gwb) / sizeof(gwb[0])), gwa[7], gn.number);
  }
  return 0;
}
