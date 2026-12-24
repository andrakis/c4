// sysupd.c -- Control Panel's System Update (plan-c4dos-net.md N8):
// C4DOS's version, where its updates come from, and Check, Install and Undo,
// each UPDATE itself (\NET\UPDATE.C4R) in a DOS Prompt window of its own,
// whose lines show as they come. So grin checks an update exactly as the
// prompt does: INDEX's signature, its serial, every file's SHA-256, never
// unchecked. grin waits while UPDATE runs, as for any DOS program.

#include "shell.h"

extern int *__c4dos_api;               // bare.c's: C4DOS's table
static int api(int k) { return __c4dos_api && __c4dos_api[5] >= k ? 1 : 0; }

enum { SBTN_W = 76, SBTN_H = 24, NBTN = 4 };
static char *labels[NBTN] = { "Check", "Install", "Undo", "Close" };
static char *cmds[3] = { "UPDATE /CHECK", "UPDATE", "UPDATE /UNDO" };

struct sysupd { int dummy; };

static int bx(int cw, int k) { return cw - (NBTN - k) * (SBTN_W + 8) - 4; }

static void su_draw(int w, int cw, int ch, int focused) {
    int k, h;
    char l[96];
    d_rect(0, 0, cw, ch, C_FACE);
    ui_cpy(l, "This is C4DOS ");
    if (api(9)) {
        ui_num(l + ui_len(l), __c4dos_api[41]);
        ui_cpy(l + ui_len(l), ".");
        ui_num(l + ui_len(l), __c4dos_api[42]);
    } else ui_cpy(l + ui_len(l), "1.0");
    ui_cpy(l + ui_len(l), ".");
    d_text(12, 14, C_DARK, F_SANS, l);
    h = gd_home();
    if (!grin_net()) d_text(12, 36, C_DARK, F_SANS, "No network: NET.SYS is not loaded.");
    else if (h < 0) d_text(12, 36, C_DARK, F_SANS, "No home drive: an update is kept there (DRIVES.SYS HOME=B:).");
    else {
        d_text(12, 36, C_DARK, F_SANS, "Check asks the repository what it has; Install fetches it,");
        d_text(12, 52, C_DARK, F_SANS, "checks its signature and every file, and keeps it in");
        ui_cpy(l, "  ");
        l[0] = 'A' + h; l[1] = ':';
        ui_cpy(l + 2, "\\SYSTEM. It starts when the machine starts again.");
        d_text(12, 68, C_DARK, F_SANS, l);
        d_text(12, 90, C_DARK, F_SANS, "Undo goes back to the system the disk has. Another repository:");
        d_text(12, 106, C_DARK, F_SANS, "UPDATE /SOURCE URL at a DOS Prompt.");
    }
    for (k = 0; k < NBTN; k++) ui_button(bx(cw, k), ch - 34, SBTN_W, SBTN_H, labels[k], 0, k == 0);
}

static void su_mouse(int w, int ev, int x, int y, int b) {
    int cw, ch, k;
    if (ev != E_DOWN) return;
    wk_size(w, &cw, &ch);
    for (k = 0; k < NBTN; k++)
        if (ui_hit(x, y, bx(cw, k), ch - 34, SBTN_W, SBTN_H)) {
            if (k == NBTN - 1) wk_close(w);
            else if (grin_net() || k == 2) dosprompt_open(cmds[k]);
            return;
        }
}

static void su_key(int w, int down, int code, int ch, int mods) {
    if (down && code == KEY_ESC) wk_close(w);
    else if (down && code == KEY_ENTER && grin_net()) dosprompt_open(cmds[0]);
}

static struct wk_class sysupd_class = { .kind = ICON_SETTINGS, .draw = su_draw, .mouse = su_mouse, .key = su_key };

void sysupd_open() {
    grin_dialog(&sysupd_class, sizeof(struct sysupd), "System Update", 440 + 2 * BORDER, 160 + 2 * BORDER + TITLE_H + 1);
}
