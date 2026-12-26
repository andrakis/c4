// termfb.h -- a game's 8-bit frames as a terminal's 256 colours, two
// pixels a cell as upper half blocks (U+2580), only the cells that changed
// sent (helios ~/gate/plans/plan-termgame.md). Plain C, for gcc and c4lc.

#ifndef TERMFB_H
#define TERMFB_H

// termfb_init's flags
enum {
    TF_POINT    = 1,    // one sample a pixel, not the average of up to 2x2
    TF_NOASPECT = 2,    // the frame's own pixels square, not shown 4:3
    TF_NOSYNC   = 4,    // no synchronized output (ESC [ ? 2026 h ... l)
    TF_STATS    = 8     // keep every frame's size, for termfb_report
};

// TF_HUD rows at the bottom are the game's text (termfb_hud), not the view
enum { TF_HUD = 1 };

// Out to FD, a terminal of COLS x ROWS cells. 1, or 0 with no memory.
int  termfb_init(int fd, int cols, int rows, int flags);
// A new size: the next frame is drawn whole.
int  termfb_resize(int cols, int rows);
// A frame: W x H 8-bit pixels, PAL 256 0x00RRGGBB words. The bytes it
// wrote; -1 when the write failed.
int  termfb_frame(unsigned char *px, int w, int h, int *pal);
// The bytes the next frame would write go to a buffer instead of FD when
// this is given (tests): termfb_out(buf, cap) and termfb_frame returns the
// length. buf 0 sends to FD again.
void termfb_out(char *buf, int cap);
// The grid the last frame left: two bytes a cell, top then bottom
// colour, row by row, COLS x (ROWS - TF_HUD).
unsigned char *termfb_grid(void);
// The nearest of xterm's colours 16-255 to R, G, B (0-255 each).
int  termfb_nearest(int r, int g, int b);
// One line to stdout: frames, bytes, and a frame's mean, median, 99th
// percentile and largest. Needs TF_STATS.
void termfb_report(char *name);
// The HUD row's text from the next frame on (ASCII, cut to the width):
// sent with a frame when it has changed, light grey on black.
void termfb_hud(char *text);
// The terminal as it was: colours, the cursor shown.
void termfb_close(void);

#endif
