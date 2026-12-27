// termin.h -- a terminal's input as a game wants it: keys pressed and let
// go, the mouse (helios ~/gate/plans/plan-termgame.md, section 3). Plain C,
// for gcc and c4lc.
//
// Keys are browser keyCodes (65-90 letters, 48-57 digits, 37-40 the arrows,
// 13 Enter, 27 Esc, 32 Space, 16 Shift, 17 Ctrl, 18 Alt, 112-123 F1-F12,
// ...), as the games' platform layers take them. Where the terminal says
// when a key is let go (the kitty keyboard protocol's event types, Windows
// Terminal's win32-input-mode) that is what is reported; from any other
// terminal a held key is told from its auto-repeat, guessed (termin.c).

#ifndef TERMIN_H
#define TERMIN_H

enum {
    TI_NONE = 0,
    TI_KEY = 1,         // code, down (1 pressed, 0 let go)
    TI_MOUSE = 2,       // x, y (columns and rows from 1, or pixels after 1016), button 0-2 or -1 (a move), down; wheel -1 up, 1 down
    TI_KITTY = 3,       // the terminal answered CSI ? u: flags in code
    TI_DA = 4,          // the primary device attributes came (every terminal sends them: the questions are answered)
    TI_MODE = 5         // a DECRQM answer: mode in code, state in down (1 set, 2 reset, 0 not known)
};

struct ti_ev {
    int type, code, down, x, y, button, wheel;
};

// From nothing; TAPMS, how long a key's lone byte holds it (0: 60 ms).
void termin_init(int tapms);
// Bytes as read from the terminal, at the machine's millisecond MS.
void termin_feed(unsigned char *b, int n, int ms);
// The next event by MS (the guessed releases come due as the time passes):
// its type, TI_NONE when there is none.
int  termin_next(struct ti_ev *e, int ms);
// How a key's lone byte holds it, for this code only (turning wants less
// than walking).
void termin_tap(int code, int ms);
// What the guesser has learned: the repeat delay and interval, in ms.
int  termin_delay(void);
int  termin_rate(void);
// 1 if any key was reported exactly (kitty or win32-input): then no guess
int  termin_exact(void);

#endif
