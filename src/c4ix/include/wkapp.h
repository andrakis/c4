// wkapp.h -- windows of a program's own on the C4IX desktop: app windows
// (plan-native-windows; docs/c4ix-desktop.md, "Application windows").
//
// A program run in the desktop (from Go, Files, or a Terminal, in the
// foreground or the background) calls wkapp_open() once: it asks the
// desktop, on the stdout it was given, for a connection of its own, two
// pipes the desktop hands it (SYS_FDGIVE). Then it opens windows, any
// number, each with its own number, and draws into memory of its own --
// surfaces, 8-bit with a palette or 32-bit -- which the desktop borrows
// once (SYS_MAPFROM) and the display reads from where they lie. A present
// names a surface and the rectangles of it that changed; the desktop draws
// just those, and says when it has read them (WE_READ): the program draws
// into that surface again only then, or into another meanwhile. Nothing of
// the pixels goes through the pipes.
//
// Everything else is records: the program's to the desktop (WA_*), the
// desktop's to the program (WE_*), each a run of 4-byte little-endian
// words -- its length in bytes, its kind, its numbers -- and, where it has
// one, its text after them, ended by a 0 and padded to a whole word. They
// are the same bytes in either word size: a 32-bit program on the 64-bit
// desktop (plan-compat32) and a 64-bit one say the same things. An address
// is two words, its low half and its high one.
//
// On the console, or over ssh, there is no desktop to ask: wkapp_open()
// answers 0, and the program does what it did before (the whole display,
// a terminal). window.h's programs get app windows through window.c.
//
// The functions are in wkapp.c, beside this file, which this includes
// unless C4IX_SHARED is defined: then a program links C4IX's shared
// libc4ix, which has them. They make system calls through the gate alone,
// as window.c does, so a program built with C4IX's libc may use them too.

#ifndef __C4IX_WKAPP_H
#define __C4IX_WKAPP_H 1

