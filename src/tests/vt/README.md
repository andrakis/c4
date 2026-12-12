# test-vt

`make test-vt` holds C4IX's three terminal emulators to one script of escape
sequences. docs/c4ix-terminal.md describes the emulators and the sequences.

| file | what it is |
|---|---|
| `script.mjs` | the script, in parts, each saying what it checks |
| `expect.txt` | the screen all three must end with |
| `utf8.mjs` | a second script: UTF-8 output as btop writes it (box drawing, braille, blocks, arrows, Latin-1, characters cut between writes, bytes that are not UTF-8) |
| `expect-utf8.txt` | its screen on the page's terminal and the desktop grid, which keep every character in it |
| `expect-utf8-c4pc.txt` | its screen on the c4pc console, which shows CP437's nearest glyph for each |
| `test-vt.mjs` | the runner: writes `.vt/script.txt`, runs each emulator, compares |
| `vtgrid.c` | `src/winkit/textgrid.c` with the window kit's calls as stubs: a bare c4 program for libjs (and, with `--cat`, the script's bytes to the console for c4pc-host) |

## The screen format

Each emulator's final screen is written as UTF-8 text:
- 25 lines, one per row, with trailing blanks dropped. Line drawing appears
  as Unicode's box drawing characters. `script.mjs` writes no other
  character outside ASCII; for `utf8.mjs`, each emulator writes the
  characters its cells hold (the desktop grid's drawn cells as the
  characters they came from, the c4pc console's CP437 as Unicode).
- `-- cursor ROW,COL`, counted from 1.
- `-- modes appcur=A hidden=H alt=L autowrap=W`, each 0 or 1.
- `-- said TEXT`: what the emulator sent back to the program (the reply to
  `ESC [ 6 n`), with ESC written as `\e`.

A failing emulator's screen is left in `.vt/NAME.out`, and the runner prints
the lines that differ.

To change the script, change `script.mjs` and then `expect.txt` by hand. All
three must still agree. To change `utf8.mjs`, change both of its screens;
the page and the desktop must still agree.
