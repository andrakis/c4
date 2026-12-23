// netcfg.c -- grin and C4DOS's network (plan-c4dos-net.md 3.7): Control
// Panel's Network, and the address it keeps in GRIN.INI applied when grin
// starts. NET.SYS's table is found as every program finds it, by DOS's
// drv_get("NET") (API v9, slot 37); with no NET.SYS, Network says so.
//
// The dialog: the card (its MAC, its link), the address in use and where
// it came from, and a choice: the card's address (its lease, or the
// switch's), or one of one's own (address and prefix, gateway, DNS).
// Renew takes the card's again. OK applies the choice and keeps it.

#include <string.h>
#include "shell.h"
#include "dosnet.h"

extern int *__c4dos_api;
enum { SLOT_VERSION = 5, SLOT_DRVGET = 37 };
static char *digits = "0123456789abcdef";

// ---- NET.SYS ------------------------------------------------------------------------

int *grin_net() {
    int *(*get)(char *);
    int *t;
    if (!__c4dos_api || __c4dos_api[SLOT_VERSION] < 9 || !__c4dos_api[SLOT_DRVGET]) return 0;
    get = (int *(*)(char *))__c4dos_api[SLOT_DRVGET];
    t = get("NET");
    return t && t[NETT_MAGIC] == NETT_MAGIC_V ? t : 0;
}
static int net_info(int *t, int *v) { return ((int (*)(int *, int))t[NETT_IFINFO])(v, NETI_WORDS); }
static int net_set(int *t, int op, int a, int b) { return ((int (*)(int, int, int))t[NETT_IFSET])(op, a, b); }

// "a.b.c.d" at s (to its end, or a ',' or '/'), or 0
int grin_ip_parse(char *s) {
    int v, k, n, d;
    v = 0;
    k = 0;
    while (k < 4) {
        if (*s < '0' || *s > '9') return 0;
        n = 0; d = 0;
        while (*s >= '0' && *s <= '9' && d < 4) { n = n * 10 + (*s - '0'); ++s; ++d; }
        if (n > 255) return 0;
        v = (v << 8) | n;
        if (k < 3) { if (*s != '.') return 0; ++s; }
        ++k;
    }
    if (*s && *s != '/' && *s != ',' && *s != '\n' && *s != '\r' && *s != ' ') return 0;
    return v & 0xffffffff;
}
char *grin_ip_str(int a, char *out) {
    char n[8];
    out[0] = 0;
    ui_cat(out, ui_num(n, (a >> 24) & 255)); ui_cat(out, ".");
    ui_cat(out, ui_num(n, (a >> 16) & 255)); ui_cat(out, ".");
    ui_cat(out, ui_num(n, (a >> 8) & 255)); ui_cat(out, ".");
    ui_cat(out, ui_num(n, a & 255));
    return out;
}

// GRIN.INI's address, at grin's start (an address of one's own; the card's
// is the card's anyway)
void grin_net_start() {
    int *t;
    if (!ini.netfixed || !ini.netip || !(t = grin_net())) return;
    net_set(t, NETS_ADDR, ini.netip, ini.netbits);
    if (ini.netgw) net_set(t, NETS_GW, ini.netgw, 0);
    if (ini.netdns) net_set(t, NETS_DNS, ini.netdns, 0);
}

// ---- the dialog ---------------------------------------------------------------------

enum { NF = 4, F_IP = 0, F_BITS = 1, F_GW = 2, F_DNS = 3, FMAX = 20, NBTN_W = 76, NBTN_H = 24 };
struct netdlg {
    char *buf; int max;               // struct grin_dlg's
    int fixed;                        // 0 the card's, 1 one's own
    char f[NF][FMAX];
    int caret[NF];
    int focus, bad;                   // the field with the keys; one OK would not take (1 up)
    char why[64];                     // ... and why
};
static int fx[NF] = { 120, 260, 120, 120 };
static int fw[NF] = { 130, 34, 130, 130 };
static int fy[NF] = { 110, 110, 138, 166 };
static char *flabel[NF] = { "Address:", "/", "Gateway:", "DNS server:" };

