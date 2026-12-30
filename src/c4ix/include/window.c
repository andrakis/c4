// window.c -- window.h's functions (window.h says how to use them).
// Included by window.h, or built into C4IX's shared libc4ix.
//
// Two ways to a window. Where the desktop has app windows (wkapp.h), a
// program's window is one of those: its frames are surfaces the desktop
// borrows once and draws from where they lie, its events records on pipes
// of its own (plan-native-windows N3). Elsewhere -- an older desktop, a
// program run with WIN_CANVAS=1 in its environment -- it is the Terminal's
// canvas, escape sequences on stdout and stdin, as it always was. The
// calls are the same either way. Written in c4cc's subset (no arrays, no
// structs, no preprocessor), with the system call gate alone.

#include "window.h"

char *win_out;   // commands waiting to go out
int   win_olen;
char *win_in;    // event bytes read but not yet parsed
int   win_ilen;

// ---- the app window's side (wkapp.h's records) -------------------------------------
int   win_app;            // 1: an app window; 0: the canvas
int   win_afin, win_afout, win_awin, win_anext, win_aflags;
char *win_ab;             // records to send
int   win_alen, win_arec;
char *win_ar;             // records read, not yet whole
int   win_arlen;
int  *win_dl;             // the drawing ops since the last present, as records' words
int   win_dln, win_dlhad;
long *win_sp;             // the surfaces lent: pixels, w, h, pitch, palette (5 words each, 4 of them)
int   win_snext, win_sid, win_fbset;
int  *win_ev;             // a record's numbers (8)
long *win_st;             // SYS_FSTAT's answer

// The C4IX system call gate (c4ix_user.h's SYS_* numbers).
long win_sys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }

void win_aflush() {
    int k, r;
    k = 0;
    while (k < win_alen) {
        r = win_sys(200, win_afout, (long)(win_ab + k), win_alen - k);       // SYS_WRITE
        if (r <= 0) break;
        k = k + r;
    }
    win_alen = 0;
}

void win_flush() {
    if (win_olen > 0) win_sys(200, 1, (long)win_out, win_olen);      // SYS_WRITE to stdout
    win_olen = 0;
    if (win_app) win_aflush();
}

void win_ch(int c) {
    if (win_olen >= WIN_OUTCAP) win_flush();
    win_out[win_olen] = c;
    win_olen = win_olen + 1;
}

void win_str(char *s) { while (*s) { win_ch(*s); s = s + 1; } }

void win_num(long v) {
    if (v < 0) { win_ch('-'); v = 0 - v; }
    if (v >= 10) win_num(v / 10);
    win_ch('0' + v % 10);
}

void win_begin(int op) { win_ch(27); win_ch('_'); win_ch('G'); win_ch(op); }
void win_end() { win_ch(27); win_ch('\\'); }
void win_arg(long v, int more) { win_num(v); if (more) win_ch(','); }

