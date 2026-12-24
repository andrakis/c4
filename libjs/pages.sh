#!/bin/sh
# libjs/pages.sh [BRANCH] -- the c4m.js page for GitHub Pages, built here
# and committed to the site's repository, its disks to theirs; pushing
# them is yours (make pages).
#
#   PAGES_TREE  the tree it builds in (default ~/git/c4-pages): a clone of
#               this repository with every game checked out that may be
#               published (GAMES, below): all but Super Blit Kart, the
#               licence on whose art is not settled. Tyrian is there as
#               OpenTyrian, the engine, without Tyrian 2.1's data, which
#               may not be passed on: the site's visitors bring their own
#               through the page's Uploads (libjs/uploads.js), and
#               libjs/site.sh refuses a site with any of it
#   PAGES_REPO  the site's repository (default ~/git/andrakis.github.io);
#               the site is its c4/, https://andrakis.github.io/c4/libjs/web/
#   PAGES_DISKS the disks' repository (default ~/git/c4-disks), a clone of
#               andrakis/c4-disks: GitHub Pages takes a site of 1 GB at most,
#               and the disks are most of it, so they are a Pages site of
#               their own, https://andrakis.github.io/c4-disks/ -- on the
#               page's host, so the page reads them as its own (no CORS,
#               and coi.js isolates it as before). Every directory under
#               src/c4bb/images and libjs/images goes there, at the same
#               path, and the site's libjs/web/site.js says where
#               (SITE.images, SITE.ljimages). The repository is all
#               pages.sh's: what it had is replaced
#   PAGES_DISKS_URL  where that site is on the page's host (default
#               /c4-disks)
#   PAGES_DISKS_FRESH  1 (the default): the disks' commit has no parent,
#               and replaces the branch's, so their repository is only ever
#               one publish deep, not every image each build changed (the
#               user's choice, 2026-12-05): pushing it is git push --force.
#               0: an ordinary commit on the last
#   PAGES_OR1K_URL  where Linux on OpenRISC 1000's sysroot is on the
#               page's host (default /c4-or1k-sysroot): andrakis/c4-or1k-sysroot,
#               a Pages site of its own, published apart -- it changes almost
#               never (libjs/or1k/mksysroot.py makes it, libjs/or1k/README.md)
#   PAGES_JOBS  make's -j (default 2)
#
# BRANCH (default: the one checked out here) is fetched from this
# repository, committed work only. The build tree keeps its objects
# between runs, so a run after the first remakes only what changed. The
# games' data comes from this tree's games/NAME/data where it is there,
# else from the games' MIRRORS (games/README.md), checked by SHA-256 --
# never Tyrian's (there is no tyrian-data; TYRIAN_ZIP set stops this
# here). Quake's is its whole shareware zip (QUAKE_AS_ZIP=1), which the
# page unpacks. Blood's is its shareware episode, version 1.11, every
# one of its files as its terms want (BLOODHLP.TXT): this tree's
# games/blood/data/blood111, else games/blood/c4/fetch-shareware.sh's
# ($BLOOD_EXE, else the web, checked by SHA-256); a directory with any
# other file than the shareware's (the registered game's TILES*.ART, say)
# stops this here.
#
# Publishing (libjs/README.md, "Publishing"): push the site first, wait
# for its deploy (pages/builds/latest: built) and ten minutes more (the
# browsers' copies of the old page), then the disks, then wait ten
# minutes and reload. The site boots C4IX from
# the disks' own kernel (app.js KERNEL), so the disks' one push brings the
# kernel with its programs. A site before 2026-12-24 read the kernel from
# itself, so with the new disks first it booted the new programs on its old
# kernel, which they do not run.
#
# The site repository is built by Jekyll (its _config.yml), which keeps
# a file without front matter as it is, but:
# - leaves out any name starting with . (the site has none: .gitignore
#   and the like are left out here) or _, unless _config.yml's include
#   names it (it has _*.h and _*.H, for the headers of Rise of the Triad
#   and Blood; Jekyll's match is case-sensitive): a name of
#   the site's it would leave out stops this here;
# - makes every .md a page (jekyll-optional-front-matter), Liquid and
#   all, so the site has none: the page reads none of them.
set -e
die() { echo "libjs/pages.sh: $*" >&2; exit 1; }
here=$(cd "$(dirname "$0")/.." && pwd)
branch=${1:-$(git -C "$here" rev-parse --abbrev-ref HEAD)}
tree=${PAGES_TREE:-$HOME/git/c4-pages}
repo=${PAGES_REPO:-$HOME/git/andrakis.github.io}
[ -d "$repo/.git" ] || die "$repo is not the site's repository (PAGES_REPO)"
[ -z "$(git -C "$repo" status --porcelain -- c4)" ] || die "$repo/c4 has changes of its own: commit or drop them first"
disks=${PAGES_DISKS:-$HOME/git/c4-disks}
durl=${PAGES_DISKS_URL:-/c4-disks}
durl=${durl%/}
[ -d "$disks/.git" ] || die "$disks is not the disks' repository (PAGES_DISKS): git clone git@github.com:andrakis/c4-disks.git $disks"
[ -z "$(git -C "$disks" status --porcelain)" ] || die "$disks has changes of its own: commit or drop them first"
[ -z "${TYRIAN_ZIP+x}" ] || die "TYRIAN_ZIP is set: Tyrian 2.1's data may not be published (unset it)"
# the games: every one but sbk
GAMES="wolf3d doom rott quake duke3d sw blood frotz advent puzzles ace bsdgames pdcurses tyrian"

