// display.h -- libjs's whole display, taken from the desktop and given
// back, as a DOS game took the screen from Windows 3 to 98.
//
// libjs's display (libjs/guest/gui.h) serves one program at a time, and
// the desktop is usually that program. A game that draws on the display
// itself (Wolfenstein 3D, or raycast -G) asks the kernel for it first;
// the desktop gives way within a frame or two -- its windows' programs
// run on, unseen -- and has it back, and draws everything again, when
// the game gives it up or ends:
//
//   if (!udisplay_take(0)) { printf("the display is in use\n"); return 1; }
//   gui_attach(ring, 65536, 640, 480);
//   ...
//   gui_detach();
//   udisplay_give();
//
// udisplay_take answers 1 when the display is the caller's, and 0 when a
// program that does not give way has it. DISP_YIELDS says the caller
// will give way in turn, as the desktop does: it then watches
// udisplay(DISP_STATE, 0), which is 1 when another asks, yields with
// udisplay(DISP_YIELD, 0), and is 2 until it has the display back (0).
// src/c4ix/sys.c, "The display", has the kernel's half.
//
// Alt+Tab: where the display keeps a screen for each program (libjs's,
// c4pc's), Alt+Tab while a game has it over the desktop parks the game --
// it is stopped, its screen kept -- and gives the desktop the display
// back. The desktop lists the parked with udisplay(DISP_PARKED, i), the
// i'th one's task id or 0 past the last, and gives way to one with
// udisplay(DISP_RESUME, id), 1 when it did; it then stands aside as for a
// game that asked. The game goes on as if nothing had happened.
//
// C4IX only: a program for the bare machine as well must know where it
// is before it asks (Wolfenstein 3D's plat-c4ix.c does).
//
// Seen from outside (the control's INFO, `vm info 0`): udisplay(DISP_INFO, K)
// is K 0 who has it, 1 who gave way to it, 2 who asks, 3 how many are
// parked, 4 the screen shown, 5 1 if who has it is a live task (or nobody
// has it: 0). DISP_NOTE puts the caller's word on the kernel's log: 1 it
// stands aside, 0 it has the display back. DISP_RECLAIM, for the desktop
// standing aside: when the task that has the display is gone, or nobody
// has it, the display is the caller's (1), and the kernel's log says so;
// 0 while a live task has it.

// libjs's display, taken from the desktop and given back (include/display.h)
#ifndef __C4IX_DISPLAY_H
#define __C4IX_DISPLAY_H 1
enum { DISP_TAKE = 0, DISP_STATE = 1, DISP_YIELD = 2, DISP_GIVE = 3, DISP_PIN = 4, DISP_PARKED = 5,
       DISP_RESUME = 6, DISP_INFO = 7, DISP_NOTE = 8,
       DISP_RECLAIM = 9, DISP_YIELDS = 1 };
int  udisplay(int op, int flags);
int  udisplay_take(int flags);
void udisplay_give();
#endif
