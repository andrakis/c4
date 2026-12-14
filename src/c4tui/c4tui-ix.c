// c4tui on C4IX: the terminal half of c4tui.c for a C4IX program, built
// with -D TUI_C4IX (c4tui.c includes this in place of C4DOS's). The
// terminal is the console (the PC's screen and keyboard, and COM1), a
// desktop Terminal, or an ssh login's pty.
//
// Keys raw: the console and a Terminal are asked with ESC _ T r ESC \
// and given the line back with ESC _ T c ESC \, as top does (console.c:
// the kernel gives it back itself if the program dies); a pty's termios
// loses ICANON, ECHO and IEXTEN, and gets its own back at the end. Ctrl-C
// stays an interrupt either way. A frame is one write. Waiting for a key
// sleeps (uevwait), as top does, rather than spinning.
#include "c4ix_user.h"

int tui_rawhow;     // 1: ESC _ T r sent; 2: the pty's termios changed
int tui_ptyw[76];   // the pty's termios as it was (UTW_WORDS), then as it is made

int tui_emit (char *b) { write(STDOUT, b, tui_strlen(b)); return 0; }
void tui_out (char *s) { write(STDOUT, s, tui_strlen(s)); }

void tui_rawmode (int on) {
  char b[6];
  b[0] = 27; b[1] = '_'; b[2] = 'T'; b[3] = on ? 'r' : 'c'; b[4] = 27; b[5] = 92;
  write(STDOUT, b, 6);
}

void tui_kbd_open () {
  int i;
  tui_escwait = 25;             // 4 ms naps: 100 ms for a lone Esc
  tui_rawhow = 0;
  if (tui_noraw) return;
  if (uptykind(STDIN) == 1 && uptyattr(STDIN, 0, tui_ptyw) == 0) {
    i = 0;
    while (i < UTW_WORDS) { tui_ptyw[UTW_WORDS + i] = tui_ptyw[i]; ++i; }
    // Linux's bits, as libc's termios has them: ICANON 2, ECHO 8, IEXTEN
    // 0x8000; ICRNL 0x100 and IXON 0x400; VTIME 5, VMIN 6
    tui_ptyw[UTW_WORDS + UTW_LFLAG] = tui_ptyw[UTW_WORDS + UTW_LFLAG] & ~(2 | 8 | 32768);
    tui_ptyw[UTW_WORDS + UTW_IFLAG] = tui_ptyw[UTW_WORDS + UTW_IFLAG] & ~(256 | 1024);
    tui_ptyw[UTW_WORDS + UTW_CC + 5] = 0;
    tui_ptyw[UTW_WORDS + UTW_CC + 6] = 1;
    if (uptyattr(STDIN, 1, tui_ptyw + UTW_WORDS) == 0) tui_rawhow = 2;
    return;
  }
  tui_rawmode(1);
  tui_rawhow = 1;
}

void tui_kbd_close () {
  if (tui_rawhow == 1) tui_rawmode(0);
  if (tui_rawhow == 2) uptyattr(STDIN, 1, tui_ptyw);
  tui_rawhow = 0;
}

// What has been typed into the ring, without waiting: as much as there is
// room for at once (the console's uavail says 1 however many came, and an
// arrow's ESC [ B read a byte at a time could be taken for Esc)
int tui_poll () {
  char b[64]; int n, i, room;
  n = uavail(STDIN);
  if (n < 0) { tui_eof = 1; return 0; }
  if (n == 0) return 0;
  room = TUI_RING - (tui_rt - tui_rh);
  if (room > 64) room = 64;
  if (room <= 0) return 0;
  n = uread(STDIN, b, room);
  if (n <= 0) { tui_eof = 1; return 0; }
  i = 0;
  while (i < n) { *(char *)(tui_rb + (tui_rt % TUI_RING)) = b[i]; ++tui_rt; ++i; }
  return n;
}

void tui_nap () { umsleep(4); }

// Nothing typed: sleep until something comes down the pipe (a Terminal's,
// an ssh login's) or 50 ms pass (the console's keys are looked at then)
void tui_idle () { uevwait(50, 0, 1); }

// The terminal's size, rows << 16 | columns, as TIOCGWINSZ says it (a
// Terminal's, a pty's), or 0 where nobody says (the console: 80x25)
int tui_termsize () {
  struct winsize w;
  if (uioctl(STDOUT, TIOCGWINSZ, &w) == 0 || uioctl(STDIN, TIOCGWINSZ, &w) == 0)
    if (w.ws_row > 0 && w.ws_col > 0) return w.ws_row * 65536 + w.ws_col;
  return 0;
}
