// appdemo.c -- an app window of a program's own (include/wkapp.h;
// plan-native-windows), what test-desktop-appwin.mjs drives. Run from the
// desktop's Terminal: it asks for a connection, opens a window with a menu
// bar and a 32-bit surface, and says each event it hears on its stdout (the
// Terminal), a line each, numbered: "appdemo: N KIND numbers...". Its keys:
//   d  one 10x10 square changed a moment later, presented alone (a damaged rectangle), unsaid
//   8  an 8-bit surface instead, scaled to the window   3  the 32-bit one again
//   b  a surface at an address it cannot lend: refused, read at once
//   p  the hand pointer over it   f / g  the whole screen, and back
//   c  "appdemo-clip" to the clipboard   v  the clipboard asked for
//   n  a second window   q  the end
//   w  widgets (plan-native-windows N4): a toolbar (Back, Forward greyed, Reload, an
//      address field, a throbber), tabs, a status line and a progress bar, and
//      scroll bars beside the pane   l  the address field given the keys
//   m  a message box (Yes, No)   i  an input box   o  the file box   k  a form
//      dialog of two pages (plan-native-windows N5); each answer said with its
//      text, the form's lines joined by ;
// A right click opens a pop-up menu (One, Two). Closing its window asks it
// first (WM_CLOSE): it says so, and ends.
//
// With the argument quiet it says nothing after it has connected.
//
//   cc -o /tmp/appdemo.c4r /usr/src/c4ix/examples/appdemo.c
#include "c4ix_user.h"
#include "wkapp.h"

static char *px;                   // surface 0: 32-bit, the window's size
static int pw, ph;
static char *p8;                   // surface 1: 8-bit, 160x100
static int pal[256];
static int win1, win2, tick, seq, dmg_at;
static int ev[8];
static char text[256];

static void fill32(char *p, int w, int h, int seed) {
    int x, y, k;
    y = 0;
    while (y < h) {
        x = 0;
        while (x < w) {
            k = (y * w + x) * 4;
            p[k] = 0x40; p[k + 1] = (y + seed) & 255; p[k + 2] = (x + seed) & 255; p[k + 3] = 0;
            ++x;
        }
        ++y;
    }
}

// a surface the window's client size, drawn and shown whole
static void surface0(int w, int h) {
    char *old;
    old = px;
    px = (char *)malloc(w * h * 4);
    if (!px) { px = old; return; }
    pw = w; ph = h;
    fill32(px, pw, ph, tick);
    wkapp_surface(win1, 0, px, pw, ph, pw * 4, 32, 0);
    wkapp_present(win1, 0, WP_ASIS, 0, 0);
    if (old) free(old);
}

// machine milliseconds
static int now_ms() { long t[2]; uclock(1, t); return t[0] * 1000 + t[1] / 1000000; }

