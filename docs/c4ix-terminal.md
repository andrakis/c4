# C4IX's terminals and the `c4ix` terminal type

C4IX draws text programs in three terminal emulators of its own. Since
2026-12-11 (milestone E0 of the editors plan) all three understand the same
set of escape sequences, enough for full-screen editors: vi, nano, mc and vim
through ncurses. The `c4ix` terminfo entry describes exactly that set, and
`make test-vt` holds the three emulators to it.

## The three emulators

| | where | code |
|---|---|---|
| the page's terminal pane | libjs's page, under the machine | `src/c4bb/web/panels.js`, class `Terminal` |
| the desktop's Terminal | a window of C4IX's desktop (libjs, c4pc) | `src/winkit/textgrid.c`, used by `src/c4ix/user/desktop/term.c` |
| the c4pc console | the PC's text screen, or its framebuffer; also a text guest's screen, attached or in Machines | `src/c4pc/pc/vterm.h`, used by `pc.c` and `hv.c` |

A real terminal (c4pc-host's or node's own, PuTTY on COM1, an ssh client)
needs none of this.

## The sequences

`CSI` is `ESC [`. A count left out is 1.

| sequence | what it does |
|---|---|
| `CR`, `LF`, `BS`, `HT` | LF returns the carriage too (the emulators do a tty's `\n` → `\r\n` themselves); tabs every 8 columns |
| `CSI r;c H`, `CSI n A/B/C/D`, `CSI n E/F`, `CSI n G`, `CSI n d` | cursor moves. Up and down stop at the scroll region's edge when they start inside it |
| `CSI J`, `CSI K` (0, 1, 2) | erases |
| `CSI ... m` | SGR: bold, underline, reverse, the 16 colours (and 256 and 24-bit in two of them) |
| `CSI t;b r` | the scroll region (no arguments: the whole screen); the cursor goes home |
| `ESC D`, `ESC M`, `ESC E` | index, reverse index (each scrolls the region at its edge), next line |
| `CSI n S`, `CSI n T` | scroll the region up or down |
| `CSI n L`, `CSI n M` | lines in and out at the cursor's row, inside the region; the cursor to column 1 |
| `CSI n @`, `CSI n P`, `CSI n X` | characters in, out, and blanked at the cursor |
| `ESC 7` / `ESC 8`, `CSI s` / `CSI u` | the cursor saved and restored, with its attributes and character set; the main screen's and the alternate one's apart |
| `CSI ? 1049 h/l` (and `47`, `1047`) | the alternate screen; `1049` saves the cursor first and restores it after |
| `CSI ? 1 h/l` | the cursor keys, Home and End as `ESC O A` ... instead of `ESC [ A` |
| `ESC ( 0` / `ESC ( B` | DEC's line drawing for `` ` `` to `~`, and back to ASCII |
| `CSI ? 7 h/l` | autowrap: off, the last column is written over |
| `CSI ? 25 h/l` | the cursor shown or hidden |
| `CSI 6 n`, `CSI 5 n` | the cursor's place (`ESC [ row ; col R`) or "OK" (`ESC [ 0 n`), sent back as if typed |
| `CSI ? 1000 h/l`, `1002`, `1003` | the mouse to the program: its buttons and wheel; and moves with a button held (`1002`); and every move (`1003`). The Terminal only (below) |
| `CSI ? 1006 h/l` | the mouse reported as `CSI < b ; col ; row M` (`m` on release) rather than `CSI M` and three bytes |
| `ESC c` | everything as new |

Wrapping waits: writing the last column arms a wrap that the next printable
character takes (`xenl`), so a program can write the bottom right cell without
the screen scrolling. Sequences other than these are read and dropped: `ESC =`
and `ESC >`, `CSI > c`, OSC strings
(`ESC ] ...` to BEL or `ESC \`: a window's title) and the like.

How each draws the line drawing:
- **the page:** Unicode's box drawing characters, in the page's font.
- **the Terminal:** lines, corners, tees and scan lines drawn as rectangles
  (the desktop's fonts are Latin-1); degree, plus-minus, pound and bullet as
  their Latin-1 characters; the rest as near ASCII. A copy or a selection
  shows `+ - |`.
- **c4pc:** CP437's glyphs, which the VGA font has.

## Characters

Output is UTF-8 in all three. A byte sequence that is not UTF-8 (a lone
byte past 127, a character cut short by an escape sequence) is read a byte
at a time as before: Latin-1 on the page and in the Terminal, CP437 on
c4pc. A character cut between two writes is put together.

- **the page:** every character, in the page's font; a wide one (CJK,
  emoji: wcwidth's East Asian ranges) takes two cells.
- **the Terminal:** Latin-1 in its font. Drawn rather than written, as the
  line drawing is: box drawing (heavy and double lines as light ones), the
  rounded corners, braille (its 2 by 4 dots), the block elements
  (`U+2580` to `U+259F`: halves, eighths, shades, quadrants), `■ ▲ ▼`, the
  arrows `← ↑ → ↓ ↵` and superscript digits. A few punctuation marks (dashes,
  curly quotes, bullets) as their ASCII or Latin-1 kin; anything else as
  `?`, two for a wide one. A copy shows drawn cells as ASCII: `. # : ^ v < >`.
- **c4pc:** CP437's nearest glyph: box drawing as its single and double
  lines, blocks and shades as `▀▄█▌▐░▒▓`, braille as a shade by how many of
  its dots are set, Latin-1 where CP437 has it, `■ ▲ ▼ ← ↑ → ↓`; `?` for
  the rest. Enough for btop's tty mode (`btop -t`).

That covers what btop draws (andrakis/c4-btop). The entry says nothing
of UTF-8: a program decides it from the locale (C4IX's is unset; btop
assumes UTF-8 there).

## The mouse

The Terminal reports the mouse to a program that asks for it (`CSI ? 1000
h` and the rest, above), as xterm does: a press as button 0, 1 or 2 (left,
middle, right) and its release as 3 (`1006`: as the button, with `m`); a
move as 32 plus the button held (35 with none, `1003` only), once a cell;
the wheel as 64 up and 65 down; with 8 added for Alt and 16 for Ctrl. With
Shift held, the mouse selects text as it does when nothing asked for it.
The page and c4pc read the sequences and drop them.

With `CSI ? 1016 h` as well as `1006` (SGR pixels, as xterm has it), the
Terminal reports the pointer in pixels from 1 instead of cells, a move at
every pixel. `doom -term` asks for it (plan-termgame), to turn finely.

### Where each emulator differs

- **Scrollback.** The page and the Terminal keep one. A line scrolls into it
  only when the scroll region is the whole screen and the main screen is
  shown; what scrolls inside a smaller region, or on the alternate screen,
  is gone. The page's screen is the last 25 of its lines: a program that sets
  a scroll region or takes the alternate screen first gets 25 of them.
- **ED 2** (`CSI 2 J`) on the page moves the cursor home as well; the others
  leave it. The terminfo entry's `clear` homes first anyway.
- **Erase colour.** The Terminal and c4pc erase in the current background,
  the page in none. The entry does not claim `bce`, so ncurses never relies on
  it.
- **Underline** (`CSI 4 m`): the page and the Terminal underline every
  character, c4pc's console only blanks (its cells are the VGA's 16 bits: an
  underlined blank is a character of its own, drawn as a line, and as an
  underscore on the VGA's text screen). vim's SpaceHi shows tabs so.

## Keys

All three send an xterm's keys:

| key | sends |
|---|---|
| Up, Down, Right, Left | `ESC [ A` ... `ESC [ D`, or `ESC O A` ... after `CSI ? 1 h` |
| Home, End | `ESC [ H`, `ESC [ F`, or `ESC O H`, `ESC O F` after `CSI ? 1 h` |
| Insert, Delete, PgUp, PgDn | `ESC [ 2 ~`, `ESC [ 3 ~`, `ESC [ 5 ~`, `ESC [ 6 ~` |
| F1–F4 | `ESC O P` ... `ESC O S` |
| F5–F12 | `ESC [ 15 ~`, `17`, `18`, `19`, `20`, `21`, `23`, `24 ~` |
| Backspace | DEL (127) |
| Alt with a key | `ESC` and the key |
| Ctrl with a letter, or with `[` `\` `]` `^` `_` | its control code; as on an xterm, Ctrl-/ is `_`'s and Ctrl-6 `^`'s |

The page decides keys in its worker (`libjs/keys.js`), and the page tells it
whether the pane wants `ESC O` keys. The Terminal decides them in `term.c`,
which asks the grid. c4pc decides them in `pc.c`'s `kbd_irq` for the PS/2
keyboard, asking `hv_appcur()` when a text guest has the keys, and in `hv.c`'s
`text_input` for keys typed in Machines' view.

**Ctrl-C** is the machine's interrupt, unless the program at the terminal has
turned signals off: termios without `ISIG` as well as without `ICANON`, which is
how nano, vi and anything that calls ncurses's `raw()` run. Then it is a 3 like
any other key (nano cancels a question with it). libc's `tcsetattr` says so to
the console or the Terminal with `ESC _ T k ESC \` after the `ESC _ T r ESC \`
of raw keys. Until E5 it was always an interrupt there: the desktop's Terminal
went back to editing lines with nano still running in it. Over ssh it is the
pty's `ISIG`, as anywhere.

c4pc's PS/2 keyboard sent only the arrows, Home, End and Delete until E0, and
Backspace was `^H`. It now sends the whole table. The keypad's `-` and `+` are
characters again.

### The kitty keyboard protocol (the Terminal)

A program in raw mode may ask the Terminal for the kitty keyboard protocol's
keys, which say when a key is let go, as a game needs (plan-termgame T5;
`doom -term`). The grid keeps the protocol's flags: `CSI > F u` pushes them
(eight deep), `CSI < N u` pops N, `CSI = F ; M u` sets them (M 1 to F, 2 or-ed
in, 3 taken out), and `CSI ? u` asks, answered `CSI ? F u`. Of the flags,
1 tells keys apart, 2 adds repeats and releases, and 8 makes every key an
escape. `term.c` sends keys through `tg_kitty_key` (textgrid.c):

| key | sends |
|---|---|
| a key that types, with 8 (or with 1, Esc and any held with Ctrl or Alt) | `CSI CP ; MODS : EV u`, CP its code point unshifted (`w` 119, Enter 13, Tab 9, Backspace 127, Esc 27) |
| Shift, Ctrl, Alt alone, with 8 only | `CSI 57441 u`, `57442`, `57443` |
| the cursor keys, Home, End, F1–F4 | `CSI 1 ; MODS : EV A` ... `D`, `H`, `F`, `P` ... `S` |
| Insert, Delete, PgUp, PgDn, F5–F12 | `CSI N ; MODS : EV ~`, N as above |

MODS is 1, plus 1 for Shift, 2 for Alt and 4 for Ctrl. EV is 1 for a press, 2 for a
repeat and 3 for a release; 2 and 3 come only with flag 2. Both are left out when
they are 1. Without 8, a key that types goes as above (its release not at all),
and so does a key with no character pressed with nothing held. Ctrl-C goes as
`CSI 99 ; 5 u` once the program has turned `ISIG` off (`ESC _ T k`). The flags
are the program's: the shell's prompt coming back clears them, and the shell's
line editor (`ESC _ T e`) never hears kitty keys. The page and c4pc don't
know the protocol: they ignore the requests and don't answer `CSI ? u`, so a
program that waits for the answer behind a `CSI c` sees that.

## Sizes

- **The page:** 25 by 80, fixed.
- **The Terminal:** its window's size, through `SYS_WINSZ` (280) on its pipes,
  with `SIGWINCH` when it changes (docs/c4ix-ssh.md has the details).
- **The console:** `TIOCGWINSZ` (and `uioctl`, `stty size`) on the console
  says 25 by 80. That is c4pc's real screen and the page's pane. Under
  c4pc-host or node's cli, the console is the host's terminal, whose size C4IX
  cannot see, and 25 by 80 is a default there. `SYS_WINSZ`'s set on the
  console changes what it says.

## What is a terminal

libc's `isatty` (`posix.c`) says yes to the console, to a pty's slave or
master, and to a pipe that has a terminal's size. Only a desktop Terminal
gives its pipes a size, and it does that before it starts what runs there
(`term.c`, `start` and `term_adopt`), so that program sees a terminal from
its first instruction. Anything else gets 0 and `ENOTTY`, as on Linux: a
file, `/dev/null`, a socket, `ssh -T`'s pipes, or a pipe a shell made
(`ls | cat`, `$( … )`). A closed fd gets `EBADF`. sh's `test -t` asks the
same question (`uwinsize`), and so do `tcgetattr` and `ioctl`, through
`isatty`.

Until December 2026, `isatty` said yes to fds 0 to 2, whatever they were,
and otherwise yes only to a pty. A program whose output went to a file or a
pipe then wrote as if to a screen: Busybox `ls` in columns, progress meters and
colours. On the bare machine and under C4DOS, 0 to 2 are the console, and
`isatty` (`bareu.c`) still says yes to them alone.

## `TERM` and the terminfo entry

C4IX's init starts with `TERM=c4ix` in its environment (`task.c`,
`task_create`, as `boot.c` makes it), and everything started from the
console inherits it.
An ssh login gets its client's `TERM` from Dropbear.

The desktop sets `TERM=c4ix-256color` itself before its first Terminal
starts a program (`term.c`, `term_type`), so its Terminals say so even when
the desktop was started from an ssh login, and it drops any `COLORTERM` it
was given (the Terminal draws 24-bit colours as the nearest of its 256, so
it claims none). It sets its own environment, the
kernel's copy that `spawn` hands on, with `SYS_ENVIRON`'s set form (`args[0]`
1, `libc4ix`'s `uenviron_set`): the kernel copies the vector as `execve`
copies one, maps the copy into the task's space under the MMU
(`mmu_adopt_env`) and frees the old one. libc's `setenv` changes only libc's
own copy, which `execv` passes and `spawn` does not.

The entry's source is `src/c4ix/terminfo/c4ix.ti`, written for C4IX from the
table above. test-vt checks it with the host's `tic -c`. The compiled database
is `/usr/share/terminfo`, from the ncurses port (`ports/ncurses`,
`make ncurses-terminfo`: the build host's `tic`): `c4ix` and
`c4ix-256color`, and for ssh logins
`ansi`, `dumb`, `linux`, `putty`, `putty-256color`, `screen`,
`screen-256color`, `tmux`, `tmux-256color`, `vt100`, `vt102`, `vt220`,
`xterm`, `xterm-256color` and `xterm-color`, from that ncurses's
`misc/terminfo.src`. Without the port the disk has none. test-ncurses reads
every entry there with ncurses's `demo_terminfo`.

The entry claims 8 colours (`setaf`/`setab` with `CSI 3n m`/`CSI 4n m`).
The emulators do more, but 8 is what every one of them draws the same way.

`c4ix-256color` is `c4ix` with xterm's 256 colours (`colors#256`,
`pairs#32767`, `setaf`/`setab` as `xterm-256color` has them: `CSI 3n m`,
`CSI 9n m`, `CSI 38;5;N m`), what the desktop's Terminal draws; the
desktop's Terminals have it. Until 2026-12-27 they said `c4ix`, and vim,
nano and mc there kept to 8 colours.

