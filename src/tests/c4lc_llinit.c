// c4lc_llinit.c -- long long values in a global's brace initializer, made
// with casts (c4lc-design 14.41): at 32 bits an element with a type name in
// it was folded in the word, so ((unsigned long long) 512 & 0xFFFFFFFF) << 32
// came out 512, not 512 << 32. PostgreSQL's role_priv_map[] holds
// ACL_GRANT_OPTION_FOR(ACL_CREATE) so, and pg_has_role's "MEMBER WITH ADMIN
// OPTION" was "MEMBER" (its privileges test). gcc wrote the golden
// (c4lc-llinit.txt).
typedef unsigned long long AclMode;
typedef long long i64;
struct pm { const char *name; AclMode value; };
static const struct pm map[] = {
  { "usage", (1 << 8) },
  { "member", (1 << 9) },
  { "admin", (((AclMode) (1 << 9) & 0xFFFFFFFF) << 32) },
  { "both", (((AclMode) (1 << 9) & 0xFFFFFFFF) << 32) | (1 << 9) },
  { "top", ((AclMode) 1) << 63 },
  { "lmask", ((AclMode) 512 & 0xFFFFFFFFULL) << 32 },
  { 0, 0 } };
struct mix { int a; i64 b; short c; unsigned char d; i64 e; };
static struct mix mixes[2] = {
  { 1, -((i64) 1 << 40), (short) 70000, (unsigned char) 300, (i64) -5 * 4000000000LL },
  { (int) 3.0 == 3, ((i64) 0x12345678 << 24) + 7, (short) -1, (unsigned char) -1, (i64) (unsigned) -1 } };
static AclMode arr[4] = { (AclMode) 1 << 32, (AclMode) 4294967295U + 1, ~(AclMode) 0, (AclMode) -1 >> 4 };
static i64 shiftsum = ((i64) 3 << 33) + ((i64) 1 << 31);
static unsigned small[3] = { (unsigned short) 70000, (unsigned) -2, (unsigned char) 513 };
static void hl(const char *what, unsigned long long v) {
  printf("%s hi %u lo %u\n", what, (unsigned) (v >> 32), (unsigned) (v & 0xFFFFFFFF));
}
int main() {
  int i;
  for (i = 0; map[i].name; i++) hl(map[i].name, map[i].value);
  for (i = 0; i < 2; i++) {
    printf("mix %d: a %d c %d d %d\n", i, mixes[i].a, mixes[i].c, mixes[i].d);
    hl("  b", (unsigned long long) mixes[i].b);
    hl("  e", (unsigned long long) mixes[i].e);
  }
  for (i = 0; i < 4; i++) hl("arr", arr[i]);
  hl("shiftsum", (unsigned long long) shiftsum);
  printf("small %u %u %u\n", small[0], small[1], small[2]);
  return 0;
}
