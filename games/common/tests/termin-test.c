// termin-test.c -- termin (games/common/termin.c) fed timed bytes as
// terminals send them, a millisecond at a time, and which keys it says are
// down checked at chosen moments. gcc only (make test-termfb).
#include <stdio.h>
#include <string.h>
#include "termin.h"

enum { T = 6000, W = 87, LEFT = 37, UPK = 38, ESC = 27 };

static int sched_ms[4096];
static char *sched_b[4096];
static int ns;
static unsigned char held[256][T];      // each key's state at each ms
static int down[256];
static char log_[4096];
static int bad;
static int n3;                          // presses of code 3 (Ctrl-C) in a run

static void at(int ms, char *b) { sched_ms[ns] = ms; sched_b[ns] = b; ++ns; }
// BYTES at FROM, then every EVERY ms up to TO
static void every(int from, int to, int step, char *b) { int t; for (t = from; t <= to; t += step) at(t, b); }

static void run(void) {
    struct ti_ev e;
    int t, i, k;
    char s[96];
    memset(down, 0, sizeof down);
    n3 = 0;
    log_[0] = 0;
    termin_init(60);
    for (t = 0; t < T; t++) {
        for (i = 0; i < ns; i++) if (sched_ms[i] == t) termin_feed((unsigned char *)sched_b[i], strlen(sched_b[i]), t);
        while (termin_next(&e, t) != TI_NONE) {
            if (e.type == TI_KEY) { down[e.code & 255] = e.down; if (e.code == 3 && e.down) ++n3; }
            else {
                sprintf(s, "%d:%d,%d,%d,%d,%d,%d,%d ", t, e.type, e.code, e.down, e.x, e.y, e.button, e.wheel);
                if (strlen(log_) + strlen(s) < sizeof log_) strcat(log_, s);
            }
        }
        for (k = 0; k < 256; k++) held[k][t] = (unsigned char)down[k];
    }
    ns = 0;
}

static void want(char *name, int code, int ms, int is) {
    if (held[code][ms] != is) {
        printf("termin-test: FAIL: %s: key %d at %d ms is %s, should be %s\n", name, code, ms, held[code][ms] ? "down" : "up", is ? "down" : "up");
        bad = 1;
    }
}

int main(void) {
    char *n;

    n = "X's repeat (660 ms, then 40 ms), W held 2 s";
    at(0, "w"); every(660, 1980, 40, "w"); run();
    want(n, W, 10, 1); want(n, W, 100, 0); want(n, W, 670, 1); want(n, W, 1500, 1); want(n, W, 1990, 1); want(n, W, 2150, 0);
    if (termin_delay() < 640 || termin_delay() > 680 || termin_rate() < 38 || termin_rate() > 42) {
        printf("termin-test: FAIL: %s: learned %d ms and %d ms\n", n, termin_delay(), termin_rate()); bad = 1;
    }

    n = "taps 400 ms apart, after a hold has taught the delay";
    at(0, "w"); every(660, 1980, 40, "w"); at(3000, "w"); at(3400, "w"); at(3800, "w"); run();
    want(n, W, 3030, 1); want(n, W, 3100, 0); want(n, W, 3430, 1); want(n, W, 3500, 0); want(n, W, 3830, 1); want(n, W, 3900, 0);
    want(n, W, 4700, 0);

    n = "walking while turning: W held, then Left held too (only Left repeats)";
    at(0, "w"); every(660, 1000, 40, "w"); at(1020, "\033[D"); every(1680, 2500, 40, "\033[D"); run();
    want(n, W, 1300, 1); want(n, W, 2000, 1); want(n, LEFT, 1050, 1); want(n, LEFT, 2000, 1);
    want(n, W, 2700, 0); want(n, LEFT, 2700, 0);

    n = "Windows' repeat (500 ms, then 33 ms)";
    at(0, "w"); every(500, 2000, 33, "w"); run();
    want(n, W, 520, 1); want(n, W, 1200, 1); want(n, W, 2000, 1); want(n, W, 2150, 0);

    n = "kitty: a press, repeats, a release";
    at(0, "\033[119u"); at(500, "\033[119;1:2u"); at(530, "\033[119;1:2u"); at(1200, "\033[119;1:3u"); run();
    want(n, W, 10, 1); want(n, W, 300, 1); want(n, W, 1100, 1); want(n, W, 1210, 0);
    if (!termin_exact()) { printf("termin-test: FAIL: %s: not taken as exact\n", n); bad = 1; }

    n = "kitty: Left with event types, CSI 1;1:1D ... 1;1:3D";
    at(0, "\033[1;1:1D"); at(800, "\033[1;1:3D"); run();
    want(n, LEFT, 400, 1); want(n, LEFT, 810, 0);

    n = "kitty: Ctrl-C (CSI 99;5u) is code 3, its release nothing more";
    at(0, "\033[99;5u"); at(30, "\033[99;5:3u"); run();
    if (!termin_exact()) { printf("termin-test: FAIL: %s: not taken as exact\n", n); bad = 1; }
    want(n, 67, 10, 0); want(n, 3, 10, 0);
    if (n3 != 1) { printf("termin-test: FAIL: %s: code 3 pressed %d times\n", n, n3); bad = 1; }

    n = "win32-input-mode: W down, its repeats, up";
    at(0, "\033[87;17;119;1;0;1_"); at(500, "\033[87;17;119;1;0;1_"); at(530, "\033[87;17;119;1;0;1_");
    at(900, "\033[87;17;119;0;0;1_"); run();
    want(n, W, 300, 1); want(n, W, 890, 1); want(n, W, 910, 0);

    n = "an arrow cut between two reads, and a lone ESC";
    at(0, "\033"); at(5, "[A"); at(200, "\033"); run();
    want(n, UPK, 10, 1); want(n, ESC, 30, 0); want(n, ESC, 240, 0); want(n, ESC, 255, 1); want(n, ESC, 400, 0);

    n = "the mouse and the answers";
    at(0, "\033[<0;10;5M"); at(10, "\033[<35;12;5M"); at(20, "\033[<0;12;5m"); at(30, "\033[<65;12;5M");
    at(40, "\033[?1u"); at(50, "\033[?62;22c"); at(60, "\033[?1016;1$y"); at(70, "\003"); run();
    if (strcmp(log_, "0:2,0,1,10,5,0,0 10:2,0,0,12,5,-1,0 20:2,0,0,12,5,0,0 30:2,0,0,12,5,-1,1 "
                     "40:3,1,0,0,0,0,0 50:4,0,0,0,0,0,0 60:5,1016,1,0,0,0,0 ")) {
        printf("termin-test: FAIL: %s: %s\n", n, log_); bad = 1;
    }
    want(n, 3, 75, 1);

    if (!bad) printf("termin-test: ok: X's and Windows' repeats, taps, walking while turning, kitty, win32-input, a cut sequence, Esc, the mouse, the answers\n");
    return bad;
}
