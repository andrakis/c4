// wkapp.c -- wkapp.h's functions (wkapp.h says how to use them).
// Included by wkapp.h, or built into C4IX's shared libc4ix. System calls
// through the gate alone (window.c's way), so C4IX's libc programs, which
// have no libc4ix, may use it as well.

#include "wkapp.h"

int  wa_fin = -1, wa_fout = -1;     // the desktop's records come on fin; ours go on fout
int  wa_caps, wa_gone, wa_nextwin, wa_sw, wa_sh;
char *wa_out;                       // records waiting to go
int  wa_olen, wa_rec;               // ... and where the one being made starts
char *wa_in;                        // bytes read, not yet a whole record
int  wa_ilen;

int wa_sys(int num, long a, long b, long c) { return __c4_opcode(c, b, a, num); }

// a 4-byte little-endian word, the same in either word size
void wa_put32(char *p, int v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
int wa_get32(char *p) {
    int v;
    v = (p[0] & 255) | ((p[1] & 255) << 8) | ((p[2] & 255) << 16) | ((p[3] & 255) << 24);
    // 2^31, in decimal: c4's int, the word, in c4lc (14.44) and c4cc alike,
    // which reads this file inside C4IX and has no L
    if (sizeof(int) == 8 && (v & 2147483648)) v = v - 2147483648 - 2147483648;
    return v;
}
// an address's halves
int wa_lo(char *p) { return (int)(long)p; }
int wa_hi(char *p) { if (sizeof(long) == 8) return ((long)p >> 16) >> 16; return 0; }

void wkapp_flush() {
    int k, r;
    k = 0;
    while (k < wa_olen && wa_fout >= 0) {
        r = wa_sys(200, wa_fout, (long)(wa_out + k), wa_olen - k);       // SYS_WRITE
        if (r <= 0) { wa_gone = 1; break; }
        k = k + r;
    }
    wa_olen = 0;
}

void wa_begin(int op) {
    if (wa_olen + WKAPP_REC_MAX > 2 * WKAPP_REC_MAX) wkapp_flush();
    wa_rec = wa_olen;
    wa_olen = wa_olen + 8;
    wa_put32(wa_out + wa_rec + 4, op);
}
void wa_w(int v) {
    if (wa_olen - wa_rec + 4 > WKAPP_REC_MAX) return;
    wa_put32(wa_out + wa_olen, v);
    wa_olen = wa_olen + 4;
}
// text, its 0, and the zeros to a whole word
void wa_str(char *s, int n) {
    int k, room;
    if (!s) s = "";
    if (n < 0) { n = 0; while (s[n]) ++n; }
    room = WKAPP_REC_MAX - (wa_olen - wa_rec) - 4;
    if (n > room) n = room;
    if (n < 0) n = 0;
    k = 0;
    while (k < n) { wa_out[wa_olen + k] = s[k]; ++k; }
    wa_olen = wa_olen + n;
    wa_out[wa_olen] = 0; ++wa_olen;
    while ((wa_olen - wa_rec) & 3) { wa_out[wa_olen] = 0; ++wa_olen; }
}
void wa_end() { wa_put32(wa_out + wa_rec, wa_olen - wa_rec); }

void wa_num(int v) {
    char d[16];
    int k;
    k = 0;
    if (v < 0) { wa_out[wa_olen] = '-'; ++wa_olen; v = 0 - v; }
    while (1) { d[k] = '0' + v % 10; ++k; v = v / 10; if (!v) break; }
    while (k > 0) { --k; wa_out[wa_olen] = d[k]; ++wa_olen; }
}

int wa_isfifo(int fd) {
    long st[8];
    if (wa_sys(236, fd, (long)st, 8) < 0) return 0;     // SYS_FSTAT: ST_MODE in word 6
    return st[6] == 4534;                               // S_IFIFO | 0666
}

int wa_read() {
    int n;
    n = wa_sys(221, wa_fin, 0, 0);                       // SYS_AVAIL
    if (n < 0 && wa_ilen < 8) { wa_gone = 1; return 0 - 1; }
    if (n > 2 * WKAPP_REC_MAX - wa_ilen) n = 2 * WKAPP_REC_MAX - wa_ilen;
    if (n > 0) {
        n = wa_sys(201, wa_fin, (long)(wa_in + wa_ilen), n);   // SYS_READ
        if (n > 0) wa_ilen = wa_ilen + n;
    }
    return 0;
}

// The connection: our stdout is a pipe of the desktop's (a Terminal's, or a
// window of the program's own): ask on it, ESC _ G A pid,in,out ESC \, for
// two pipes given to us as fds IN and OUT -- two descriptors held open on
// /dev/null meanwhile, so that they are ours to be given -- then the
// desktop's welcome, and our hello.
int wkapp_open() {
    int k, n, pid;
    if (wa_fin >= 0) return !wa_gone;
    if (!wa_isfifo(1)) return 0;
    if (!wa_out) {
        wa_out = (char *)malloc(2 * WKAPP_REC_MAX + 64);
        wa_in = (char *)malloc(2 * WKAPP_REC_MAX + 64);
        if (!wa_out || !wa_in) return 0;
    }
    wa_fin = wa_sys(202, (long)"/dev/null", 0, 0);       // SYS_OPEN
    wa_fout = wa_sys(202, (long)"/dev/null", 0, 0);
    if (wa_fin < 0 || wa_fout < 0) { if (wa_fin >= 0) wa_sys(203, wa_fin, 0, 0); wa_fin = -1; wa_fout = -1; return 0; }
    pid = wa_sys(209, 0, 0, 0);                         // SYS_GETPID
    wa_olen = 0;
    wa_out[0] = 27; wa_out[1] = '_'; wa_out[2] = 'G'; wa_out[3] = 'A'; wa_olen = 4;
    wa_num(pid); wa_out[wa_olen] = ','; ++wa_olen;
    wa_num(wa_fin); wa_out[wa_olen] = ','; ++wa_olen;
    wa_num(wa_fout);
    wa_out[wa_olen] = 27; wa_out[wa_olen + 1] = '\\'; wa_olen = wa_olen + 2;
    n = 0;
    k = 0;
    while (k < wa_olen) { n = wa_sys(200, 1, (long)(wa_out + k), wa_olen - k); if (n <= 0) break; k = k + n; }
    wa_olen = 0;
    // the pipes, then the welcome: 5 seconds at most
    k = 0;
    while (!(wa_isfifo(wa_fin) && wa_isfifo(wa_fout)) && k < 250) { wa_sys(220, 20, 0, 0); ++k; }   // SYS_SLEEP
    if (k >= 250) { wa_sys(203, wa_fin, 0, 0); wa_sys(203, wa_fout, 0, 0); wa_fin = -1; wa_fout = -1; return 0; }
    wa_ilen = 0;
    k = 0;
    while (k < 250) {
        if (wa_read() < 0) break;
        if (wa_ilen >= 24 && wa_get32(wa_in + 4) == WE_WELCOME) break;
        wa_sys(220, 20, 0, 0);
        ++k;
    }
    if (wa_ilen < 24 || wa_get32(wa_in + 4) != WE_WELCOME) { wa_gone = 1; return 0; }
    wa_caps = wa_get32(wa_in + 12);
    wa_sw = wa_get32(wa_in + 16); wa_sh = wa_get32(wa_in + 20);
    n = wa_get32(wa_in);
    k = 0;
    while (n + k < wa_ilen) { wa_in[k] = wa_in[n + k]; ++k; }
    wa_ilen = k;
    // its word, and its int where that is narrower (LP64: a palette is ints)
    wa_begin(WA_HELLO); wa_w(WKAPP_VERSION); wa_w(sizeof(long) * 8); wa_w(sizeof(int) < sizeof(long) ? sizeof(int) * 8 : 0); wa_end();
    wkapp_flush();
    return !wa_gone;
}

int wkapp_caps() { return wa_caps; }
void wkapp_screen(int *w, int *h) { *w = wa_sw; *h = wa_sh; }
int wkapp_fd() { return wa_fin; }

int wkapp_window(int w, int h, int flags, char *title) {
    if (wa_fin < 0 || wa_gone) return 0;
    wa_nextwin = wa_nextwin + 1;
    wa_begin(WA_OPEN); wa_w(wa_nextwin); wa_w(w); wa_w(h); wa_w(flags); wa_w(0); wa_str(title, 0 - 1); wa_end();
    wkapp_flush();
    return wa_nextwin;
}
void wkapp_close(int win) { wa_begin(WA_CLOSE); wa_w(win); wa_end(); wkapp_flush(); }
void wkapp_title(int win, char *title) { wa_begin(WA_TITLE); wa_w(win); wa_str(title, 0 - 1); wa_end(); }
void wkapp_events(int mask) { wa_begin(WA_EVENTS); wa_w(mask); wa_end(); }
void wkapp_surface(int win, int sid, char *pixels, int w, int h, int pitch, int fmt, int *pal) {
    wa_begin(WA_SURFACE); wa_w(win); wa_w(sid); wa_w(wa_lo(pixels)); wa_w(wa_hi(pixels));
    wa_w(w); wa_w(h); wa_w(pitch); wa_w(fmt); wa_w(wa_lo((char *)pal)); wa_w(wa_hi((char *)pal)); wa_end();
}
void wkapp_present(int win, int sid, int how, int n, int *rects) {
    int k;
    if (n < 0) n = 0;
    if (n > 256) n = 0;                                  // too many: all of it
    wa_begin(WA_PRESENT); wa_w(win); wa_w(sid); wa_w(how); wa_w(n);
    k = 0;
    while (k < 4 * n) { wa_w(rects[k]); ++k; }
    wa_end();
    wkapp_flush();
}
void wkapp_menu(int win, int menu, char *title) { wa_begin(WA_MENU); wa_w(win); wa_w(menu); wa_str(title, 0 - 1); wa_end(); }
void wkapp_item(int win, int menu, int flags, char *label) { wa_begin(WA_ITEM); wa_w(win); wa_w(menu); wa_w(flags); wa_str(label, 0 - 1); wa_end(); }
void wkapp_itemset(int win, int menu, int item, int flags) { wa_begin(WA_ITEMSET); wa_w(win); wa_w(menu); wa_w(item); wa_w(flags); wa_end(); }
void wkapp_popup(int win, int x, int y, char *items) { wa_begin(WA_POPUP); wa_w(win); wa_w(x); wa_w(y); wa_str(items, 0 - 1); wa_end(); wkapp_flush(); }
void wkapp_pointer(int win, int shape) { wa_begin(WA_POINTER); wa_w(win); wa_w(shape); wa_end(); }
void wkapp_lock(int win, int on) { wa_begin(WA_LOCK); wa_w(win); wa_w(on != 0); wa_end(); wkapp_flush(); }
void wkapp_full(int win, int on) { wa_begin(WA_FULL); wa_w(win); wa_w(on != 0); wa_end(); wkapp_flush(); }
void wkapp_size(int win, int w, int h) { wa_begin(WA_SIZE); wa_w(win); wa_w(w); wa_w(h); wa_end(); wkapp_flush(); }
void wkapp_raise(int win) { wa_begin(WA_RAISE); wa_w(win); wa_end(); wkapp_flush(); }
void wkapp_copy(char *text, int n) { wa_begin(WA_COPY); wa_str(text, n); wa_end(); wkapp_flush(); }
void wkapp_paste(int win) { wa_begin(WA_PASTE); wa_w(win); wa_end(); wkapp_flush(); }
void wkapp_draw(int win, int *ops, int n) {
    int k;
    wa_begin(WA_DRAW); wa_w(win);
    k = 0;
    while (k < n) { wa_w(ops[k]); ++k; }
    wa_end();
}

void wkapp_flags(int win, int flags) { wa_begin(WA_FLAGS); wa_w(win); wa_w(flags); wa_end(); wkapp_flush(); }
void wkapp_widget(int win, int id, int kind, int row, int flags, int value, int weight, char *text) {
    wa_begin(WA_WIDGET); wa_w(win); wa_w(id); wa_w(kind); wa_w(row); wa_w(flags); wa_w(value); wa_w(weight);
    wa_str(text, 0 - 1); wa_end();
}
void wkapp_dialog(int win, int id, int kind, int flags, char *text) {
    wa_begin(WA_DIALOG); wa_w(win); wa_w(id); wa_w(kind); wa_w(flags); wa_str(text, 0 - 1); wa_end(); wkapp_flush();
}
void wkapp_scroll(int win, int which, int total, int visible, int pos) {
    wa_begin(WA_SCROLL); wa_w(win); wa_w(which); wa_w(total); wa_w(visible); wa_w(pos); wa_end();
}

int wkapp_poll(int *ev, char *text, int max) {
    int n, kind, k, nw, t;
    if (wa_fin < 0) return 0 - 1;
    if (wa_ilen < 8 || wa_ilen < wa_get32(wa_in)) { if (wa_read() < 0) return 0 - 1; }
    if (wa_ilen < 8) return wa_gone ? 0 - 1 : 0;
    n = wa_get32(wa_in);
    if (n < 8 || n > WKAPP_REC_MAX || (n & 3)) { wa_ilen = 0; return 0; }   // nonsense: dropped
    if (wa_ilen < n) return 0;
    kind = wa_get32(wa_in + 4);
    // its numbers, as many as it has before any text (8 at most)
    nw = (n - 8) / 4;
    if (kind == WE_PASTE) nw = 1;
    if (kind == WE_WIDGET) nw = 4;
    if (kind == WE_DIALOG) nw = 3;
    if (nw > 8) nw = 8;
    k = 0;
    while (k < 8) { ev[k] = k < nw ? wa_get32(wa_in + 8 + 4 * k) : 0; ++k; }
    if (text && max > 0) {
        text[0] = 0;
        if (kind == WE_PASTE || kind == WE_WIDGET || kind == WE_DIALOG) {
            k = 8 + 4 * nw;
            t = 0;
            while (k + t < n && wa_in[k + t] && t < max - 1) { text[t] = wa_in[k + t]; ++t; }
            text[t] = 0;
        }
    }
    k = 0;
    while (n + k < wa_ilen) { wa_in[k] = wa_in[n + k]; ++k; }
    wa_ilen = k;
    return kind;
}

void wkapp_wait(int ms) {
    if (wa_ilen >= 8 && wa_ilen >= wa_get32(wa_in)) return;
    wa_sys(230, ms, 0, 1);                              // SYS_EVWAIT: the clock, or a pipe it reads
}
