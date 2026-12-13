#!/bin/bash
# test-pkg.sh [32|64|all] -- pkg, C4IX's packages (docs/c4ix-packages.md),
# in C4IX on c4pc-host: the 32-bit system (c4pc-host) and the 64-bit one
# (c4pc-host64w). make test-pkg.
#
# The packages (.c4pc/pkgs, make c4ix-pkgs) and this tree's pkg go on an
# ext2 disk mke2fs makes (hd0, mounted at /mnt/r), with packages made to be
# refused (pkgcheck.py extra); a blank ext2 disk is the target (hd1, /mnt/t)
# that pkg -R fills, as the installer will. Afterwards debugfs reads the
# target from here: every file a package names with its bytes, its links,
# its records in /var/lib/pkg; and e2fsck finds the disk clean.
#
# 32 bits: list -a, search, info; -n and --progress (@need, @total, @pkg,
# @progress, @done); games-text into the target with what it depends on;
# list, files, owner, verify; refused: removing frotz-32 while zork needs
# frotz, a package claiming frotz-32's file, a repository whose INDEX has
# another SHA-256, a damaged package; a changed file found by verify and
# kept by remove; zork and frotz-32 removed, their menu lines with them;
# doom on the running system itself (/, the RAM): doom-32 and the
# doom-shareware it recommends, both removed again.
# 64 bits: vi and btop (vi-64, btop-64), doom refused (there is no
# doom-64), doom-shareware (arch all) taken.
set -u
WHICH=${1:-all}
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
HERE=$(dirname "$0")
W=.c4pc/pkgtest
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "test-pkg: skipped, no e2fsprogs"; exit 0
fi
[ -f $REPO/INDEX ] || { echo "test-pkg: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
rm -rf $W && mkdir -p $W/repo
cp -al $REPO/INDEX $REPO/ix32 $REPO/ix64 $REPO/all $W/repo/
python3 -I $HERE/pkgcheck.py extra $REPO $W/repo/extra > /dev/null || { echo "test-pkg: pkgcheck extra failed"; exit 1; }
cp .c4pc/bin/c4ix-pkg.c4r $W/repo/pkg32.c4r
[ -f .c4pc/disk64/c4ix-pkg.c4r ] && cp .c4pc/disk64/c4ix-pkg.c4r $W/repo/pkg64.c4r
mb=$(( $(du -sm $W/repo | cut -f1) * 5 / 4 + 32 ))
mke2fs -q -t ext2 -b 4096 -d $W/repo $W/repo.img ${mb}M
pk () { ls $REPO/*/"$1"_*.pkg | head -1; }
grepo () { grep -qF -- "$2" $1; }

run32 () {
  echo "  ---   32 bits (c4pc-host, $IMAGES)"
  mke2fs -q -t ext2 -b 1024 $W/t32.img 96M
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'cp /mnt/r/pkg32.c4r /bin/pkg' \
    'pkg --repo /mnt/r list -a' 'pkg --repo /mnt/r search zork' 'pkg --repo /mnt/r info doom' \
    'pkg -R /mnt/t --repo /mnt/r -n -P install games-text' \
    'pkg -R /mnt/t --repo /mnt/r -P install games-text' \
    'pkg -R /mnt/t list' 'pkg -R /mnt/t files zork' 'pkg -R /mnt/t owner /usr/games/bin/zork1' 'pkg -R /mnt/t verify' \
    'pkg -R /mnt/t --repo /mnt/r install frotz-32' \
    'pkg -R /mnt/t remove frotz-32' 'pkg -R /mnt/t remove games-text' 'pkg -R /mnt/t remove frotz-32' \
    'pkg -R /mnt/t install /mnt/r/extra/conflict.pkg' \
    'pkg -R /mnt/t --repo /mnt/r/extra/bad install doom-shareware' \
    'pkg -R /mnt/t remove advent-32' 'pkg -R /mnt/t install /mnt/r/extra/damaged.pkg' \
    'pkg -R /mnt/t --repo /mnt/r install advent' \
    'echo changed > /mnt/t/usr/games/advent/advent.c4r' \
    'pkg -R /mnt/t verify' 'pkg -R /mnt/t remove advent-32' \
    'pkg -R /mnt/t remove zork' 'pkg -R /mnt/t remove frotz-32' \
    'pkg -R /mnt/t --repo /mnt/r install zork' \
    'pkg --repo /mnt/r install doom' 'echo ==A' 'pkg list' 'pkg owner /usr/games/doom/doom1.wad' 'pkg owner /usr/games/bin/doom' \
    'pkg remove doom-32' 'echo ==B' 'pkg list' 'pkg remove doom-shareware' 'echo ==C' 'pkg list' 'echo ==D' \
    'cd /' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/in32.txt
  timeout 1800 ./c4pc-host --mmu -m 192 -d $IMAGES/disk --disk $W/repo.img --disk $W/t32.img $IMAGES/c4ix32.c4r < $W/in32.txt > $W/out32.txt 2>&1
  o=$W/out32.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  grepo $o "i bsdgames-32:ix32" && grepo $o "i zork:all" && ok "list: what was installed, games-text's members" || bad "list"
  grep -qE "^  doom-32:ix32 .*Doom" $o && grep -qE "^  zork:all " $o && ok "list -a: the repository's, doom-32 and zork among them" || bad "list -a"
  grep -qE "zork:all .*Zork I, II and III" $o && ok "search zork" || bad "search zork"
  grep -qx "name: doom-32" $o && grep -qx "installed: no" $o && ok "info doom: doom-32's manifest (doom provided by it)" || bad "info doom"
  grep -qE "^@need frotz-32 [^ ]+ ix32 [0-9]+$" $o && grep -qE "^@need zork [^ ]+ all [0-9]+$" $o && grep -qE "^@need games-text " $o \
    && grep -qE "^@total [0-9]+$" $o && ok "-n -P: @need each, frotz-32 before the zork that needs it, and @total" || bad "-n -P"
  grep -qE "^@pkg bsdgames-32 [0-9]+$" $o && grep -qE "^@progress [0-9]+ [0-9]+ /usr/games/bsdgames/" $o && grep -qx "@done games-text" $o \
    && ok "-P: @pkg, @progress KB_DONE KB_TOTAL PATH, @done" || bad "-P lines"
  awk '/^@progress/{d=$2; t=$3} END{exit !(d>0 && d<=t)}' $o && ok "-P: KB_DONE ends at most KB_TOTAL" || bad "-P: KB_DONE against KB_TOTAL"
  grepo $o "/usr/games/frotz/data/zork1.z3" && grepo $o "/usr/games/bin/zork1" && ok "files zork: its files and its links" || bad "files zork"
  grep -qx "zork" $o && ok "owner /usr/games/bin/zork1: zork" || bad "owner"
  grepo $o "pkg: every file is as it was installed" && ok "verify: nothing changed" || bad "verify on a fresh install"
  grepo $o "pkg: frotz-32 0-" && grepo $o "is installed already" && ok "install of what is there: said so, nothing done" || bad "installing what is installed"
  grepo $o "frotz-32: games-text depends on it" && ok "remove frotz-32: refused, the group games-text depends on it" || bad "remove what a group needs"
  grepo $o "frotz-32: zork depends on it" && ok "... and once games-text is gone, refused still: zork depends on frotz" || bad "remove what another needs"
  grepo $o "/usr/games/frotz/frotz.c4r belongs to frotz-32" && ok "a package claiming frotz-32's file: refused" || bad "the conflicting package"
  grepo $o "is not the package INDEX names" && ok "a package whose SHA-256 is not INDEX's: refused" || bad "INDEX's SHA-256"
  grepo $o "the package is damaged" && ok "a damaged package: refused" || bad "the damaged package"
  grepo $o "/usr/games/advent/advent.c4r has changed" && ok "verify: a changed file found" || bad "verify: the changed file"
  grepo $o "kept /usr/games/advent/advent.c4r: changed since it was installed" && ok "remove: the changed file kept" || bad "remove: the changed file"
  sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
  sec A B | grep -q "^i doom-32:ix32" && sec A B | grep -q "^i doom-shareware:all" && sec A B | grep -qx doom-shareware \
    && sec A B | grep -qx doom-32 && ok "doom on the running system: doom-32 and the doom-shareware it recommends" || bad "doom on the running system"
  ! sec B C | grep -q "doom-32" && sec B C | grep -q "^i doom-shareware:all" && ! sec C D | grep -q "doom" \
    && ok "... removed one, then the other" || bad "removing doom-32, then doom-shareware"
  echo; for p in bsdgames-32; do python3 -I $HERE/pkgcheck.py has $W/t32.img $(pk $p) || fail=1; done
  grep -q "cannot link" $o && { grep "cannot link" $o | head -3; bad "a link not made"; } || ok "every link made"
  for p in zork frotz-32; do python3 -I $HERE/pkgcheck.py has $W/t32.img $(pk $p) || fail=1; done
  for p in games-text advent-32; do
    python3 -I $HERE/pkgcheck.py gone $W/t32.img $(pk $p) > $W/gone.txt
    grep -v "advent/advent.c4r is still there\|: 1 wrong\|OK$" $W/gone.txt | grep -q . && { cat $W/gone.txt; bad "$p: not all gone"; } || ok "$p: its files, links and records gone (a changed file kept)"
  done
  python3 -I $HERE/pkgcheck.py cat $W/t32.img /usr/games/advent/advent.c4r | grep -qx changed && ok "the changed file is still there" || bad "the kept file"
  apps=$(python3 -I $HERE/pkgcheck.py cat $W/t32.img /etc/desktop.apps)
  echo "$apps" | grep -q "^Games/BSD Games|Go Fish|fish$" && echo "$apps" | grep -q "^Games/Text Adventures|Zork I|zork1$" \
    && ! echo "$apps" | grep -q "Open Adventure" && [ $(echo "$apps" | grep -c "Zork I|") = 1 ] \
    && ok "/etc/desktop.apps: the BSD games' lines, zork's once (reinstalled), none of advent's" || bad "/etc/desktop.apps"
  PATH=$PATH:/sbin e2fsck -fn $W/t32.img > $W/fsck32.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsck32.txt)"
}

run64 () {
  echo "  ---   64 bits (c4pc-host64w, .c4pc/disk64)"
  [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; return; }
  mke2fs -q -t ext2 -b 1024 $W/t64.img 32M
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'cp /mnt/r/pkg64.c4r /bin/pkg' \
    'pkg -R /mnt/t --repo /mnt/r -P install vi btop' 'pkg -R /mnt/t --repo /mnt/r install doom' \
    'pkg -R /mnt/t --repo /mnt/r install doom-shareware' 'pkg -R /mnt/t list' 'pkg -R /mnt/t verify' \
    'cd /' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/in64.txt
  timeout 1800 ./c4pc-host64w --mmu -m 192 -d .c4pc/disk64 --disk $W/repo.img --disk $W/t64.img .c4pc/disk64/c4ix.c4r < $W/in64.txt > $W/out64.txt 2>&1
  o=$W/out64.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  grep -qx "@done vi-64" $o && grep -qx "@done btop-64" $o && ok "vi and btop: vi-64 and btop-64" || bad "vi and btop at 64 bits"
  grepo $o "doom: no repository has it" && ok "doom: refused, there is no doom-64" || bad "doom at 64 bits"
  grepo $o "i doom-shareware:all" && ok "doom-shareware, arch all: installed" || bad "doom-shareware at 64 bits"
  echo; for p in vi-64 btop-64 doom-shareware; do python3 -I $HERE/pkgcheck.py has $W/t64.img $(pk $p) || fail=1; done
  PATH=$PATH:/sbin e2fsck -fn $W/t64.img > $W/fsck64.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsck64.txt)"
}

case $WHICH in 32) run32 ;; 64) run64 ;; *) run32; run64 ;; esac
[ $fail = 0 ] && echo "test-pkg: OK" || { echo "test-pkg: FAILED (logs in $W)"; exit 1; }