# the build tree, at BRANCH
[ -d "$tree/.git" ] || git clone -q --no-checkout "$here" "$tree"
git -C "$tree" fetch -q "$here" "$branch"
git -C "$tree" checkout -q --detach FETCH_HEAD
for g in $GAMES; do
    u=$(git -C "$here" config "submodule.$g.url" || true)
    if [ -n "$u" ]; then git -C "$tree" config "submodule.$g.url" "$u"; fi
done
# (.gitmodules says update = none for every game: checkout, here)
git -C "$tree" -c protocol.file.allow=always $(for g in $GAMES; do printf ' -c submodule.%s.update=checkout' $g; done) \
    submodule update -q --init --checkout $(for g in $GAMES; do printf ' games/%s' $g; done)
# a tree that had Super Blit Kart checked out by an older run
if [ -e "$tree/games/sbk/c4.mk" ]; then git -C "$tree" submodule deinit -q -f games/sbk; fi
# Tyrian's data directory as committed (its README), nothing more
extra=$(git -C "$tree/games/tyrian" status --porcelain --ignored -- data)
[ -z "$extra" ] || die "$tree/games/tyrian/data has more than its README: Tyrian 2.1's data may not be published: $extra"
rev=$(git -C "$tree" rev-parse --short HEAD)

# the games' data: this tree's copies, else their MIRRORS
cd "$tree"
have() { if [ -f "$here/games/$1" ]; then echo "$here/games/$1"; fi; }
WOLF3D_ZIP=${WOLF3D_ZIP:-$(have wolf3d/data/1wolf14.zip)} \
DOOM_WAD=${DOOM_WAD:-$(have doom/data/doom1.wad)} \
ROTT_ZIP=${ROTT_ZIP:-$(have rott/data/1rott13.zip)} \
QUAKE_ZIP=${QUAKE_ZIP:-$(have quake/data/quake106.zip)} \
DUKE3D_ZIP=${DUKE3D_ZIP:-$(have duke3d/data/3dduke13.zip)} \
SW_ZIP=${SW_ZIP:-$(have sw/data/3dsw12.zip)} \
ZORK1_Z3=${ZORK1_Z3:-$(have frotz/data/zork1.z3)} \
ZORK2_Z3=${ZORK2_Z3:-$(have frotz/data/zork2.z3)} \
ZORK3_Z3=${ZORK3_Z3:-$(have frotz/data/zork3.z3)} \
    make -s wolf3d-data doom-data rott-data quake-data duke3d-data sw-data frotz-data
# Blood's shareware: this tree's, else fetch-shareware.sh's; nothing but
# its files (games/blood/c4-images.sh's BLOOD_FILES, all of which go on the disk)
bd=games/blood/data/blood111
if [ ! -f $bd/BLOOD.RFF ] && [ -f "$here/$bd/BLOOD.RFF" ]; then
    mkdir -p $bd && cp "$here/$bd"/* $bd/
fi
make -s blood-data
want=$(sed -n 's/^BLOOD_FILES="\(.*\)"$/\1/p' games/blood/c4-images.sh | tr ' ' '\n' | sort)
[ -n "$want" ] || die "games/blood/c4-images.sh names no BLOOD_FILES"
[ "$(ls $bd | sort)" = "$want" ] || die "$tree/$bd is not Blood's shareware, file for file (only it may be published): $(ls $bd | tr '\n' ' ')"
echo "libjs/pages.sh: building the images in $tree at $branch ($rev)"
QUAKE_AS_ZIP=1 make -s -j"${PAGES_JOBS:-2}" c4bb-images

# the site, in the site's repository
sh libjs/site.sh "$repo/c4"
# two disks the page never loads, so the disks stay under Pages' 1 GB:
# climb, the node tests', and c4ke-root, whose programs only the Code
# Explorer lists (libjs/web/explore.js skips a disk that is not there)
rm -rf "$repo/c4/src/c4bb/images/climb" "$repo/c4/src/c4bb/images/c4ke-root"
# the disks, in theirs: every directory under the two images directories,
# at the same path. Their site is served as it is (.nojekyll), so their
# .c4ix-dir files, sources' .md and _*.h stay. The site's site.js is the
# tree's, and where the disks are
grep -q '^export const SITE = ' "$repo/c4/libjs/web/site.js" || die "libjs/web/site.js exports no SITE"
find "$disks" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
for d in src/c4bb/images libjs/images; do
    mkdir -p "$disks/$d"
    for s in "$repo/c4/$d"/*/; do mv "${s%/}" "$disks/$d/"; done