int main(int argc, char **argv) {
    int k, r[4], i, done;
    if (!wkapp_open()) { uprintf("appdemo: no desktop to ask\n"); return 1; }
    uprintf("appdemo: %d connected caps %d\n", ++seq, wkapp_caps());
    // quiet: say nothing more (its records have pipes of their own): a test's
    // picture, with no Terminal under it drawing what it says
    if (argc > 1 && !ustrcmp(argv[1], "quiet")) { i = uopen("/dev/null", 1); if (i >= 0) { udup2(i, 1); uclose(i); } }
    wkapp_events(WM_DEFAULT | WM_WHEEL | WM_FOCUS | WM_CLOSE | WM_DOUBLE);
    win1 = wkapp_window(320, 200, WF_RESIZABLE, "AppDemo");
    wkapp_menu(win1, 0, "File");
    wkapp_item(win1, 0, 0, "Count\tCtrl+K");
    wkapp_item(win1, 0, 0, "New Window");
    wkapp_item(win1, 0, 0, "-");
    wkapp_item(win1, 0, WI_GREY, "Greyed Item");
    wkapp_item(win1, 0, WI_CHECKED, "Checked Item");
    wkapp_item(win1, 0, 0, "Quit");
    wkapp_menu(win1, 1, "View");
    wkapp_item(win1, 1, 0, "Eight Bits");
    wkapp_flush();
    p8 = (char *)malloc(160 * 100);
    i = 0;
    while (i < 256) { pal[i] = (i << 16) | ((255 - i) << 8) | 0x80; ++i; }
    i = 0;
    while (i < 160 * 100) { p8[i] = (i % 160 + i / 160) & 255; ++i; }
    surface0(320, 200);
    wkapp_surface(win1, 1, p8, 160, 100, 160, 8, pal);
    wkapp_flush();
    done = 0;
    while (!done) {
        k = wkapp_poll(ev, text, 256);
        if (k < 0) { uprintf("appdemo: %d the desktop went\n", ++seq); break; }
        if (k == 0) {
            // d's square, a moment after the key (the kit draws everything again for a key)
            if (dmg_at && now_ms() - dmg_at >= 0) {
                dmg_at = 0;
                ++tick;
                r[0] = 20; r[1] = 20; r[2] = 10; r[3] = 10;
                i = 0;
                while (i < 100) { k = ((20 + i / 10) * pw + 20 + i % 10) * 4; px[k] = 0xff; px[k + 1] = tick * 40; px[k + 2] = 0; ++i; }
                wkapp_present(win1, 0, WP_ASIS, 1, r);
            }
            wkapp_wait(dmg_at ? 20 : 200);
            continue;
        }
        if (k == WE_SIZE) {
            uprintf("appdemo: %d size %d %d %d\n", ++seq, ev[0], ev[1], ev[2]);
            if (ev[0] == win1 && (ev[1] != pw || ev[2] != ph)) surface0(ev[1], ev[2]);
        } else if (k == WE_READ) uprintf("appdemo: %d read %d %d\n", ++seq, ev[0], ev[1]);
        else if (k == WE_MOUSE) {
            uprintf("appdemo: %d mouse %d %d %d %d %d\n", ++seq, ev[1], ev[2], ev[3], ev[4], ev[5]);
            if (ev[1] == WK_MDOWN && ev[4] == 2) wkapp_popup(ev[0], ev[2], ev[3], "One\nTwo");
        } else if (k == WE_WHEEL) uprintf("appdemo: %d wheel %d\n", ++seq, ev[3]);
        else if (k == WE_FOCUS) uprintf("appdemo: %d focus %d %d\n", ++seq, ev[0], ev[1]);
        else if (k == WE_MENU) {
            uprintf("appdemo: %d menu %d %d %d\n", ++seq, ev[0], ev[1], ev[2]);
            if (ev[1] == 0 && ev[2] == 5) done = 1;
        } else if (k == WE_PASTE) uprintf("appdemo: %d paste %s\n", ++seq, text);
        else if (k == WE_WIDGET) uprintf("appdemo: %d widget %d %d %d [%s]\n", ++seq, ev[1], ev[2], ev[3], text);
        else if (k == WE_SCROLL) uprintf("appdemo: %d scroll %d %d\n", ++seq, ev[1], ev[2]);
        else if (k == WE_DIALOG) {
            i = 0;
            while (text[i]) { if (text[i] == 10) text[i] = ';'; ++i; }
            uprintf("appdemo: %d dialog %d %d [%s]\n", ++seq, ev[1], ev[2], text);
        }
        else if (k == WE_GONE) uprintf("appdemo: %d gone %d\n", ++seq, ev[0]);
        else if (k == WE_CLOSE) {
            uprintf("appdemo: %d close asked %d\n", ++seq, ev[0]);
            wkapp_close(ev[0]);
            if (ev[0] == win1) done = 1;
        } else if (k == WE_KEY && ev[1]) {
            uprintf("appdemo: %d key %d %d\n", ++seq, ev[2], ev[3]);
            if (ev[3] == 'd') dmg_at = now_ms() + 300;
            else if (ev[3] == '8') wkapp_present(win1, 1, WP_SCALED, 0, 0);
            else if (ev[3] == '3') wkapp_present(win1, 0, WP_ASIS, 0, 0);
            else if (ev[3] == 'b') { wkapp_surface(win1, 2, (char *)0x12, 64, 64, 256, 32, 0); wkapp_present(win1, 2, WP_ASIS, 0, 0); }
            else if (ev[3] == 'p') { wkapp_pointer(win1, 3); wkapp_flush(); }
            else if (ev[3] == 'f') wkapp_full(win1, 1);
            else if (ev[3] == 'g') wkapp_full(win1, 0);
            else if (ev[3] == 'c') wkapp_copy("appdemo-clip", 0 - 1);
            else if (ev[3] == 'v') wkapp_paste(win1);
            else if (ev[3] == 'n' && !win2) {
                win2 = wkapp_window(200, 120, 0, "AppDemo Two");
                wkapp_surface(win2, 1, p8, 160, 100, 160, 8, pal);
                wkapp_present(win2, 1, WP_SCALED, 0, 0);
            }
            else if (ev[3] == 'w') {
                wkapp_widget(win1, 1, WW_BUTTON, 0, 0, WIC_BACK, 0, "Back");
                wkapp_widget(win1, 2, WW_BUTTON, 0, WWF_GREY, WIC_FORWARD, 0, "Forward");
                wkapp_widget(win1, 3, WW_BUTTON, 0, 0, WIC_RELOAD, 0, "Reload");
                wkapp_widget(win1, 10, WW_FIELD, 0, 0, 0, 1, "about:blank");
                wkapp_widget(win1, 11, WW_THROBBER, 0, 0, 1, 0, "");
                wkapp_widget(win1, 12, WW_TABS, 1, 0, 0, 1, "One\nTwo");
                wkapp_widget(win1, 13, WW_STATUS, 2, 0, 0, 1, "Ready");
                wkapp_widget(win1, 14, WW_PROGRESS, 2, 0, 500, 0, "");
                wkapp_scroll(win1, 0, 1000, 100, 0);
                wkapp_scroll(win1, 1, 640, 200, 0);
                wkapp_flush();
            }
            else if (ev[3] == 'l') { wkapp_widget(win1, 10, WW_FIELD, 0, WWF_KEYS, 0, 1, "about:blank"); wkapp_flush(); }
            else if (ev[3] == 'm') wkapp_dialog(win1, 30, WD_MSG, 1, "AppDemo\nReally?");
            else if (ev[3] == 'i') wkapp_dialog(win1, 31, WD_INPUT, 0, "AppDemo\nYour name:\nabc");
            else if (ev[3] == 'o') wkapp_dialog(win1, 32, WD_FILE, 0, "*\n/tmp/");
            else if (ev[3] == 'k')
                wkapp_dialog(win1, 33, WD_FORM, 0,
                    "Settings\n"
                    "tab||General\n"
                    "field|1|Home page|about:welcome\n"
                    "check|2|Load images|1\n"
                    "tab||Content\n"
                    "drop|3|Font size|1|Small;Normal;Large\n"
                    "number|4|Minimum size|9|6-24\n"
                    "radio|5|Colours|0|Page;Desktop\n");
            else if (ev[3] == 'q') done = 1;
        }
    }
    uprintf("appdemo: %d done\n", ++seq);
    return 0;
}
