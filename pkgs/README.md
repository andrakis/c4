# pkgs/: what C4IX's packages are made of

Each `NAME.txt` here describes the packages cut from one game's or port's
`c4ix.vfs.txt` block (games/NAME, ports/NAME). `tools/mkpkg.py` reads them,
resolves the block's entries against the built disks and writes the
packages and their INDEX (`make c4ix-pkgs`, docs/c4ix-packages.md).

A file is stanzas, a blank line between them, `key: value` lines in each.
A line that starts with a space continues the key before it.

| key | in | what |
|---|---|---|
| `from` | the first stanza | the block: `games/doom` or `ports/neatvi` |
| `package` | each stanza | the package's name: a program's is made NAME-32 or NAME-64 for its word size, which then provides NAME; data (arch `all`) keeps NAME |
| `arch` | each | `ix32`, `ix64`, both (`ix32 ix64`), or `all` (data only) |
| `files` | each | the block's entries this package takes, by their path inside the block's directory (`doom.c4r`, `data/`, `*.DEM`); `*` is everything no stanza before took |
| `skip` | the first | entries no package takes: data that may not be passed on (tyrian's `data/`) |
| `apps` | any | `yes`: the block's `#@app` lines go in this package (the first stanza's by default) |
| `version` | any | the upstream version; mkpkg adds `-c4.N`, N the commits on the block's repository |
| `group`, `summary`, `description`, `licence`, `publish`, `depends`, `recommends`, `provides` | any | copied into the package's +PKG |
| `cd` | any | `no`: published (with `publish: yes`), but not on the CD: in `pkgs-public`, not `pkgs-cd` (postgres: installed from a repository when asked for) |
| `source` | the first | `no`: no NAME-source package of the repository's files (made by default) |
| `omit` | the first | `yes`: no package at all from this block (sbk) |
| `tree` | the first | a staged tree instead of a block: a port built inside C4IX by its own configure and make, installed with `DESTDIR` and brought out to `TREE/ix32` (and `TREE/ix64`) from the c4 tree's root. `files` and `skip` then name paths in it without the leading `/` (`usr/bin/*`, `usr/share/info/dir`); a symbolic link or a second name of a file is a `+LINKS` line; an arch whose tree isn't there is left out, saying so (`make NAME-built` makes it, by hand). No `NAME-source`: the fork is the source (helios `~/gate/plans/plan-buildtools.md`, B4) |

`publish: no` keeps a package out of `pkgs-public`, the set any public
repository gets, and so out of `pkgs-cd`, the CD's, which is that set less
the packages that say `cd: no`. Registered or private game data is never described
here: `skip` it. `deny-names.txt` lists names that must never be in any
package, and mkpkg refuses one that is (section 7 of plan-packages.md).

`groups.txt` holds the group packages, which only depend on their members.
