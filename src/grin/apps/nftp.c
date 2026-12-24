// nftp.c -- NFTP.C4R, File Transfer: grin's window for FTP (plan-c4dos-net.md
// 3.7). A server, a name and a password (anonymous to start with), and a
// local folder (the home drive, B:); Connect, the server's files in a
// list, and Get (the one chosen, into the local folder), Put (the file
// named) and Refresh. Passive mode. Nothing in it waits: a timer takes the
// next step of what was asked -- the connection, a command and its reply,
// the data connection, a piece of a file -- so grin goes on meanwhile.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "winkit.h"
#include "grin.h"
#include "dosnet.h"
#include "dosnetc.h"

enum { FMAX = 64, NF = 5, F_HOST = 0, F_USER = 1, F_PASS = 2, F_LOCAL = 3, F_PUT = 4,
       NAMES = 64, NAMEMAX = 48, LISTMAX = 8192, LINE = 600, BUF = 4096, TICK = 10, LH = 16, WAIT = 30000 };
enum { T_NONE, T_LOGIN, T_LIST, T_GET, T_PUT };
static int *net;

struct ft {
    char f[NF][FMAX]; int caret[NF], focus;
    int task, step, ctl, data, ip, deadline, sel, top, n, connected;
    char names[NAMES][NAMEMAX];
    char note[120], rbuf[LINE], name[NAMEMAX + 8], path[FMAX + NAMEMAX + 4];
    int code, mline, total, t0, bpos, blen, eof;
    struct dn_rd rd;
    FILE *file;
    char list[LISTMAX]; int ll;
    char buf[BUF];
};

static int t_connect(int s, int ip, int port) { return ((int (*)(int, int, int))net[NETT_CONNECT])(s, ip, port); }
static void note(struct ft *t, char *s) { snprintf(t->note, sizeof t->note, "%s", s); }

static void drop_data(struct ft *t) { if (t->data >= 0) { dn_close(t->data); t->data = -1; } if (t->file) { fclose(t->file); t->file = 0; } }
static void fail(struct ft *t, char *why) {
    drop_data(t);
    t->task = T_NONE;
    if (why) note(t, why);
}
static void disconnect(struct ft *t) {
    drop_data(t);
    if (t->ctl >= 0) { dn_send_all(t->ctl, "QUIT\r\n", 6); dn_close(t->ctl); t->ctl = -1; }
    t->connected = 0; t->task = T_NONE; t->n = 0; t->sel = -1;
}

static int cmd(struct ft *t, char *c, char *a) {
    char l[LINE];
    int n;
    n = snprintf(l, LINE, a ? "%s %s\r\n" : "%s\r\n", c, a);
    if (dn_send_all(t->ctl, l, n) < 0) { fail(t, "The connection to the server went."); disconnect(t); return -1; }
    t->deadline = dn_now() + WAIT;
    return 0;
}
// the server's reply, a whole one (its last line: a code and a space): 1 and
// its code in t->code; 0 not yet; -1 gone or too long waited
static int reply(struct ft *t) {
    int n;
    while (1) {
        n = dn_rd_poll(&t->rd, t->rbuf, LINE);
        if (n == NET_AGAIN) {
            if (dn_now() - t->deadline >= 0) { fail(t, "The server does not answer."); disconnect(t); return -1; }
            return 0;
        }
        if (n < 0) { fail(t, "The server closed the connection."); disconnect(t); return -1; }
        if (n >= 4 && t->rbuf[0] >= '1' && t->rbuf[0] <= '5' && t->rbuf[3] == ' ') { t->code = atoi(t->rbuf); return 1; }
    }
}
// a passive data connection begun, from the 227 in rbuf: 0, or -1
static int pasv_connect(struct ft *t) {
    int h1, h2, h3, h4, p1, p2, ip;
    char *p;
    p = strchr(t->rbuf, '(');
    if (!p || sscanf(p + 1, "%d,%d,%d,%d,%d,%d", &h1, &h2, &h3, &h4, &p1, &p2) != 6) { fail(t, "A PASV reply this does not follow."); return -1; }
    ip = (h1 << 24 | h2 << 16 | h3 << 8 | h4) & 0xffffffff;
    if (!ip) ip = t->ip;
    if ((t->data = dn_socket(NETK_TCP)) < 0) { fail(t, "No socket free."); return -1; }
    t->bpos = (p1 << 8) | p2;                     // the port, until connected
    t->blen = ip;
    t_connect(t->data, ip, t->bpos);
    t->deadline = dn_now() + WAIT;
    return 0;
}
// the data connection made: 1; 0 not yet; -1 failed
static int data_up(struct ft *t) {
    int r;
    r = t_connect(t->data, t->blen, t->bpos);
    if (r == NET_AGAIN) { if (dn_now() - t->deadline >= 0) { fail(t, "No data connection."); return -1; } return 0; }
    if (r < 0) { fail(t, "No data connection."); return -1; }
    return 1;
}

