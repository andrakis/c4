// termin.c -- a terminal's input as a game wants it (termin.h; helios
// ~/gate/plans/plan-termgame.md, section 3.1).
//
// Three kinds of key come in, and each is taken as what it is:
//
// - The kitty keyboard protocol's, after CSI > 11 u: CSI code ; mods : event
//   u (and CSI 1 ; mods : event A for the arrows, CSI n ; mods : event ~),
//   event 1 a press, 2 a repeat, 3 a release. Exact.
// - Windows Terminal's win32-input-mode, after CSI ? 9001 h: CSI Vk ; Sc ;
//   Uc ; Kd ; Cs ; Rc _, Vk Windows' virtual key (a browser's keyCode for
//   all a game uses) and Kd 1 down, 0 up. Exact.
// - Plain bytes and the VT100's sequences, which say nothing of a key let
//   go. A held key is told from the terminal's auto-repeat: its first byte
//   presses it for a tap's length (TAPMS); a byte of the same key at about
//   the repeat delay after it is its first repeat, and the key is held from
//   then while its repeats keep coming, at about the repeat interval. Both
//   are learned from the repeats seen (X's are 660 ms and 40 ms, Windows'
//   about 500 and 33). A key that stops repeating is let go -- unless a key
//   pressed after it is repeating, or may yet begin to (its repeat delay
//   not over): a terminal repeats only the last key pressed, so a walk held
//   while turning goes on until the turning stops too.
//
// The mouse comes as SGR reports, CSI < b ; x ; y M or m. A lone ESC is the
// Esc key once 50 ms pass with nothing after it.

#include "termin.h"

enum {
    QN = 128,           // events waiting
    PB = 256,           // bytes of a sequence not yet whole
    NA = 32,            // keys guessed down at once
    ESCMS = 50,         // a lone ESC waits this long
    FAST = 90,          // a byte this soon after the last of its key is a repeat
    EARLY = 80, LATE = 120,     // a first repeat: from the delay less EARLY to the delay and LATE
    WMIN = 180, WMAX = 1100     // ... before the delay is known
};
enum { UP = 0, TAP = 1, WAIT = 2, HELD = 3 };

static struct ti_ev q[QN];
static int qh, qt;
static unsigned char pb[PB];
static int np, esc_t;
static int st[256], t0[256], tl[256], tapend[256], sq[256], g1[256], tapms[256];
static int xd[256];             // exact keys down
static int act[NA], nact, seq;
static int dly, rate, exact, deftap;

static void push(int type, int code, int down, int x, int y, int button, int wheel) {
    struct ti_ev *e;
    if ((qt + 1) % QN == qh) return;
    e = q + qt;
    e->type = type; e->code = code; e->down = down; e->x = x; e->y = y; e->button = button; e->wheel = wheel;
    qt = (qt + 1) % QN;
}
static void key(int code, int down) { push(TI_KEY, code, down, 0, 0, 0, 0); }

void termin_init(int t) {
    int i;
    qh = qt = np = nact = seq = 0;
    dly = 0; rate = 0; exact = 0;
    deftap = t > 0 ? t : 60;
    i = 0;
    while (i < 256) { st[i] = UP; xd[i] = 0; tapms[i] = deftap; ++i; }
}
void termin_tap(int code, int ms) { if (code >= 0 && code < 256) tapms[code] = ms > 0 ? ms : deftap; }
int termin_delay(void) { return dly; }
int termin_rate(void) { return rate; }
int termin_exact(void) { return exact; }

// ---- the guess ----

static int thr(void) {
    int r, t;
    r = rate ? rate : 40;
    t = r * 5 / 2;
    if (t < r + 40) t = r + 40;
    if (t < 70) t = 70;
    return t;
}
static int win_lo(void) { return dly ? dly - EARLY : WMIN; }
static int win_hi(void) { return dly ? dly + LATE : WMAX; }

static void drop(int k) {
    int i;
    i = 0;
    while (i < nact && act[i] != k) ++i;
    if (i == nact) return;
    --nact;
    while (i < nact) { act[i] = act[i + 1]; ++i; }
    st[k] = UP;
}

static void press(int k, int t) {
    if (st[k] == UP) {
        if (nact >= NA) return;
        act[nact++] = k;
    }
    st[k] = TAP; t0[k] = t; tl[k] = t; tapend[k] = t + tapms[k]; sq[k] = ++seq;
    key(k, 1);
}

// when key K's hold could last to, on its own account
static int deadline(int k) {
    if (st[k] == HELD) return tl[k] + thr();
    if (st[k] == TAP || st[k] == WAIT) return t0[k] + win_hi();
    return 0;
}

