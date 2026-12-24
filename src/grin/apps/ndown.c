// ndown.c -- NDOWN.C4R, Download: grin's window for FETCH (plan-c4dos-net.md
// 3.7). A URL (http://), where to save it (the home drive, B:, where the
// page keeps it), Download, and how it goes: a progress bar where the
// length is known, the bytes and the rate. Nothing in it waits: a timer
// takes the next step every 20 ms -- the connection, the request, the
// head (redirects followed, five at most), the body (chunked or not) --
// so grin's loop goes on meanwhile.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "winkit.h"
#include "grin.h"
#include "dosnet.h"
#include "dosnetc.h"

enum { URLMAX = 256, LINEMAX = 1024, BUF = 4096, TICK = 20, MAXREDIR = 5 };
enum { S_IDLE, S_CONN, S_HEAD, S_BODY, S_DONE };
enum { CH_SIZE, CH_DATA, CH_CRLF, CH_END };
static int *net;

struct dl {
    char url[URLMAX], save[URLMAX]; int caret[2], focus;
    int state, s, ip, port, redirects, status, length, chunked, ch, chleft, got, t0, t;
    char host[128], path[URLMAX], loc[URLMAX], line[LINEMAX]; int ll;
    char note[120];
    FILE *f;
    char buf[BUF];
};

static int t_connect(int s, int ip, int port) { return ((int (*)(int, int, int))net[NETT_CONNECT])(s, ip, port); }

static void note(struct dl *d, char *s) { snprintf(d->note, sizeof d->note, "%s", s); }
static void finish(struct dl *d, char *why) {
    if (d->s >= 0) { dn_close(d->s); d->s = -1; }
    if (d->f) { fclose(d->f); d->f = 0; }
    d->state = why ? S_IDLE : S_DONE;
    if (why) note(d, why);
}

// URL into host, port, path; 0, or -1
static int parse(struct dl *d) {
    char *h, *e, *c;
    int n;
    if (strncasecmp(d->url, "http://", 7)) return -1;
    h = d->url + 7;
    e = h;
    while (*e && *e != '/' && *e != '?' && *e != '#') ++e;
    c = h;
    while (c < e && *c != ':') ++c;
    n = c - h;
    if (n <= 0 || n >= 127) return -1;
    memcpy(d->host, h, n);
    d->host[n] = 0;
    d->port = c < e ? atoi(c + 1) : 80;
    if (d->port <= 0 || d->port > 65535) return -1;
    if (!*e || *e == '#') strcpy(d->path, "/");
    else { n = 0; if (*e == '?') d->path[n++] = '/'; while (*e && *e != '#' && n < URLMAX - 1) d->path[n++] = *e++; d->path[n] = 0; }
    return 0;
}

static void begin(struct dl *d) {
    char a[20];
    if (parse(d) < 0) { finish(d, strncasecmp(d->url, "https://", 8) ? "Not an http:// URL." : "https:// is not here yet: http:// only."); return; }
    if (!(d->ip = dn_resolve(d->host))) { finish(d, "Unknown host."); return; }
    if ((d->s = dn_socket(NETK_TCP)) < 0) { finish(d, "No socket free."); return; }
    d->state = S_CONN;
    d->status = 0; d->length = -1; d->chunked = 0; d->ll = 0; d->loc[0] = 0; d->got = 0;
    d->t0 = dn_now();
    snprintf(d->note, sizeof d->note, "Connecting to %s...", dn_ipstr(d->ip, a));
}

static void start(struct dl *d) {
    finish(d, 0);
    d->redirects = 0;
    if (!d->save[0]) { note(d, "Say where to save it."); d->state = S_IDLE; return; }
    begin(d);
}

// a line of the head, taken
static void head_line(struct dl *d) {
    int n;
    if (!d->status) { d->status = strncmp(d->line, "HTTP/1.", 7) ? -1 : atoi(d->line + 9); return; }
    if (!strncasecmp(d->line, "Content-Length:", 15)) d->length = atoi(d->line + 15);
    else if (!strncasecmp(d->line, "Transfer-Encoding:", 18) && strstr(d->line, "chunked")) d->chunked = 1;
    else if (!strncasecmp(d->line, "Location:", 9)) { n = 9; while (d->line[n] == ' ') ++n; snprintf(d->loc, URLMAX, "%s", d->line + n); }
}