static void nd_fill(struct netdlg *d) {
    int *t, v[NETI_WORDS];
    char n[8];
    int k;
    for (k = 0; k < NF; k++) { d->f[k][0] = 0; d->caret[k] = 0; }
    if (!(t = grin_net())) return;
    net_info(t, v);
    d->fixed = v[NETI_SOURCE] == NETSRC_FIXED;
    if (v[NETI_IP]) grin_ip_str(v[NETI_IP], d->f[F_IP]);
    ui_cpy(d->f[F_BITS], ui_num(n, v[NETI_BITS]));
    if (v[NETI_GW]) grin_ip_str(v[NETI_GW], d->f[F_GW]);
    if (v[NETI_DNS]) grin_ip_str(v[NETI_DNS], d->f[F_DNS]);
    for (k = 0; k < NF; k++) d->caret[k] = ui_len(d->f[k]);
}

static void nd_draw(int w, int cw, int ch, int focused) {
    struct netdlg *d;
    int *t, v[NETI_WORDS], k, m0, m1;
    char line[120], a[20], hx[4];

    d = (struct netdlg *)wk_state(w);
    d_rect(0, 0, cw, ch, C_FACE);
    if (!(t = grin_net())) {
        d_text(12, 14, C_DARK, F_SANS, "No network: NET.SYS is not loaded. It needs a card,");
        d_text(12, 32, C_DARK, F_SANS, "and DEVICE=NET.SYS in CONFIG.SYS below CLOCK.SYS.");
        ui_button(cw / 2 - NBTN_W / 2, ch - 34, NBTN_W, NBTN_H, "OK", 0, 1);
        return;
    }
    net_info(t, v);
    m0 = v[NETI_MAC0]; m1 = v[NETI_MAC1];
    line[0] = 0;
    ui_cat(line, "Card: ");
    for (k = 0; k < 6; k++) {
        int b;
        b = k < 4 ? (m0 >> (8 * k)) & 255 : (m1 >> (8 * (k - 4))) & 255;
        hx[0] = digits[b >> 4]; hx[1] = digits[b & 15]; hx[2] = k < 5 ? ':' : 0; hx[3] = 0;
        ui_cat(line, hx);
    }
    ui_cat(line, (v[NETI_FLAGS] & NETF_LINK) ? ", link up" : ", no link");
    d_text(12, 12, C_DARK, F_SANS, line);
    line[0] = 0;
    ui_cat(line, "Now: ");
    if (v[NETI_IP]) { ui_cat(line, grin_ip_str(v[NETI_IP], a)); ui_cat(line, "/"); ui_cat(line, ui_num(a, v[NETI_BITS])); }
    else ui_cat(line, "no address");
    ui_cat(line, v[NETI_SOURCE] == NETSRC_FIXED ? " (its own)" : v[NETI_SOURCE] == NETSRC_CARD ? " (the card's)" : "");
    d_text(12, 30, C_DARK, F_SANS, line);
    ui_radio(16, 58, "Obtain an address automatically (the card's)", !d->fixed);
    ui_radio(16, 80, "Use this address:", d->fixed);
    for (k = 0; k < NF; k++) {
        d_text(k == F_BITS ? fx[k] - 10 : 32, fy[k] + 4, C_DARK, F_SANS, flabel[k]);
        ui_field(fx[k], fy[k], fw[k], d->f[k], d->caret[k], focused && d->focus == k);
        if (d->bad == k + 1) ui_field_bad(fx[k], fy[k], fw[k]);
    }
    if (d->bad) d_text(32, fy[F_DNS] + 30, 0xc02020, F_SANS, d->why);
    ui_button(12, ch - 34, NBTN_W, NBTN_H, "Renew", 0, 0);
    ui_button(cw - 2 * NBTN_W - 18, ch - 34, NBTN_W, NBTN_H, "OK", 0, 1);
    ui_button(cw - NBTN_W - 12, ch - 34, NBTN_W, NBTN_H, "Cancel", 0, 0);
}

// field K refused by OK, and why
static void nd_bad(int w, struct netdlg *d, int k, char *why) {
    d->bad = k + 1;
    d->focus = k;
    ui_ncpy(d->why, why, 64);
    wk_invalidate(w, 0, 0, 0, 0);
}