static void tick(int ms) {
    int i, j, k, dl, d;
    i = 0;
    while (i < nact) {
        k = act[i];
        if (st[k] == TAP && ms >= tapend[k]) { key(k, 0); st[k] = WAIT; }
        if (st[k] == WAIT && ms > t0[k] + win_hi()) { drop(k); continue; }
        if (st[k] == HELD) {
            dl = deadline(k);
            j = 0;
            while (j < nact) {
                if (sq[act[j]] > sq[k] && (d = deadline(act[j])) > dl) dl = d;
                ++j;
            }
            if (ms > dl) { key(k, 0); drop(k); continue; }
        }
        ++i;
    }
}

static void guess(int k, int t) {
    int g;
    if (k <= 0 || k > 255 || xd[k]) return;
    if (st[k] == UP) { press(k, t); return; }
    if (st[k] == HELD) {
        g = t - tl[k];
        if (g < 150) {
            rate = rate ? (3 * rate + g) / 4 : g;
            // the second repeat, at the rate: the gap before the first was the delay
            if (g1[k] >= 150) { dly = dly ? (dly + g1[k]) / 2 : g1[k]; g1[k] = 0; }
        }
        tl[k] = t;
        return;
    }
    // TAP or WAIT: a repeat, or a new press of the key
    g = t - t0[k];
    if (g < FAST || (g >= win_lo() && g <= win_hi())) {
        if (st[k] == WAIT) key(k, 1);
        st[k] = HELD; g1[k] = g; tl[k] = t;
        return;
    }
    if (st[k] == TAP) key(k, 0);
    press(k, t);
}

// ---- exact keys ----

static void exact_key(int k, int down) {
    if (k <= 0 || k > 255) return;
    exact = 1;
    if (st[k] != UP) { if (st[k] != WAIT) key(k, 0); drop(k); }
    if (down && !xd[k]) { xd[k] = 1; key(k, 1); }
    if (!down && xd[k]) { xd[k] = 0; key(k, 0); }
}

// ---- what bytes and codes are ----

// a plain byte's key
static int bcode(int c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 'A' && c <= 'Z') return c;
    if (c >= '0' && c <= '9') return c;
    if (c == ' ') return 32;
    if (c == 13 || c == 10) return 13;
    if (c == 9) return 9;
    if (c == 127 || c == 8) return 8;
    if (c == 27) return 27;
    if (c == 3) return 3;                       // Ctrl-C: code 3, which no key has (the game's way out)
    if (c >= 1 && c <= 26) return c + 64;      // Ctrl and another letter: the letter
    if (c == ',' || c == '<') return 188;
    if (c == '.' || c == '>') return 190;
    if (c == '/' || c == '?') return 191;
    if (c == ';' || c == ':') return 186;
    if (c == 39 || c == '"') return 222;
    if (c == '[' || c == '{') return 219;
    if (c == ']' || c == '}') return 221;
    if (c == 92 || c == '|') return 220;
    if (c == '`' || c == '~') return 192;
    if (c == '-' || c == '_') return 189;
    if (c == '=' || c == '+') return 187;
    return 0;
}

// a kitty key code (a Unicode code point, or one of its own for the modifiers)
static int kcode(int cp) {
    if (cp == 57441 || cp == 57447) return 16;
    if (cp == 57442 || cp == 57448) return 17;
    if (cp == 57443 || cp == 57449) return 18;
    if (cp > 0 && cp < 128) return bcode(cp);
    return 0;
}

// CSI n ~'s key
static int tilde(int n) {
    if (n == 1 || n == 7) return 36;
    if (n == 4 || n == 8) return 35;
    if (n == 2) return 45;
    if (n == 3) return 46;
    if (n == 5) return 33;
    if (n == 6) return 34;
    if (n >= 11 && n <= 15) return 112 + n - 11;
    if (n >= 17 && n <= 21) return 117 + n - 17;
    if (n == 23 || n == 24) return 122 + n - 23;
    return 0;
}

// a final letter's key: the arrows, Home, End, F1-F4
static int letter(int f) {
    if (f == 'A') return 38;
    if (f == 'B') return 40;
    if (f == 'C') return 39;
    if (f == 'D') return 37;
    if (f == 'H') return 36;
    if (f == 'F') return 35;
    if (f >= 'P' && f <= 'S') return 112 + f - 'P';
    return 0;
}

// ---- sequences ----

enum { NF = 8, NS = 3 };
static int a[NF][NS], nf;

// CSI's parameters, P[0..n), as fields by ; and their parts by : (-1: none)
static void fields(unsigned char *p, int n) {
    int i, f, s, v, any;
    f = 0; s = 0; v = 0; any = 0;
    i = 0;
    while (i < NF) { a[i][0] = a[i][1] = a[i][2] = 0 - 1; ++i; }
    i = 0;
    while (i <= n) {
        if (i == n || p[i] == ';' || p[i] == ':') {
            if (f < NF && s < NS) a[f][s] = any ? v : 0 - 1;
            v = 0; any = 0;
            if (i < n && p[i] == ';') { ++f; s = 0; } else ++s;
        } else if (p[i] >= '0' && p[i] <= '9') { v = v * 10 + p[i] - '0'; any = 1; }
        ++i;
    }
    nf = f + 1;
}