enum {
    WKAPP_VERSION = 1,
    // the program's records
    WA_HELLO = 1,      // version, word bits, int bits where the int is narrower than the word, else 0:
                       // 32 64 32 an LP64 program (c4lc -mlp64), whose palettes are ints (plan-lp64 L8d)
    WA_OPEN = 2,       // win, client w, h, flags (WF_*), 0; title
    WA_CLOSE = 3,      // win
    WA_TITLE = 4,      // win; title
    WA_EVENTS = 5,     // mask (WM_*): the events it wants besides those always sent
    WA_SURFACE = 6,    // win, sid, address low, high, w, h, pitch, fmt (8 or 32), palette low, high
    WA_PRESENT = 7,    // win, sid, how (WP_*), n, then n of x, y, w, h (in the surface; n 0: all of it)
    WA_MENU = 8,       // win, menu: the menu bar's menu (0 starts the bar again); title
    WA_ITEM = 9,       // win, menu, flags (WI_*); label, a tab before its shortcut's text
    WA_ITEMSET = 10,   // win, menu, item, flags: an item's check and grey changed
    WA_POPUP = 11,     // win, x, y; the items, one a line ("-" a rule): picked as WE_MENU, menu WK_POPUP
    WA_POINTER = 12,   // win, shape (the kit's PTR_*, gui.h's GUI_PTR_*)
    WA_LOCK = 13,      // win, on: the mouse locked to the window at a click (WE_REL)
    WA_FULL = 14,      // win, on: the window covers the screen, with no chrome
    WA_SIZE = 15,      // win, client w, h asked for
    WA_RAISE = 16,     // win
    WA_COPY = 17,      // the clipboard: the text
    WA_PASTE = 18,     // win: send the clipboard (WE_PASTE)
    WA_DRAW = 19,      // win, then window.h's drawing ops as words, the window's list from now on:
                       // [len, op, numbers...], 't' as [len, 't', x, y, rgb, size, n, bytes 4 a word] (window.c)
    WA_FLAGS = 20,     // win, flags (WF_*): resizable from now on, or not
    WA_WIDGET = 21,    // win, id, kind (WW_*; 0 takes it away), row (0, 1 above the pane, 2, 3 below),
                       // flags (WWF_*), value, weight (a stretching one's share of its row); text:
                       // a button's label, a field's text, a status's, the tabs' labels a line each
    WA_SCROLL = 22,    // win, which (0 the bar down the pane's side, 1 the one across), total, visible,
                       // position (total 0: no bar)
    WA_DIALOG = 23,    // win, id, kind (WD_*), flags; text, its parts a line each:
                       //   WD_MSG    title, the message (flags: WK_OK 0, WK_YESNO 1, WK_OKCANCEL 2)
                       //   WD_INPUT  title, the prompt, the text to start with
                       //   WD_FILE   the patterns ("*", "C (*.c)|*.c|All (*)|*"), the folder or path to start at
                       //             (flags: WDF_SAVE)
                       //   WD_FORM   title, then a control a line: KIND|ID|LABEL|VALUE|MORE, KIND one of
                       //             tab (a page, LABEL its name), field, number (MORE lo-hi), check (VALUE
                       //             0 or 1), drop and radio (VALUE the one chosen, MORE the choices, ;
                       //             between them), label (a heading) (flags: WDF_APPLY, an Apply button)
    // the desktop's records
    WE_WELCOME = 101,  // version, caps (WC_*), screen w, h
    WE_SIZE = 102,     // win, client w, h: after it opened, and once it has held still at a new size
    WE_MOUSE = 103,    // win, kind (WK_M*), x, y, button (0 left, 1 middle, 2 right), buttons held, mods
    WE_WHEEL = 104,    // win, x, y, steps (down positive), mods
    WE_KEY = 105,      // win, down, keycode, char, mods
    WE_FOCUS = 106,    // win, on
    WE_CLOSE = 107,    // win: its close box (with WM_CLOSE asked for; else the program is ended)
    WE_READ = 108,     // win, sid: the display has read what was presented: draw into it again
    WE_MENU = 109,     // win, menu, item (separators counted)
    WE_REL = 110,      // win, dx, dy, buttons: the mouse locked, moving
    WE_PASTE = 111,    // win; the clipboard's text
    WE_GONE = 112,     // win: the desktop closed it
    WE_WIDGET = 113,   // win, id, what (WV_*), value; text (a field's, for WV_ENTER and WV_ESCAPE)
    WE_SCROLL = 114,   // win, which, position: a scroll bar moved
    WE_DIALOG = 115,   // win, id, result (WK_NO 0, WK_YES 1 -- Cancel and OK -- or 2 for Apply); text:
                       // an input box's text, the file box's path, a form's values ID=VALUE a line each
    WD_MSG = 1, WD_INPUT = 2, WD_FILE = 3, WD_FORM = 4,
    WDF_SAVE = 1, WDF_APPLY = 1,
    // widgets (WA_WIDGET): kinds, flags, and what they say
    WW_BUTTON = 1,     // value: a stock icon (WI_*; 0, the text as its label)
    WW_FIELD = 2,      // an edit field, edited by the desktop
    WW_THROBBER = 3,   // value 1: turning
    WW_TABS = 4,       // value: the tab chosen; a + and an x beside them
    WW_STATUS = 5,     // a status line's text
    WW_PROGRESS = 6,   // value: 0 to 1000
    WW_LABEL = 7,
    WWF_GREY = 1, WWF_PRESSED = 2, WWF_KEYS = 4,   // KEYS: a field given the keys, its caret at its end
    WIC_BACK = 1, WIC_FORWARD = 2, WIC_RELOAD = 3, WIC_STOP = 4, WIC_HOME = 5, WIC_NEW = 6, WIC_MENU = 7, WIC_GO = 8,
    WV_PRESS = 1, WV_ENTER = 2, WV_ESCAPE = 3, WV_TAB = 4, WV_TABCLOSE = 5, WV_TABNEW = 6, WV_FOCUS = 7,
    // events a program asks for (WA_EVENTS); sizes, frames read, menus and
    // a window gone come always
    WM_MOVE = 1, WM_BUTTONS = 2, WM_KEYS = 4, WM_KEYUP = 8, WM_WHEEL = 16, WM_FOCUS = 32,
    WM_CLOSE = 64, WM_DOUBLE = 128,
    WM_DEFAULT = 15,   // move, buttons, keys and keys let go, as window.h has them
    // WA_OPEN's flags
    WF_RESIZABLE = 1, WF_CENTER = 2,
    // WA_PRESENT's how
    WP_ASIS = 0,       // the surface at the client area's corner, a pixel a pixel
    WP_SCALED = 1,     // the whole surface scaled to the client area (a game's frame)
    // WA_ITEM's flags
    WI_CHECKED = 1, WI_GREY = 2,
    // WE_MOUSE's kinds
    WK_MDOWN = 1, WK_MUP = 2, WK_MMOVE = 3, WK_MDOUBLE = 4,
    // WE_WELCOME's caps
    WC_BLIT32 = 1,
    // the most a record of either side may be, in bytes
    WKAPP_REC_MAX = 16384
};