// N body bytes at P, through the chunks if there are any, to the file
static int body(struct dl *d, char *p, int n) {
    int k, m;
    if (!d->chunked) { fwrite(p, 1, n, d->f); d->got = d->got + n; return 0; }
    k = 0;
    while (k < n && d->ch != CH_END) {
        if (d->ch == CH_DATA) {
            m = n - k < d->chleft ? n - k : d->chleft;
            fwrite(p + k, 1, m, d->f);
            d->got = d->got + m; d->chleft = d->chleft - m; k = k + m;
            if (!d->chleft) { d->ch = CH_CRLF; d->ll = 0; }
            continue;
        }
        // a size line, or the CR LF after a chunk
        if (p[k] == '\n') {
            d->line[d->ll] = 0;
            if (d->ch == CH_CRLF) d->ch = CH_SIZE;
            else { d->chleft = (int)strtol(d->line, 0, 16); d->ch = d->chleft ? CH_DATA : CH_END; }
            d->ll = 0;
        } else if (d->ll < LINEMAX - 1) d->line[d->ll++] = p[k];
        ++k;
    }
    return d->ch == CH_END;
}

static void step(int w) {
    struct dl *d;
    int r, n, k, end;
    char a[20], req[URLMAX + 200];
    d = (struct dl *)wk_state(w);
    if (d->state == S_CONN) {
        r = t_connect(d->s, d->ip, d->port);
        if (r == NET_AGAIN) return;
        if (r < 0) { finish(d, r == NET_REFUSED ? "Refused: nothing listens there." : r == NET_TIMEDOUT ? "Timed out." : "No route to the host."); return; }
        n = snprintf(req, sizeof req, "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: c4dos-grin/1\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n", d->path, d->host);
        if (dn_send_all(d->s, req, n) < 0) { finish(d, "The connection went."); return; }
        d->state = S_HEAD;
        note(d, "Asked; waiting for the answer...");
        return;
    }
    if (d->state != S_HEAD && d->state != S_BODY) return;
    while ((n = dn_recv(d->s, d->buf, BUF)) > 0) {
        k = 0;
        if (d->state == S_HEAD) {
            while (k < n && d->state == S_HEAD) {
                if (d->buf[k] == '\n') {
                    if (d->ll && d->line[d->ll - 1] == '\r') --d->ll;
                    d->line[d->ll] = 0;
                    if (!d->ll) {
                        // the head's end
                        if ((d->status == 301 || d->status == 302 || d->status == 303 || d->status == 307 || d->status == 308) && d->loc[0]) {
                            if (++d->redirects > MAXREDIR) { finish(d, "Too many redirects."); return; }
                            dn_close(d->s); d->s = -1;
                            if (!strncasecmp(d->loc, "http://", 7)) snprintf(d->url, URLMAX, "%s", d->loc);
                            else if (d->loc[0] == '/') { snprintf(req, sizeof req, "http://%s:%d%s", d->host, d->port, d->loc); snprintf(d->url, URLMAX, "%s", req); }
                            else { finish(d, "A redirect I do not follow."); return; }
                            begin(d);
                            return;
                        }
                        if (d->status < 200 || d->status > 299) { snprintf(req, 64, "The server said %d.", d->status); finish(d, req); return; }
                        if (!(d->f = fopen(d->save, "wb"))) { finish(d, "Cannot write there (a RAM disk or a home drive: CONFIG.SYS)."); return; }
                        d->state = S_BODY;
                        d->ch = CH_SIZE; d->ll = 0;
                        note(d, "Downloading...");
                    } else head_line(d);
                    d->ll = 0;
                } else if (d->ll < LINEMAX - 1) d->line[d->ll++] = d->buf[k];
                ++k;
            }
        }
        if (d->state == S_BODY && k < n) {
            end = body(d, d->buf + k, n - k);
            if (end || (d->length >= 0 && d->got >= d->length)) break;
        }
    }
    if (d->state == S_BODY && (n == 0 || (d->chunked && d->ch == CH_END) || (d->length >= 0 && d->got >= d->length))) {
        d->t = dn_now() - d->t0;
        if (d->length >= 0 && d->got < d->length) { finish(d, "The download was cut short."); return; }
        finish(d, 0);
        snprintf(d->note, sizeof d->note, "Done: %d bytes to %s in %d ms (%d KB/s).", d->got, d->save, d->t, d->t > 0 ? d->got / d->t : 0);
        return;
    }
    if (n == 0 && d->state == S_HEAD) { finish(d, "The server closed before it answered."); return; }
    if (n < 0 && n != NET_AGAIN) finish(d, "The connection was reset.");
}