**`ttyname` and btop's tty mode.** libc names a terminal that is no pty
`/dev/tty`: the console, and also the Terminal's pipes (`less`'s keys,
Busybox patch `0030`, count on that). Upstream btop takes `/dev/tty...`
for Linux's text console and draws in its tty mode there: 16 colours, ASCII
graphs and no braille. btop's port (`ports/btop`, `real_tty` in
`c4/src/btop.c`) now takes only the console for one, a character device, and
not a pipe, so in a Terminal it draws as over ssh: braille graphs, rounded
boxes and its theme's colours, which the Terminal draws as the nearest of
its 256. On the console it still runs in tty mode, as c4pc's needs.

The Terminal also answers DECRQM (`CSI ? N $ p`, answered `CSI ? N ; S $ y`, S
1 set, 2 reset, 0 not known) for modes 1, 7, 25, 47/1047/1049, 1000, 1002,
1003, 1006, 1016 and 2026. It also keeps synchronized output: after `CSI ?
2026 h`, the window is drawn again only at `CSI ? 2026 l`, or after 200 ms,
so a frame is never shown half written. None of these is in the entry: a
program asks for them itself.

**Not yet:** the mouse on the page and c4pc, insert mode (`CSI 4 h`),
settable tab stops, characters underlined on c4pc.

