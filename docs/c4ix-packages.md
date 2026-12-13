# C4IX packages

The games, ports and services are packages. You install and remove them
from C4IX's command line, from a folder, the install CD or a repository on
the network. This page has four parts:
- what a package is;
- how the build makes them;
- what may and may not be in one;
- (from step P2) the `pkg` command.

The plan, with its steps and the decisions behind them, is
`~/gate/plans/plan-packages.md` on the build host.

## What a package is

A package is one file, `NAME_VERSION_ARCH.pkg`: a ustar archive, gzipped.
C4IX's own `tar` lists and unpacks one as it is. Its first four members
describe it:

| member | what |
|---|---|
| `+PKG` | the manifest, `key: value` lines (below) |
| `+FILES` | one line a file: `/PATH SIZE SHA256` |
| `+LINKS` | one line a hard link: `/NEWPATH /PATH` |
| `+APPS` | its lines for `/etc/desktop.apps`, the desktop's Go menu |

The files follow, at their paths in C4IX's tree without the leading `/`:
`usr/games/doom/doom.c4r`.

In `+FILES`, `+LINKS` and the installer's lists, some characters in a path
are written as `/etc/fstab` writes them, because fields are split at
spaces:

| character | written as |
|---|---|
| backslash | `\\` |
| space | `\040` |
| tab | `\011` |
| newline | `\012` |

Only a few source files have any (Shadow Warrior's Xcode files).

`+PKG`:
```
name: doom-32
version: 0-c4.21
arch: ix32
group: games-3d
summary: Doom, id Software's 1993 shooter (doomgeneric)
description: doomgeneric's Doom, compiled by c4lc, with sound. Plays id's
 shareware episode (doom-shareware) or your own IWAD from /home/doom
 (Go > Games > Doom > Your files).
recommends: doom-shareware
provides: doom
size: 1351204
licence: GPL-2.0
publish: yes
```
- `size:` is in bytes: what the files take, installed.
- A line that starts with a space continues the key before it.
- `depends:` names packages that must be installed first.
- `recommends:` names packages that are installed with it unless asked
  not to be.
- `provides:` names what it stands in for.

**Arch.** A program compiled for one word size does not run on the other,
so a package is one of three:
- `ix32`, for 32-bit C4IX;
- `ix64`, for 64-bit C4IX;
- `all`: data only, the same bytes for both (WADs, GRPs, paks, story
  files, sources, groups).

**Names.** A program's package is named for its word size: `doom-32`,
`vi-64`. Each one also *provides* the plain name, so all of these name
`doom` and get the running system's (or `--arch`'s):
- `pkg install doom`;
- a group's `depends: doom`;
- `zork`'s `depends: frotz`.

Data keeps its plain name (`doom-shareware`, `zork`, `doom-source`).
The file is `NAME_VERSION_ARCH.pkg`: `doom-32_0-c4.21_ix32.pkg`. Every
game is built at 32 bits only so far. The 64-bit system has the ports
(`vi-64`, `btop-64`) and, from P1b, its own packages.

**Version.** `UPSTREAM-c4.N`:
- UPSTREAM is the program's own version where we know it (`btop`
  1.4.8, `doom-shareware` 1.9), else 0.
