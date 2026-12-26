// keyprobe.c -- what a terminal sends when keys are held and the mouse
// moves (plan-termgame T0). Run it in the terminal to be measured, over
// ssh or not: it asks the terminal what it knows (the kitty keyboard
// protocol's query, XTVERSION, the device attributes), then has the person
// hold, combine and tap keys and move the mouse under each mode, logging
// every byte with its millisecond, and says what it saw: the repeat delay
// and rate, whether releases came, and the mouse's reports.
//
//   keyprobe [LOG]          (LOG: keyprobe-TERM-SECONDS.log in the current directory)
//
// Plain POSIX termios and select, for gcc and c4lc. Every mode it turns on
// it turns off again, also when it is stopped with Ctrl-C (a byte here).

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <time.h>
#include <sys/time.h>
#include <sys/select.h>

enum { MAXB = 65536, MAXEV = 8192 };

static struct termios saved;
static int raw_on;
static FILE *logf;
static long t0;
static unsigned char buf[MAXB];
static int evms[MAXEV], evat[MAXEV], evlen[MAXEV];
static int nev, nbuf;

static long now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, 0);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}

static void out(char *s) { if (write(1, s, strlen(s)) < 0) return; }

static void modes_off(void) {
    // the kitty flags popped, win32-input, the mouse modes and the cursor keys back
    out("\033[<u\033[?9001l\033[?1016l\033[?1006l\033[?1003l\033[?1000l\033[0m\033[?25h");
}

static void restore(void) {
    if (!raw_on) return;
    modes_off();
    tcsetattr(0, TCSANOW, &saved);
    raw_on = 0;
}

static int raw(void) {
    struct termios t;
    if (tcgetattr(0, &saved) < 0) return 0;
    t = saved;
    t.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    t.c_oflag &= ~OPOST;
    t.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t.c_cflag &= ~(CSIZE | PARENB);
    t.c_cflag |= CS8;
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(0, TCSANOW, &t) < 0) return 0;
    raw_on = 1;
    atexit(restore);
    return 1;
}

// the bytes that come within MS of nothing, each read as one event; stop
// after QUIET ms with none once any has come (0: wait MS only)
static void gather(int ms, int quiet) {
    fd_set r;
    struct timeval tv;
    long start, last, t;
    int k, got, abort;
    nev = 0; nbuf = 0;
    start = now_ms(); last = 0; got = 0; abort = 0;
    while (!abort) {
        t = now_ms();
        if (!got && t - start >= ms) break;
        if (got && quiet && t - last >= quiet) break;
        if (got && !quiet && t - start >= ms) break;
        FD_ZERO(&r); FD_SET(0, &r);
        tv.tv_sec = 0; tv.tv_usec = 5000;
        if (select(1, &r, 0, 0, &tv) <= 0) continue;
        if (nbuf >= MAXB - 256 || nev >= MAXEV) break;
        k = read(0, buf + nbuf, 256);
        if (k <= 0) continue;
        t = now_ms();
        evms[nev] = (int)(t - t0); evat[nev] = nbuf; evlen[nev] = k; ++nev;
        if (k == 1 && buf[nbuf] == 3) abort = 1;
        nbuf += k;
        last = t; got = 1;
    }
    if (abort) { restore(); printf("keyprobe: stopped (Ctrl-C)\n"); exit(1); }
}

static void log_events(char *what) {
    int i, j;
    unsigned char c;
    fprintf(logf, "## %s: %d reads, %d bytes\n", what, nev, nbuf);
    for (i = 0; i < nev; i++) {
        fprintf(logf, "%8d +%5d ", evms[i], i ? evms[i] - evms[i - 1] : 0);
        for (j = 0; j < evlen[i]; j++) fprintf(logf, "%02x", buf[evat[i] + j]);
        fprintf(logf, "  ");
        for (j = 0; j < evlen[i]; j++) {
            c = buf[evat[i] + j];
            if (c == 27) fprintf(logf, "\\e"); else if (c >= 32 && c < 127) fputc(c, logf); else fprintf(logf, "<%d>", c);
        }
        fputc('\n', logf);
    }
    fflush(logf);
}

static int has(char *s) {
    int n, i;
    n = strlen(s);
    for (i = 0; i + n <= nbuf; i++) if (!memcmp(buf + i, s, n)) return 1;
    return 0;
}

static void say(char *s) {
    // a line of instructions, the cursor at the start of the next
    out(s); out("\r\n");
}

