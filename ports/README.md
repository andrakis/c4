# ports

Programs from elsewhere that C4IX runs as its own, built by c4lc against
C4IX's libc. Like the games (games/README.md), each lives in a repository of
its own, a fork of its upstream with c4's port on top as commits on a branch
`c4`, and is an optional submodule here:

| path | repository | upstream | on C4IX |
|---|---|---|---|
| `ports/btop` | [andrakis/c4-btop](https://github.com/andrakis/c4-btop) | [aristocratos/btop](https://github.com/aristocratos/btop) v1.4.8, Jakob P. Liljenberg's resource monitor (Apache-2.0). btop is C++20, which c4lc does not compile: `c4` holds it translated to C by hand, file for file (`c4/src`, `c4/README.md`), its frames held byte for byte to upstream's own C++ (`c4/tests`), and a collector for C4IX | `/bin/btop`; Go > Accessories > Resource Monitor (btop) |
| `ports/curl` | [andrakis/c4-curl](https://github.com/andrakis/c4-curl) | [curl/curl](https://github.com/curl/curl) 8.14.1, Daniel Stenberg's curl (curl licence): libcurl alone, HTTP and HTTPS, with BearSSL set up by C4IX's libtls and gzip by `ports/zlib` (`c4/README.md`) | no program: a static library, for NetSurf; its checks are `make test-tls`'s |
| `ports/fonts` | [andrakis/c4-fonts](https://github.com/andrakis/c4-fonts) | [liberationfonts/liberation-fonts](https://github.com/liberationfonts/liberation-fonts) 2.1.5 (SIL OFL 1.1) and [dejavu-fonts/dejavu-fonts](https://github.com/dejavu-fonts/dejavu-fonts) 2.37 (Bitstream Vera licence; DejaVu's changes public domain): their released TrueType fonts, not a fork of either (`README.md` there), made `.c4f` faces by c4's `src/c4pc/mkfont.py` with each family's font list (plan-fonts) | no program: `/usr/share/fonts/c4ix`, what NetSurf draws text in; the packages `fonts-liberation` and `fonts-dejavu` |
| `ports/glib` | [andrakis/c4-glib](https://github.com/andrakis/c4-glib) | [GNOME/glib](https://github.com/GNOME/glib) 2.90.2 (LGPL-2.1-or-later): its core alone, `glib/` (no GObject or GIO), with the headers meson would make by hand (`c4/README.md`); made with `ports/pcre2` | no program: a static library for the ports that link with it; its own tests held to gcc's by `make test-glib` |
| `ports/mc` | [andrakis/c4-mc](https://github.com/andrakis/c4-mc) | [MidnightCommander/mc](https://github.com/MidnightCommander/mc) 4.8.33 (GPL-3.0-or-later), its `config.h` by hand; linked with `ports/ncurses`'s shared library and, in the program, `ports/glib` and `ports/pcre2`, all of which it needs | `/bin/mc`, and `mcedit`, `mcview` and `mcdiff`, `/etc/mc`, its help, skins and syntax colouring in `/usr/share/mc`; Go > Accessories > File Manager (mc) |
| `ports/nano` | [andrakis/c4-nano](https://github.com/andrakis/c4-nano) | GNU nano 9.3 (GPL-3.0-or-later), from [madnight/nano](https://github.com/madnight/nano), a mirror on GitHub of nano's own repository on savannah.gnu.org; its `config.h` by hand (`c4/include`), without translations or UTF-8; linked with `ports/ncurses`'s shared library, which it needs | `/bin/nano` and `/bin/rnano`, `/etc/nanorc`, its syntax colouring in `/usr/share/nano`; Go > Accessories > Text Editor (nano) |
| `ports/ncurses` | [andrakis/c4-ncurses](https://github.com/andrakis/c4-ncurses) | [ThomasDickey/ncurses-snapshots](https://github.com/ThomasDickey/ncurses-snapshots) v6_6_20261205, Thomas E. Dickey's ncurses (MIT-X11), its maintainer's own repository: narrow characters only (no ncursesw), configured once on the host (`c4/README.md`) | no program: `/usr/share/terminfo` (C4IX's `c4ix` and the common terminals'), and the shared library `/lib/libncurses.c4s` for the ports that link with it; ncurses's test programs in `/usr/lib/ncurses/test` |
| `ports/neatvi` | [andrakis/c4-neatvi](https://github.com/andrakis/c4-neatvi) | [aligrudi/neatvi](https://github.com/aligrudi/neatvi), Ali Gholami Rudi's vi (ISC); it has no release tags, so `c4` starts at its head of 2026-12-04, cdc7612 | `/bin/vi` and `/bin/ex`; Go > Accessories > Text Editor (vi) |
| `ports/netsurf` | [andrakis/c4-netsurf](https://github.com/andrakis/c4-netsurf) | [netsurf-browser/netsurf](https://github.com/netsurf-browser/netsurf) 3.11 (GPL-2.0), the web browser with a front end of C4IX's (app windows: the desktop's menus, toolbar and scroll bars, the page drawn by the framebuffer front end's plotters), with the libraries netsurf-all-3.11 bundles (MIT) vendored under `libs/` and what their build would generate committed; fetching with `ports/curl` (`c4/README.md`). 32-bit only so far | `/bin/netsurf`, its resources in `/usr/share/netsurf`; Go > Accessories > Web Browser (NetSurf), in a window of its own |
| `ports/pdpmake` | [andrakis/c4-pdpmake](https://github.com/andrakis/c4-pdpmake) | [rmyorston/pdpmake](https://github.com/rmyorston/pdpmake) 2.0.4 and after (its head of 2026-08-28, 02f03e2), Ron Yorston's POSIX make (Unlicense), with its extensions on: upstream's units as they are, the two things it called that libc lacked (`confstr`, `ar.h`) added to libc | `/bin/make` and `/bin/pdpmake` |
| `ports/pcre2` | [andrakis/c4-pcre2](https://github.com/andrakis/c4-pcre2) | [PCRE2Project/pcre2](https://github.com/PCRE2Project/pcre2) 10.50 (BSD-3-Clause with the PCRE2 exception), 8-bit characters, Unicode, no JIT | no program: a static library, for `ports/glib`'s `GRegex` |
| `ports/postgres` | [andrakis/c4-postgres](https://github.com/andrakis/c4-postgres) | PostgreSQL 17.12 (PostgreSQL licence) as postgresql.org releases it, `postgresql-17.12.tar.bz2`, not a fork of a repository: its own build replayed with C4IX's configure answers and the files a host build generates (`c4/README.md`), built by gcc's C4 target (`PG_COMPILER=c4lc`: c4lc). 32-bit only | `/usr/pgsql`: the server, `initdb`, `pg_ctl`, `psql`, `pgbench` and the rest in `bin`; the package `postgres`, and `postgres-source` (its licence and README: c4/disk-sources.txt) |
| `ports/sqlite` | [andrakis/c4-sqlite](https://github.com/andrakis/c4-sqlite) | SQLite 3.55.0 (public domain) as sqlite.org releases it for building elsewhere, `sqlite-autoconf-3550000.tar.gz`, not a fork of a repository: the amalgamation and the shell, with SQLite's switches for C4IX and, for the 64-bit system, four places in the amalgamation that took a u32 for 4 bytes (`c4/README.md`) | `/bin/sqlite3`, and `sqlite3.h` for c99 |
| `ports/zlib` | [andrakis/c4-zlib](https://github.com/andrakis/c4-zlib) | [madler/zlib](https://github.com/madler/zlib) 1.4, Jean-loup Gailly and Mark Adler's compression library (zlib licence), with the switches its `./configure` gives a Unix (`c4/README.md`) | no program: a static library, for NetSurf |

A clone of c4 has none of them (`update = none` in `.gitmodules`). To have
one:

```
git submodule update --init --checkout ports/ncurses
git submodule update --init --checkout ports/neatvi
git submodule update --init --checkout ports/nano
git submodule update --init --checkout ports/pcre2
git submodule update --init --checkout ports/zlib
git submodule update --init --checkout ports/curl
git submodule update --init --checkout ports/fonts
git submodule update --init --checkout ports/netsurf
git submodule update --init --checkout ports/glib
git submodule update --init --checkout ports/mc
git submodule update --init --checkout ports/btop
git submodule update --init --checkout ports/pdpmake
git submodule update --init --checkout ports/sqlite
git submodule update --init --checkout ports/postgres
make c4bb-images
```

The upstream's own files stay as they are, but for small changes the port
needs, each a commit of its own on `c4` (neatvi: its screen on the
terminal's alternate screen, so the shell's comes back after `:q`). A gap a
port finds in c4lc, C4IX's libc or its terminals is fixed here, in c4.

## What a port brings

Its branch `c4` carries, beside the program, what a game's does
(games/README.md, "What a game brings"):

- `c4.mk`: its rules, which c4's Makefile includes when it is there: its
  objects (`NAME-objs`, added to `PORT_OBJS`, which `make c4bb-images`
  builds), the gcc build `NAME-host` and `test-NAME` (added to
  `PORT_TESTS`). A port that is not here has its test say it was skipped.
- `c4-images.sh`: its part of `src/c4bb/tests/build-images.sh`, which
  sources it with `c4ix` after the games, to link its programs against
  C4IX's libc (`$PB/lib/libc.c4s`) onto the disk as `c4ix-NAME.c4r` or
  `c4ix-NAME-*.c4r`, and its other files as `c4ix-NAME-*`. A library
  for other ports is kept beside libc (`$PB/lib/libncurses.c4s`). Only C4IX has the ports: the bare machine and C4DOS
  have no terminal for them. c4pc's disk (`.c4pc/disk.tar`) is C4IX's,
  so they are there too. `src/c4pc/disk64.sh`, the 64-bit system's disk,
  sources it with `c4ix64`: there it compiles its units again with lc64
  (`$LC`, or disk64.sh's `par`) and links them against that disk's libc
  (`$T/lib/libc.c4s`) into `$OUT`.
- `c4ix.vfs.txt`: its block of C4IX's manifest, which
  `src/c4bb/tests/vfs-games.py` puts at `#@ports`, in `/bin`, for each port
  on the disk: `vi: c4ix-neatvi.c4r`. A line `#@in DIR` starts lines that
  go elsewhere, where C4IX's manifest has `#@ports-in DIR` (`/lib`,
  `/usr/share`, `/usr/lib`), or in `/etc`: ncurses's `terminfo/` goes in
  `/usr/share`, nano's `nanorc` in `/etc`. Its `#@app` lines go into
  `/etc/desktop.apps` with the games': `#@app Accessories|Text Editor
  (vi)|vi` puts it in the Go menu's Accessories, which is there when
  something is in it, and runs it in a new Terminal. A program named alone
  there is looked for in `/usr/games/bin`, then `/bin`.
- `c4/needs.txt`, if it links with another port's library: that port's
  name, a name a line (nano's: ncurses). `tools/ports.sh` lists the ports
  with each after what it needs, the order both disks are built in.
- `c4/headers.txt`, if programs built inside C4IX include its headers:
  the files, a line each (and a name, if not the file's), which
  `tools/port-headers.sh` copies into the root archive's
  `/usr/include/libc`, where c99 looks. ncurses's are `curses.h` and the
  others its `make install.includes` installs.
- `c4/tests/`: its test.

Its sources, as the games', are on the disk for the IDE's Code tab:
lazy files under `/usr/ports/NAME`, which the images' source maps name.
A `c4/disk-sources.txt` names the ones to bring (a path a line, a directory
for all in it), where the repository holds much that C4IX never compiles:
c4pc keeps the whole disk in the PC's memory.