- N is the number of commits on the game's or port's repository (the
  c4 tree's, for a group).

Versions compare part by part, numbers as numbers.

**What there is.** A game's program and its shareware data are separate
packages:
- the program, `doom-32`, recommends its data;
- the data, `doom-shareware`, arch `all`.

So a game you own plays from your files in /home/NAME without the
shareware package. It reaches you as today: the page's Uploads, or scp.
Every game and port also has a `NAME-source` package, arch `all`, group
`sources`: the repository's files at /usr/games/NAME or /usr/ports/NAME,
where the IDE's Code tab finds them. Super Blit Kart has no package at
all (`omit: yes`): the licence on its art is not settled, so it stays on
the live disk only.

| group | packages |
|---|---|
| games-3d | quake doom wolf3d duke3d blood sw rott, and their `-shareware` |
| games-arcade | tyrian (the game only; Tyrian 2.1's data is yours to add) |
| games-cards-puzzles | ace puzzles |
| games-text | bsdgames advent frotz zork |
| tools | vi btop |
| (none) | pdcurses (its demos) |

Each group is a package too, holding nothing and depending on its members;
`games` depends on every game group. The installer
(docs/c4ix-install.md) lists the games one per line: ticking one installs
the program and its `-shareware` package.

## How the build makes them

```
make c4ix-pkgs          # .c4pc/pkgs/{ix32,ix64,all}/*.pkg and INDEX
make test-pkgs-build    # ... and checks them
```

What feeds it:
- **`pkgs/NAME.txt`** (pkgs/README.md) says which entries of a game's or
  port's own `c4ix.vfs.txt` block go into which package. That block is the
  same one `src/c4bb/tests/vfs-games.py` splices into the disk's manifest,
  so the packages and the disk cannot disagree about what a game is.
- **`tools/mkpkg.py`** resolves each entry against the built disks:
  - `$(C4PC_IMAGES)/disk`, made by build-images.sh, at 32 bits;
  - `.c4pc/disk64`, made by disk64.sh, at 64 bits.

  It refuses:
  - an entry no package takes;
  - a file two packages take;
  - a file from outside the disks.
- **The `/usr/games/bin` names** are worked out as vfs-games.py does.
- **The menu lines** are the block's `#@app` lines. An `#@app-if PATH` line
  is kept only where some package holds PATH. That is how Tyrian 2.1's
  menu entry stays out: its data is never packaged.

The output is reproducible: fixed owners, modes and times (the
repository's last commit), and gzip's time 0. The same tree gives the same
bytes.

**`.c4pc/pkgs/INDEX`** has one stanza a package: its `+PKG`, plus `kb:`
(installed KB), `file:` and `sha256:`. A blank line ends each stanza.
Reading it needs no unpacking, which is what the installer's lists and
`pkg search` read. **`.c4pc/pkgs-public`** is the same for the `publish:
yes` packages only. That set goes on the CD, and into any repository
outside the LAN. **`.c4pc/pkgs-lists/NAME.list`** holds each
package's paths.

**test-pkgs-build** checks:
- two runs give the same bytes;
- each package's layout, sizes and SHA-256s, and INDEX's;
- the public set is exactly the `publish: yes` packages;
- the packages' `/usr/games/bin` names and menu lines are the disk's own
  (`c4ix.vfs.txt`, `c4ix-desktop.apps`);
- a private file, planted by name and then by SHA-256, stops the build.

## What may be in a package

Only what the tree builds, and only what may be passed on.

**Never packaged, by anything:**
- registered or private game data: registered Blood, Tyrian 2.1's data,
  Duke Nukem 3D's Atomic GRP, registered Shadow Warrior, ROTT's DARKWAR
  files, Doom's full IWADs, Quake's pak1;
- anything from outside the tree, or from /home.

**How the build stops it:**
- `pkgs/tyrian.txt` skips Tyrian's `data/`, so the `tyrian` package is the
  program alone.
- `pkgs/deny-names.txt` lists names no package may hold.
- `PKG_DENY` names files of SHA-256s no package may hold. On the build host,
  `~/.config/c4pkg/private.sha256` (mode 600) holds the hashes of the
  private copies there, less those the shareware packages also have. It
  holds hashes only, never the files.
- Either match stops the build.

**What the licences say:**
- The programs that play your own files (`bloodreg`, `rottreg`, `wolf3d6`,
  `doom -home`) hold no data, so they are packaged.
- The shareware episodes are passed on unchanged, as their authors allowed.
- Zork I-III are MIT-licensed since 2025.
- `sbk`'s art has no settled licence, so it is not packaged at all.
- `publish: no` keeps any other such package to the LAN repository, never
  the CD or a public one.