static void csi(int pre, unsigned char *p, int n, int inter, int fin, int ms) {
    int k, ev, b;
    fields(p, n);
    if (pre == '<' && (fin == 'M' || fin == 'm')) {
        b = a[0][0];
        if (b < 0) return;
        if (b & 64) { if (fin == 'M') push(TI_MOUSE, 0, 0, a[1][0], a[2][0], 0 - 1, (b & 1) ? 1 : 0 - 1); return; }
        if (b & 32) { push(TI_MOUSE, 0, 0, a[1][0], a[2][0], 0 - 1, 0); return; }
        push(TI_MOUSE, 0, fin == 'M', a[1][0], a[2][0], b & 3, 0);
        return;
    }
    if (pre == '?' && fin == 'u') { push(TI_KITTY, a[0][0], 0, 0, 0, 0, 0); return; }
    if (pre == '?' && fin == 'c') { push(TI_DA, 0, 0, 0, 0, 0, 0); return; }
    if (pre == '?' && inter == '$' && fin == 'y') { push(TI_MODE, a[0][0], a[1][0], 0, 0, 0, 0); return; }
    if (pre) return;
    if (fin == '_') {                                   // win32-input-mode
        if (a[0][0] > 0 && a[3][0] >= 0) exact_key(a[0][0] & 255, a[3][0] != 0);
        return;
    }
    // Ctrl-C as the kitty protocol has it (CSI 99 ; 5 u): code 3, as the byte is
    if (fin == 'u' && (a[0][0] == 99 || a[0][0] == 67) && a[1][0] > 0 && ((a[1][0] - 1) & 4)) {
        if (a[1][1] != 3) { exact_key(3, 1); exact_key(3, 0); }
        return;
    }
    if (fin == 'u') k = kcode(a[0][0]);
    else if (fin == '~') k = tilde(a[0][0]);
    else k = letter(fin);
    if (!k) return;
    ev = a[1][1];                                       // kitty's event type, when there is one
    if (fin == 'u' || ev > 0) {
        if (ev < 0) ev = 1;
        exact_key(k, ev != 3);
        return;
    }
    guess(k, ms);
}

// how many bytes of pb from I make one whole input (0: not whole yet)
static int one(int i, int ms) {
    int j, pre, inter;
    if (pb[i] != 27) { guess(bcode(pb[i]), ms); return 1; }
    if (i + 1 >= np) return 0;
    if (pb[i + 1] == 'O') {                             // SS3: the arrows, F1-F4 in the keypad's mode
        if (i + 2 >= np) return 0;
        guess(letter(pb[i + 2]), ms);
        return 3;
    }
    if (pb[i + 1] != '[') { guess(bcode(pb[i + 1]), ms); return 2; }   // Alt and a key: the key
    j = i + 2;
    pre = 0;
    if (j < np && (pb[j] == '<' || pb[j] == '?' || pb[j] == '>' || pb[j] == '=')) pre = pb[j++];
    while (j < np && pb[j] >= 0x30 && pb[j] <= 0x3b) ++j;
    inter = 0;
    while (j < np && pb[j] >= 0x20 && pb[j] <= 0x2f) inter = pb[j++];
    if (j >= np) return j - i > 64 ? j - i : 0;        // a broken one is dropped
    csi(pre, pb + i + 2 + (pre != 0), j - i - 2 - (pre != 0) - (inter != 0), inter, pb[j], ms);
    return j + 1 - i;
}

static void parse(int ms) {
    int i, k;
    i = 0;
    while (i < np && (k = one(i, ms)) > 0) i += k;
    k = 0;
    while (i + k < np) { pb[k] = pb[i + k]; ++k; }
    np = k;
}

void termin_feed(unsigned char *b, int n, int ms) {
    int i;
    tick(ms);
    i = 0;
    while (i < n) {
        if (np == 0 && b[i] == 27) esc_t = ms;
        if (np < PB) pb[np++] = b[i];
        ++i;
    }
    parse(ms);
}

int termin_next(struct ti_ev *e, int ms) {
    tick(ms);
    // a lone ESC, nothing after it: the Esc key
    if (np == 1 && pb[0] == 27 && ms - esc_t >= ESCMS) { np = 0; guess(27, ms); }
    if (qh == qt) { e->type = TI_NONE; return TI_NONE; }
    *e = q[qh];
    qh = (qh + 1) % QN;
    return e->type;
}