// the gaps between reads that are one key's repeats: the first gap (the
// delay) and the median of the rest (the rate)
static void repeat_summary(char *what) {
    int gaps[MAXEV], n, i, j, v, first;
    char line[160];
    if (nev < 2) { sprintf(line, "  %s: %d reads: no repeat seen", what, nev); say(line); fprintf(logf, "%s\n", line); return; }
    first = evms[1] - evms[0];
    n = 0;
    for (i = 2; i < nev; i++) gaps[n++] = evms[i] - evms[i - 1];
    for (i = 1; i < n; i++) { v = gaps[i]; j = i; while (j > 0 && gaps[j - 1] > v) { gaps[j] = gaps[j - 1]; --j; } gaps[j] = v; }
    if (n) sprintf(line, "  %s: %d reads; first gap %d ms (the delay), then median %d ms (%d a second), %d to %d ms",
                   what, nev, first, gaps[n / 2], gaps[n / 2] ? 1000 / gaps[n / 2] : 0, gaps[0], gaps[n - 1]);
    else sprintf(line, "  %s: 2 reads, %d ms apart", what, first);
    say(line);
    fprintf(logf, "%s\n", line);
}

static void step(char *what, char *ask, char *on, char *off, int quiet) {
    char line[200];
    say("");
    sprintf(line, "== %s: %s", what, ask);
    say(line);
    say("   (start within 10 seconds; it ends after a quiet pause)");
    if (on) out(on);
    gather(10000, quiet);
    if (off) out(off);
    log_events(what);
}

int main(int argc, char **argv) {
    char name[256], line[200], *term;
    int kitty, w32, i, j;
    term = getenv("TERM");
    if (!term) term = "unknown";
    if (argc > 1) strcpy(name, argv[1]);
    else sprintf(name, "keyprobe-%s-%ld.log", term, (long)time(0));
    if (!(logf = fopen(name, "w"))) { perror(name); return 1; }
    if (!isatty(0)) { printf("keyprobe: stdin is not a terminal (ssh -t?)\n"); return 1; }
    if (!raw()) { printf("keyprobe: cannot make the terminal raw\n"); return 1; }
    t0 = now_ms();
    fprintf(logf, "# keyprobe: TERM=%s\n", term);
    say("keyprobe: what this terminal sends (plan-termgame T0). Ctrl-C stops it at any time.");

    // the questions: kitty's flags, XTVERSION (the terminal's name), DA2, then DA1,
    // which every terminal answers, so the answers end there
    out("\033[?u\033[>q\033[>c\033[c");
    gather(1500, 300);
    log_events("queries: CSI ? u, CSI > q, CSI > c, CSI c");
    // a kitty answer is ESC [ ? FLAGS u; DA1 is ESC [ ? ... c
    kitty = 0;
    for (i = 0; i + 3 < nbuf; i++) {
        if (buf[i] == 27 && buf[i + 1] == '[' && buf[i + 2] == '?') {
            j = i + 3;
            while (j < nbuf && buf[j] >= '0' && buf[j] <= '9') ++j;
            if (j < nbuf && j > i + 3 && buf[j] == 'u') kitty = 1;
        }
    }
    sprintf(line, "  the kitty keyboard protocol: %s", kitty ? "yes" : "no answer");
    say(line); fprintf(logf, "%s\n", line);

    step("hold", "press W and HOLD it for about two seconds, then let go", 0, 0, 1500);
    repeat_summary("hold W");
    step("two keys", "hold W, then also hold Left for a second, let go of Left, then of W", 0, 0, 1500);
    step("taps", "tap W five times, at a normal pace", 0, 0, 1500);
    if (kitty) {
        step("kitty hold", "press W and HOLD it for about two seconds, then let go", "\033[>11u", "\033[<u", 1500);
        sprintf(line, "  kitty: releases %s", has(":3u") ? "came (event 3)" : "did not come");
        say(line); fprintf(logf, "%s\n", line);
    }
    step("win32-input hold", "press W and HOLD it for about two seconds, then let go (nothing may show)",
         "\033[?9001h", "\033[?9001l", 1500);
    // win32-input-mode's key events end in _, Kd (the fourth number) 1 down, 0 up
    w32 = has("_") && has("\033[");
    sprintf(line, "  win32-input-mode: %s", w32 ? "key events came" : "nothing of its own came");
    say(line); fprintf(logf, "%s\n", line);
    step("mouse", "move the mouse over this window, click left and right, scroll once; stop for 2 s to end",
         "\033[?1003h\033[?1006h", "\033[?1006l\033[?1003l", 2000);
    sprintf(line, "  mouse: %s", has("\033[<") ? "SGR reports came" : (has("\033[M") ? "old-style reports came" : "nothing came"));
    say(line); fprintf(logf, "%s\n", line);
    step("mouse pixels", "move the mouse again; stop for 2 s to end",
         "\033[?1003h\033[?1006h\033[?1016h", "\033[?1016l\033[?1006l\033[?1003l", 2000);
    say("");
    sprintf(line, "keyprobe: done; the log is %s", name);
    say(line);
    restore();
    fclose(logf);
    return 0;
}