static void begin(struct ft *t, int task) { t->task = task; t->step = 0; }

static void names_from_list(struct ft *t) {
    char *p, *e;
    int k;
    t->n = 0;
    t->list[t->ll] = 0;
    p = t->list;
    while (*p && t->n < NAMES) {
        e = p;
        while (*e && *e != '\r' && *e != '\n') ++e;
        k = e - p;
        if (k > 0 && k < NAMEMAX) { memcpy(t->names[t->n], p, k); t->names[t->n][k] = 0; ++t->n; }
        p = e;
        while (*p == '\r' || *p == '\n') ++p;
    }
    if (t->sel >= t->n) t->sel = -1;
}

// the next step of the task
static void step(struct ft *t) {
    int r, n;
    char l[160];
    if (t->task == T_LOGIN) {
        if (t->step == 0) {
            if (!(t->ip = dn_resolve(t->f[F_HOST]))) { fail(t, "Unknown host."); return; }
            if ((t->ctl = dn_socket(NETK_TCP)) < 0) { fail(t, "No socket free."); return; }
            t_connect(t->ctl, t->ip, 21);
            t->deadline = dn_now() + WAIT;
            note(t, "Connecting...");
            t->step = 1;
        } else if (t->step == 1) {
            r = t_connect(t->ctl, t->ip, 21);
            if (r == NET_AGAIN) { if (dn_now() - t->deadline >= 0) { fail(t, "Timed out."); dn_close(t->ctl); t->ctl = -1; } return; }
            if (r < 0) { fail(t, r == NET_REFUSED ? "Refused: no FTP server there." : "No route to the server."); dn_close(t->ctl); t->ctl = -1; return; }
            dn_rd_init(&t->rd, t->ctl);
            t->deadline = dn_now() + WAIT;
            t->step = 2;
        } else if (t->step == 2) {
            if (reply(t) != 1) return;
            if (t->code != 220) { fail(t, t->rbuf); disconnect(t); return; }
            if (cmd(t, "USER", t->f[F_USER]) < 0) return;
            t->step = 3;
        } else if (t->step == 3) {
            if (reply(t) != 1) return;
            if (t->code == 230) { t->connected = 1; begin(t, T_LIST); return; }
            if (t->code != 331) { fail(t, t->rbuf); disconnect(t); return; }
            if (cmd(t, "PASS", t->f[F_PASS]) < 0) return;
            t->step = 4;
        } else if (t->step == 4) {
            if (reply(t) != 1) return;
            if (t->code != 230) { fail(t, "Login incorrect."); disconnect(t); return; }
            t->connected = 1;
            begin(t, T_LIST);
        }
        return;
    }
    // LIST, GET, PUT: TYPE I (GET, PUT), PASV, the data connection, the command
    if (t->step == 0) {
        if (t->task == T_LIST) { if (cmd(t, "PASV", 0) < 0) return; t->step = 2; }
        else { if (cmd(t, "TYPE", "I") < 0) return; t->step = 1; }
    } else if (t->step == 1) {
        if (reply(t) != 1) return;
        if (cmd(t, "PASV", 0) < 0) return;
        t->step = 2;
    } else if (t->step == 2) {
        if (reply(t) != 1) return;
        if (t->code != 227) { fail(t, t->rbuf); return; }
        if (pasv_connect(t) < 0) return;
        t->step = 3;
    } else if (t->step == 3) {
        if ((r = data_up(t)) <= 0) return;
        if (t->task == T_LIST) r = cmd(t, "NLST", 0);
        else if (t->task == T_GET) r = cmd(t, "RETR", t->name);
        else r = cmd(t, "STOR", t->name);
        if (r < 0) return;
        t->step = 4;
    } else if (t->step == 4) {
        if (reply(t) != 1) return;
        if (t->code != 150 && t->code != 125) { fail(t, t->rbuf); return; }
        t->ll = 0; t->total = 0; t->t0 = dn_now(); t->bpos = 0; t->blen = 0; t->eof = 0;
        if (t->task == T_GET && !(t->file = fopen(t->path, "wb"))) { fail(t, "Cannot write there (a RAM disk or a home drive)."); return; }
        if (t->task == T_PUT && !(t->file = fopen(t->path, "rb"))) { fail(t, "No such local file."); return; }
        note(t, t->task == T_LIST ? "Listing..." : t->task == T_GET ? "Getting..." : "Putting...");
        t->step = 5;
    } else if (t->step == 5) {
        if (t->task == T_PUT) {
            if (t->bpos == t->blen && !t->eof) { t->blen = fread(t->buf, 1, BUF, t->file); t->bpos = 0; if (t->blen <= 0) { t->blen = 0; t->eof = 1; dn_shutdown(t->data); } }
            if (t->bpos < t->blen) {
                n = dn_send(t->data, t->buf + t->bpos, t->blen - t->bpos);
                if (n < 0) { fail(t, "The data connection went."); return; }
                t->bpos = t->bpos + n; t->total = t->total + n;
                return;
            }
            if (t->eof) {
                int st[NETST_WORDS];
                if (dn_state(t->data, st) == 0 && st[NETST_OUT] > 0 && st[NETST_STATE] >= NETT_EST) return;
                drop_data(t);
                t->deadline = dn_now() + WAIT;
                t->step = 6;
            }
            return;
        }
        while ((n = dn_recv(t->data, t->buf, BUF)) > 0) {
            if (t->task == T_LIST) { if (t->ll + n < LISTMAX - 1) { memcpy(t->list + t->ll, t->buf, n); t->ll = t->ll + n; } }
            else if ((int)fwrite(t->buf, 1, n, t->file) != n) { fail(t, "Cannot write (full?)."); return; }
            t->total = t->total + n;
        }
        if (n == NET_AGAIN) return;
        drop_data(t);
        t->deadline = dn_now() + WAIT;
        t->step = 6;
    } else if (t->step == 6) {
        if (reply(t) != 1) return;
        if (t->code != 226) { fail(t, t->rbuf); return; }
        if (t->task == T_LIST) { names_from_list(t); snprintf(l, 160, "%s: %d files.", t->f[F_HOST], t->n); note(t, l); t->task = T_NONE; return; }
        n = dn_now() - t->t0;
        snprintf(l, 160, "%s %s: %d bytes in %d ms (%d KB/s).", t->task == T_GET ? "Got" : "Put", t->name, t->total, n, n > 0 ? t->total / n : 0);
        note(t, l);
        if (t->task == T_PUT) { begin(t, T_LIST); return; }
        t->task = T_NONE;
    }
}

