/* test-logclean.c -- a machine's console as a log to read (src/c4ix/include/
 * logclean.h: Machines' Log tab and hvweb's /api/log; make test-logclean, gcc
 * only), on bytes as programs write them: tdoom's screen (2026-12-27, its
 * colours and cursor moves were the Log's text), a shell's colours, a
 * progress line, backspaces, UTF-8, a window title, a cut-off sequence. */
#include <stdio.h>
#include <string.h>
#include "logclean.h"

static int fails;
static void check(const char *what, const char *in, const char *want) {
  static char b[4096];
  int n;
  strcpy(b, in);
  n = logclean(b);
  int good = !strcmp(b, want) && n == (int)strlen(want);
  printf("  %s  %s\n", good ? "ok  " : "FAIL", what);
  if (!good) {
    printf("        got  [");
    for (int k = 0; b[k]; k++) { unsigned c = (unsigned char)b[k]; if (c >= 32 && c < 127) putchar(c); else printf("\\x%02x", c); }
    printf("]\n        want [%s]\n", want);
    fails = 1;
  }
}
int main(void) {
  char full[160];
  /* (the line takes the room the program's drawing leaves: a real one's is
   * kilobytes, so these draw a little more than its length) */
  snprintf(full, sizeof full, "%s", LC_FULL);
  printf("test-logclean:\n");
  {
    char want[400];
    snprintf(want, sizeof want, "c4ix-sh$ tdoom\n%s\nc4ix-sh$ ", full);
    check("tdoom: its screen (alternate screen, colours, half blocks, cursor moves) one line; the shell before and after kept",
          "c4ix-sh$ tdoom\n\033[?1049h\033[?25l\033[H\033[38;5;235m\033[48;5;234m\xe2\x96\x80\xe2\x96\x84\033[1C\xe2\x96\x80"
          "\033[2;1H\033[38;5;16m\xe2\x96\x84\xe2\x96\x84 DOOM\r\n\033[0m\033[?25h\033[?1049lc4ix-sh$ ", want);
  }
  {
    char want[400];
    snprintf(want, sizeof want, "ok\n%s\n", full);
    check("a program that hid the cursor and drew, then showed it again: one line too",
          "ok\n\033[?25l\033[5;5Hxxxxxxxxxxxxxxxxxxxx\033[6;5Hyyyyyyyyyyyyyyyyyyyy\033[7;5Hzzzzzzzzzzzzzzzzzzzz\033[?25h", want);
    snprintf(want, sizeof want, "x\n%s\n", full);
    check("a program still on its own screen at the ring's end: said so",
          "x\n\033[?1049h\033[H\033[2J\033[1;1Hjunk junk junk junk junk\033[2;1Hjunk junk junk junk junk", want);
  }
  check("a shell's colours: gone, the words kept", "\033[1;31merror\033[0m: no such file\n", "error: no such file\n");
  check("CR alone: a progress line's last state", "copying 10%\rcopying 20%\rcopying 100%\ndone\n", "copying 100%\ndone\n");
  check("CR LF: a line's end as LF", "one\r\ntwo\r\n", "one\ntwo\n");
  check("backspace takes a character back", "ab\bc\n", "ac\n");
  check("UTF-8: Latin-1's letters as Latin-1, box lines - and |, a block #, the rest ?",
        "caf\xc3\xa9 \xe2\x94\x80\xe2\x94\x82\xe2\x94\x8c \xe2\x96\x84 \xe2\x82\xac\n", "caf\xe9 -|+ # ?\n");
  check("a byte that is not UTF-8: ?", "a\xff" "b\x80" "c\n", "a?b?c\n");
  check("a window's title (OSC, BEL)", "\033]0;c4ix: ~\007hello\n", "hello\n");
  check("OSC ended by ESC \\", "\033]2;t\033\\hi\n", "hi\n");
  check("a character set's ESC ( B", "\033(Bok\033)0\n", "ok\n");
  check("other control bytes go; a tab stays", "a\x01\x07" "b\tc\x7f\n", "ab\tc\n");
  check("a sequence cut off by the ring's end: dropped", "abc\033[3", "abc");
  check("ESC at the very end: dropped", "abc\033", "abc");
  check("plain text as it was", "C4IX 1.1.0 booting\nc4ix-sh$ ls\nbin etc\n", "C4IX 1.1.0 booting\nc4ix-sh$ ls\nbin etc\n");
  check("a clear (CSI H, CSI 2J) is not a full-screen program: what follows kept", "\033[H\033[2Jc4ix-sh$ echo hi\nhi\n", "c4ix-sh$ echo hi\nhi\n");
  printf("test-logclean: %s\n", fails ? "FAILED" : "passed");
  return fails;
}
