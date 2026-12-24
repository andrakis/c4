// nstatus.c -- NSTATUS.C4R, Network Status: grin's window on C4DOS's
// network (plan-c4dos-net.md 3.7). The card and its address, frames and
// bytes each way with their rates over the last second, and the sockets
// open, as NETSTAT has them; looked at again every second.

#include <stdio.h>
#include <string.h>
#include "winkit.h"
#include "grin.h"
#include "dosnet.h"
#include "dosnetc.h"

enum { MAXS = 16, LH = 17 };
static char *states[11] = { "CLOSED", "LISTEN", "SYN_SENT", "SYN_RECV", "ESTABLISHED", "FIN_WAIT1",
                            "FIN_WAIT2", "CLOSE_WAIT", "CLOSING", "LAST_ACK", "TIME_WAIT" };
static char *hex = "0123456789abcdef";
static int *net;

struct ns { int v[NETI_WORDS], last[NETI_WORDS], rxs, txs, at, o[MAXS * NETO_WORDS], n; };

static void ns_look(struct ns *s) {
    int now, t, k;
    for (k = 0; k < NETI_WORDS; k++) s->last[k] = s->v[k];
    dn_ifinfo(s->v, NETI_WORDS);
    s->n = ((int (*)(int *, int))net[NETT_SOCKETS])(s->o, MAXS);
    now = dn_now();
    t = now - s->at;
    if (s->at && t > 0) {
        s->rxs = (s->v[NETI_RXB] - s->last[NETI_RXB]) * 1000 / t;
        s->txs = (s->v[NETI_TXB] - s->last[NETI_TXB]) * 1000 / t;
    }
    s->at = now;
}

static void ns_draw(int w, int cw, int ch, int focused) {
    struct ns *s;
    char line[160], a[20], b[20];
    int k, y, m0, m1, *o;
    s = (struct ns *)wk_state(w);
    d_rect(0, 0, cw, ch, C_WHITE);
    m0 = s->v[NETI_MAC0]; m1 = s->v[NETI_MAC1];
    snprintf(line, 160, "Card: %c%c:%c%c:%c%c:%c%c:%c%c:%c%c, %s",
             hex[(m0 >> 4) & 15], hex[m0 & 15], hex[(m0 >> 12) & 15], hex[(m0 >> 8) & 15],
             hex[(m0 >> 20) & 15], hex[(m0 >> 16) & 15], hex[(m0 >> 28) & 15], hex[(m0 >> 24) & 15],
             hex[(m1 >> 4) & 15], hex[m1 & 15], hex[(m1 >> 12) & 15], hex[(m1 >> 8) & 15],
             (s->v[NETI_FLAGS] & NETF_LINK) ? "link up" : "no link");
    d_text(10, 8, C_DARK, F_SANS, line);
    if (s->v[NETI_IP]) snprintf(line, 160, "Address: %s/%d (%s)", dn_ipstr(s->v[NETI_IP], a), s->v[NETI_BITS],
                                s->v[NETI_SOURCE] == NETSRC_FIXED ? "its own" : "the card's");
    else snprintf(line, 160, "Address: none yet");
    d_text(10, 8 + LH, C_DARK, F_SANS, line);
    snprintf(line, 160, "Gateway: %s   DNS: %s   MTU %d", s->v[NETI_GW] ? dn_ipstr(s->v[NETI_GW], a) : "none",
             s->v[NETI_DNS] ? dn_ipstr(s->v[NETI_DNS], b) : "none", s->v[NETI_MTU]);
    d_text(10, 8 + 2 * LH, C_DARK, F_SANS, line);
    snprintf(line, 160, "In: %d frames, %d bytes (%d bytes/s)", s->v[NETI_RXF], s->v[NETI_RXB], s->rxs);
    d_text(10, 8 + 3 * LH, C_DARK, F_SANS, line);
    snprintf(line, 160, "Out: %d frames, %d bytes (%d bytes/s)", s->v[NETI_TXF], s->v[NETI_TXB], s->txs);
    d_text(10, 8 + 4 * LH, C_DARK, F_SANS, line);
    snprintf(line, 160, "Pings answered %d, dropped %d, TCP sent again %d", s->v[NETI_ECHO], s->v[NETI_DROP], s->v[NETI_TREX]);
    d_text(10, 8 + 5 * LH, C_DARK, F_SANS, line);
    y = 8 + 7 * LH;
    d_text(10, y, C_DARK, F_BOLD, s->n ? "Sockets:" : "No sockets open");
    y = y + LH;
    for (k = 0; k < s->n && y < ch - LH; k++) {
        o = s->o + k * NETO_WORDS;
        if (o[NETO_KIND] == NETK_TCP && o[NETO_RIP])
            snprintf(line, 160, "tcp %d to %s:%d  %s  in %d out %d", o[NETO_PORT], dn_ipstr(o[NETO_RIP], a), o[NETO_RPORT],
                     o[NETO_STATE] >= 0 && o[NETO_STATE] <= 10 ? states[o[NETO_STATE]] : "", o[NETO_QUEUED], o[NETO_SENDQ]);
        else
            snprintf(line, 160, "%s %d  %s", o[NETO_KIND] == NETK_TCP ? "tcp" : o[NETO_KIND] == NETK_UDP ? "udp" : "icmp",
                     o[NETO_PORT], o[NETO_KIND] == NETK_TCP && o[NETO_STATE] >= 0 && o[NETO_STATE] <= 10 ? states[o[NETO_STATE]] : "");
        d_text(18, y, C_DARK, F_SANS, line);
        y = y + LH;
    }
}

static void ns_timer(int w, int id) {
    ns_look((struct ns *)wk_state(w));
    wk_invalidate(w, 0, 0, 0, 0);
}

static struct wk_class ns_class = { .draw = ns_draw, .timer = ns_timer };

int main(int argc, char **argv) {
    int w;
    if (!grin_present()) { printf("NSTATUS is grin's Network Status: run it from grin's Program Manager.\n"); return 1; }
    if (!(net = dn_open("NSTATUS"))) return 1;
    ns_class.size = sizeof(struct ns);
    if ((w = wk_open(&ns_class, "Network Status", 420, 320, 0, 0)) < 0) return 1;
    ns_look((struct ns *)wk_state(w));
    wk_timer(w, 1, 1000);
    return GRIN_RESIDENT;
}
