// c4lc_wstr.c -- wide strings (c4lc-design 14.28): L"..." is an array of
// wchar_t, which is int, a character a byte, as L'x' is. In an expression,
// sizeof, joined to a string, a pointer's initializer (global, local, a
// struct's member) and an array of wchar_t, sized from it or not. C89's
// declarations only, no float and no typedef (wchar_t is written int), so
// c4fc compiles it too: c4lc and c4fc write the same bytes (C4FC_GEN_SWEEP).
// gcc wrote the golden (c4lc-wstr.txt); counts are printed, not bytes, since
// c4's int is the word.
struct named { int number; int *name; };
int *gw = L"global";
int gwa[8] = L"array";
int gwb[] = L"sized";
struct named gn = { 7, L"in a global struct" };
int wlen(int *w) { int n = 0; while (w[n]) n++; return n; }
void wput(int *w) { while (*w) { printf("%c", *w); w++; } printf("\n"); }
int main() {
  int *w = L"wide";
  int lw[] = L"local";
  int lw8[8] = L"pad";
  struct named ln = { 3, L"in a local struct" };
  printf("wide %d %d %d\n", (int)(sizeof(L"abc") / sizeof(int)), wlen(w), w[1]);
  printf("arrays %d %d %d %d\n", (int)(sizeof(lw) / sizeof(lw[0])), wlen(lw), wlen(lw8), lw8[7]);
  printf("joined %d %d\n", wlen(L"ab" "cd"), wlen("ef" L"gh"));
  printf("escapes %d %d %d\n", L"\t"[0], L"\x41"[0], L"\377"[0]);
  printf("char %d\n", L'Z');
  wput(gw); wput(gwa); wput(gwb); wput(gn.name); wput(ln.name); wput(lw); wput(lw8);
  printf("globals %d %d %d %d\n", (int)(sizeof(gwb) / sizeof(gwb[0])), gwa[7], gn.number, ln.number);
  return 0;
}