// the functions (wkapp.c)
int  wkapp_open();                    // 1: connected (a desktop answered)
int  wkapp_caps();                    // WE_WELCOME's caps (WC_*)
void wkapp_screen(int *w, int *h);    // ... and the screen's size
int  wkapp_fd();                      // the pipe the desktop's records come on (poll(), uevwait)
int  wkapp_window(int w, int h, int flags, char *title);   // a new window's number (1 up), or 0
void wkapp_close(int win);
void wkapp_title(int win, char *title);
void wkapp_events(int mask);
// a surface: W x H pixels at PIXELS, PITCH bytes a row; FMT 8 (bytes, PAL's
// 256 colours 0x00RRGGBB in the program's own words) or 32 (0x00RRGGBB, 4
// bytes each). Sent again whenever it moves or changes size.
void wkapp_surface(int win, int sid, char *pixels, int w, int h, int pitch, int fmt, int *pal);
// present surface SID: N rectangles of it, RECTS x, y, w, h each (N 0: all)
void wkapp_present(int win, int sid, int how, int n, int *rects);
void wkapp_menu(int win, int menu, char *title);
void wkapp_item(int win, int menu, int flags, char *label);
void wkapp_itemset(int win, int menu, int item, int flags);
void wkapp_popup(int win, int x, int y, char *items);
void wkapp_pointer(int win, int shape);
void wkapp_lock(int win, int on);
void wkapp_full(int win, int on);
void wkapp_size(int win, int w, int h);
void wkapp_raise(int win);
void wkapp_copy(char *text, int n);
void wkapp_paste(int win);
void wkapp_draw(int win, int *ops, int n);   // window.h's drawing ops (window.c)
void wkapp_flags(int win, int flags);   // WF_RESIZABLE now, or not
// a widget of a row: added, or changed when its ID is sent again (KIND 0: taken away)
void wkapp_widget(int win, int id, int kind, int row, int flags, int value, int weight, char *text);
void wkapp_scroll(int win, int which, int total, int visible, int pos);
void wkapp_dialog(int win, int id, int kind, int flags, char *text);   // its answer: WE_DIALOG
void wkapp_flush();                   // what was asked, sent (a present sends it too)
// The next event: its kind (WE_*), its numbers in EV[0..7] (EV[0] the
// window), its text (WE_PASTE, WE_WIDGET, WE_DIALOG) in TEXT, at most MAX bytes with its 0; 0 for
// none yet; -1 once the desktop has gone. Never waits.
int  wkapp_poll(int *ev, char *text, int max);
// sleep until the desktop says something, or MS milliseconds have gone
void wkapp_wait(int ms);

#ifndef C4IX_SHARED
#include "wkapp.c"
#endif

#endif // __C4IX_WKAPP_H
