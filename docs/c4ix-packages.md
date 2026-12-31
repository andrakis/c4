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
- `needs-base:` is the oldest `base` whose libraries have everything the
  package's programs use from them, `needs-base: 1-c4.1901` ("The base a
  package needs", below). The build writes it; base, the kernel and data
  have none.
- `recommends:` names packages that are installed with it unless asked
  not to be.
- `provides:` names what it stands in for.

**Its file list** (plan-pkggui P2, 2026-12-30). Beside each package in a
repository is `NAME_VERSION_ARCH.files`: its `+FILES`, a line `+LINKS`,
then its `+LINKS`, byte for byte. Its INDEX stanza says how big it is and
its SHA-256 (`files-kb:`, `files-sha256:`), so the signed INDEX covers it
too, and `pkg files NAME` can say what a package holds before it is
installed (below). A pkg from before reads no such keys. `tools/pkgsets.py`
keeps each list with its package, through the sets and the prune.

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
A port built inside C4IX by its own `./configure` and make (GNU m4,
flex, bison: helios `~/gate/plans/plan-buildtools.md`) comes from a staged
tree instead (`tree:` in pkgs/README.md): `make install DESTDIR=...` in
the machine, the tree brought out to the host, its paths C4IX's.
`tools/test-mkpkg-tree.py` (`make test-mkpkg-tree`) checks that on a
made-up port; such a port has no `NAME-source` package, as its fork is
its source. PostgreSQL (ports/postgres) comes the same way, from a tree
`make postgres-built` stages on the host (gcc's build, `/usr/pgsql`): it is
no part of the disk or the CD, and installed when asked for (`pkg install
postgres`). Every other game and port has one, arch `all`, group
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

**The system's own packages** come from the installer's components
(`src/c4bb/fs/c4ix.components.txt`, or a disk's own copy
`c4ix-components.txt`; docs/c4ix-install.md). Each component without a
`game:` or `port:` becomes a package:
- `base-32`, `busybox-32`, `desktop-32`, `hypervisor-32`, `ssh-32`,
  `ftpd-32`, `httpd-32`, `c4exporter-32`, `devel-32`, `src-32`,
  `libc-tests-32`, `build-32`, and the 64-bit ones the 64-bit disk has (no
  hypervisor and no build there: a component's `word: 32` keeps it to
  the 32-bit disk);
- each depends on `base`, and on what its component depends on; `base`
  depends on `kernel-32` or `kernel-64` ("The kernel", below);
- each keeps the component's `service:`.

They are cut from the tree the disk gives C4IX at boot (`tools/c4ixtree.py`:
its `c4ix.vfs.txt` with `each()`, `ilink()` and `hostdir()`, and its root
archives unpacked over it: `c4ix-root.tgz`, and `c4ix-dev.tar`, /build,
init `--dev`'s; the sources are the disk's `usr/`):
- a component takes what its `paths:` name that no game, port or source
  package has;
- `base` takes the rest;
- no package takes `/home`, `/root`, `/etc/desktop.apps` (each package's
  lines are added and taken out by pkg), `/usr/share/pkgs` (the disk's own
  repository, below), sbk's files and Tyrian 2.1's data. They are listed in
  `.c4pc/pkgs/NOT-PACKAGED.ix32` and `.ix64`; `/usr/share/pkgs/` as the
  directory alone, since what it holds is made from these packages and its
  names change with each build of them.

**What a boot leaves out** (the minimal root archive, 2026-12-18;
docs/c4ix-design.md). The root archive every boot unpacks holds only what
`cc` needs; the rest is packages:
- `build` (32 bits): `/build`, what `b4ke -C /usr` makes, already made, so
  that a build inside C4IX -- b4ke, the IDE's Build -- remakes only what
  was edited (16 MB). Depends on `devel` and `src`. Not ticked in the
  installer.
- `libc-tests`: libc's test programs (`/bin/*test`) and their sources. Not
  ticked in the installer; the live disk keeps the programs.
- `src` and `devel` as before. On the libjs disk (the page, cli.js) `src`'s
  files are lazy files already, read from the disk when opened.

Until 2026-12-18 `base` held `/build`, which no component named: 16.6 MB of
its 21 MB. **An upgrade to the new base takes /build away** (pkg deletes
what a version's successor has not, where it was not changed); `pkg
install build` puts it back.

**The disk's own repository.** `make disk-pkgs` writes `build`, `src`,
`devel` and `libc-tests` (`mkpkg.py --disk-repo`, `.c4pc/pkgs-disk`, signed
where the key is) and puts them on the libjs disk as `pkgs/`, C4IX's
`/usr/share/pkgs`, the first line of `/etc/pkg.conf`: `pkg install build`
on the page or under cli.js needs no network. Run it before a page's disk
is published. Where the disk has none (c4pc's disk.tar, an installed
system), pkg passes over that line saying nothing.

**What a boot is made of.** A system booted from a disk that is not
installed has no records, but its disk is made of the system's packages:
`c4ix-provides.txt` on the boot disk (build-images.sh, disk64.sh) names
them, and pkg counts each as installed when something depends on one, so
`pkg install build` installs build alone, not `base` and the kernel over
the running system. c4pc's disk.tar does not say `src`, whose files it
leaves out; no disk says `build`.

So the packages together are the whole disk. Installing `base` and then
the packages chosen makes a system, which is what the installer does
(`pkg -R /mnt/install --repo /mnt/c4pc/pkgs -P install base desktop doom ...`).
Its fallback copies the same paths from `.c4pc/pkgs-lists/NAME.list`.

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
- **The `/usr/games/bin` names** are worked out as vfs-games.py does: one for
  each program, and one for each `#@name NAME PROG` line of the block (Doom's
  `tdoom`). Each is a hard link in `+LINKS`; the disk's are symbolic links.
- **The menu lines** are the block's `#@app` lines. An `#@app-if PATH` line
  is kept only where some package holds PATH. That is how Tyrian 2.1's
  menu entry stays out: its data is never packaged.

The output is reproducible: fixed owners, modes and times (the
repository's last commit), and gzip's time 0. The same tree gives the same
bytes.

**`.c4pc/pkgs/INDEX`** begins with its serial (`serial: STAMP`, below:
"Serials"), then has one stanza a package: its `+PKG`, plus `kb:`
(installed KB), `file:` and `sha256:`. A blank line ends each stanza.
Reading it needs no unpacking, which is what the installer's lists and
`pkg search` read. **`.c4pc/pkgs-public`** is the same for the `publish:
yes` packages only. That set goes into any repository outside the LAN,
and on the CD as **`.c4pc/pkgs-cd`**, less the packages that say `cd: no`
(PostgreSQL's: installed from a repository when asked for). **`.c4pc/pkgs-lists/NAME.list`** holds each
package's paths.

**test-pkgs-build** checks:
- two runs give the same bytes;
- each package's layout, sizes and SHA-256s, and INDEX's;
- the public set is exactly the `publish: yes` packages;
- every path each disk gives C4IX is in one package, or in NOT-PACKAGED
  and only what may never be packaged;
- the packages' `/usr/games/bin` names and menu lines are the disk's own
  (`c4ix.vfs.txt`, `c4ix-desktop.apps`);
- a private file, planted by name and then by SHA-256, stops the build;
- so does a name too long for an old C4IX, planted by a lower bound.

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
- **Names an old C4IX can take.** A pkg from before 2026-12-26 installs any
  package, on a kernel from before the long names (names of 63 bytes,
  paths of 255), putting each file in place as `PATH.pkgnew` first. So
  mkpkg refuses a package with a file or link name over 56 bytes, a
  directory name over 63 or a path over 248: that pkg would stop half way
  through it (the Pi's upgrade from base 1674, 2026-12-28).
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

## The `pkg` command

`/bin/pkg` (src/c4ix/user/pkg.c) installs, removes and lists packages, at
32 and at 64 bits.

```
pkg install NAME... | FILE.pkg...   (add) with what each depends on and recommends
pkg remove NAME...                  (del)
pkg upgrade [NAME...]               what the repositories have newer
pkg list [-a]                       installed; -a: the repositories' too ("i" marks installed)
pkg search WORD                     in names and summaries
pkg info NAME | FILE.pkg            the manifest
pkg show [NAME...]                  every package, for a program to read (below, "Looking without root")
pkg files [-l] NAME                 what it put where; one not installed, what it would (-l: sizes, links' targets)
pkg owner PATH                      whose a file is
pkg repair                          every program made 0755 (below, "Modes")
pkg verify [NAME]                   files changed or missing since they were installed
pkg revert                          the sets the repositories keep (below, "Going back")
pkg revert SET [-n]                 every installed package to its version in SET
pkg revert --undo                   the hold lifted, then pkg upgrade
pkg repo                            /etc/pkg.conf's repositories, in the order pkg asks them
pkg repo --https | --http | --off   the public repository's line (below, "The public repository")
```

**Options:**
- `-R ROOT`: act on the system whose `/` is ROOT, a mounted disk. Its
  records, its `/etc/desktop.apps`, and its files all go under ROOT.
- `--repo DIR|URL`: use this repository only, not `/etc/pkg.conf`'s. It
  may be given more than once.
- `--ca FILE`: an https repository's certificate must lead to a root in
  FILE, not in `/etc/ssl/certs` (pkg.conf's `ca` line).
- `--arch ix32|ix64`: which word size a plain name means. The default is
  the running system's.
- `-P` (`--progress`): print only `@` lines, for a program to read.
- `-n`: say what would be installed (or removed), and do nothing. Anyone
  may ask: a user who is not root too.
- `-C` (`--cached`): the kept copies of the repositories' INDEXes only,
  nothing fetched; for a command that changes nothing (below, "Looking
  without root").
- `-y`: ask nothing before installing. At a terminal, `pkg upgrade` lists
  what it will upgrade (`NAME:ARCH OLD -> NEW (KB)`) and asks `Upgrade
  them? [Y/n]`; `n` changes nothing. Where a package needs a newer `base`
  than the system has, pkg asks to upgrade base first ("The base a package
  needs"). `-y` answers both yes. With no one at a terminal (a script,
  `ssh HOST pkg upgrade`) or `-P`, upgrade asks nothing, as before.
- `-f`: remove what others need, install the same version again, and take
  files another package has. What you changed under `/etc` stays. Do not
  hold the system back for a newer kernel, nor for a newer base.
- `--no-recommends`: install only what is depended on.

**Names.** `pkg install doom` installs `doom-32` on the 32-bit system,
because it provides `doom`. There is no `doom-64`. A 64-bit system whose
kernel runs 32-bit programs (`/proc/cpuinfo` says `compat32`) takes
`doom-32` instead, and says so. `doom-shareware`, arch `all`, installs on
either.

**32-bit packages on the 64-bit system.** Where a name has no ix64
package and the kernel says `compat32`, pkg installs the ix32 one. Its
dependencies are found at ix32 too (each package's at its own arch: a 64-bit
one it brings in has its own found at ix64, one of arch `all` at its
caller's). It brings `lib32-32` with it, the
32-bit base's shared libraries, in place of base. Any path under `/lib/`
in a 32-bit package goes to `/lib32/`, in the files it installs and in
its records. A 32-bit program's loader looks for its libraries there.
`name:ix32` asks for the 32-bit package outright. `lib32-32` is not for
the 32-bit system, whose base has the same files. mkpkg makes `lib32-32`
from base-32's libraries. A 32-bit package's `needs-base:` is held against
the `lib32-32` there will be, as the others' are against base ("The base
a package needs", below): where it is too old, a newer one goes in first,
and pkg says so (`pkg: lib32-32 1-c4.2500 first: doom-32 needs lib32
1-c4.2500 (this system has 1-c4.2402)`). Where no repository has one new
enough, pkg refuses and names both. `-f` installs anyway, with a warning,
and `pkg verify` names the package that needs a newer lib32.

**Old pkgs and lib32-32.** A pkg from before compat32 (2026-12-27) finds a
package by its name whatever its arch, and puts its files where its list
says: `pkg install lib32-32` there would put the 32-bit libraries at `/lib`,
over the 64-bit system's own. So `lib32-32` depends on `lib32-needs-new-pkg`,
which only `lib32-guard-32` provides: a package with no files, which depends
on `lib32` in turn. Such a pkg looks a dependency up at the running system's
arch, ix64, where no package has either name, and refuses: `pkg:
lib32-needs-new-pkg: no repository has it` (or `pkg: lib32: ...` for the
guard alone). This pkg looks a 32-bit package's dependencies up at ix32 and
installs both. An old system upgrades base first (`pkg upgrade base-64`),
which brings a pkg that puts lib32 at `/lib32`. mkpkg makes the guard beside
`lib32-32`; `make test-pkg` (its guard part) builds the pkg of 2026-12-25 from
git and shows both: an unguarded `lib32-32` going to `/lib`, a guarded one
refused.

**The Packages window** (plan-pkggui P3-P6): the desktop's Go > Packages, or
`packages` in its Terminal, shows what `pkg show` says, by category, with each
package's About, Dependencies and Files (`pkg files`), and changes packages
through pkg alone; docs/c4ix-desktop.md says how it looks and its keys. What
it runs (`pkgq.c`), each read through a pipe while the desktop goes on:

| when | the command | as |
|---|---|---|
| it opens | `pkg -C -P show`, then `pkg -P show` | the user |
| Refresh | `pkg -P update`, then `pkg -P show` | the user |
| a package's Files | `pkg -P files NAME` (installed: its record; else its list) | the user |
| Apply, Upgrade all | `pkg -n -P remove/install/upgrade NAMES`, `pkg -n -P -f install` for a reinstall | the user |
| Lift the hold | `pkg -n -P revert --undo` | the user |
| OK on the plan | the same without `-n`, with `-y`: removals, installs, upgrades, reinstalls | root: `doas [-n] /bin/pkg ...` on a pty |

The user's runs need nothing of root's (P1: kept copies, `~/.cache/pkg`).
The real ones are root's: root's desktop runs pkg itself; anyone else's runs
doas on a pty of the desktop's own (`desk_admin_spawn`, shell.c), where doas
asks for the password and the window types the one its box took, kept only
while the changes run. The window reads the `-P` lines: `@index` for its
banner and which packages need the network, the stanzas for its list,
`@need`, `@remove` and `@total` for the plan, `@fetch`, `@pkg`,
`@progress`, `@done`, `@error` and `@restart` for the run. Install C4IX's
`c4si` goes through doas on a pty the same way (docs/c4ix-users.md).

**Looking without root** (plan-pkggui P1, 2026-12-30). Anyone may look:
`list`, `search`, `info`, `show`, `files`, `owner`, `verify`, `revert`
with no set, and `-n` of `install`, `remove`, `upgrade` and `revert`,
which say what would be done and change nothing. Only root changes the
packages (`doas pkg ...`).
- **A user's fetches** go to `~/.cache/pkg`, never to root's
  `/var/lib/pkg/index`; `pkg update` as a user fetches there. Each INDEX
  is checked as root's is: its signature, and its serial against those root
  has kept (`/usr/lib/pkg/serials`), so an INDEX older than one root took
  is refused for a user too.
- **Kept copies.** A network repository's INDEX stays where it was fetched:
  `/var/lib/pkg/index/INDEX.R` (and `.sig`), and `INDEX.R.url`, which names
  the repository it came from and is written once the INDEX is taken (R is
  its line's place in pkg.conf). A command that changes nothing takes a
  kept copy where the repository does not answer, saying so (`pkg:
  URL: REASON: its INDEX as it was kept, from before`); a user's pkg takes
  the newer of root's and its own while that is under a day old, and asks
  the repository otherwise; `-C` takes a kept copy always and fetches
  nothing. A command that changes something takes none: it asks the
  repository, as before.
- **`pkg -n remove`** says what would go (`NAME VERSION (ARCH) KB KB: would
  be removed`; `@remove NAME VERSION ARCH KB` with `-P`). Until 2026-12-30
  `-n` was not heard by remove, and the package went. A remove refused for
  what depends on it is not refused for one named on the same line: `pkg
  remove frotz-32 zork` removes both.
- **`pkg show [NAME...]`**, for a program (the desktop's Packages window)
  to read in one run:
  ```
  @system ix32 compat32 0 uid 1000
  @index https://pkgs.jaithe.dev/ kept 20261228T163849Z 5130
  name: doom-32
  version: 0-c4.21.2865
  ...                         the INDEX's stanza as it is
  repo: https://pkgs.jaithe.dev/
  fits: yes                   yes; compat32 (a 32-bit program on the 64-bit system); no
  installed: 0-c4.21.2865     or disk (the boot disk is made of it); no line where it is not
  held: yes                   where pkg revert holds it
  (a blank line)
  ```
  An `@index` line a repository: `URL STATE SERIAL AGE [WHY]`, STATE
  `fetched`, `kept`, `old` (kept, the repository not answering: WHY is what
  it answered), `dir` (a directory's) or `none` (no INDEX: WHY); SERIAL
  `-` for none; AGE the seconds since it was fetched, `-1` where not known.
  Then each name's newest stanza in the repositories, and after them each
  installed package no repository has (its record, `repo: -`). NAMEs: only
  those named, or that provide one of them.
- **One pkg at a time** changes a system: `/usr/lib/pkg/lock`, a directory
  with `pid` in it. A second pkg is refused, naming the first (`pkg:
  another pkg is changing the packages: pid N`); the lock of one that has
  ended is taken over. Not with `-R`.

- **`pkg files NAME` of a package not installed** reads its file list
  from the repository: fetched (into `/var/cache/pkg`, a user's into
  `~/.cache/pkg`), its SHA-256 held to the INDEX's `files-sha256:`, and
  kept there for the next time while it is still the INDEX's. A
  directory's (the CD's, a copied folder's) with no list beside the
  package reads the package where it lies. A network repository's set from
  before the lists says so: its files are known once it is installed.
  `-l` puts each file's size after it, and each link's target (`NEW ->
  PATH`). With `-P`: a first line `@files NAME VERSION installed|list|package`,
  then `@file PATH SIZE` and `@link NEW PATH`, the paths as `+FILES` writes
  them (`\040` for a space).

`make test-pkg-user` (src/c4pc/tests/test-pkg-user.sh) checks all of this,
at 32 bits and at 64.

**Repositories.** Without `--repo`, pkg reads `/etc/pkg.conf`: one
`repo DIR` line each, searched in order. For one name, the newest version
in any of them wins. With `-R`, a target that has no pkg.conf (a blank
disk) uses the running system's. A repository is a directory holding
`INDEX`, `ix32/`, `ix64/` and `all/`: `.c4pc/pkgs` as it is, on a disk,
on the CD, or copied with scp. The same over the network is
`https://HOST[:PORT]/PATH` or `http://HOST[:PORT]/PATH`. Its INDEX is
fetched into `/var/lib/pkg/index`, and each package into `/var/cache/pkg`
(under ROOT), which is deleted once it is installed. `pkg update` fetches
every INDEX and says how many packages there are. A repository that can't
be reached is skipped with `no INDEX from URL`, and the others are still
used: a second line is a fallback.

**Over https** (2026-12-23, `docs/c4ix-tls.md` H3), pkg has `/bin/fetch`
get each file. pkg has no TLS of its own.
- **The certificate** must lead to a root in `/etc/ssl/certs`, name the
  host and be in date. A LAN repository with a CA of its own names it in
  pkg.conf, `ca /etc/pkg/my-ca.pem`, or with `--ca`. With `-R`, a target's
  own pkg.conf names a file under ROOT where it is there.
- **The signature is still required.** TLS says which host answered; the
  INDEX's signature says whose packages they are, wherever they came from.
- **A machine with no date** (or one before the CA bundle's, libtls's
  floor) has the certificates' dates skipped, and only those, and pkg says
  so once. `sntp -s` sets the date.
- **A refusal is said with fetch's reason**, as in
  `pkg: https://HOST/INDEX: its certificate was refused: REASON`, or on
  an `@error` line with `-P`, which is what the installer shows.
- **Each file is a handshake of its own,** a fifth of a second with the
  crypto accelerators. pkg can't do without them anyway, for the
  signature's check.
- **An http:// repository that answers with a redirect to https://** is
  followed there, with a note to change the line. A pkg from before
  2026-12-23 follows no redirect, so a server that moves to https must
  keep answering http for such machines.

Plain http:// is pkg's own small HTTP/1.0 client, as before: for a LAN
repository, which needs no certificate.

**Installing** a package:
1. Checks that the file is the one INDEX names, by its SHA-256.
2. Reads its four first members.
3. Refuses if any file it holds belongs to another installed package. A
   file nobody owns, such as one of a game's files already on the live
   disk, is taken over.
4. Refuses if the disk has not the room.
5. Unpacks every file under a short name beside it (`DIR/.pkgnew.N`, so
   that a name as long as C4IX allows, 63 bytes, has room), checking each
   one's SHA-256 against `+FILES` as it goes. Only when all are there does
   it rename them over their paths. A damaged package leaves nothing behind.
6. Makes its links, and appends its menu lines to `/etc/desktop.apps`.
7. Writes its records in `/usr/lib/pkg/records`: `NAME.pkg`, `.files`, `.links`
   and `.apps`, which are its own four members as they were.

Before step 1, the whole plan is held against the base it needs ("The base
a package needs", below), and the kernel and then base go first.

Dependencies go in first. What a package recommends goes in after it:
`zork`, which links to frotz-32's program, comes after the frotz-32 that
recommends it. Reinstalling the same version is refused unless `-f` is
given. A newer version takes the place of the old: the files only the old
one had are removed, where they are still as they were installed.

**What is yours** stays through an install or an upgrade:
- **The records** are in `/usr/lib/pkg/records`. Until 2026-12-16 they were
  in `/var/lib/pkg`, which C4IX hid at every boot: until 2026-12-17 it made
  all of `/var` in the RAM, in front of the disk's, so an installed system
  forgot its packages.
  pkg moves them, from there or from `/etc/pkg/records`, the first time
  root runs it. (A disk installed before then and booted from itself cannot
  see its old ones: a new CD's installer can, and moves them.)
- **A file under `/etc`** that you changed since its package was
  installed, or that was there before it, is kept. `/etc/passwd` with an
  account added is one.

  | you changed it | the package's is new too | what happens |
  |---|---|---|
  | no | either | the package's takes its place |
  | yes | no | yours is kept |
  | yes | yes | yours is kept, and the package's is put beside it as `PATH.pkgnew`, for you to compare |

  pkg says which files it kept. `-f` keeps them too.
- **A file the new version no longer has** goes only if it is as it was
  installed, and never from `/etc`, `/home` or `/root`.
- **`/etc/shadow`** is in no package: the passwords are the machine's.
- **A disk that the installer (`c4si`) filled by copying** a running system has records
  of its own (`installed-by: install` in `NAME.pkg`: `install` was its name), which list
  everything that was on the disk, your files too. Installing a package
  over such a record removes nothing for being in it, and the record is
  the package's afterwards. It holds sizes alone, so it cannot say whether
  you changed a file under `/etc`: every one that differs from the
  package's is kept, the package's beside it as `PATH.pkgnew`. `pkg remove` refuses such a record: install
  the package first, then remove it.

`make test-pkg-keep` (src/c4pc/tests/test-pkg-keep.sh) checks all of this.

**Upgrading from a pkg older than 2026-12-16.** That pkg kept none of the
above. Upgrading `base`, it would put the first `/etc/passwd` back (the
accounts added are lost) and delete `/etc/shadow`; on a disk filled by
copying it would also delete what install's records list, `/home` and
`/vm` among it. The program doing the upgrade is the old one, so a fix in
the new pkg is too late for that step. Two things make it safe:
- The system's packages (base, busybox, desktop, ssh and the rest of the
  installer's components) depend on `pkg-new-second`, a name no package
  has. The new pkg takes it as there. The old one stops at it, with
  `pkg-new-second: no repository has it`, and changes nothing of theirs.
  (The packages of 2026-12-16 from c4pc 0b4a16c9 to 751a330a depend on
  `pkg-new-first`, which the pkg among them has: that one keeps your files
  but leaves programs 0644, and is refused now too.)
- `pkg-new-32` and `pkg-new-64` hold the new pkg as `/usr/lib/pkg/pkg`, a
  path nothing else has, so the old pkg installs it safely.

The steps, with a repository made from 2026-12-16 on:
```
cp /etc/passwd /etc/passwd.mine        a copy, to be sure
cp /etc/shadow /etc/shadow.mine
pkg install pkg-new                    the old pkg, adding /usr/lib/pkg/pkg
chmod 755 /usr/lib/pkg/pkg             which that pkg leaves 0644
/usr/lib/pkg/pkg upgrade               the new one does the upgrade
pkg remove pkg-new-32                  /bin/pkg is the new one now (-64 on a 64-bit system)
```
**Never** let the old pkg upgrade or install `base` from a repository made
before that date: those packages have no guard.

**Removing** a package:
1. Refuses while an installed package depends on it, or on a name it
   provides. `zork` depends on `frotz`, which `frotz-32` provides. Groups
   depend on their members, so remove the group first.
2. Turns its service off if its +PKG names one (`service: sshd` runs
   `sshd off`).
3. Deletes its links and files, then any of their directories left
   empty. A file whose SHA-256 is no longer the installed one is kept,
   and pkg says so. (A record install wrote by copying is refused: see
   "What is yours".)
4. Takes its menu lines out of `/etc/desktop.apps`, each one once.
5. Deletes its records.

Installing never turns a service on: `sshd on` does that, or the
installer.

**Modes:** pkg makes a program 0755, known by its first bytes (a C4R), and
the packages say so too. Until 2026-12-16 both left programs in `/bin` 0644:
no user could run one, nor root one just read from a disk, so a system whose
`base` came from a package stopped at its next boot with no `/bin/sh` to run.
The first install or upgrade by a newer pkg puts right every program already
there, and `pkg repair` does it whenever asked. A setuid program is 04755: only
`base` has one, `/bin/busybox-suid` (`su` and `passwd`, [c4ix-users.md](c4ix-users.md)).
A pkg from before U4 installs it 0755, so that `su` works for root alone; after such
an upgrade, `pkg repair` (or the next install or upgrade) puts that right too.

**Versions:** a program's is `UPSTREAM-c4.N.M`: N the commits of its own
repository, M those of this one, whose compiler and libraries it is built
with (the system's packages: `1-c4.M`). Every build from a later commit is
therefore newer. INDEX's `content:` is the SHA-256 of what is in a package
but its version, and `pkg upgrade` passes over one whose content is what is
installed already.

### The base a package needs

A program is linked against base's shared libraries (`/lib/*.c4s`: libc,
libc4ix, libarc, libgui), and the kernel's loader finds each name it uses
there when it starts. A base older than the program was built for may lack
one, and then the program does not start:
```
sh: the kernel says: /bin/mc needs 'posix_memalign', which none of its libraries has
```
(mc-32 of 19 December on a system installed from the 16 December CD.)

**What the build works out.** `tools/pkgabi.py` reads a program's C4R
file: the libraries it needs (its `__c4_needed` symbols), the names it
imports (each symbol reference left for the loader), and what a library
exports (its functions and globals that are neither static nor extern), as
the loader does. `pkgs/base-symbols.list` lists, for each arch, every name
base's libraries export, with the oldest base known to have it:
```
arch ix32
base 1-c4.1674
base 1-c4.1731
base 1-c4.1901
posix_memalign 1-c4.1901
...
```
For each package whose programs or libraries need libraries, mkpkg takes
the names they import that this build's base exports, and writes the newest
of their versions in the table as `needs-base:`. A name the table does not
have is taken as new in this build's base. So the version is never too low,
and at worst higher than it need be.

`make pkg-abi-table` adds what the base packages kept on the build host
(`~/c4pkgs/*/ix*/base-*.pkg`, `PKG_ABI_BASES`) have to the table, keeping
what it has. Run it after a publish and commit the table. A line
`floor VERSION` under an arch raises every package's need to at least that
version: use it where base changed what a name does and kept the name,
which symbols cannot show.

**The check.** `make test-pkgs-build` runs `pkgabi.py check` over the
repository. It fails where:
- a package imports from base and says no `needs-base:`, or says less than
  the rule gives;
- the base it names is at hand (this build's, or one of `~/c4pkgs`'s) and
  that base's libraries lack a name it imports;
- a name it imports is exported by no library, of base or of any package.

**What pkg does.** On `install` and `upgrade`, pkg takes the highest
`needs-base:` in the plan and holds it against the base there will be: the
one in the plan, else the installed one (with `-R`, the target's). Where
that is older:
- a repository has a new enough base: pkg puts it in first, and what it
  depends on (the kernel). At a terminal it asks:
  ```
  pkg: base-32 1-c4.1950 first: mc-32 needs base 1-c4.1901 (this system has 1-c4.1674)
    Upgrade base-32 to 1-c4.1950 first (and what it needs, the kernel among them)? [Y/n]
  ```
  Before the question, and with `-y`, pkg says why, a line for each
  package: `pkg: base-32 1-c4.1950 first: mc-32 needs base 1-c4.1901
  (this system has 1-c4.1674)`. Where the new base needs a newer kernel,
  the kernel alone goes in (below), and once it is in, pkg names what
  waits for the restart: `These wait for the new kernel, and are not
  installed yet: base-32 mc-32.`
  `-y` and `-P` (the installer, the desktop) go on without asking, and
  `-n` shows base in the plan. With no one at a terminal and no `-y`, pkg
  refuses: `pkg upgrade base-32 first, or -y to have it done first`.
- no repository has a new enough one: pkg refuses, naming the version
  needed, the one installed and the repositories' newest.

The kernel then follows its own rule ("The kernel", below): it goes in
first, and where base needs more system calls than the running kernel has,
the rest waits for the restart. `-f` installs without the newer base,
which leaves the same broken program the check is there to stop, so pkg
warns, naming the gap: `pkg: warning: mc-32 needs base 1-c4.1901 or newer,
and this system has base-32 1-c4.1674: installed anyway (-f)`.

The installer (`c4si`, `-P`) installs into a blank disk with `base` in its
plan, and pkg takes the newest base any repository has: an older CD's and
the network repository's together (a guest's pkg.conf, 2026-12-21) give the
network's. test-pkg checks both that and a `-P` install onto a system with
an older base.

`make pkg-abi-table` only reads the base packages kept on the build host
and writes the table. It is no part of a publish, which stays on the user's
word.

A system with no record of its base (the live CD, the libjs page, a blank
`-R` target before base is in its plan) is not held: nothing says which
base it has. `pkg verify` also reports an installed package whose
`needs-base:` is newer than the installed base (one installed with `-f`,
or by an older pkg).

**An older pkg** (before 2026-12-21) reads no `needs-base:` key, as it read
no `calls:` before it knew it: it installs as it always did, and so can
still put mc on an old base. `pkg upgrade` by it upgrades base with
everything else, which puts it right. The key is not in `depends:` on
purpose: an older pkg would take `base>=1-c4.1901` for a package no
repository has, and refuse every upgrade.

A Pi running base 1-c4.1674 (2026-12-16) hit this on 2026-12-27. `pkg
install doom` put doom-32 0-c4.21.2402 in, and the loader then refused it
for `__c4ix64_stat`, a name that base 1-c4.2402 brought in (32-bit `off_t`,
plan-2gb A4). Nothing in an INDEX can make such a pkg refuse one package
and still upgrade:
- A name in `depends:` that only the new base provides would have it
  install that base and the kernel without asking, from any `pkg install`,
  while the old kernel still runs. The pkgs of 2026-12-21 on read no such
  name either, and they would do the same where their base is new enough
  already.
- A name nothing provides would stop every `pkg upgrade` of the package.

On such a machine, upgrade first. Either use plain `pkg upgrade`, which
brings base with the rest, or let the new pkg do it, which asks and puts
the kernel first:
```
pkg install pkg-new                    the new pkg as /usr/lib/pkg/pkg, which reads needs-base:
/usr/lib/pkg/pkg upgrade               base and the kernel first, asked; then restart
```
On the Pi the restart takes the new kernel from `/boot` (docs/c4ix-pi.md,
"A new kernel from inside it"). The program an older pkg put on the old
base is not damaged: once base is upgraded, it starts.

**The desktop's Go menu** reads `/etc/desktop.apps` again whenever its
size or change count has moved since it last read it (shell.c,
`apps_changed`). It checks each time Go is opened. So a game installed or
removed from a Terminal shows in, or leaves, Go > Games or Accessories at
once, with no restart. A command whose program is gone (a package's
`/usr/games/bin` name or `/bin` name) is left out of the menu anyway.
test-pkg's desktop part opens Go > Accessories, installs and removes vi
in a Terminal, and opens it again. It reads the strings c4pc-host's
display drew (`--texts`).

**A system not on a disk** (the live CD, the libjs page, c4pc-host with
`-d`) keeps its installs only until it stops. pkg runs `sync` (persist
save) afterwards, which keeps them where the machine has a drive for
that.

**`-P`**, for the installer, prints only these lines:
```
@pkg NAME KB                          a package starts (KB 0 when it is being removed)
@fetch NAME BYTES                     a package of an HTTP(S) repository is fetched now
@progress KB_DONE KB_TOTAL PATH       a file is in place
@done NAME
@error NAME TEXT                      and pkg exits 1
@need NAME VERSION ARCH KB            -n: each package it would install
@total KB                             -n: all of them
@restart                              last: a new kernel waits for one
```
`KB_TOTAL` is the whole command's.
(`@fetch` since 2026-12-24, I5b: the installer counts what is fetched in its
progress, docs/c4ix-install.md "Where the packages come from".)

**The install CD.** `c4pc.iso` carries the public packages
(`.c4pc/pkgs-cd`, made as its recipe runs) as `/pkgs`, beside the
live disk, which keeps its games as before. Every disk's `/etc/pkg.conf`
names it:
```
repo /mnt/c4pc/pkgs
```
pkg mounts the disc at /mnt/c4pc when it is not there, as `c4si`
does (the CD whose label is C4PC). On a machine booted from the CD,
`pkg install doom` therefore needs no network, and the installer installs
its components from there.

**The public repository** (since 2026-12-26; the user: "default to the
HTTPS source, and allow users to drop it back to HTTP if they need the
performance"). Every disk asks `https://pkgs.jaithe.dev/` too, so that
`pkg upgrade` brings what is newer there. `base`'s own `/etc/pkg.conf` has
the line (the images' file, `src/c4bb/tests/vfs-games.py`: the live CD's,
the page's and cli.js's as well), so a disk installed from the packages
has it as base wrote it, and `pkg verify` finds the file unchanged; an
older disk whose pkg.conf nobody changed gets it with its next upgrade of
`base`. `c4si` puts it in where a disk's file has no internet
repository: a PC's, a Hyper-V machine's and the hypervisor's own (VM 0)
after the CD's line, which is faster where the CD is in (for one version
in both, pkg takes the first repository's); a guest of the hypervisor's
first (base's file put in that order), as since 2026-12-21, with the CD's line kept only where the
machine has the C4PC CD (vm.cfg `cdrom pc` or the ISO):
```
# a PC's: base's file (its other comments left out here); /usr/share/pkgs,
# the boot disk's own, is skipped on a disk that has none
repo /usr/share/pkgs
repo /mnt/c4pc/pkgs
# the public repository, https (pkg repo --http: plain http, faster; --off: none)
repo https://pkgs.jaithe.dev/
```
**https is the default.** Plain http is faster (no handshake for each
file), and still safe from a changed package: the INDEX's signature is
checked either way, and every package's SHA-256 against it. What https
adds is privacy and a check of which host answered. To drop back to http:
- at install, `repo=http://pkgs.jaithe.dev/` in the answers, or
  `setup -r http://pkgs.jaithe.dev/` (`desktop --install -r` the same);
- afterwards, as root:

      pkg repo --http

  `pkg repo --https` puts https back, `pkg repo --off` takes the line out
  (a machine with no network), and `pkg repo` lists the repositories in
  the order pkg asks them. `pkg -n repo --http` shows the file it would
  write; `-R ROOT` changes a mounted disk's. By hand, the same is one
  line of `/etc/pkg.conf`: `repo http://pkgs.jaithe.dev/` in place of the
  https one.

Lodestar serves both, http with no redirect. **With no network**, the
public repository is skipped and the CD's packages are used: pkg says one
line, `pkg: https://pkgs.jaithe.dev/: ...: can't find host pkgs.jaithe.dev
(the other repositories' packages only)`, and goes on, its exit status
what the rest of it makes it. Where no network card or no DNS server is
there, that costs about a fifth of a second; where a DNS server is set but
does not answer, about 3 s (C4IX's resolver, two tries of 1.5 s); where
the name is found but the host never answers, about 6 s (TCP's five tries
at connecting, 0.2 s doubling). Where the network repository is the only
one, or the first, pkg says why it could not be read, as before.

An upgrade (`c4si -u`, setup's Upgrade) keeps the disk's pkg.conf. It adds
the public line only where the file has no internet repository at all,
and never after `pkg repo --off`. The `repo http://pkgs.jaithe.dev/` line
c4si wrote in guests until 2026-12-23 is made https (the user, 2026-12-23:
"move it over to https"), but not one that `pkg repo --http` chose: its
comment says so. A `repo=` of the public repository's in the upgrade's
answers puts that line in all the same.

**Signatures.** An `INDEX.sig` beside `INDEX` holds one line:
```
ed25519 KEYID SIGNATURE
```
SIGNATURE is the Ed25519 signature of INDEX's bytes (R then S, 128 hex
digits). KEYID is the first 16 hex digits of the SHA-256 of the public
key.

How the key is kept:
- The build signs with `PKG_SIGN`. On helios that is
  `~/.config/c4pkg/signing.pem`, mode 600, and never anywhere else.
- Its public half is `src/c4ix/pkg-keys/c4pkg.pub`, which every disk
  has as `/etc/pkg/keys/c4pkg.pub`. Another key can sit beside it when
  this one is replaced.

What pkg checks:
- It finds the key in ROOT's `/etc/pkg/keys`, else the running system's.
- It works out h = SHA-512(R || A || INDEX) mod L, using the machine's
  SHA-512 accelerator and a bit-at-a-time reduction in C, and checks
  that [S]B - [h]A is R (`cx_ed25519_check`, c4ix_accel.h).
- Each package's SHA-256 is in INDEX, so a good INDEX vouches for every
  package. Neither the network nor a mirror needs to be trusted.

What pkg refuses:
- **An HTTP repository** without a good signature: no INDEX.sig, an
  INDEX changed after it was signed, or a key /etc/pkg/keys has not.
- **A directory** (the CD, a disk) whose INDEX.sig does not check out.
  A directory with no INDEX.sig is taken, with a note, so that a build
  made where there is no key can still be tried.

A machine without the crypto accelerators cannot check, and says so.

**The public repository** is `https://pkgs.jaithe.dev/` on Lodestar
(`~/gate/pkg/lodestar-setup.md`). A C4IX installed in a machine of the
hypervisor's asks it first (above, the install CD).
- Each publish happens only on the user's word, as a push does:
  `make pkg-publish DEST=c4pkgs@stargazer.onl:`.
- That re-runs the licence checks, then sends the signed `publish: yes`
  set with rsync to an account that can do nothing else (rrsync), in
  three passes:
  1. the new packages;
  2. `INDEX.sig` and `INDEX`;
  3. a pass that removes what no INDEX names.
- https is the default (the user, 2026-12-14: "make it https the
  default"; 2026-12-23: "move it over to https"). Lodestar still answers
  plain http, with no redirect, for the machines whose pkg is older than
  2026-12-23 or whose pkg.conf still says http://, until the user turns
  it off.

**Old sets** (since 2026-12-24, plan-pkghistory.md H1). Both repositories
keep every set they were given, not only the newest, so that a machine
can be taken back to one (`pkg revert`, below, "Going back"). The layout, kept by `tools/pkgsets.py`, is the same for both:
```
INDEX, INDEX.sig            the newest set, as pkg has always read it
ix32/ ix64/ all/            every package file of every set kept
sets/LIST                   a line a set, newest first:
                            STAMP COMMIT BASE-VERSION PACKAGES
sets/STAMP-COMMIT/INDEX     that set's INDEX as it was made (STAMP its
sets/STAMP-COMMIT/INDEX.sig serial), and its signature
```
- A pkg sees what it always saw: INDEX, and the files INDEX names.
- A package file's name holds its version, so the sets share the pool.
  Two sets that name one file with different bytes are refused: the pool
  holds one file a name, and the other set's INDEX would not match it.
- `sets/LIST` is not signed. It is only a list: every INDEX it points to
  is signed.
- Nothing is taken away (`PKG_KEEP`, `PKG_PUBLIC_KEEP`: 0, all): the
  public repository keeps every set until there is an archive of them
  (plan-pkghistory.md H4). With N, `pkgsets.py prune` keeps the N newest
  sets, then removes every package file no kept INDEX names.
- `pkgsets.py check DIR --key PUB`: every set's files there with their
  SHA-256s, its signature good, INDEX the newest's, LIST right, and no
  file no set names.

**The public repository** is sent from a copy of it on helios,
`~/c4pkgs/public` (`PKG_PUBLIC`): `make pkg-publish` adds the new set
there, checks it, then `tools/pkg-publish.sh` makes Lodestar a copy of it
in five rsync passes, so that a reader never sees an INDEX whose files are
not there yet:
1. the package files;
2. `sets/STAMP-COMMIT/`;
3. `INDEX.sig`, then `INDEX`;
4. `sets/LIST`;
5. `--delete`: what the copy on helios has not (a prune's) goes.

A copy with no sets (the first publish in this layout) is refused unless
`PKG_PUBLIC_NEW=1`: the last pass would delete every set Lodestar has that
the copy lacks. The sets already out there go into it first (plan H1b),
or history starts at that set.

**The LAN repository.** On helios, `make pkg-repo` works as follows:
1. Adds `.c4pc/pkgs` as a set to `~/c4pkgs/repo`, in the layout above:
   the package files, the set's INDEX under `sets/`, then INDEX.sig and
   INDEX, then LIST. A machine reading the repository never sees an INDEX
   whose files are not there.
2. The copies of whole sets from before it (`~/c4pkgs/STAMP-COMMIT`, as
   pkg-repo made them until 2026-12-24) are taken in as sets first, and
   removed once the repository has each of them whole.
3. Points `~/c4pkgs/current` at `repo`.

The user unit `c4pkgs-http` (python3's http.server, read-only) serves
`current` on port 8790. So any C4IX on the LAN has the packages with this
line in its `/etc/pkg.conf`:
```
repo http://192.168.1.202:8790
```

**Serials** (since 2026-12-24, plan-pkghistory.md H2). A signature says
who made an INDEX, not when: somebody between a machine and its
repository (over plain http, or a mirror) could serve it an INDEX it saw once,
and with old sets on the servers, an old INDEX is easy to come by. So:
- mkpkg writes `serial: STAMP` as INDEX's first line (UTC,
  `20261224T013000Z`), inside the signed bytes. STAMP is the time of the
  tree's last commit: the same tree still gives the same bytes, and a set
  made from a later commit is later. `--serial` (`PKG_SERIAL`) gives
  another.
- pkg keeps the highest serial it has taken from each network repository
  (http:// or https://) in
  `/usr/lib/pkg/serials` (a line `STAMP URL` each; under `-R ROOT`, ROOT's;
  not /var, which is in the RAM). An INDEX with a lower one is refused:
  `URL: its INDEX is older than one seen before (A < B): a replay, or a
  mirror behind`. Going back is for `pkg revert`, which asks for an old set
  by name ("Going back", below), and neither checks nor keeps its serial.
- An INDEX with no serial (any made before) is taken from a repository pkg
  has kept no serial for, as before, and changes nothing. From one it has
  kept a serial for, it is refused (`URL: its INDEX has no serial, but one
  from STAMP was seen before: a replay, or a mirror behind`): the sets made
  before serials are signed too, and would otherwise be a replay nothing
  catches. A directory's (the CD, a disk) is never compared.
- The serial is in the first package's stanza, where a pkg from before
  serials reads it as a key it never asks for. The one thing such a pkg
  shows of it: `pkg info` of the first package, not installed, prints the
  serial line above the stanza.

**Going back** (since 2026-12-24, plan-pkghistory.md H3). `pkg revert`
takes a machine back to a set a repository keeps (`sets/LIST`, above):
```
# pkg revert
http://192.168.1.202:8790:
  20261224T120000Z-0c1d2e3f  base 1-c4.2190, 88 packages  <- the newest
  20261219T130828Z-6a51891b  base 1-c4.1901, 86 packages
pkg revert SET puts every installed package back to its version there
# pkg revert 6a51891b
```
- SET is a line's `STAMP-COMMIT`, or its STAMP or COMMIT alone. Its INDEX
  (`sets/SET/INDEX`) must be signed as INDEX is.
- A whole set, never one package: base and the kernel's calls, pkg-new-first
  and -second and the libraries in base were made and tested together. One
  package can still go back by hand with `pkg install FILE.pkg` (-f), for
  someone who knows what they are doing.
- Each installed package whose version in SET differs is installed at SET's.
  One whose `content:` is SET's already is left, as upgrade leaves it.
- A package SET has not (build-32 in a set made before it) is kept, and
  listed: `pkg: kept, as SET has none of them: build-32`. One SET has that is
  not installed: nothing.
- The order is an upgrade's turned round: base first, the kernel last. An
  older base needs no more system calls than the running, newer kernel has,
  so nothing waits for a restart. Then the older kernel goes in, the newer
  one kept as `/boot/NAME.old` and in GRUB's menu, and pkg asks for the
  restart as an upgrade does (`pkg: the set's kernel is installed. ...`).
- At a terminal pkg lists what goes back and asks `Revert them? [Y/n]`
  (`-y`: not asked). `-n` prints the plan; with `-P`, `@need NAME VERSION
  ARCH KB` lines, the kernel's last, and `@total KB`, as `install -n` does,
  for the installer and the desktop's package window.
- **Held after.** pkg writes `/usr/lib/pkg/held` (under `-R ROOT`, ROOT's;
  not /var, which is in the RAM) before it installs anything: `SET REPO`,
  then every installed package SET has, a name a line, put back or at SET's
  already. `pkg upgrade` passes them over and says so once (`pkg: the
  packages pkg revert put back are held at SET: pkg revert --undo (or pkg
  upgrade -f) brings them forward`); `pkg install` of one is refused, and
  base is not brought forward for another's `needs-base:`. Otherwise the
  next upgrade would undo the revert by accident.
- `pkg revert --undo` lifts the hold, then upgrades: the newest set again,
  its kernel among it (a restart). `pkg upgrade -f` lifts it too. Stopped
  part way, a revert is held as far as it went, and --undo brings it all
  forward.
- **A set made before pkg revert** (its base's stanza says no
  `pkg-has: revert`, which mkpkg writes since then) puts back a pkg that has
  no revert and holds nothing. The machine then stays there only until
  someone runs `pkg upgrade`, which brings it forward as ever. pkg says so
  before it starts: `pkg: SET was made before pkg revert: ...`.
- A set's INDEX is asked for by name, so its serial is neither held against
  the serials kept ("Serials", above) nor kept.

`make test-pkg-revert` (src/c4pc/tests/test-pkg-revert.sh) installs a PC in QEMU
from the CD, at 32 bits and at 64, every boot after the install with
`REVERT_MEM` MB (64, the Pi's). Its repository, a folder of a second disk,
keeps three sets of what the CD installed: one older than pkg revert
without busybox, the CD's own, and a newest with base and busybox a version
on and another kernel. It upgrades to the newest and restarts; lists the
sets; checks `-P -n revert`'s lines and `-n revert` to the oldest (said to
be older than pkg revert, busybox kept); reverts to the CD's set, asked
first, the kernel last, and restarts. Then the shell runs, `pkg list` is
that set's, `pkg verify` is clean, `/usr/lib/pkg/held` names it, upgrade
passes the held packages over and install refuses one. Last, `pkg revert
--undo` and a restart: the newest set again, nothing held. e2fsck finds the
disk clean.

**The test.** `make test-pkg` (src/c4pc/tests/test-pkg.sh) does three things:
1. Puts the packages, this tree's pkg and some packages made to be
   refused (pkgcheck.py) on an ext2 disk.
2. Boots C4IX on c4pc-host and c4pc-host64w with a blank target disk
   beside it, and runs the commands above against it.
3. Reads the target back with debugfs: every file with its bytes, the
   links, the records and the menu file. e2fsck must find it clean.

Where the tree has made `c4pc.iso`, test-pkg also boots with it as the
CD. It lists its packages, which makes pkg mount it, and installs
games-text from it into a blank disk.

`make test-pkg-net` (src/c4pc/tests/test-pkg-net.sh) does the same over HTTP:
1. Serves the packages with python3's http.server, which C4IX on
   c4pc-host reaches through a QEMU user network at 10.4.0.254, as
   test-ssh's machines do.
2. Fetches pkg itself with Busybox's wget.
3. Runs `update`, games-text into a blank target, and `upgrade` to a
   newer advent-32 from a second repository. The new version's file must
   arrive, and the records must be the new version's.
4. Checks that nothing is left in /var/cache/pkg, and that a missing
   repository's 404 is reported.

It signs what it serves with a key of its own, which C4IX fetches into
/etc/pkg/keys. It also checks that three repositories are refused: one
unsigned, one whose INDEX was changed after signing, and one signed by a
key C4IX has not.

Then the same over https, from test-tls's server with a certificate under
test-tls's throwaway CA:
- update, games-text into a second blank target, and the upgrade;
- the changed INDEX refused by its signature, over https too;
- the certificate refused without `--ca`, and one that has expired, each
  with fetch's reason;
- a pkg.conf with a `ca` line, an https line whose certificate is refused
  and an http line, which is still used;
- an http repository that redirects to https, followed;
- booted again with no date: said, and the update works.

`make test-pkg-hist` (src/c4pc/tests/test-pkg-hist.sh) serves two sets in the
layout above ("Old sets"), the newer one with a package a version on, and
at 32 bits and at 64:
1. Installs the package from the older set, and upgrades it from the
   layout: the newer set's version arrives.
2. Has a repository serve the newer INDEX, then the older one, as a replay
   would: the first is taken, the second refused, by update and upgrade.
3. Refuses there, after the newer one, an INDEX with no serial (signed, as
   the sets made before serials are); takes one from a repository with no
   serial kept; and checks `/usr/lib/pkg/serials`.
4. At 32 bits, runs each older pkg at hand (`PKG_OLD_BASES`: the base
   packages of the sets kept in `~/c4pkgs`) against the new INDEX: it counts
   and lists the packages, and installs and upgrades as this pkg does.

`make test-pkgsets` (tools/test-pkgsets.py) runs tools/pkgsets.py and
tools/pkg-publish.sh on sets made up for it: two publishes into a
directory, as into Lodestar's account, the prune, a clash and a changed set
refused, old copies taken in and retired, and what check finds.
## The kernel

`kernel-32` and `kernel-64` hold what GRUB loads from an installed disk's
`/boot`, the same files as the CD's:

| package | files |
|---|---|
| `kernel-32` | `/boot/c4pc.elf`, `/boot/c4pc64.elf` (the machine, on an i686 and on an x86-64), `/boot/c4ix32.c4r` (C4IX's kernel) |
| `kernel-64` | `/boot/c4pcw64.elf`, `/boot/c4ix64.c4r` |

`base` depends on it, so `pkg upgrade` brings a new kernel with the rest of
the system. GRUB itself is not in it: only the CD's installer writes that.

**The restart.** A new kernel runs once the machine is restarted. pkg never
restarts it. At a terminal it asks, and anything but `y` is no:
```
pkg: a new kernel is installed. The old one runs until this machine is restarted.
  The old one is still in the boot menu, under its last entry.
  Restarting ends every program, login and virtual machine on it.
  Restart now? [y/N]
```
With no one at a terminal (a script, `ssh HOST pkg upgrade`) it says
`Restart it when it suits you: reboot`, and reads nothing. With `-P` the
last line is `@restart`. Until the restart, each login shell says that a new
kernel is waiting: pkg leaves `/var/log/restart-needed`, which is in memory
and so is gone at the next boot. A kernel package whose files are what
`/boot` has already asks for nothing.

Two cases where pkg cannot ask, and what is said instead:
- **A machine whose kernel does not come from this disk** (no
  `/boot/grub/grub.cfg` or `/boot/loader`: a hypervisor's guest, a live
  disk). pkg says that a new kernel package is installed but this machine
  does not start from it, and that a guest gets its kernel from the control
  machine.
- **The upgrade was made by a pkg older than 2026-12-17**, which puts the
  kernel in and says nothing. The login shell says it then. It compares
  how many system calls the installed base's programs know (`calls:` in
  its record) with how many the running kernel has (`/proc/version`). Where
  the kernel has fewer, each login shell says: `The kernel running is older
  than this system's programs, which may need a newer one: restart this
  machine (reboot) to run the one installed, or pkg upgrade if none is.`

**The kernel before** stays, as `/boot/NAME.old`, and in GRUB's menu: the last
entry, "The kernel before the last upgrade", has every entry of the menu
again with the old files. If a new kernel does not start, pick it there,
then report it. What is kept is the kernel that was running: a second
upgrade before the restart replaces the one that never ran. A file's
SHA-256 is checked before it goes in.

**The power, and a full disk.** If the power goes part way, the machine
starts again: `/boot` has a whole kernel and a whole menu at every moment,
each file the old one or the new one. The new files are written out to the
disk before the first takes its place, and the old ones keep a second name
(`DIR/.pkgwas.N`) meanwhile. An upgrade cut short can leave the new c4pc with
the old kernel or the other way round; `pkg upgrade` again finishes it. Where
the disk has no room for the kernel package and 64 KB more, pkg says that it
does not fit, and changes nothing. The old kernel is kept beside the new one,
so it needs about 8 MB (32-bit) or 4 MB (64-bit) free.

**Programs newer than the kernel.** A program that makes a system call the
running kernel does not have is ended, and `reboot` could be such a program.
So the system's packages say how many system calls their libraries know
(`calls:`, `SYS_TOP` in c4ix.h), and the kernel says how many it has
(`/proc/version`, `calls`). Where the packages know more, pkg installs the
kernel alone, says how many packages wait, and asks for the restart. The
same command again after it installs them. Before it, pkg says to restart
first. `-f` goes on anyway. The refusal names both counts, `(it needs 302
system calls; the running kernel has 296)`, or says that the running kernel
gives none (one from before 2026-12-17). A hypervisor's guest runs the
kernel its control machine gives it (`vm images` there), not the one its own
kernel package puts in `/boot`, so a guest can be refused with an
up-to-date kernel package installed. This sees new system calls only, not a change in
what an old one does.

**Machines whose kernel is not GRUB's:**
- the Raspberry Pi: c4pc-host-pi loads a kernel from the Pi's own disk.
  `c4ix-pi` takes a new one out of C4IX's `/boot` at each start, so the same
  `pkg upgrade` and `reboot` do it there (docs/c4ix-pi.md). `/boot/loader`
  tells pkg so. c4pc-host-pi itself still comes with `c4ix-pi update`;
- a guest of the hypervisor gets its kernel from the control machine
  (`/vm/images`, `vm images`). The files are put on its disk and not used,
  and pkg asks for nothing.

**From a pkg older than this** (2026-12-17): it installs `kernel-32` as any
other package. It does not ask, and keeps no old kernel. Restart the machine
after that upgrade. On a machine with 64 MB and a kernel from before
c4pc f9a27aa2, put the new kernel in first and restart
(`pkg install kernel-32`, `reboot`, `pkg upgrade`): the old kernel can
damage files in an upgrade that writes more than fits in its memory.

`make test-pkg-kernel` (src/c4pc/tests/test-pkg-kernel.sh) does all of this on a
PC in QEMU, at 32 and at 64 bits: the question answered both ways, the
restart, the rest of the system after it, the old kernel from GRUB's menu,
no terminal, a full disk, and `/boot` after every single write the upgrade
makes to the disk, as a power cut there would leave it.


### The kernel's version (2026-12-22)

The kernel has a version, MAJOR.MINOR.PATCH, starting at 1.0.0: `#define
C4IX_VERSION` in `src/c4ix/c4ix.h`, the one line to change. It is bumped by
hand in the commit that changes a kernel that is published: PATCH for a
fix, MINOR when the system calls grow (`SYS_TOP`, what pkg compares) or a
program can see the change, MAJOR for one that breaks programs.

- The boot says it, on the console and in `/var/log/kernel` (dmesg):
  `c4ix: C4IX 1.0.0, 64-bit, 302 calls`.
- `/proc/version` starts with a line as Linux's does, `C4IX version 1.0.0
  (64-bit, 302 calls)`, then its "name value" lines as before (`release 1`,
  `bits`, `image`, `calls`) and `version 1.0.0`. What read it before reads
  it still: pkg and sh look for `calls`, setup and the desktop's installer
  for `release`.
- libc's `uname()` takes the version (`uname -r`: 1.0.0; `-v`: `1.0.0
  (64-bit, 302 calls)`; from a kernel before versions, 1 and C4IX).
- The kernel packages say it, `kernel-version:`, and their image's SHA-256,
  `kernel-image:`; and c4pc's version, the machine in /boot beside it,
  `machine-version:` (src/c4pc/version.h; [c4pc.md](c4pc.md), "Version"),
  which nothing compares. pkg names both kernels when it has put a new one in:
  "The new one is 1.0.1; this machine runs 1.0.0."
- `mkpkg.py --published DIR` (the publish step gives it the repository
  that is out) refuses a kernel whose image is not the one published under
  the same version: a change with no bump cannot go out. A published
  repository from before has no `kernel-image:`, and nothing is compared.

Compatibility stays with `calls:` (above): a kernel older than versions has
no version line, and pkg and sh go on as they did.

What each version added:

| version | date | what programs can see |
|---|---|---|
| 1.0.0 | 2026-12-22 | the first: the version itself, in the boot line, `/proc/version` and `uname -r` |
| 1.1.0 | 2026-12-23 | `#!` scripts: execve and spawn of a file that begins `#!` run the interpreter its first line names, as Linux's do (docs/c4ix-design.md, "#! scripts"); and mmap, `SYS_MMAN` (mmap, munmap, mprotect, msync, madvise: src/c4ix/mmap.c, docs/c4ix-mmu.md), so 303 calls. MINOR: the calls grew, and a script run by ash now runs the interpreter it names, not ash |
| 1.2.0 | 2026-12-27 | `fstrim` and hole punching, `SYS_FSTRIM` and `SYS_FPUNCH` (plan-trim); a signal ignored stays ignored across spawn, exec and fork, `SYS_SIGIGN`; file names up to 255 bytes and paths up to 1023, with `SYS_READDIR2` for whole names (plan-longnames); so 313 calls (311 is free). On the 64-bit kernel, 32-bit programs (`compat32` in /proc/cpuinfo, plan-compat32) and a user window up to 1 GB. MINOR: the calls grew. (The 2026-12-26 set's 1.1.0 had 308 already: `SYS_FTRUNC64`, `SYS_FALLOC`, `SYS_FHOLE` and `SYS_HALTHOLD`, plan-2gb, came without a bump.) |

### Why the running kernel is not replaced

It was looked at (2026-12-17), and a restart is the better choice.

- **What is in the way.** Everything C4IX knows about its programs is in the
  old kernel's own memory, in the old build's layout: each task's record
  (`struct task`, about 100 fields), its page directory and memory regions, its
  open files, the vnodes and the disk cache, the TCP connections, the ptys,
  the desktop's event rings, timers and locks. Pointers run between all of
  them. A new build's structures can differ in any field, and nothing would
  notice a mistake until it damaged a file.
- **What would help.** C4IX is better placed than most: a program that waits
  in a system call has no kernel stack to carry over, since its call is made
  again when it wakes (`sys_block`). So at one quiet moment there is no old
  code to return to.
- **The ways to do it:**
  - *Patching functions* (Linux's livepatch): a fix's new functions are
    loaded beside the old ones, and calls are sent there. It works only where
    no structure changes, and each patch needs writing and checking by hand.
    The fix to files dropped from the cache (f9a27aa2) could have been one.
    But 86 of the kernel's 163 commits from 2026-11-20 to 2026-12-17 changed
    its shared header too, where the structures are.
  - *Handing over*: the old kernel writes all of its state out in a fixed
    form, and the new one reads it in. That is a writer, a reader and a
    version for each subsystem in 21,000 lines of kernel, all to be kept
    right from then on, and tested from every version to every later one.
  - *Loading the new kernel without the BIOS* (Linux's kexec): every program
    still ends. It saves only the BIOS and GRUB's menu, a few seconds.
- **What it would save.** A restart: about 17 seconds on the Raspberry Pi, 6
  to stop and 12 to the next login. Servers started by `/etc/rc` come back by
  themselves. What is lost is what programs had open, which is why pkg asks.

