// c4lc: octal and hex escapes, with and without -conforming
// (c4lc-design 14.20). C4IX's cc never passes -conforming, and until
// 2026-12-14 c4lc read "\033[" there as a NUL byte and then "33", and
// "\x1b" as the letters x, 1, b: raycast's colours over ssh, and musl's
// regex \e. Everything here means the same in both modes, so the output
// is gcc's either way, at 32 and 64 bits. \t \r \a \b \f \v and 'ab'
// still differ without the flag, and are c4lc_esc.c's business.

char arr[] = "\101\x42\103";

void bytes (char *what, char *s, int n) {
  int i;
  printf("%s:", what);
  i = 0;
  while (i < n) { printf(" %d", s[i] & 255); ++i; }
  printf("\n");
}

int main () {
  char *s;

  // one, two and three octal digits
  printf("oct1 %d %d %d\n", '\1', '\7', '\0');
  printf("oct2 %d %d %d\n", '\12', '\40', '\77');
  printf("oct3 %d %d %d %d\n", '\101', '\033', '\177', '\377' & 255);
  // octal stops at three digits, and at the first digit that is not octal
  bytes("oct0012", "\0012", 2);
  bytes("oct1234", "\1234", 2);
  bytes("oct08", "\08", 2);
  bytes("oct0009", "\0009", 2);
  bytes("oct19", "\19", 2);
  // \0 alone, in the middle of a string
  bytes("nul", "a\0b", 3);

  // hex: one or two digits, either case, leading zeros, and the first
  // byte that is not a hex digit ends it
  printf("hex %d %d %d %d %d\n", '\x41', '\x7f', '\xA', '\xaB' & 255, '\x0041');
  bytes("hex41G", "\x41G", 2);
  bytes("hex4g", "\x4g", 2);
  bytes("hexrun", "\x41\x42\x43", 3);
  bytes("hexff", "\xff\x80", 2);

  // what raycast and the terminal programs write
  bytes("esc", "\033[48;5;145m", 12);
  bytes("x1b", "\x1b[0m", 4);

  // an escaped backslash is not an escape's start
  bytes("bsdigits", "\\101", 4);
  bytes("bsx", "\\x41", 4);
  printf("quote %d %d %d\n", '\'', '\"', '\\');

  // a global array's initializer, and the end of a string
  bytes("arr", arr, 4);
  s = "ab\101";
  bytes("end", s, 4);
  return 0;
}
