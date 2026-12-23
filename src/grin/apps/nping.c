// nping.c -- NPING.C4R, Ping: grin's window for PING (plan-c4dos-net.md
// 3.7). A host, Start and Stop, and the replies in a list. Nothing in it
// waits: a timer sends a request every second and looks for replies every
// 10 ms, so grin's loop goes on meanwhile. A name DNS must answer is asked
// once, when Start is pressed (up to 3 s, the only wait).

#include <stdio.h>
#include <string.h>
#include "winkit.h"
#include "grin.h"
#include "dosnet.h"
#include "dosnetc.h"

enum { HOSTMAX = 64, NL = 14, LL = 72, LH = 16, T_TICK = 1, TICK = 10, SIZE = 56, WAIT = 1000 };
static int *net;

struct pg {
    char host[HOSTMAX]; int caret;
    int on, s, ip, ident, seq, sent, got, sentat, waiting, tmin, tmax, tsum;
    char lines[NL][LL]; int nlines;
    char out[1500], in[1500];
};

static void say(struct pg *p, char *line) {
    int k;
    if (p->nlines == NL) { for (k = 1; k < NL; k++) memcpy(p->lines[k - 1], p->lines[k], LL); p->nlines = NL - 1; }
    snprintf(p->lines[p->nlines++], LL, "%s", line);
}

static void stop(struct pg *p) {
    char l[LL];
    if (!p->on) return;
    p->on = 0;
    if (p->s >= 0) { dn_close(p->s); p->s = -1; }
    snprintf(l, LL, "%d sent, %d received, %d%% lost", p->sent, p->got, p->sent ? (p->sent - p->got) * 100 / p->sent : 0);
    say(p, l);
    if (p->got) { snprintf(l, LL, "round trip min/avg/max %d/%d/%d ms", p->tmin, p->tsum / p->got, p->tmax); say(p, l); }
}

static void start(struct pg *p) {
    char l[LL], a[20];
    if (p->on) stop(p);
    p->nlines = 0;
    if (!p->host[0]) { say(p, "Type a host first."); return; }
    if (!(p->ip = dn_resolve(p->host))) { snprintf(l, LL, "%s: unknown host", p->host); say(p, l); return; }
    if ((p->s = dn_socket(NETK_ICMP)) < 0) { say(p, "No socket free."); return; }
    p->ident = dn_bind(p->s, 0);
    p->on = 1; p->seq = 0; p->sent = 0; p->got = 0; p->waiting = 0; p->tmin = 0; p->tmax = 0; p->tsum = 0;
    p->sentat = dn_now() - 1000;
    snprintf(l, LL, "Pinging %s (%s):", p->host, dn_ipstr(p->ip, a));
    say(p, l);
}

static void put16(char *b, int v) { b[0] = v >> 8; b[1] = v; }
static int get16(char *b) { return (b[0] & 255) << 8 | (b[1] & 255); }

static void tick(int w) {
    struct pg *p;
    int n, from, ttl, t, k, now;
    char l[LL], a[20];
    p = (struct pg *)wk_state(w);
    if (!p->on) return;
    now = dn_now();
    // what has come
    while ((n = dn_recvfrom(p->s, p->in, sizeof p->in, &from, &ttl)) >= 0) {
        if (n < 8 || p->in[0] != 0 || get16(p->in + 4) != p->ident || !p->waiting || get16(p->in + 6) != p->seq) continue;
        t = now - p->sentat;
        if (!p->got || t < p->tmin) p->tmin = t;
        if (t > p->tmax) p->tmax = t;
        p->tsum = p->tsum + t;
        ++p->got;
        p->waiting = 0;
        snprintf(l, LL, "Reply from %s: seq %d, time %s%d ms, TTL %d", dn_ipstr(from, a), p->seq, t < 1 ? "<" : "", t < 1 ? 1 : t, ttl);
        say(p, l);
        wk_invalidate(w, 0, 0, 0, 0);
    }
    if (p->waiting && now - p->sentat >= WAIT) { p->waiting = 0; say(p, "Request timed out."); wk_invalidate(w, 0, 0, 0, 0); }
    // the next, a second after the last
    if (!p->waiting && now - p->sentat >= 1000) {
        ++p->seq;
        p->out[0] = 8; p->out[1] = 0; put16(p->out + 2, 0); put16(p->out + 4, p->ident); put16(p->out + 6, p->seq);
        for (k = 8; k < 8 + SIZE; k++) p->out[k] = k;
        if (dn_sendto(p->s, p->out, 8 + SIZE, p->ip, 0) < 0) { say(p, "No route to the host."); stop(p); wk_invalidate(w, 0, 0, 0, 0); return; }
        ++p->sent;
        p->sentat = now;
        p->waiting = 1;
    }
}

static void pg_draw(int w, int cw, int ch, int focused) {
    struct pg *p;
    int k;
    p = (struct pg *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    d_text(10, 14, C_DARK, F_SANS, "Host:");
    ui_field(52, 10, cw - 52 - 172, p->host, p->caret, focused);
    ui_button(cw - 162, 9, 72, 24, "Start", 0, !p->on);
    ui_button(cw - 82, 9, 72, 24, "Stop", 0, 0);
    d_bevel(8, 42, cw - 16, ch - 50, B_FIELD);
    d_rect(10, 44, cw - 20, ch - 54, C_WHITE);
    for (k = 0; k < p->nlines; k++) d_text(14, 48 + k * LH, C_DARK, F_SANS, p->lines[k]);
}

static void pg_mouse(int w, int ev, int x, int y, int b) {
    struct pg *p;
    int cw, ch;
    p = (struct pg *)wk_state(w);
    if (ev != E_DOWN) return;
    wk_size(w, &cw, &ch);
    if (ui_hit(x, y, cw - 162, 9, 72, 24)) start(p);
    else if (ui_hit(x, y, cw - 82, 9, 72, 24)) stop(p);
    else if (ui_hit(x, y, 52, 10, cw - 52 - 172, 22)) p->caret = ui_field_hit(x, 52, cw - 52 - 172, p->host, p->caret);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void pg_key(int w, int down, int code, int ch, int mods) {
    struct pg *p;
    p = (struct pg *)wk_state(w);
    if (!down) return;
    if (code == KEY_ENTER) start(p);
    else if (code == KEY_ESC) stop(p);
    else ui_field_key(p->host, HOSTMAX, &p->caret, code, ch, mods);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void pg_timer(int w, int id) { tick(w); }
static void pg_destroy(int w) { stop((struct pg *)wk_state(w)); }

static struct wk_class pg_class = { .draw = pg_draw, .mouse = pg_mouse, .key = pg_key, .timer = pg_timer, .destroy = pg_destroy };

int main(int argc, char **argv) {
    int w;
    struct pg *p;
    if (!grin_present()) { printf("NPING is grin's Ping: run it from grin's Program Manager.\n"); return 1; }
    if (!(net = dn_open("NPING"))) return 1;
    pg_class.size = sizeof(struct pg);
    if ((w = wk_open(&pg_class, "Ping", 440, 300, 0, 0)) < 0) return 1;
    p = (struct pg *)wk_state(w);
    p->s = -1;
    if (argc > 1) { snprintf(p->host, HOSTMAX, "%s", argv[1]); p->caret = strlen(p->host); }
    wk_timer(w, T_TICK, TICK);
    return GRIN_RESIDENT;
}