static void nd_ok(int w) {
    struct netdlg *d;
    int *t, ip, bits, gw, dns;
    d = (struct netdlg *)wk_state(w);
    if (!(t = grin_net())) { wk_close(w); return; }
    if (!d->fixed) {
        net_set(t, NETS_CARD, 0, 0);
        ini.netfixed = 0;
    } else {
        ip = grin_ip_parse(d->f[F_IP]);
        bits = ui_num_ok(d->f[F_BITS], 8, 30) ? ini_number(d->f[F_BITS]) : 0;
        gw = d->f[F_GW][0] ? grin_ip_parse(d->f[F_GW]) : 0;
        dns = d->f[F_DNS][0] ? grin_ip_parse(d->f[F_DNS]) : 0;
        if (!ip) { nd_bad(w, d, F_IP, "The address is a.b.c.d, each 0 to 255."); return; }
        if (!bits) { nd_bad(w, d, F_BITS, "The prefix is 8 to 30 (24 for 255.255.255.0)."); return; }
        if (d->f[F_GW][0] && !gw) { nd_bad(w, d, F_GW, "The gateway is a.b.c.d, or nothing."); return; }
        if (d->f[F_DNS][0] && !dns) { nd_bad(w, d, F_DNS, "The DNS server is a.b.c.d, or nothing."); return; }
        net_set(t, NETS_ADDR, ip, bits);
        net_set(t, NETS_GW, gw, 0);
        net_set(t, NETS_DNS, dns, 0);
        ini.netfixed = 1; ini.netip = ip; ini.netbits = bits; ini.netgw = gw; ini.netdns = dns;
    }
    ini_save();
    wk_close(w);
}

static void nd_mouse(int w, int ev, int x, int y, int b) {
    struct netdlg *d;
    int cw, ch, k;
    d = (struct netdlg *)wk_state(w);
    if (ev != E_DOWN) return;
    wk_size(w, &cw, &ch);
    if (!grin_net()) { if (ui_hit(x, y, cw / 2 - NBTN_W / 2, ch - 34, NBTN_W, NBTN_H)) wk_close(w); return; }
    if (ui_hit(x, y, 12, ch - 34, NBTN_W, NBTN_H)) {
        net_set(grin_net(), NETS_CARD, 0, 0);
        ini.netfixed = 0; ini_save();
        nd_fill(d); d->fixed = 0;
        return;
    }
    if (ui_hit(x, y, cw - 2 * NBTN_W - 18, ch - 34, NBTN_W, NBTN_H)) { nd_ok(w); return; }
    if (ui_hit(x, y, cw - NBTN_W - 12, ch - 34, NBTN_W, NBTN_H)) { wk_close(w); return; }
    if (ui_hit(x, y, 12, 54, cw - 24, 20)) { d->fixed = 0; return; }
    if (ui_hit(x, y, 12, 76, cw - 24, 20)) { d->fixed = 1; return; }
    for (k = 0; k < NF; k++)
        if (ui_hit(x, y, fx[k], fy[k], fw[k], 22)) {
            d->focus = k; d->fixed = 1; d->bad = 0;
            d->caret[k] = ui_field_hit(x, fx[k], fw[k], d->f[k], d->caret[k]);
            return;
        }
}

static void nd_key(int w, int down, int code, int ch, int mods) {
    struct netdlg *d;
    d = (struct netdlg *)wk_state(w);
    if (!down) return;
    if (code == KEY_ESC) { wk_close(w); return; }
    if (code == KEY_ENTER) { nd_ok(w); return; }
    if (code == KEY_TAB) { d->focus = (d->focus + ((mods & M_SHIFT) ? NF - 1 : 1)) % NF; return; }
    if (!grin_net()) return;
    d->fixed = 1;
    d->bad = 0;
    if (d->focus == F_BITS) ui_numfield_key(d->f[F_BITS], 3, &d->caret[F_BITS], code, ch, mods);
    else ui_field_key(d->f[d->focus], 16, &d->caret[d->focus], code, ch, mods);
}

static void nd_timer(int w, int id) { wk_invalidate(w, 0, 0, 0, 30); }

static struct wk_class netdlg_class = { .kind = ICON_SETTINGS, .draw = nd_draw, .mouse = nd_mouse, .key = nd_key, .timer = nd_timer };

void netcfg_open() {
    int w;
    struct netdlg *d;
    if ((w = grin_dialog(&netdlg_class, sizeof(struct netdlg), "Network", 380 + 2 * BORDER, 240 + 2 * BORDER + TITLE_H + 1)) < 0) return;
    d = (struct netdlg *)wk_state(w);
    nd_fill(d);
    wk_timer(w, 1, 1000);
}
