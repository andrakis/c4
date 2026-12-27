// blit32test.c -- GUI_BLIT32 from a C4IX program (plan-native-windows N1;
// src/c4pc/tests/test-c4ix-blit32.sh). The program takes the display, asks
// whether it has BLIT32 (GUI_CAPS 128), and draws one 64x32 surface of
// 32-bit pixels, built byte by byte (0x00RRGGBB, 4 bytes a pixel in either
// word), five ways: as it is at (10, 10); scaled 2x at (100, 10); a part of
// it (columns 16-47, rows 8-23: a damaged rectangle) at (300, 10); half off
// the display's corner at (600, 460); and once from an address that is not
// a whole pixel, at (10, 200), which the display refuses (black). Then it
// writes BLIT32-READY on the display, for the test to take its picture, and
// waits. Pixel (x, y) is red x * 4, green y * 8, blue 0x80.
//
// It carries gui.c itself (not C4IX_SHARED): the image's libgui.c4s may be
// older than BLIT32.
#include "c4ix_user.h"
#include "display.h"
#include "libjs/guest/gui.h"

enum { SW = 64, SH = 32 };

int main(int argc, char **argv) {
    char *s;
    int *ring;
    int x, y, caps, k, pitch;
    if (!gui_present()) { uprintf("blit32: no display\n"); return 1; }
    caps = *(int *)GUI_CAPS;
    uprintf("blit32: caps %d\n", caps);
    if (!(caps & GUI_CAP_BLIT32)) { uprintf("blit32: the display has no BLIT32\n"); return 1; }
    pitch = SW * 4;
    s = (char *)ualloc(pitch * SH + 16);
    ring = ualloc(65536);
    if (!s || !ring) { uprintf("blit32: no memory\n"); return 1; }
    y = 0;
    while (y < SH) {
        x = 0;
        while (x < SW) {
            k = y * pitch + x * 4;
            s[k] = 0x80; s[k + 1] = y * 8; s[k + 2] = x * 4; s[k + 3] = 0x77;   // the top byte is not a colour
            ++x;
        }
        ++y;
    }
    if (!udisplay_take(0)) { uprintf("blit32: the display is in use\n"); return 1; }
    if (!gui_attach(ring, 65536, 640, 480)) { udisplay_give(); uprintf("blit32: no display\n"); return 1; }
    gui_clear(0);
    gui_blit32(10, 10, SW, SH, s, pitch, 0, 0);
    gui_blit32(100, 10, SW, SH, s, pitch, SW * 2, SH * 2);
    gui_blit32(300, 10, 32, 16, s + 8 * pitch + 16 * 4, pitch, 0, 0);
    gui_blit32(600, 460, SW, SH, s, pitch, 0, 0);
    gui_blit32(10, 200, SW, SH, s + 1, pitch, 0, 0);
    gui_text(10, 300, 0xffffff, 16, "BLIT32-READY");
    gui_show();
    umsleep(20000);
    gui_detach();
    udisplay_give();
    uprintf("blit32: done\n");
    return 0;
}