## test-vt

`make test-vt` (`src/tests/vt/`) feeds one script of escape sequences,
`script.mjs`, to each emulator:
- **page:** panels.js's `Terminal`, in node, three bytes per write;
- **desktop:** `textgrid.c` with stubs for the window kit (`vtgrid.c`), built
  by c4lc into `.vt/vtgrid.c4r` and run by libjs's `cli.js`, five bytes per
  feed;
- **c4pc:** `c4pc-host --vt FILE`, which draws its console's output on a
  `vterm.h` screen and writes that screen to FILE at the end; `vtgrid.c4r
  --cat` writes the script to the console.

Each final screen must equal `expect.txt`. A second script, `utf8.mjs`
(UTF-8 as btop writes it), goes to each too: the page's and the desktop's
screens must equal `expect-utf8.txt`, c4pc's `expect-utf8-c4pc.txt`. Then
the desktop grid's mouse reports (`vtgrid.c4r --mouse`): a press, a drag,
a release and the wheel in both forms, and none once the program says
`CSI ? 1002 l`. test-vt then runs C4IX on
c4pc-host, when this tree's images are built, where `echo $TERM` must say
`c4ix` and `stty size` `25 80`; checks libjs's keys with `ESC O` on and off;
and checks the terminfo entry with `tic -c`. test-desktop checks that a
Terminal's programs see `TERM=c4ix-256color` and no `COLORTERM`;
test-desktop-termcap, that a Terminal draws its cursor and hides it for
`CSI ? 25 l`, that vim shows its cursor there, and that btop draws there
with braille and more than 16 colours.
`src/tests/vt/README.md` describes the screen format.