static void dl_draw(int w, int cw, int ch, int focused) {
    struct dl *d;
    char line[80], n1[16], n2[16];
    d = (struct dl *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    d_text(10, 14, C_DARK, F_SANS, "URL:");
    ui_field(70, 10, cw - 80, d->url, d->caret[0], focused && d->focus == 0);
    d_text(10, 44, C_DARK, F_SANS, "Save as:");
    ui_field(70, 40, cw - 80, d->save, d->caret[1], focused && d->focus == 1);
    ui_button(10, 72, 96, 24, "Download", 0, 1);
    if (d->state == S_BODY || d->state == S_DONE) {
        if (d->length > 0) {
            // a progress bar of its own (ui_progress is not in grin's table)
            d_bevel(116, 74, cw - 126, 20, B_SUNKEN);
            d_rect(118, 76, (int)((cw - 130) * (d->got / 1024) / (d->length / 1024 > 0 ? d->length / 1024 : 1)), 16, C_TITLE);
        }
        snprintf(line, 80, "%s bytes%s%s", ui_num_commas(n1, d->got), d->length >= 0 ? " of " : "", d->length >= 0 ? ui_num_commas(n2, d->length) : "");
        d_text(10, 106, C_DARK, F_SANS, line);
    }
    d_text(10, 126, C_DARK, F_SANS, d->note);
}

static void dl_mouse(int w, int ev, int x, int y, int b) {
    struct dl *d;
    int cw, ch;
    d = (struct dl *)wk_state(w);
    if (ev != E_DOWN) return;
    wk_size(w, &cw, &ch);
    if (ui_hit(x, y, 10, 72, 96, 24)) start(d);
    else if (ui_hit(x, y, 70, 10, cw - 80, 22)) { d->focus = 0; d->caret[0] = ui_field_hit(x, 70, cw - 80, d->url, d->caret[0]); }
    else if (ui_hit(x, y, 70, 40, cw - 80, 22)) { d->focus = 1; d->caret[1] = ui_field_hit(x, 70, cw - 80, d->save, d->caret[1]); }
    wk_invalidate(w, 0, 0, 0, 0);
}

static void dl_key(int w, int down, int code, int ch, int mods) {
    struct dl *d;
    d = (struct dl *)wk_state(w);
    if (!down) return;
    if (code == KEY_ENTER) start(d);
    else if (code == KEY_TAB) d->focus = !d->focus;
    else ui_field_key(d->focus ? d->save : d->url, URLMAX - 1, &d->caret[d->focus], code, ch, mods);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void dl_timer(int w, int id) {
    struct dl *d;
    int was;
    d = (struct dl *)wk_state(w);
    if (d->state == S_IDLE || d->state == S_DONE) return;
    was = d->got;
    step(w);
    if (d->got != was || d->state == S_IDLE || d->state == S_DONE) wk_invalidate(w, 0, 0, 0, 0);
}
static void dl_destroy(int w) { finish((struct dl *)wk_state(w), "closed"); }

static struct wk_class dl_class = { .draw = dl_draw, .mouse = dl_mouse, .key = dl_key, .timer = dl_timer, .destroy = dl_destroy };

int main(int argc, char **argv) {
    int w;
    struct dl *d;
    if (!grin_present()) { printf("NDOWN is grin's Download: run it from grin's Program Manager.\n"); return 1; }
    if (!(net = dn_open("NDOWN"))) return 1;
    dl_class.size = sizeof(struct dl);
    if ((w = wk_open(&dl_class, "Download", 460, 180, 0, 0)) < 0) return 1;
    d = (struct dl *)wk_state(w);
    d->s = -1;
    strcpy(d->url, argc > 1 ? argv[1] : "http://");
    d->caret[0] = strlen(d->url);
    strcpy(d->save, argc > 2 ? argv[2] : "B:DOWNLOAD.BIN");
    d->caret[1] = strlen(d->save);
    note(d, "Type a URL, and Download.");
    wk_timer(w, 1, TICK);
    return GRIN_RESIDENT;
}
