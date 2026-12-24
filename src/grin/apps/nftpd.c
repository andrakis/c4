// nftpd.c -- NFTPD.C4R, FTP Server: grin's window for FTPD (plan-c4dos-net.md
// 3.7). The folder to serve, whether clients may write there, Start and
// Stop, and what happens in a log. FTPD's own server (ftpdcore.c) runs
// from a timer, a step at a time, so grin goes on meanwhile; anonymous
// logins only, as FTPD without -u.

#include <stdio.h>
#include <string.h>
#include "winkit.h"
#include "grin.h"
#include "dosnet.h"
#include "dosnetc.h"
#include "ftpdcore.h"

enum { DIRMAX = 80, NL = 14, LL = 80, LH = 16, TICK = 10, STEPS = 50 };
static int *net;
static int win;

struct fs { char dir[DIRMAX]; int caret, writable, on; char lines[NL][LL]; int nlines; };

static void say(char *l) {
    struct fs *f;
    int k;
    if (!(f = (struct fs *)wk_state(win))) return;
    if (f->nlines == NL) { for (k = 1; k < NL; k++) memcpy(f->lines[k - 1], f->lines[k], LL); f->nlines = NL - 1; }
    snprintf(f->lines[f->nlines++], LL, "%s", !strncmp(l, "FTPD: ", 6) ? l + 6 : l);
    wk_invalidate(win, 0, 0, 0, 0);
}

static void start(struct fs *f) {
    int v[NETI_WORDS];
    char a[20], l[LL];
    if (f->on) return;
    f->nlines = 0;
    if (ftpd_start(21, f->dir, f->writable, 0, 0, 0, say) < 0) { say("Port 21 is taken: another FTP server runs."); return; }
    f->on = 1;
    dn_ifinfo(v, NETI_WORDS);
    snprintf(l, LL, "Serving %s at ftp://%s/, %s", ftpd_root(), dn_ipstr(v[NETI_IP], a), f->writable ? "uploads allowed" : "read-only");
    say(l);
}
static void stop(struct fs *f) {
    if (!f->on) return;
    ftpd_stop();
    f->on = 0;
    say("Stopped.");
}

static void fs_draw(int w, int cw, int ch, int focused) {
    struct fs *f;
    int k;
    f = (struct fs *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    d_text(10, 14, C_DARK, F_SANS, "Folder:");
    ui_field(64, 10, cw - 64 - 172, f->dir, f->caret, focused && !f->on);
    ui_button(cw - 162, 9, 72, 24, "Start", 0, !f->on);
    ui_button(cw - 82, 9, 72, 24, "Stop", 0, 0);
    ui_check(10, 42, "Let clients write here (upload, delete)", f->writable);
    d_text(10, 64, C_DARK, F_SANS, f->on ? (ftpd_busy() ? "Running: a client is connected." : "Running: waiting for a client.") : "Stopped. Anyone who can reach this machine may log in.");
    d_bevel(8, 84, cw - 16, ch - 92, B_FIELD);
    d_rect(10, 86, cw - 20, ch - 96, C_WHITE);
    for (k = 0; k < f->nlines; k++) d_text(14, 90 + k * LH, C_DARK, F_SANS, f->lines[k]);
}

static void fs_mouse(int w, int ev, int x, int y, int b) {
    struct fs *f;
    int cw, ch;
    f = (struct fs *)wk_state(w);
    if (ev != E_DOWN) return;
    wk_size(w, &cw, &ch);
    if (ui_hit(x, y, cw - 162, 9, 72, 24)) start(f);
    else if (ui_hit(x, y, cw - 82, 9, 72, 24)) stop(f);
    else if (!f->on && ui_hit(x, y, 8, 38, cw - 16, 20)) f->writable = !f->writable;
    else if (!f->on && ui_hit(x, y, 64, 10, cw - 64 - 172, 22)) f->caret = ui_field_hit(x, 64, cw - 64 - 172, f->dir, f->caret);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void fs_key(int w, int down, int code, int ch, int mods) {
    struct fs *f;
    f = (struct fs *)wk_state(w);
    if (!down || f->on) return;
    if (code == KEY_ENTER) start(f);
    else ui_field_key(f->dir, DIRMAX, &f->caret, code, ch, mods);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void fs_timer(int w, int id) {
    struct fs *f;
    int k, was;
    f = (struct fs *)wk_state(w);
    if (!f->on) return;
    was = ftpd_busy();
    for (k = 0; k < STEPS && ftpd_poll(); k++) ;
    if (ftpd_busy() != was) wk_invalidate(w, 0, 0, 0, 0);
}
static void fs_destroy(int w) { stop((struct fs *)wk_state(w)); }

static struct wk_class fs_class = { .draw = fs_draw, .mouse = fs_mouse, .key = fs_key, .timer = fs_timer, .destroy = fs_destroy };

int main(int argc, char **argv) {
    struct fs *f;
    if (!grin_present()) { printf("NFTPD is grin's FTP Server: run it from grin's Program Manager.\n"); return 1; }
    if (!(net = dn_open("NFTPD"))) return 1;
    fs_class.size = sizeof(struct fs);
    if ((win = wk_open(&fs_class, "FTP Server", 460, 330, 0, 0)) < 0) return 1;
    f = (struct fs *)wk_state(win);
    strcpy(f->dir, argc > 1 ? argv[1] : "B:");
    f->caret = strlen(f->dir);
    wk_timer(win, 1, TICK);
    return GRIN_RESIDENT;
}