static int fx[NF] = { 50, 50, 228, 90, 90 };
static int fyy[NF] = { 10, 38, 38, 0, 0 };
static int fw(int k, int cw) { return k == F_HOST ? cw - 50 - 100 : k == F_LOCAL || k == F_PUT ? cw - 90 - 100 : 120; }
static int fy(int k, int ch) { return k == F_LOCAL ? ch - 66 : k == F_PUT ? ch - 36 : fyy[k]; }

static void ft_draw(int w, int cw, int ch, int focused) {
    struct ft *t;
    int k, y;
    char stars[FMAX];
    t = (struct ft *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    d_text(10, 14, C_DARK, F_SANS, "Server:");
    d_text(10, 42, C_DARK, F_SANS, "User:");
    d_text(178, 42, C_DARK, F_SANS, "Password:");
    d_text(10, ch - 62, C_DARK, F_SANS, "Get into:");
    d_text(10, ch - 32, C_DARK, F_SANS, "Put file:");
    for (k = 0; k < NF; k++) {
        if (k == F_PASS) { int i; for (i = 0; t->f[k][i]; i++) stars[i] = '*'; stars[i] = 0; ui_field(fx[k], fy(k, ch), fw(k, cw), stars, t->caret[k], focused && t->focus == k); }
        else ui_field(fx[k], fy(k, ch), fw(k, cw), t->f[k], t->caret[k], focused && t->focus == k);
    }
    ui_button(cw - 92, 9, 84, 24, t->connected ? "Disconnect" : "Connect", 0, !t->connected);
    ui_button(cw - 92, ch - 67, 84, 24, "Get", 0, 0);
    ui_button(cw - 92, ch - 37, 84, 24, "Put", 0, 0);
    ui_button(cw - 92, 70, 84, 24, "Refresh", 0, 0);
    d_bevel(8, 70, cw - 108, ch - 162, B_FIELD);
    d_rect(10, 72, cw - 112, ch - 166, C_WHITE);
    y = 74;
    for (k = 0; k < t->n && y < ch - 96 - LH; k++) {
        if (k == t->sel) d_rect(10, y - 1, cw - 112, LH, C_SEL);
        d_text(14, y, k == t->sel ? C_WHITE : C_DARK, F_SANS, t->names[k]);
        y = y + LH;
    }
    d_text(10, ch - 88, C_DARK, F_SANS, t->note);
}

static void ft_mouse(int w, int ev, int x, int y, int b) {
    struct ft *t;
    int cw, ch, k;
    t = (struct ft *)wk_state(w);
    if (ev != E_DOWN && ev != E_DBL) return;
    wk_size(w, &cw, &ch);
    if (ui_hit(x, y, cw - 92, 9, 84, 24)) {
        if (t->connected || t->ctl >= 0) { disconnect(t); note(t, "Disconnected."); }
        else if (t->task == T_NONE) begin(t, T_LOGIN);
    } else if (ui_hit(x, y, cw - 92, 70, 84, 24)) { if (t->connected && t->task == T_NONE) begin(t, T_LIST); }
    else if (ui_hit(x, y, cw - 92, ch - 67, 84, 24)) {
        if (t->connected && t->task == T_NONE && t->sel >= 0) {
            snprintf(t->name, sizeof t->name, "%s", t->names[t->sel]);
            snprintf(t->path, sizeof t->path, "%s%s%s", t->f[F_LOCAL], t->f[F_LOCAL][0] && t->f[F_LOCAL][strlen(t->f[F_LOCAL]) - 1] != ':' && t->f[F_LOCAL][strlen(t->f[F_LOCAL]) - 1] != '\\' ? "\\" : "", t->name);
            begin(t, T_GET);
        } else if (t->sel < 0) note(t, "Choose a file in the list first.");
    } else if (ui_hit(x, y, cw - 92, ch - 37, 84, 24)) {
        if (t->connected && t->task == T_NONE && t->f[F_PUT][0]) {
            char *p;
            snprintf(t->path, sizeof t->path, "%s", t->f[F_PUT]);
            p = t->f[F_PUT] + strlen(t->f[F_PUT]);
            while (p > t->f[F_PUT] && p[-1] != '\\' && p[-1] != '/' && p[-1] != ':') --p;
            snprintf(t->name, sizeof t->name, "%s", p);
            begin(t, T_PUT);
        }
    } else if (ui_hit(x, y, 10, 72, cw - 112, ch - 166)) {
        k = (y - 74) / LH;
        t->sel = k >= 0 && k < t->n ? k : -1;
    } else for (k = 0; k < NF; k++)
        if (ui_hit(x, y, fx[k], fy(k, ch), fw(k, cw), 22)) { t->focus = k; t->caret[k] = ui_field_hit(x, fx[k], fw(k, cw), t->f[k], t->caret[k]); }
    wk_invalidate(w, 0, 0, 0, 0);
}

static void ft_key(int w, int down, int code, int ch, int mods) {
    struct ft *t;
    t = (struct ft *)wk_state(w);
    if (!down) return;
    if (code == KEY_TAB) t->focus = (t->focus + 1) % NF;
    else if (code == KEY_ENTER && !t->connected && t->task == T_NONE) begin(t, T_LOGIN);
    else ui_field_key(t->f[t->focus], FMAX - 1, &t->caret[t->focus], code, ch, mods);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void ft_timer(int w, int id) {
    struct ft *t;
    int k, was;
    t = (struct ft *)wk_state(w);
    if (t->task == T_NONE) return;
    for (k = 0; k < 20 && t->task != T_NONE; k++) { was = t->step * 16 + t->task; step(t); if (t->step * 16 + t->task == was && t->task != T_NONE && !(t->task == T_PUT && t->step == 5)) break; }
    wk_invalidate(w, 0, 0, 0, 0);
}
static void ft_destroy(int w) { disconnect((struct ft *)wk_state(w)); }

static struct wk_class ft_class = { .draw = ft_draw, .mouse = ft_mouse, .key = ft_key, .timer = ft_timer, .destroy = ft_destroy };

int main(int argc, char **argv) {
    int w, k;
    struct ft *t;
    if (!grin_present()) { printf("NFTP is grin's File Transfer: run it from grin's Program Manager.\n"); return 1; }
    if (!(net = dn_open("NFTP"))) return 1;
    ft_class.size = sizeof(struct ft);
    if ((w = wk_open(&ft_class, "File Transfer", 480, 380, 0, 0)) < 0) return 1;
    t = (struct ft *)wk_state(w);
    t->ctl = -1; t->data = -1; t->sel = -1;
    strcpy(t->f[F_HOST], argc > 1 ? argv[1] : "");
    strcpy(t->f[F_USER], "anonymous");
    strcpy(t->f[F_PASS], "guest");
    strcpy(t->f[F_LOCAL], "B:");
    for (k = 0; k < NF; k++) t->caret[k] = strlen(t->f[k]);
    note(t, "Name a server, and Connect.");
    wk_timer(w, 1, TICK);
    return GRIN_RESIDENT;
}
