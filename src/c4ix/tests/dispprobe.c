// dispprobe.c -- the display's hand-over seen from outside (include/display.h:
// DISP_INFO, DISP_NOTE, DISP_RECLAIM; test-c4pc-ringwrap.sh runs it). It
// takes the display as the desktop does (giving way), a child asks for it,
// it gives way; INFO says who has it and who gave way; RECLAIM refuses
// while the child lives; the child ends without giving it up, and the
// display comes back; given up, nobody has it, and RECLAIM takes it.
#include "c4ix_user.h"

static int bad;
static void want(char *what, int got, int expect) {
    if (got != expect) { uprintf("dispprobe: %s is %d, not %d\n", what, got, expect); bad = 1; }
}

int main(int argc, char **argv) {
    int me, kid, n;
    me = getpid();
    want("TAKE, giving way", udisplay_take(DISP_YIELDS), 1);
    want("INFO holder", udisplay(DISP_INFO, 0), me);
    want("INFO live", udisplay(DISP_INFO, 5), 1);
    kid = ufork();
    if (kid == 0) {
        udisplay_take(0);
        umsleep(300);
        uexit(0);
    }
    n = 0;
    while (udisplay(DISP_STATE, 0) != 1 && n < 500) { umsleep(10); ++n; }
    want("YIELD", udisplay(DISP_YIELD, 0), 1);
    udisplay(DISP_NOTE, 1);
    want("STATE aside", udisplay(DISP_STATE, 0), 2);
    want("INFO holder (the child)", udisplay(DISP_INFO, 0), kid);
    want("INFO gave way", udisplay(DISP_INFO, 1), me);
    want("RECLAIM while the child lives", udisplay(DISP_RECLAIM, 0), 0);
    uwait(kid);
    want("STATE, the child gone", udisplay(DISP_STATE, 0), 0);
    udisplay(DISP_NOTE, 0);
    udisplay_give();
    want("INFO holder, given up", udisplay(DISP_INFO, 0), 0);
    want("RECLAIM, nobody has it", udisplay(DISP_RECLAIM, 0), 1);
    want("INFO holder, taken back", udisplay(DISP_INFO, 0), me);
    udisplay_give();
    if (!bad) uprintf("dispprobe: ok\n");
    return bad;
}