done
rmdir "$repo/c4/libjs/images" 2>/dev/null || true
: > "$disks/.nojekyll"
# GitHub's secret scanning reads Blood's tile art (*.ART) as text: some
# of its pixels spell a WeChat App ID by chance (WX6666655F6204A0A4 in
# SHARE000.ART, as in every repository with Blood's tiles), and each
# publish would raise the alert again
mkdir -p "$disks/.github"
cat > "$disks/.github/secret_scanning.yml" <<EOF
# libjs/pages.sh: Blood's tile art is pixels, not secrets
paths-ignore:
  - "**/*.ART"
  - "**/*.art"
EOF
cat > "$disks/README.md" <<EOF
# c4-disks

The disks of the c4m.js page, https://andrakis.github.io/c4/libjs/web/,
from c4 $rev (andrakis/c4, $branch): the directories of its
src/c4bb/images and libjs/images, at the same paths. The page is a site
of its own (andrakis.github.io's c4/), and GitHub Pages takes a site of
1 GB at most, so its disks are here, served on the same host; the page's
libjs/web/site.js says where. c4's libjs/pages.sh builds both.

The games on the disks are their shareware releases, each under its own
terms, which are on the disks with it.
EOF
cat >> "$repo/c4/libjs/web/site.js" <<EOF

// libjs/pages.sh: this site's disks are a Pages site of their own,
// andrakis/c4-disks, on this host
Object.assign(SITE, { images: '$durl/src/c4bb/images', ljimages: '$durl/libjs/images' });
EOF
# the network's relay is the page's own default (wss://relay.jaithe.dev/) unless C4_PAGES_RELAY names another
[ -z "${C4_PAGES_RELAY:-}" ] || echo "Object.assign(SITE, { relay: '$C4_PAGES_RELAY' });" >> "$repo/c4/libjs/web/site.js"
# Linux on OpenRISC 1000's sysroot, andrakis/c4-or1k-sysroot on this host
echo "Object.assign(SITE, { or1k: '${PAGES_OR1K_URL:-/c4-or1k-sysroot}/' });" >> "$repo/c4/libjs/web/site.js"
# GitHub Pages refuses a site over 1 GB
for t in "$repo/c4" "$disks"; do
    n=$(du -sb --exclude=.git "$t" | cut -f1)
    [ "$n" -le 1000000000 ] || die "$t is $n bytes: GitHub Pages takes 1 GB at most"
done
find "$repo/c4" -name '*.md' -delete
find "$repo/c4" -mindepth 1 -name '.*' -prune -exec rm -rf {} +
hidden=$(cd "$repo/c4" && find . -name '_*' ! -name '_*.h' ! -name '_*.H' | head -5 | tr '\n' ' ')
[ -z "$hidden" ] || die "Jekyll would leave these out of the site (_config.yml's include): $hidden"
grep -q '_\*\.h' "$repo/_config.yml" || die "$repo/_config.yml does not include _*.h (Rise of the Triad's headers)"
grep -q '_\*\.H' "$repo/_config.yml" || die "$repo/_config.yml does not include _*.H (Blood's headers)"
# the disks' commit, then the site's, which names it
msg() {
    printf '%s at c4 %s (%s)\n\nBuilt by c4'"'"'s libjs/pages.sh, with the games that may be published:\n%s; Tyrian\nwith the visitor'"'"'s own data (Uploads).\n%s%s' \
        "$1" "$rev" "$branch" "$GAMES" "$2" "${PAGES_TRAILER:+
$PAGES_TRAILER
}"
}
cd "$disks"
git add -A .
if git diff --cached --quiet; then
    echo "libjs/pages.sh: the disks are as they were"
elif [ "${PAGES_DISKS_FRESH:-1}" != 0 ] && git rev-parse -q --verify HEAD >/dev/null; then
    b=$(git symbolic-ref --short HEAD)
    git checkout -q --orphan c4-disks-fresh
    msg "The c4m.js page's disks" '' | git commit -q -F -
    git branch -q -M "$b"
    echo "libjs/pages.sh: committed $(git rev-parse --short HEAD) in $disks with no parent, $(du -sh --exclude=.git . | cut -f1); git -C $disks push --force to publish it, after the site"
else
    msg "The c4m.js page's disks" '' | git commit -q -F -
    echo "libjs/pages.sh: committed $(git rev-parse --short HEAD) in $disks, $(du -sh --exclude=.git . | cut -f1); git -C $disks push to publish it, after the site"
fi
drev=$(git rev-parse --short HEAD)
cd "$repo"
git add -A c4
if git diff --cached --quiet -- c4; then
    echo "libjs/pages.sh: the site is as it was; nothing to commit"
    exit 0
fi
msg 'c4: the c4m.js page' "
Its disks: andrakis/c4-disks $drev.
" | git commit -q -F - -- c4
echo "libjs/pages.sh: committed $(git rev-parse --short HEAD) in $repo, $(du -sh c4 | cut -f1); git -C $repo push to publish it, then, once it is deployed and ten minutes more, the disks (libjs/README.md, Publishing)"
