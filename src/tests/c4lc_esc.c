// C's escape sequences, in c4cc, c4lc and c4fc, with and without
// -conforming (c4lc-design 14.20); gcc is the oracle. Until 2026-12-17
// \t was 8 and \r 10 without the flag, in all three, and \a \b \f \v were
// the letters.

int main () {
  char *ansi;
  int i;

  ansi = "\033[31mRED\033[0m";
  printf("tab=%d cr=%d nl=%d\n", '\t', '\r', '\n');
  printf("a=%d b=%d f=%d v=%d\n", '\a', '\b', '\f', '\v');
  printf("hexA=%d oct101=%d esc=%d\n", '\x41', '\101', '\033');
  printf("bs=%d qt=%d ap=%d qm=%d\n", '\\', '\"', '\'', '\?');
  // an octal escape stops at three digits: "\0012" is \001 then '2'
  printf("oct3cap=%d then=%d\n", "\0012"[0], "\0012"[1]);
  i = 0;
  while (ansi[i]) { printf("%d ", ansi[i]); ++i; }
  printf("\n");
  return 0;
}
