// ringwrap.c -- the display's command ring past 2^31 and 2^32 words
// (test-c4pc-ringwrap.sh). The guest's count of words written, gui_out[1],
// never stops rising; the control on Cyron drew nothing more once its
// desktop had written about 2^31 words (vm0-frozen-1229, -1231): the host
// read and wrote the counts as 32 bits, giving the 64-bit guest a negative
// tail (no room again, every command dropped), and took the place in the
// ring as the count modulo its size, which jumps when a 32-bit count wraps.
// This starts the counts a few rings short of the boundary -- the count a
// whole number of rings, where the place is 0 either way -- draws past it,
// and ends on green over the whole display, which the shot must show.
//   ringwrap      the boundary the word's: 2^31 at 64 bits, 2^32 at 32
#include "c4ix_user.h"
#include "gui.h"

extern long *gui_out;
extern int gui_at;

enum { RING = 65536, W = 320, H = 200 };

int main(int argc, char **argv) {
    long *region;
    int cap, x, r, i, j, rounds, wide;
    if (!gui_present()) { uprintf("ringwrap: no display\n"); return 1; }
    if (!udisplay_take(0)) { uprintf("ringwrap: the display is in use\n"); return 1; }
    region = (long *)malloc(RING);
    if (!gui_attach(region, RING, W, H)) { uprintf("ringwrap: the display refused the ring\n"); return 1; }
    cap = gui_out[0];
    wide = sizeof(long) == 8;
    if (wide) {
        // a whole number of rings, four short of 2^31
        x = (2147483647 / cap) * cap - 4 * cap;
    } else {
        // four rings short of 2^32, a whole number of them: 2^32 - (2^32 mod cap) - 4 cap, as 32 bits
        r = (2147483647 % cap + 1) % cap;
        r = (r * 2) % cap;
        x = 0 - r - 4 * cap;
    }
    gui_out[1] = x; gui_out[2] = x; gui_at = 0;
    uprintf("ringwrap: %d-bit words, ring %d words, the counts from %d\n", wide ? 64 : 32, cap, x);
    rounds = 40;
    i = 0;
    while (i < rounds) {
        j = 0;
        while (j < 600) { gui_rect(j % W, (j / W) * 8, 8, 8, (i * 4 + j) & 255); ++j; }
        gui_show();
        ++i;
    }
    gui_rect(0, 0, W, H, 0x00ff00);
    gui_show();
    gui_flush();
    uprintf("ringwrap: written to %d, read to %d: %d words past the start\n", gui_out[1], gui_out[2], gui_out[1] - x);
    // every command written: 600 squares of 8 words a round, the last square, 41 presents
    if (gui_out[1] - x < rounds * 600 * 8 + 8 + 41 * 3) uprintf("ringwrap: %d words written, short of %d: commands dropped\n", gui_out[1] - x, rounds * 600 * 8 + 8 + 41 * 3);
    else if (gui_out[1] != gui_out[2]) uprintf("ringwrap: the display has not read it all\n");
    else uprintf("ringwrap: done\n");
    return 0;
}