// a 4-byte little-endian word, the same in either word size (wkapp.h)
void win_p32(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
int win_g32(char *p) {
    int v;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    // 2^31, in decimal: c4's int, the word, in c4lc (14.44) and c4cc alike,
    // which reads this file inside C4IX and has no L
    if (sizeof(int) == 8) { if (v & 2147483648) v = v - 2147483648 - 2147483648; }
    return v;
}
int win_hi(long a) { if (sizeof(long) == 8) return (a >> 16) >> 16; return 0; }

// a record: its kind, then words, then text and its 0 to a whole word
void win_rbegin(int op) {
    if (win_alen + 8192 > 16384) win_aflush();
    win_arec = win_alen;
    win_alen = win_alen + 8;
    win_p32(win_ab + win_arec + 4, op);
}
void win_rw(int v) { win_p32(win_ab + win_alen, v); win_alen = win_alen + 4; }
void win_rstr(char *s) {
    int n;
    n = 0;
    while (s[n] && n < 4000) { win_ab[win_alen] = s[n]; win_alen = win_alen + 1; n = n + 1; }
    win_ab[win_alen] = 0; win_alen = win_alen + 1;
    while ((win_alen - win_arec) & 3) { win_ab[win_alen] = 0; win_alen = win_alen + 1; }
}
void win_rend() { win_p32(win_ab + win_arec, win_alen - win_arec); }

// a pipe? SYS_FSTAT's ST_MODE (word 6): a pipe is S_IFIFO|0666
int win_fifo(int fd) {
    if (win_sys(236, fd, (long)win_st, 8) < 0) return 0;
    return win_st[6] == 4534;
}

// 1 when stdin and stdout are both pipes, as a window of the desktop's
// gives them: a Terminal, or one the desktop opened for the program alone.
// SYS_FSTAT's ST_MODE (c4ix_user.h): a pipe is S_IFIFO|0666, the console
// S_IFCHR|0666.
int win_here() {
    long *st; int k, r;
    st = (long *)malloc(8 * sizeof(long));
    if (!st) return 0;
    r = 1; k = 0;
    while (k < 2) {
        if (win_sys(236, k, (long)st, 8) < 0 || st[6] != 4534) r = 0;
        k = k + 1;
    }
    free((char *)st);
    return r;
}

// WIN_CANVAS=1 in the environment (SYS_ENVIRON): the Terminal's canvas, as before
int win_want_canvas() {
    long *e; int k, j;
    char *s, *t;
    e = (long *)win_sys(239, 0, 0, 0);
    if (!e) return 0;
    t = "WIN_CANVAS=1";
    k = 0;
    while (e[k]) {
        s = (char *)e[k];
        j = 0;
        while (t[j] && s[j] == t[j]) j = j + 1;
        if (!t[j] && !s[j]) return 1;
        k = k + 1;
    }
    return 0;
}

// Ask the desktop for a connection, as wkapp.c does: ESC _ G A pid,in,out
// ESC \ on stdout, two descriptors held open on /dev/null meanwhile for it to
// give the pipes as; then its welcome, and our hello. 1 if it answered.
int win_aconnect() {
    int k, n;
    if (!win_fifo(1) || win_want_canvas()) return 0;
    win_ab = (char *)malloc(16384 + 64);
    win_ar = (char *)malloc(32768 + 64);
    win_dl = (int *)malloc(6000 * sizeof(int));
    win_sp = (long *)malloc(20 * sizeof(long));
    win_ev = (int *)malloc(8 * sizeof(int));
    if (!win_ab || !win_ar || !win_dl || !win_sp || !win_ev) return 0;
    win_afin = win_sys(202, (long)"/dev/null", 0, 0);                  // SYS_OPEN
    win_afout = win_sys(202, (long)"/dev/null", 0, 0);
    if (win_afin < 0 || win_afout < 0) return 0;
    win_begin('A'); win_arg(win_sys(209, 0, 0, 0), 1); win_arg(win_afin, 1); win_arg(win_afout, 0); win_end();   // SYS_GETPID
    win_flush();
    k = 0;
    while (!(win_fifo(win_afin) && win_fifo(win_afout)) && k < 150) { win_sys(220, 20, 0, 0); k = k + 1; }
    if (k >= 150) { win_sys(203, win_afin, 0, 0); win_sys(203, win_afout, 0, 0); return 0; }   // nobody answers: the canvas
    win_arlen = 0;
    k = 0;
    while (k < 250 && !(win_arlen >= 8 && win_arlen >= win_g32(win_ar))) {
        n = win_sys(221, win_afin, 0, 0);
        if (n > 0) { n = win_sys(201, win_afin, (long)(win_ar + win_arlen), n < 1024 ? n : 1024); if (n > 0) win_arlen = win_arlen + n; }
        else win_sys(220, 20, 0, 0);
        k = k + 1;
    }
    if (win_arlen < 8 || win_g32(win_ar + 4) != 101) return 0;        // WE_WELCOME
    n = win_g32(win_ar);
    k = 0;
    while (n + k < win_arlen) { win_ar[k] = win_ar[n + k]; k = k + 1; }
    win_arlen = k;
    win_app = 1;
    // WA_HELLO: our word, and our int where it is narrower (LP64: a palette is ints)
    win_rbegin(1); win_rw(1); win_rw(sizeof(long) * 8); win_rw(sizeof(int) < sizeof(long) ? sizeof(int) * 8 : 0); win_rend();
    win_rbegin(5); win_rw(15); win_rend();                                       // WA_EVENTS: as window.h's
    return 1;
}

// Become a canvas, titled. 1 on success.
//
// With app windows, a window of its own: from a Terminal the Terminal stays
// a terminal. Otherwise the canvas: with an input that has ended, the
// program is a job a Terminal's shell ran in the background (sh.c gives one
// no input, as POSIX's shell does), and that Terminal's canvas is its
// foreground job's: it asks for a window of its own instead (op O, with its
// task id), and the desktop gives it that window's pipes as its stdin and
// stdout (term.c, term_adopt). It waits up to 10 seconds for them; with
// none, 0.
int win_open(char *title) {
    int k;
    if (!win_out) {
        win_out = (char *)malloc(WIN_OUTCAP + 16);
        win_in = (char *)malloc(WIN_INCAP + 16);
        win_st = (long *)malloc(8 * sizeof(long));
        if (!win_out || !win_in || !win_st) return 0;
    }
    win_olen = 0; win_ilen = 0;
    if (win_app || win_aconnect()) {
        win_anext = win_anext + 1;
        win_awin = win_anext;
        win_aflags = 0; win_snext = 0; win_sid = 0 - 1; win_fbset = 0; win_dln = 0; win_dlhad = 0;
        win_rbegin(2); win_rw(win_awin); win_rw(WIN_W); win_rw(WIN_H); win_rw(0); win_rw(0); win_rstr(title); win_rend();   // WA_OPEN
        win_aflush();
        return 1;
    }
    // a program in a window draws too: CPU 0, unless it was pinned (sched_softpin).
    // SYS_DISPLAY, DISP_PIN, by the gate here: c4cc builds this file into a program
    // with no libc4ix.
    win_sys(240, 4, 0, 0);
    if (win_sys(221, 0, 0, 0) < 0) {                                  // SYS_AVAIL: stdin has ended
        win_begin('O'); win_num(win_sys(209, 0, 0, 0)); win_ch(';');   // SYS_GETPID
        win_str(title); win_end();
        win_flush();
        k = 0;
        while (win_sys(221, 0, 0, 0) < 0) {
            if (k >= 500) return 0;
            win_sleep(20);
            k = k + 1;
        }
    }
    win_begin('o'); win_ch(';'); win_str(title); win_end();
    win_flush();
    return 1;
}

// Back to a terminal (the window closed). A program that ends without this is fine too.
void win_close() {
    if (win_app) { win_rbegin(3); win_rw(win_awin); win_rend(); win_aflush(); win_awin = 0; return; }
    win_begin('q'); win_end(); win_flush();
}

// a drawing op of the frame being made: as a record's words [len, op, numbers...]
void win_dop(int op, int n, int a, int b, int c, int d, int e) {
    if (win_dln + 2 + n > 5000) return;
    win_dl[win_dln] = 2 + n; win_dl[win_dln + 1] = op;
    if (n > 0) win_dl[win_dln + 2] = a;
    if (n > 1) win_dl[win_dln + 3] = b;
    if (n > 2) win_dl[win_dln + 4] = c;
    if (n > 3) win_dl[win_dln + 5] = d;
    if (n > 4) win_dl[win_dln + 6] = e;
    win_dln = win_dln + 2 + n;
}

void win_clear(int rgb) {
    if (win_app) { win_dop('c', 1, rgb, 0, 0, 0, 0); return; }
    win_begin('c'); win_arg(rgb, 0); win_end();
}
void win_rect(int x, int y, int w, int h, int rgb) {
    if (win_app) { win_dop('r', 5, x, y, w, h, rgb); return; }
    win_begin('r'); win_arg(x, 1); win_arg(y, 1); win_arg(w, 1); win_arg(h, 1); win_arg(rgb, 0); win_end();
}
void win_frame(int x, int y, int w, int h, int rgb) {
    if (win_app) { win_dop('R', 5, x, y, w, h, rgb); return; }
    win_begin('R'); win_arg(x, 1); win_arg(y, 1); win_arg(w, 1); win_arg(h, 1); win_arg(rgb, 0); win_end();
}
void win_line(int x0, int y0, int x1, int y1, int rgb) {
    if (win_app) { win_dop('l', 5, x0, y0, x1, y1, rgb); return; }
    win_begin('l'); win_arg(x0, 1); win_arg(y0, 1); win_arg(x1, 1); win_arg(y1, 1); win_arg(rgb, 0); win_end();
}
void win_disc(int x, int y, int r, int rgb) {
    if (win_app) { win_dop('d', 4, x, y, r, rgb, 0); return; }
    win_begin('d'); win_arg(x, 1); win_arg(y, 1); win_arg(r, 1); win_arg(rgb, 0); win_end();
}
// size is the font's pixel height (11 is the desktop's own).
void win_text(int x, int y, int rgb, int size, char *s) {
    int n, k, w;
    if (win_app) {
        n = 0;
        while (s[n] && n < 200) n = n + 1;
        if (win_dln + 7 + (n + 4) / 4 > 5000) return;
        // [len, 't', x, y, rgb, size, n, the bytes four to a word, little-endian]
        win_dl[win_dln] = 7 + (n + 3) / 4; win_dl[win_dln + 1] = 't';
        win_dl[win_dln + 2] = x; win_dl[win_dln + 3] = y; win_dl[win_dln + 4] = rgb; win_dl[win_dln + 5] = size;
        win_dl[win_dln + 6] = n;
        k = 0;
        while (k < n) {
            if (!(k & 3)) win_dl[win_dln + 7 + k / 4] = 0;
            w = win_dl[win_dln + 7 + k / 4];
            win_dl[win_dln + 7 + k / 4] = w | ((s[k] & 255) << ((k & 3) * 8));
            k = k + 1;
        }
        win_dln = win_dln + 7 + (n + 3) / 4;
        return;
    }
    win_begin('t'); win_arg(x, 1); win_arg(y, 1); win_arg(rgb, 1); win_arg(size, 0);
    win_ch(';'); win_str(s); win_end();
}

// Show what was drawn since the last present, all at once: a framebuffer
// (win_fb) presented, scaled to the window, with the ops over it; or the ops
// alone (WA_DRAW).
void win_present() {
    int k;
    if (win_app) {
        if (win_dln || win_dlhad) {
            win_rbegin(19); win_rw(win_awin);                                     // WA_DRAW
            k = 0;
            while (k < win_dln) { win_rw(win_dl[k]); k = k + 1; }
            win_rend();
            win_dlhad = win_dln != 0;
        }
        if (win_fbset) { win_rbegin(7); win_rw(win_awin); win_rw(win_sid); win_rw(1); win_rw(0); win_rend(); }   // WA_PRESENT, scaled
        win_dln = 0; win_fbset = 0;
        win_aflush();
        return;
    }
    win_begin('p'); win_end(); win_flush();
}

// An 8-bit frame: w x h bytes at pixels, pitch bytes a row, through the
// 256 colours (0x00RRGGBB) at pal, scaled to fill the canvas; present to
// show it. The window reads them when it draws, and then sends WIN_FRAME:
// draw the next frame into them only after that, or into other memory.
// The menu bar of a window of the program's own (window.h): menu n, and an
// item of it. Sent with the next frame.
void win_menu(int n, char *title) {
    if (win_app) { win_rbegin(8); win_rw(win_awin); win_rw(n); win_rstr(title); win_rend(); return; }
    win_begin('M'); win_num(n); win_ch(';'); win_str(title); win_end();
}
void win_item(int n, char *label) {
    if (win_app) {
        win_rbegin(9); win_rw(win_awin); win_rw(n);
        if (label[0] == '*') { win_rw(1); win_rstr(label + 1); } else { win_rw(0); win_rstr(label); }
        win_rend();
        return;
    }
    win_begin('I'); win_num(n); win_ch(';'); win_str(label); win_end();
}
// the canvas follows the window's size: WIN_SIZE tells each new one
void win_resizable() {
    if (win_app) { win_aflags = 1; win_rbegin(20); win_rw(win_awin); win_rw(1); win_rend(); win_aflush(); return; }   // WA_FLAGS
    win_begin('z'); win_num(1); win_end(); win_flush();
}
// the mouse locked to the canvas at a click, its motion as WIN_REL (on 0: not)
void win_lock(int on) {
    if (win_app) { win_rbegin(13); win_rw(win_awin); win_rw(on != 0); win_rend(); win_aflush(); return; }
    win_begin('L'); win_num(on != 0); win_end(); win_flush();
}

void win_fb(char *pixels, int w, int h, int pitch, int *pal) {
    int k, s;
    if (win_app) {
        // the surface for this memory: lent once, the first time it is seen
        s = 0 - 1;
        k = 0;
        while (k < win_snext) {
            if (win_sp[5 * k] == (long)pixels && win_sp[5 * k + 1] == w && win_sp[5 * k + 2] == h &&
                win_sp[5 * k + 3] == pitch && win_sp[5 * k + 4] == (long)pal) s = k;
            k = k + 1;
        }
        if (s < 0) {
            if (win_snext < 4) { s = win_snext; win_snext = win_snext + 1; }
            else s = (win_sid + 1) & 3;
            win_sp[5 * s] = (long)pixels; win_sp[5 * s + 1] = w; win_sp[5 * s + 2] = h;
            win_sp[5 * s + 3] = pitch; win_sp[5 * s + 4] = (long)pal;
            win_rbegin(6); win_rw(win_awin); win_rw(s); win_rw((int)pixels); win_rw(win_hi((long)pixels));   // WA_SURFACE
            win_rw(w); win_rw(h); win_rw(pitch); win_rw(8); win_rw((int)pal); win_rw(win_hi((long)pal)); win_rend();
        }
        win_sid = s;
        win_fbset = 1;
        return;
    }
    win_begin('f'); win_arg((long)pixels, 1); win_arg(w, 1); win_arg(h, 1);
    win_arg(pitch, 1); win_arg((long)pal, 1);
    win_arg(sizeof(int), 0);             // the palette's words (plan-compat32: a 32-bit program's are 4)
    win_end();
}

// Sleep, letting the rest of the machine run.
void win_sleep(int ms) { win_sys(220, ms, 0, 0); }                  // SYS_SLEEP

// The next event from the app window's records, as window.h's: WIN_NONE
// for none yet, -1 when the window or the desktop has gone.
int win_apoll(int *ev) {
    int n, kind, k, nw;
    while (1) {
        if (win_arlen < 8 || win_arlen < win_g32(win_ar)) {
            n = win_sys(221, win_afin, 0, 0);
            if (n < 0 && win_arlen < 8) return 0 - 1;
            if (n > 32768 - win_arlen) n = 32768 - win_arlen;
            if (n > 0) { n = win_sys(201, win_afin, (long)(win_ar + win_arlen), n); if (n > 0) win_arlen = win_arlen + n; }
        }
        if (win_arlen < 8) return WIN_NONE;
        n = win_g32(win_ar);
        if (n < 8 || n > 16384 || (n & 3)) { win_arlen = 0; return WIN_NONE; }
        if (win_arlen < n) return WIN_NONE;
        kind = win_g32(win_ar + 4);
        nw = (n - 8) / 4;
        k = 0;
        while (k < 8) { if (k < nw) win_ev[k] = win_g32(win_ar + 8 + 4 * k); else win_ev[k] = 0; k = k + 1; }
        k = 0;
        while (n + k < win_arlen) { win_ar[k] = win_ar[n + k]; k = k + 1; }
        win_arlen = k;
        if (win_ev[0] != win_awin) continue;                          // another window of this program's
        if (kind == 112) return 0 - 1;                                // WE_GONE: the window closed
        if (kind == 103) {                                            // WE_MOUSE: kind, x, y, button, buttons
            ev[0] = win_ev[2]; ev[1] = win_ev[3];
            if (win_ev[1] == 3) { ev[2] = win_ev[5]; return WIN_MOVE; }
            ev[2] = win_ev[4];
            if (win_ev[1] == 1) return WIN_DOWN;
            if (win_ev[1] == 2) return WIN_UP;
            continue;
        }
        // Ctrl-C ends the program (SIGINT), as it did in the Terminal's
        // canvas and in a window of the program's own (term.c): the key is
        // not the program's
        if (kind == 105 && win_ev[1] && (win_ev[4] & WIN_CTRL) && (win_ev[2] == 'C' || win_ev[3] == 'c' || win_ev[3] == 'C' || win_ev[3] == 3)) {
            win_sys(219, win_sys(209, 0, 0, 0), 2, 0);                // SYS_KILL, SYS_GETPID, SIGINT
            continue;
        }
        if (kind == 105) { ev[0] = win_ev[2]; ev[1] = win_ev[3]; ev[2] = win_ev[4]; if (win_ev[1]) return WIN_KEY; return WIN_KEYUP; }
        if (kind == 102) { ev[0] = win_ev[1]; ev[1] = win_ev[2]; ev[2] = 0; return WIN_SIZE; }
        if (kind == 108) { ev[0] = 0; ev[1] = 0; ev[2] = 0; return WIN_FRAME; }
        if (kind == 109) { ev[0] = win_ev[1]; ev[1] = win_ev[2]; ev[2] = 0; return WIN_MENU; }
        if (kind == 110) { ev[0] = win_ev[1]; ev[1] = win_ev[2]; ev[2] = win_ev[3]; return WIN_REL; }
    }
}

// The next event, or WIN_NONE; never waits. ev[0..2] get its numbers:
// x, y and the button for the mouse (dx, dy and the buttons for WIN_REL);
// keycode, character and modifiers for a key. -1 when stdin has ended (the window was closed).
int win_poll(int *ev) {
    int n, i, j, k, kind, v, neg;
    if (win_app) { if (win_alen) win_aflush(); if (!win_awin) return 0 - 1; return win_apoll(ev); }
    // take what has arrived
    n = win_sys(221, 0, 0, 0);                                        // SYS_AVAIL on stdin
    if (n < 0 && win_ilen == 0) return 0 - 1;
    if (n > WIN_INCAP - win_ilen) n = WIN_INCAP - win_ilen;
    if (n > 0) {
        n = win_sys(201, 0, (long)(win_in + win_ilen), n);            // SYS_READ
        if (n > 0) win_ilen = win_ilen + n;
    }
    // one whole line, if there is one
    i = 0;
    while (i < win_ilen && win_in[i] != 10) i = i + 1;
    if (i >= win_ilen) {
        if (win_ilen >= WIN_INCAP) win_ilen = 0;    // garbage without an end: drop it
        return WIN_NONE;
    }
    kind = WIN_NONE;
    if (i >= 3 && win_in[0] == 27 && win_in[1] == 'E') {
        k = win_in[2];
        if (k == 'd') kind = WIN_DOWN;
        else if (k == 'u') kind = WIN_UP;
        else if (k == 'm') kind = WIN_MOVE;
        else if (k == 'k') kind = WIN_KEY;
        else if (k == 's') kind = WIN_SIZE;
        else if (k == 'K') kind = WIN_KEYUP;
        else if (k == 'f') kind = WIN_FRAME;
        else if (k == 'c') kind = WIN_MENU;
        else if (k == 'r') kind = WIN_REL;
        j = 3; k = 0;
        while (k < 3) {
            v = 0; neg = 0;
            if (j < i && win_in[j] == '-') { neg = 1; j = j + 1; }
            while (j < i && win_in[j] >= '0' && win_in[j] <= '9') { v = v * 10 + (win_in[j] - '0'); j = j + 1; }
            if (neg) v = 0 - v;
            ev[k] = v;
            k = k + 1;
            if (j < i && win_in[j] == ',') j = j + 1;
        }
    }
    // drop the line
    i = i + 1;
    j = 0;
    while (i < win_ilen) { win_in[j] = win_in[i]; i = i + 1; j = j + 1; }
    win_ilen = j;
    return kind;
}
