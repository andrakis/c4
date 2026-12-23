// printf-widths.c -- the engine's PRTF formatter (src/c4pc/fmt.c) on widths,
// precisions and flags: test-c4pc-printf.sh runs it on c4pc-host and
// c4pc-host64w and checks what they print against what C prints. (Until
// 2026-12-23 fmt.c read each width digit with AT(i++), a macro that names
// its argument twice, so %5d came out as "%" and ps's columns in C4KE
// spread across the line.)
int main() {
  printf("A[%5d|%3ld|%03d|%c|%9ld|%d%%]\n", 42, 7, 5, 'x', 6344, 3);
  printf("B[%5d%5d ]\n", 1, 2);
  printf("C[ %c%4d%3d%%%3d%%]\n", 'K', 0, 12, 34);
  printf("D[%-6s|%6s|%.2s|%-4d]\n", "ab", "cd", "efgh", 9);
  printf("F[%+d|%x|%08x|%10.3d]\n", 5, 255, 48879, 7);       // (PRTF takes 6 arguments at most)
  printf("E[%*d|%-*d|%.*s]\n", 4, 1, 4, 2, 3, "abcdef");
  return 0;
}
