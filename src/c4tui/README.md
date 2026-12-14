# c4tui — a character-cell UI library for C4DOS and C4IX

c4tui is about 700 lines of strict-c4 C that give a full-screen program a
grid of cells (character plus attribute), a damage-tracked flush, a
keyboard decoder, and DOS-style widgets: boxes, windows with shadows, a
menu bar, pop-up menus, dialogs, a one-line input field and a list. It was
written for C4DOS, which offers a program the nine stock c4 builtins and
no console calls, so the library supplies what it needs itself.

It is a library, not a framework: it owns the screen and the bytes sent to
the terminal, not the program's main loop. It is used by including it as a
source file; there is no separate object.

Two decisions shape it. Each flush emits only the cells that changed since
the last one, and emits them in one write (`PUTS` on c4m, c4mp and c4bb,
where a whole frame is one instruction). The cursor is drawn into a cell
rather than placed, since `PUTS` appends a newline.

## Build

| target | produces |
|---|---|
| `make c4tui-demo.c4r` | the demo, 64-bit: `c4lc -O -conforming -P -I src/c4tui src/c4tui/demo.c` |
| `make c4tui-demo32.c4r` | the same at 32 bits (`c4sc-host32`, the compiled c4lc), for c4bb |
| `make c4tui-widgets.c4r`, `c4tui-widgets32.c4r` | the widgets demo (`widgets.c`): the check list, marks, a choice, a progress bar, wrapped text |
| `make c4ix-tuiwidgets.c4r` | the widgets demo as a C4IX program: `-D TUI_C4IX`, linked with `libc4ix.c4l` |

To use it in your own program:

    # c4lc (has a preprocessor): put #include "c4tui.c" in yourprog.c
    ./c4sc-host compile -O -conforming -P -I src/c4tui yourprog.c yourprog.c4r
    # or the same compiler interpreted:
    ./c4sp src/c4sp/lisp/c4lc.lisp -O -conforming -P -I src/c4tui yourprog.c yourprog.c4r
    # c4cc (no preprocessor): pass the library first
    ./c4cc -o yourprog.c4r src/c4tui/c4tui.c yourprog.c

The library writes its escapes as the byte 27, so it needs no
`-conforming` (the demos still build with it). A C4IX program defines
`TUI_C4IX` (`-D TUI_C4IX -I src/c4tui -I src/c4ix/include`) and links with
`libc4ix.c4l`: `c4tui-ix.c` is then its terminal. Defining
`TUI_PLAIN_C4` (through a preprocessor, e.g. c4lc's `-D`) makes the flush
use `printf` instead of `puts`, which plain c4 does not have. c4cc skips
`#` lines, so a c4cc build always takes the `puts` branch.

## Run

    ./c4m load-c4r.c -- c4tui-demo.c4r
    node src/c4bb/sim/cli.js -i -d <disk> c4tui-demo32.c4r

Alt-F / Alt-E / Alt-H open the menus, F2 a dialog, F3 a list, F4 an input
field, Esc quits.

## Test

`make test-c4tui` (not in `make test`) feeds a fixed key sequence to the
demo on native c4m and on c4bb, compares both outputs byte for byte with
`tests/expected/demo.txt`, and checks that the second frame is short,
which fails if the flush stops being incremental. It then does the same
for the widgets demo (`tests/expected/widgets.txt`), and runs it on C4IX
under c4m with the same keys given by `-k` (`widgets-ix.txt`): the ticks,
a group folded and opened, a default marked, the screen size changed and
a progress bar run, and what was chosen printed at the end.

## Layout

| file | what |
|---|---|
| `c4tui.c` | the library: grid, attributes (DOS layout, fg low nibble / bg high), flush, key decoder, widgets |
| `demo.c` | every widget, driven from a menu bar; also the manual test |
| `c4tui-ix.c` | the terminal on C4IX (`-D TUI_C4IX`): raw keys from the console, a desktop Terminal or a pty; the size from TIOCGWINSZ |
| `widgets.c` | the installer's widgets, and their test |
| `tests/expected/widgets.txt`, `widgets-ix.txt` | their golden output, C4DOS's and C4IX's |
| `tests/expected/demo.txt` | the golden output for `test-c4tui` |

## Hosts

- **c4m, c4mp, c4bb**: `puts` exists; the default build.
- **Plain c4**: needs a build with `TUI_PLAIN_C4` defined; no make target
  builds one.
- **C4IX** (`-D TUI_C4IX`): a frame is one `write`. The keys are raw by
  `ESC _ T r ESC \` on the console (the PC's screen, COM1) and a desktop
  Terminal, as top asks, or through a pty's termios (an ssh login), given
  back at the end; Ctrl-C stays an interrupt. Waiting for a key sleeps
  (`uevwait`). `tui_termsize()` is TIOCGWINSZ's answer, or 0 on the
  console.
- **Keys**: input comes from a second descriptor opened non-blocking on
  `/dev/tty`, never a blocking read of fd 0. On c4bb, a program that opens
  `/dev/tty` gets raw keys (arrows, function keys, Alt-letters) from both
  `cli.js` and the web terminal.

## Limits and known issues

- Boxes are ASCII (`+ - |`); c4bb's terminal stores one byte per cell.
- The screen size is declared (`tui_init(w, h)`, 80x25 by default in the
  demo); on C4IX `tui_termsize()` says a Terminal's or a pty's, not the
  console's.
- Esc and the start of an arrow-key sequence are the same byte; the
  decoder waits `TUI_ESCWAIT` polls to tell them apart.
- `tui_input` is a single line.

## Docs

[docs/c4tui-design.md](../../docs/c4tui-design.md) has the API and the
design.
