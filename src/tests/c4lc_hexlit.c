/* c4lc_hexlit.c -- hex and octal literals past INT_MAX have C's types
   (docs/c4lc-design.md 14.44): unsigned int, then long, unsigned long,
   long long, unsigned long long, as gcc gives them at 32 and 64 bits.
   gcc's golden; no headers: printf is the engine's. */
typedef unsigned long long U64;
static unsigned tab[3] = { 0x80000000 >> 31, 0xFFFFFFFF / 3, 037777777777 % 1000 };
int main() {
  unsigned u; int i; U64 w; int n;
  n = 3;
  /* 2^31 .. 2^32-1: unsigned int */
  printf("div %u %u\n", 0x80000000 / n, 0xFFFFFFFF / 7);
  printf("shift %u %u\n", 0x80000000 >> 31, 0xF0000000 >> 28);
  printf("wrap %u %u\n", 0xFFFFFFFF + 1, 0x80000000 + 0x80000000);
  printf("cmp %d %d %d\n", 0x80000000 > 0, -1 < 0xFFFFFFFF, 0xFFFFFFFF > 2147483647);
  printf("neg %u\n", -0x80000000);
  printf("wide %u %u\n", (unsigned) (((U64) 0xFFFFFFFF + 1) >> 32), (unsigned) ((0xFFFFFFFF + (U64) 1) >> 32));
  printf("octal %u %u %d\n", 020000000000 >> 30, 037777777777 / 2, 020000000000 > 0);
  i = -5; u = 0xFFFFFFFB;
  printf("eq %d %d\n", i == 0xFFFFFFFB, u == 0xFFFFFFFB);
  printf("table %u %u %u\n", tab[0], tab[1], tab[2]);
  /* past 32 bits: long (64-bit) or long long (32-bit), then unsigned */
  w = 0x100000000;
  printf("big %u %u\n", (unsigned) (w >> 32), (unsigned) (0x100000000 >> 32));
  w = 0xFFFFFFFFFFFFFFFF;
  printf("top %u %u %d\n", (unsigned) (w >> 32), (unsigned) (0xFFFFFFFFFFFFFFFF >> 63), 0xFFFFFFFFFFFFFFFF > 0);
  w = 0x8000000000000000;
  printf("sign %u %d\n", (unsigned) (w >> 63), 0x8000000000000000 > 0);
  /* below INT_MAX, and with suffixes: as before */
  printf("small %d %d %u %d\n", 0x7FFFFFFF / 2, 0x10 - 0x20, 0x10u, 017 - 020);
  return 0;
}
