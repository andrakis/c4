#!/bin/bash
# test-pkg.sh [32|64|base|lib32|guard|cd|qemu|desk|all] -- pkg, C4IX's packages (docs/c4ix-packages.md),
# in C4IX on c4pc-host: the 32-bit system (c4pc-host) and the 64-bit one
# (c4pc-host64w). make test-pkg.
#
# The packages (.c4pc/pkgs, make c4ix-pkgs) and this tree's pkg go on an
# ext2 disk mke2fs makes (hd0, mounted at /mnt/r), with packages made to be
# refused (pkgcheck.py extra); a blank ext2 disk is the target (hd1, /mnt/t)
# that pkg -R fills, as the installer will. Afterwards debugfs reads the
# target from here: every file a package names with its bytes, its links,
# its records in /usr/lib/pkg/records; and e2fsck finds the disk clean.
#
# 32 bits: list -a, search, info; -n and --progress (@need, @total, @pkg,
# @progress, @done); games-text into the target with what it depends on;
# list, files, owner, verify; refused: removing frotz-32 while zork needs
# frotz, a package claiming frotz-32's file, a repository whose INDEX has
# another SHA-256, a damaged package; a changed file found by verify and
# kept by remove; zork and frotz-32 removed, their menu lines with them;
# doom on the running system itself (/, the RAM): the image's /usr/games/bin/doom
# and tdoom symbolic links to doom.c4r (vfs-games.py), then doom-32 and the
# doom-shareware it recommends, pkg owner naming doom-32 for both names, both
# removed again.
# 64 bits: the desktop's four pictures (the hypervisor's two among them) in
# desktop-64 and on the 64-bit disk; vi and btop (vi-64, btop-64); doom,
# which has no doom-64, the 32-bit doom-32 with lib32 (the 32-bit system's
# libraries, at /lib32), as this system runs 32-bit programs (plan-compat32
# C6); doom-shareware (arch all) taken.
# plain (plan-or1kpkg K0): pkg selftest (RFC 8032's Ed25519 vectors, SHA-256
# and SHA-512), the INDEX's signature and a big package's SHA-256 timed, at 32
# and 64 bits, with the machine's crypto accelerators on and then off
# (--no-osaccel), and the repository read with them off: pkg's plain C.
# PKG_HOST_FLAGS: more flags for every c4pc-host run (--no-osaccel: all of
# test-pkg with the accelerators off).
# guard: lib32-32 depends on lib32-needs-new-pkg, which only the empty
# lib32-guard-32 provides (mkpkg.py): today's pkg installs both; the pkg of
# 2026-12-25 (OLDREV64, built from git as disk64.sh builds pkg, finding a
# name as every pkg before compat32 C6 does) puts an unguarded lib32-32 at
# /lib, and refuses a guarded one, and the guard alone, naming what it lacks;
# app-32, whose depends tool-32 and tool-64 both provide, takes tool-32.
set -u
HOSTF=${PKG_HOST_FLAGS:-}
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
for d in INDEX INDEX.sig ix32 ix64 all; do [ -e $REPO/$d ] && cp -al $REPO/$d $W/repo/; done
python3 -I $HERE/pkgcheck.py extra $REPO $W/repo/extra > /dev/null || { echo "test-pkg: pkgcheck extra failed"; exit 1; }
for b in 32 64; do
  python3 -I $HERE/pkgcheck.py basereq $W/repo/nb$b $b > /dev/null || { echo "test-pkg: pkgcheck basereq failed"; exit 1; }
done
python3 -I $HERE/pkgcheck.py lib32req $W/repo/l32 > /dev/null || { echo "test-pkg: pkgcheck lib32req failed"; exit 1; }
python3 -I $HERE/pkgcheck.py lib32guard $W/repo/l32g > /dev/null || { echo "test-pkg: pkgcheck lib32guard failed"; exit 1; }
# the 64-bit pkg of 2026-12-25 (the CD c4pc-18e2ed59's): its name lookup is
# every pkg's before compat32 C6 (6a5060d3). Built as disk64.sh builds pkg,
# against the disk's libraries under their /lib names
OLDREV64=${OLDREV64:-18e2ed59}
old64=no
if [ -f .c4pc/disk64/c4ix-libarc.c4s ] && git cat-file -e $OLDREV64:src/c4ix/user/pkg.c 2> /dev/null; then
  mkdir -p $W/old64/lib
  cp .c4pc/disk64/c4ix-libarc.c4s $W/old64/lib/libarc.c4s; cp .c4pc/disk64/c4ix-libc4ix.c4s $W/old64/lib/libc4ix.c4s
  git show $OLDREV64:src/c4ix/user/pkg.c > $W/old64/pkg.c
  ./c4sc-host compile -O -c -D C4IX_SHARED -I src/c4ix/include $W/old64/pkg.c $W/old64/pkg.c4o > $W/old64/log.txt 2>&1 &&
    ./c4rlink $W/old64/pkg.c4o -l $W/old64/lib/libarc.c4s -l $W/old64/lib/libc4ix.c4s -o $W/repo/old64.c4r >> $W/old64/log.txt 2>&1 && old64=yes
fi
cp .c4pc/bin/c4ix-pkg.c4r $W/repo/pkg32.c4r
# the key the packages' INDEX may be signed with (PKG_SIGN), for /etc/pkg/keys
cp src/c4ix/pkg-keys/c4pkg.pub $W/repo/c4pkg.pub
[ -f .c4pc/disk64/c4ix-pkg.c4r ] && cp .c4pc/disk64/c4ix-pkg.c4r $W/repo/pkg64.c4r
mb=$(( $(du -sm $W/repo | cut -f1) * 5 / 4 + 32 ))
mke2fs -q -t ext2 -b 4096 -d $W/repo $W/repo.img ${mb}M
pk () { ls $REPO/*/"$1"_*.pkg | head -1; }
KEYIN=('mkdir /etc/pkg' 'mkdir /etc/pkg/keys' 'cp /mnt/r/c4pkg.pub /etc/pkg/keys/c4pkg.pub')
signed=no; [ -f $REPO/INDEX.sig ] && signed=yes
grepo () { grep -qF -- "$2" $1; }

run32 () {
  echo "  ---   32 bits (c4pc-host, $IMAGES)"
  mke2fs -q -t ext2 -b 1024 $W/t32.img 96M
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'cp /mnt/r/pkg32.c4r /bin/pkg' "${KEYIN[@]}" \
    'pkg --repo /mnt/r list -a' 'pkg --repo /mnt/r search zork' 'pkg --repo /mnt/r info doom' \
    'pkg -R /mnt/t --repo /mnt/r -n -P install games-text' \
    'pkg -R /mnt/t --repo /mnt/r -P install games-text' \
    'pkg -R /mnt/t list' 'pkg -R /mnt/t files zork' 'pkg -R /mnt/t owner /usr/games/bin/zork1' 'pkg -R /mnt/t verify' \
    'pkg -R /mnt/t --repo /mnt/r install frotz-32' \
    'pkg -R /mnt/t remove frotz-32' 'pkg -R /mnt/t remove games-text' 'pkg -R /mnt/t remove frotz-32' \
    'pkg -R /mnt/t install /mnt/r/extra/conflict.pkg' \
    'pkg -R /mnt/t --repo /mnt/r/extra/bad install doom-shareware' \
    'pkg -R /mnt/t remove advent-32' 'pkg -R /mnt/t install /mnt/r/extra/damaged.pkg' \
    'pkg -R /mnt/t install /mnt/r/extra/otherarch.pkg' \
    'pkg -R /mnt/t --repo /mnt/r install advent' \
    'echo changed > /mnt/t/usr/games/advent/advent.c4r' \
    'pkg -R /mnt/t verify' 'pkg -R /mnt/t remove advent-32' \
    'pkg -R /mnt/t remove zork' 'pkg -R /mnt/t remove frotz-32' \
    'pkg -R /mnt/t --repo /mnt/r install zork' \
    'echo ==S' 'ls -l /usr/games/bin/doom /usr/games/bin/tdoom' 'echo ==T' \
    'pkg --repo /mnt/r install doom' 'echo ==A' 'pkg list' 'pkg owner /usr/games/doom/doom1.wad' 'pkg owner /usr/games/bin/doom' \
    'pkg owner /usr/games/bin/tdoom' 'echo ==E' 'ls -l /usr/games/bin/doom /usr/games/bin/tdoom /usr/games/doom/doom.c4r' 'echo ==F' \
    'pkg remove doom-32' 'echo ==B' 'pkg list' 'pkg remove doom-shareware' 'echo ==C' 'pkg list' 'echo ==D' \
    'cd /' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/in32.txt
  timeout 1800 ./c4pc-host $HOSTF --mmu -m 192 -d $IMAGES/disk --disk $W/repo.img --disk $W/t32.img $IMAGES/c4ix32.c4r < $W/in32.txt > $W/out32.txt 2>&1
  o=$W/out32.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  grepo $o "i bsdgames-32:ix32" && grepo $o "i zork:all" && ok "list: what was installed, games-text's members" || bad "list"
  if [ $signed = yes ]; then
    grep -q "signature is wrong\|has no INDEX.sig\|a key /etc/pkg/keys has not\|/mnt/r is not signed" $o && bad "the packages' INDEX.sig (PKG_SIGN) against src/c4ix/pkg-keys/c4pkg.pub" \
      || ok "the packages' INDEX.sig (PKG_SIGN) checks out against /etc/pkg/keys/c4pkg.pub"
  fi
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
  grepo $o "otherarch-or1k: is for or1k, which this system cannot run (it installs ix32)" && ! grep -q "^i otherarch" $o \
    && ok "a package for another machine (or1k): refused" || bad "the or1k package (K3b)"
  grepo $o "/usr/games/advent/advent.c4r has changed" && ok "verify: a changed file found" || bad "verify: the changed file"
  grepo $o "kept /usr/games/advent/advent.c4r: changed since it was installed" && ok "remove: the changed file kept" || bad "remove: the changed file"
  sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
  sec A B | grep -q "^i doom-32:ix32" && sec A B | grep -q "^i doom-shareware:all" && sec A B | grep -qx doom-shareware \
    && sec A B | grep -qx doom-32 && ok "doom on the running system: doom-32 and the doom-shareware it recommends" || bad "doom on the running system"
  sec S T | grep -q "doom -> /usr/games/doom/doom.c4r" && sec S T | grep -q "tdoom -> /usr/games/doom/doom.c4r" \
    && ok "the image's /usr/games/bin/doom and tdoom: symbolic links to /usr/games/doom/doom.c4r" \
    || bad "/usr/games/bin/doom, tdoom on the image: $(sec S T | tr '\n' ' ' | head -c 300)"
  [ "$(sec A E | grep -cx doom-32)" -ge 2 ] && ok "pkg owner /usr/games/bin/doom and /usr/games/bin/tdoom: doom-32" \
    || bad "pkg owner of /usr/games/bin/doom, tdoom: $(sec A E | tail -3 | tr '\n' ' ')"
  # doom-32's links are hard links: the one program, three names (two links in /usr/games/bin)
  [ "$(sec E F | grep -c '^-rwxr-xr-x *3 ')" = 3 ] && ok "after pkg install doom: /usr/games/bin/doom and tdoom are doom.c4r's hard links" \
    || bad "after pkg install doom: $(sec E F | tr '\n' ' ' | head -c 300)"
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
  # the desktop's pictures (wall.c wall_pick), the hypervisor's control
  # C4IX's own among them: on the 64-bit disk and in desktop-64, as at 32 bits
  local d m=
  d=$(pk desktop-64)
  zcat "$d" | tar tf - > $W/desk64.files 2> /dev/null
  for f in c4ix c4ix-wide hv hv-wide; do
    grep -qx "usr/share/splash/$f.c4p.gz" $W/desk64.files || m="$m desktop-64:$f"
    grep -q "^[[:space:]]*$f.c4p.gz: " .c4pc/disk64/c4ix.vfs.txt || m="$m vfs:$f"
  done
  for f in "" -wide -hv -hv-wide; do [ -s .c4pc/disk64/c4ix-splash$f.c4p.gz ] || m="$m disk64:c4ix-splash$f"; done
  [ -z "$m" ] && ok "the pictures, hv.c4p.gz and hv-wide.c4p.gz among them: in desktop-64 and on the 64-bit disk" \
    || bad "the 64-bit desktop's pictures missing:$m"
  [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; return; }
  mke2fs -q -t ext2 -b 1024 $W/t64.img 32M
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'cp /mnt/r/pkg64.c4r /bin/pkg' "${KEYIN[@]}" \
    'pkg -R /mnt/t --repo /mnt/r -P install vi btop' 'pkg -R /mnt/t --repo /mnt/r install doom' \
    'pkg -R /mnt/t --repo /mnt/r install doom-shareware' 'pkg -R /mnt/t list' 'pkg -R /mnt/t verify' 'pkg -R /mnt/t files lib32-32' \
    'cd /' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/in64.txt
  timeout 1800 ./c4pc-host64w $HOSTF --mmu -m 192 -d .c4pc/disk64 --disk $W/repo.img --disk $W/t64.img .c4pc/disk64/c4ix.c4r < $W/in64.txt > $W/out64.txt 2>&1
  o=$W/out64.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  grep -qx "@done vi-64" $o && grep -qx "@done btop-64" $o && ok "vi and btop: vi-64 and btop-64" || bad "vi and btop at 64 bits"
  grepo $o "doom: no 64-bit package; the 32-bit one" && grepo $o "installing doom-32" && ok "doom: the 32-bit doom-32, as this system runs 32-bit programs" || bad "doom at 64 bits"
  grepo $o "installing lib32-32" && ok "... with lib32-32, the 32-bit system's libraries" || bad "no lib32-32 with doom-32"
  grepo $o "installing lib32-guard-32" && ok "... and lib32-guard-32, which keeps lib32-32 from a pkg before compat32" || bad "no lib32-guard-32 with doom-32"
  grep -aq "^/lib32/libc4ix.c4s" $o && ! grep -aq "^/lib/libc4ix.c4s" $o && ok "lib32-32's records: its libraries at /lib32" || bad "lib32-32's files ($(grep -a "lib.*libc4ix" $o | head -2 | tr '\n' ' '))"
  python3 -I $HERE/pkgcheck.py cat $W/t64.img /lib32/libc4ix.c4s 2> /dev/null | head -c 3 | grep -q C4R && ok "/lib32/libc4ix.c4s on the target, a 32-bit library" || bad "no /lib32/libc4ix.c4s on the target"
  grepo $o "i doom-shareware:all" && ok "doom-shareware, arch all: installed" || bad "doom-shareware at 64 bits"
  echo; for p in vi-64 btop-64 doom-shareware; do python3 -I $HERE/pkgcheck.py has $W/t64.img $(pk $p) || fail=1; done
  PATH=$PATH:/sbin e2fsck -fn $W/t64.img > $W/fsck64.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsck64.txt)"
}

# A 32-bit package's base on the 64-bit system (needs-base:, pkg.c's
# lib32_for), with small packages pkgcheck.py lib32req makes: n32-32, which
# needs base 1-c4.5, into a blank target with old/ (lib32-32 1-c4.1) and
# new/: the newest lib32, 1-c4.5, with it; lib32-32 1-c4.1 put back with -f,
# then n32 refused where no repository has a newer one, both named; a newer
# one in the repository: lib32-32 1-c4.5 first, said; verify after -f put the
# old one back says n32 needs more; -f installs anyway, with a warning
runlib32 () {
  echo "  ---   a 32-bit package's lib32, 64 bits (c4pc-host64w, .c4pc/disk64)"
  [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; return; }
  mke2fs -q -t ext2 -b 1024 $W/tl.img 16M
  mke2fs -q -t ext2 -b 1024 $W/tm.img 16M
  local r=/mnt/r/l32
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'mkdir /mnt/u' 'mount hd2 /mnt/u' 'cp /mnt/r/pkg64.c4r /bin/pkg' \
    "pkg -R /mnt/u --repo $r/old --repo $r/new install n32" 'pkg -R /mnt/u list' 'echo ==1' \
    "pkg -R /mnt/t --repo $r/old install lib32-32:ix32" 'pkg -R /mnt/t list' 'echo ==2' \
    "pkg -R /mnt/t --repo $r/old --repo $r/app install n32" 'pkg -R /mnt/t list' 'echo ==3' \
    "pkg -R /mnt/t --repo $r/new install n32" 'pkg -R /mnt/t list' 'pkg -R /mnt/t verify' 'echo ==4' \
    "pkg -R /mnt/t --repo $r/old -f install lib32-32:ix32" 'pkg -R /mnt/t verify' 'echo ==5' \
    "pkg -R /mnt/t remove n32-32" "pkg -R /mnt/t --repo $r/old --repo $r/app -f install n32" 'pkg -R /mnt/t list' 'echo ==6' \
    'cd /' 'umount /mnt/u' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/inl.txt
  timeout 900 ./c4pc-host64w $HOSTF --mmu -m 192 -d .c4pc/disk64 --disk $W/repo.img --disk $W/tl.img --disk $W/tm.img .c4pc/disk64/c4ix.c4r < $W/inl.txt > $W/outl.txt 2>&1
  local o=$W/outl.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
  awk '$0=="==1"{exit} {print}' $o | grep -qE "^i lib32-32:ix32 1-c4.5 " && awk '$0=="==1"{exit} {print}' $o | grep -qE "^i n32-32:ix32 1-c4.5 " \
    && ok "n32-32 into a blank target, old/ first: the newest lib32-32 (1-c4.5) with it" || bad "blank target: $(awk '$0=="==1"{exit} {print}' $o | grep -v '^$' | tail -4 | tr '\n' ' ')"
  local need="n32-32: needs lib32 1-c4.5 or newer, and this system has lib32-32 1-c4.1"
  sec 1 2 | grep -qE "^i lib32-32:ix32 1-c4.1 " && ok "lib32-32 1-c4.1 into the second target" || bad "the old lib32: $(sec 1 2 | grep -v '^$' | tail -3 | tr '\n' ' ')"
  sec 2 3 | grep -qF "$need: no repository has a new enough one (the newest is 1-c4.1)" && ! sec 2 3 | grep -q "installing n32-" \
    && ok "n32, needing base 1-c4.5, with no newer lib32 anywhere: refused, both versions named" || bad "no newer lib32: $(sec 2 3 | grep -v '^$' | head -3 | tr '\n' ' ')"
  sec 3 4 | grep -qF "pkg: lib32-32 1-c4.5 first: n32-32 needs lib32 1-c4.5 (this system has 1-c4.1)" \
    && sec 3 4 | grep -qE "^i lib32-32:ix32 1-c4.5 " && sec 3 4 | grep -qE "^i n32-32:ix32 1-c4.5 " && sec 3 4 | grep -q "every file is as it was installed" \
    && ok "a newer lib32 in the repository: lib32-32 1-c4.5 first, said, then n32-32; verify clean" || bad "lib32 first: $(sec 3 4 | grep -v '^$' | head -5 | tr '\n' ' ')"
  sec 4 5 | grep -qF "n32-32: needs lib32 1-c4.5 or newer, and lib32-32 is 1-c4.1: pkg upgrade lib32-32" \
    && ok "verify, lib32 put back to 1-c4.1 with -f: n32-32 needs a newer one" || bad "verify: $(sec 4 5 | grep -v '^$' | tail -3 | tr '\n' ' ')"
  sec 5 6 | grep -qF "pkg: warning: n32-32 needs lib32 1-c4.5 or newer, and this system has lib32-32 1-c4.1: installed anyway (-f)" \
    && sec 5 6 | grep -qE "^i n32-32:ix32 1-c4.5 " && sec 5 6 | grep -qE "^i lib32-32:ix32 1-c4.1 " \
    && ok "-f: installed with the old lib32, with a warning naming the gap" || bad "-f: $(sec 5 6 | grep -v '^$' | head -4 | tr '\n' ' ')"
}

# lib32-32's guard (mkpkg.py LIB32_GUARD), with pkgcheck.py lib32guard's
# small repositories: the real INDEX's lib32-32 depends on it; this pkg
# installs a guarded lib32-32 with lib32-guard-32, and n32-32 with both; the
# pkg of 2026-12-25 puts an unguarded lib32-32 at /lib (what the guard is
# for), refuses a guarded one (by name, and as lib32-32:ix32) naming
# lib32-needs-new-pkg, and the guard alone naming lib32, leaving the target empty
runguard () {
  echo "  ---   lib32-32's guard against a pkg from before compat32, 64 bits (c4pc-host64w)"
  awk 'BEGIN{RS=""} /^name: lib32-32\n/' $REPO/INDEX | grep -qE "^depends: (.* )?lib32-needs-new-pkg( |$)" &&
    awk 'BEGIN{RS=""} /^name: lib32-guard-32\n/' $REPO/INDEX | grep -q "^provides: lib32-needs-new-pkg" \
    && ok "the INDEX: lib32-32 depends on lib32-needs-new-pkg, which lib32-guard-32 provides" || bad "the INDEX has no lib32 guard"
  [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; return; }
  [ $old64 = yes ] || echo "  skip  the pkg of 2026-12-25: not built ($(tail -2 $W/old64/log.txt 2> /dev/null | tr '\n' ' '))"
  local g=/mnt/r/l32g i n want=3
  for i in a b c d e; do mke2fs -q -t ext2 -b 1024 $W/tg$i.img 8M; done
  # one target at a time at /mnt/t: the kernel mounts four ext2 disks at most
  {
    printf '%s\n' 'mount hd0 /mnt/r' 'cp /mnt/r/pkg64.c4r /bin/pkg' \
      'mount hd1 /mnt/t' 'echo ==new1' "pkg -R /mnt/t --repo $g/guarded install lib32-32" 'pkg -R /mnt/t list' 'umount /mnt/t' \
      'mount hd2 /mnt/t' 'echo ==new2' "pkg -R /mnt/t --repo $g/guarded install n32" 'pkg -R /mnt/t list' 'umount /mnt/t' \
      'mount hd5 /mnt/t' 'echo ==arch' "pkg -R /mnt/t --repo $g/arch install app" 'pkg -R /mnt/t list' 'umount /mnt/t'
    [ $old64 = yes ] && printf '%s\n' 'cp /mnt/r/old64.c4r /tmp/old' \
      'mount hd3 /mnt/t' 'echo ==old1' "/tmp/old -R /mnt/t --repo $g/plain install lib32-32" 'umount /mnt/t' \
      'mount hd4 /mnt/t' 'echo ==old2' "/tmp/old -R /mnt/t --repo $g/guarded install lib32-32" "/tmp/old -R /mnt/t --repo $g/guarded install lib32-32:ix32" \
      'echo ==old3' "/tmp/old -R /mnt/t --repo $g/guarded install lib32-guard-32" 'umount /mnt/t'
    printf '%s\n' 'echo ==end' 'cd /' 'umount /mnt/r' 'exit'
  } > $W/ing.txt
  timeout 900 ./c4pc-host64w $HOSTF --mmu -m 192 -d .c4pc/disk64 --disk $W/repo.img --disk $W/tga.img --disk $W/tgb.img \
    --disk $W/tgc.img --disk $W/tgd.img --disk $W/tge.img .c4pc/disk64/c4ix.c4r < $W/ing.txt > $W/outg.txt 2>&1
  local o=$W/outg.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  [ $old64 = yes ] && want=$((want + 2))
  n=$(grep -cE '^mount: hd[1-9] on /mnt/t, nosuid$' $o)
  [ "$n" = $want ] && ok "the $want targets, each mounted in turn at /mnt/t" || bad "the targets: $n of $want mounted at /mnt/t"
  # the lines after ==NAME, up to the next ==
  sec () { awk -v m="==$1" '/^==[a-z0-9]+$/ { if (on) exit; on = ($0 == m); next } on' $o; }
  sec new1 | grep -qE "^i lib32-guard-32:ix32 1-c4.5 " && sec new1 | grep -qE "^i lib32-32:ix32 1-c4.5 " &&
    python3 -I $HERE/pkgcheck.py cat $W/tga.img /lib32/l32test.txt 2> /dev/null | grep -qx "lib32 five" \
    && ok "this pkg: a guarded lib32-32 with lib32-guard-32, its file at /lib32" || bad "this pkg, lib32-32: $(sec new1 | grep -v '^$' | tail -4 | tr '\n' ' ')"
  sec new2 | grep -qE "^i n32-32:ix32 " && sec new2 | grep -qE "^i lib32-32:ix32 " && sec new2 | grep -qE "^i lib32-guard-32:ix32 " \
    && ok "... and n32-32 with lib32-32 and the guard" || bad "this pkg, n32: $(sec new2 | grep -v '^$' | tail -4 | tr '\n' ' ')"
  # app into a blank target, so that lib32-32 comes in with it: the case of
  # 2026-12-31 (lib32_for's add_plan reset dep_arch, and tool was tool-64)
  sec arch | grep -qE "^i tool-32:ix32 1-c4.5 " && ! sec arch | grep -qE "^i tool-64:" && sec arch | grep -qE "^i app-32:ix32 " &&
    python3 -I $HERE/pkgcheck.py cat $W/tge.img /usr/share/l32test/tool.txt 2> /dev/null | grep -qx "tool 32" \
    && ok "app-32's depends, tool, at ix32: tool-32, not tool-64, after lib32-32 came in" || bad "app-32's depends: $(sec arch | grep -E '^i |installing' | tr '\n' ' ')"
  [ $old64 = yes ] || return
  sec old1 | grep -qF "installing lib32-32" && python3 -I $HERE/pkgcheck.py cat $W/tgc.img /lib/l32test.txt 2> /dev/null | grep -qx "lib32 five" \
    && ok "the pkg of 2026-12-25: an unguarded lib32-32 goes to /lib, over the system's own (why the guard is there)" \
    || bad "the old pkg, unguarded: $(sec old1 | grep -v '^$' | tail -3 | tr '\n' ' ')"
  [ "$(sec old2 | grep -cxF "pkg: lib32-needs-new-pkg: no repository has it")" = 2 ] && ! sec old2 | grep -q "installing" \
    && ok "... a guarded one refused, by name and as lib32-32:ix32: \"pkg: lib32-needs-new-pkg: no repository has it\"" \
    || bad "the old pkg, guarded: $(sec old2 | grep -v '^$' | tail -4 | tr '\n' ' ')"
  sec old3 | grep -qxF "pkg: lib32: no repository has it" && ! sec old3 | grep -q "installing" \
    && ok "... and the guard alone: \"pkg: lib32: no repository has it\"" || bad "the old pkg, the guard alone: $(sec old3 | grep -v '^$' | tail -3 | tr '\n' ' ')"
  { python3 -I $HERE/pkgcheck.py cat $W/tgd.img /lib/l32test.txt; python3 -I $HERE/pkgcheck.py cat $W/tgd.img /lib32/l32test.txt; } 2> /dev/null | grep -q "lib32 five" \
    && bad "the old pkg put a file of lib32-32's on the guarded target" || ok "... the guarded target left without lib32-32's file"
}

# The base a package needs (needs-base:, pkg.c's base_first), at 32 and at
# 64 bits, with small packages pkgcheck.py basereq makes: base-BITS 1-c4.1
# into a blank target; nb-BITS, which needs base 1-c4.5, refused where no
# repository has one, and where no one says yes; -n -P plans base first; -y
# installs base 1-c4.5, then nb; base put back to 1-c4.1 with -f, and verify
# says nb needs more; upgrade nb-BITS alone (to 1-c4.6), -y: base first again
runbase () {
  local b=$1 host disk kern
  echo "  ---   the base a package needs, $b bits"
  if [ $b = 32 ]; then host=./c4pc-host disk=$IMAGES/disk kern=$IMAGES/c4ix32.c4r
  else host=./c4pc-host64w disk=.c4pc/disk64 kern=.c4pc/disk64/c4ix.c4r
       [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; return; }; fi
  mke2fs -q -t ext2 -b 1024 $W/tb$b.img 16M
  local r="/mnt/r/nb$b"
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' "cp /mnt/r/pkg$b.c4r /bin/pkg" \
    "pkg -R /mnt/t --repo $r/old install base-$b" 'echo ==1' \
    "pkg -R /mnt/t --repo $r/old --repo $r/app install nb" 'echo ==2' \
    "pkg -R /mnt/t --repo $r/new install nb" 'n' 'echo ==3' \
    "pkg -R /mnt/t --repo $r/new -n -P install nb" 'echo ==4' \
    "pkg -R /mnt/t --repo $r/new -y install nb" 'pkg -R /mnt/t list' 'echo ==5' \
    "pkg -R /mnt/t --repo $r/old -f install base-$b" 'pkg -R /mnt/t verify' 'echo ==6' \
    "pkg -R /mnt/t --repo $r/newer -y upgrade nb-$b" 'pkg -R /mnt/t list' 'pkg -R /mnt/t verify' 'echo ==7' \
    'mkdir /mnt/u' 'mount hd2 /mnt/u' \
    "pkg -R /mnt/u --repo $r/old --repo $r/new -P install base-$b nb" 'pkg -R /mnt/u list' 'echo ==8' \
    "pkg -R /mnt/u --repo $r/old -f install base-$b" "pkg -R /mnt/u remove nb-$b" 'echo ==9' \
    "pkg -R /mnt/u --repo $r/old --repo $r/new -P install nb" 'pkg -R /mnt/u list' 'echo ==10' \
    "pkg -R /mnt/u --repo $r/old -f install base-$b" "pkg -R /mnt/u remove nb-$b" 'echo ==11' \
    "pkg -R /mnt/u --repo $r/new -f install nb" 'pkg -R /mnt/u list' 'echo ==12' \
    'cd /' 'umount /mnt/u' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/inb$b.txt
  mke2fs -q -t ext2 -b 1024 $W/tu$b.img 16M
  timeout 900 $host $HOSTF --mmu -m 192 -d $disk --disk $W/repo.img --disk $W/tb$b.img --disk $W/tu$b.img $kern < $W/inb$b.txt > $W/outb$b.txt 2>&1
  local o=$W/outb$b.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
  local need="nb-$b: needs base 1-c4.5 or newer, and this system has base-$b 1-c4.1"
  grep -qE "^(pkg: )?installing base-$b 1-c4.1 " $o && ok "base-$b 1-c4.1 into the blank target" || bad "the old base"
  sec 1 2 | grep -qF "$need: no repository has a new enough one (the newest is 1-c4.1)" && ! sec 1 2 | grep -q "installing nb-" \
    && ok "nb, needing base 1-c4.5, with no newer base anywhere: refused, both versions named" || bad "no newer base: $(sec 1 2 | grep -v '^$' | head -3)"
  sec 2 3 | grep -qF "$need" && sec 2 3 | grep -qE "or -y to have it done first|pkg upgrade base-$b first" && ! sec 2 3 | grep -q "installing " \
    && ok "... with one in the repository, no -y and no yes: refused, saying what to do" || bad "no -y: $(sec 2 3 | grep -v '^$' | head -3)"
  sec 3 4 | grep -E "^@need " | head -2 | tr '\n' ' ' | grep -qE "^@need base-$b 1-c4.5 ix$b [0-9]+ @need nb-$b 1-c4.5 " \
    && ok "-n -P: @need base-$b 1-c4.5 first, then nb-$b" || bad "-n -P: $(sec 3 4 | grep '^@' | head -3)"
  sec 4 5 | grep -E "installing (base|nb)-" | tr '\n' ' ' | grep -qE "installing base-$b 1-c4.5 .*installing nb-$b 1-c4.5 " \
    && sec 4 5 | grep -qE "^i base-$b:ix$b 1-c4.5 " && sec 4 5 | grep -qE "^i nb-$b:ix$b 1-c4.5 " \
    && ok "-y: base-$b 1-c4.5 installed first, then nb-$b" || bad "-y: $(sec 4 5 | grep -v '^$' | head -4)"
  sec 5 6 | grep -qF "nb-$b: needs base 1-c4.5 or newer, and base-$b is 1-c4.1" \
    && ok "verify, base put back to 1-c4.1 with -f: nb-$b needs a newer one" || bad "verify: $(sec 5 6 | grep -v '^$' | tail -3)"
  sec 6 7 | grep -qE "^i base-$b:ix$b 1-c4.5 " && sec 6 7 | grep -qE "^i nb-$b:ix$b 1-c4.6 " && sec 6 7 | grep -q "every file is as it was installed" \
    && ok "upgrade nb-$b alone, -y: base-$b 1-c4.5 first, nb-$b 1-c4.6, verify clean" || bad "upgrade: $(sec 6 7 | grep -v '^$' | head -4)"
  sec 4 5 | grep -qF "pkg: base-$b 1-c4.5 first: nb-$b needs base 1-c4.5 (this system has 1-c4.1)" \
    && ok "-y: a line saying why base goes first, naming the package" || bad "-y: no line saying why: $(sec 4 5 | head -3 | tr '\n' ' ')"
  # the installer's way (-P), as on a guest installed from an older CD with
  # the newer network repository after it: base from the newer one, first
  sec 7 8 | grep -E "^@done (base|nb)-" | tr '\n' ' ' | grep -qE "^@done base-$b @done nb-$b " && sec 7 8 | grep -qE "^i base-$b:ix$b 1-c4.5 " \
    && ok "-P into a blank target, the old repository first: base 1-c4.5 from the newer one, before nb" || bad "-P blank: $(sec 7 8 | head -6 | tr '\n' ' ')"
  sec 9 10 | grep -E "^@pkg (base|nb)-" | cut -d' ' -f2 | tr '\n' ' ' | grep -qx "base-$b nb-$b " && sec 9 10 | grep -qE "^i base-$b:ix$b 1-c4.5 " \
    && ! sec 9 10 | grep -q "Y/n\|^@error" && ok "-P onto an installed old base: base upgraded first, nothing asked" || bad "-P installed: $(sec 9 10 | head -6 | tr '\n' ' ')"
  sec 11 12 | grep -qF "pkg: warning: nb-$b needs base 1-c4.5 or newer, and this system has base-$b 1-c4.1: installed anyway (-f)," \
    && sec 11 12 | grep -qE "^i nb-$b:ix$b 1-c4.5 " && sec 11 12 | grep -qE "^i base-$b:ix$b 1-c4.1 " \
    && ok "-f: installed on the old base, with a warning naming the gap" || bad "-f: $(sec 11 12 | head -4 | tr '\n' ' ')"
  python3 -I $HERE/pkgcheck.py cat $W/tb$b.img /usr/share/nbtest/base.txt | grep -qx "base five" \
    && python3 -I $HERE/pkgcheck.py cat $W/tb$b.img /usr/share/nbtest/nb.txt | grep -qx "nb six" \
    && ok "the target holds base 1-c4.5's file and nb 1-c4.6's" || bad "the target's files"
  # nb's file and link whose names are 63 bytes, the most C4IX allows: in
  # place through the install and the upgrade, nothing of pkg's left beside
  # them (it wrote PATH.pkgnew until 2026-12-26, which had no room)
  local long=/usr/share/nbtest/$(python3 -I -c "print(('a-file-name-as-long-as-c4ix-allows-' + 'x' * 64)[:59] + '.txt')")
  local link=/usr/share/nbtest/$(python3 -I -c "print(('a-link-name-as-long-as-c4ix-allows-' + 'y' * 64)[:59] + '.txt')")
  sec 4 5 | grep -q "cannot put in place\|cannot link" && bad "-y: nb-$b 1-c4.5's 63-byte names: $(sec 4 5 | grep 'cannot' | head -2)" \
    || ok "nb-$b 1-c4.5 installed with a file and a link whose names are 63 bytes long"
  python3 -I $HERE/pkgcheck.py cat $W/tb$b.img $long | grep -qx "long six" && python3 -I $HERE/pkgcheck.py cat $W/tb$b.img $link | grep -qx "long six" \
    && ok "... and upgraded: the long-named file and its link hold 1-c4.6's bytes" || bad "the 63-byte names after the upgrade: '$(python3 -I $HERE/pkgcheck.py cat $W/tb$b.img $long)'"
  local left=$(debugfs -R "ls -l /usr/share/nbtest" $W/tb$b.img 2> /dev/null | grep -c '\.pkg')
  [ "$left" = 0 ] && ok "nothing of pkg's left in /usr/share/nbtest" || bad "/usr/share/nbtest has $left of pkg's names: $(debugfs -R 'ls /usr/share/nbtest' $W/tb$b.img 2> /dev/null | tr -s ' \n' ' ')"
  PATH=$PATH:/sbin e2fsck -fn $W/tb$b.img > $W/fsckb$b.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsckb$b.txt)"
}

# The install CD (c4pc.iso, make c4pc.iso): its /pkgs, the public packages,
# which pkg finds as /mnt/c4pc/pkgs, mounting the disc itself as install
# does; games-text from it into a blank target
runcd () {
  echo "  ---   the install CD's packages (c4pc.iso's /pkgs, mounted by pkg)"
  if [ ! -f c4pc.iso ] || [ ! -f .c4pc/iso/pkgs/INDEX ]; then echo "  skip  no c4pc.iso with /pkgs here (make c4pc.iso)"; return; fi
  mke2fs -q -t ext2 -b 1024 $W/tcd.img 64M
  printf '%s\n' 'mount hd0 /mnt/r' 'mount hd1 /mnt/t' 'cp /mnt/r/pkg32.c4r /bin/pkg' "${KEYIN[@]}" \
    'pkg --repo /mnt/c4pc/pkgs list -a' 'pkg -R /mnt/t --repo /mnt/c4pc/pkgs install games-text' 'pkg -R /mnt/t list' \
    'cd /' 'umount /mnt/t' 'umount /mnt/r' 'exit' > $W/incd.txt
  timeout 1800 ./c4pc-host $HOSTF --mmu -m 192 -d $IMAGES/disk --cdrom c4pc.iso --disk $W/repo.img --disk $W/tcd.img $IMAGES/c4ix32.c4r < $W/incd.txt > $W/outcd.txt 2>&1
  o=$W/outcd.txt
  tr -d '\r' < $o > $o.t && mv $o.t $o
  grep -qE "^  bsdgames-32:ix32 " $o && grep -qE "^  doom-shareware:all " $o && ok "list -a from the CD: its packages (the disc mounted by pkg)" || bad "list -a from the CD"
  grep -qE "^i bsdgames-32:ix32 " $o && grep -qE "^i zork:all " $o && ok "games-text installed from the CD" || bad "games-text from the CD"
  echo; python3 -I $HERE/pkgcheck.py has $W/tcd.img $(pk bsdgames-32) || fail=1
  PATH=$PATH:/sbin e2fsck -fn $W/tcd.img > $W/fsckcd.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsckcd.txt)"
}

# A c4pc machine: c4pc.elf in QEMU, booted as test-c4pc boots it (the
# kernel, the boot disk and the commands as stdin, modules of the loader),
# with c4pc.iso as its CD and a blank disk as hd0. pkg as the boot disk
# has it (/bin/pkg, /etc/pkg.conf naming the CD's /pkgs): games-text from
# the CD onto the disk, then doom on the running system, both removed
runqemu () {
  echo "  ---   on a c4pc machine (c4pc.elf in QEMU, the CD's packages)"
  local Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)} kvm=
  for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/iso/pkgs/INDEX; do
    [ -f $f ] || { echo "  skip  no $f here (make c4pc.iso)"; return; }
  done
  [ -x "$Q" ] || { echo "  skip  no qemu-system-x86_64"; return; }
  [ -w /dev/kvm ] && kvm="-accel kvm -cpu host"
  tar -tf .c4pc/disk.tar | grep -q '^./c4ix-pkg.c4r$' || { bad "the boot disk (.c4pc/disk.tar) has no pkg"; return; }
  mke2fs -q -t ext2 -b 1024 $W/tq.img 64M
  printf '%s\n' 'cat /etc/pkg.conf' 'cat 2:.c4pc-drive' 'echo ==L' 'pkg list -a' 'echo ==M' 'mkdir /mnt/t' 'mount hd0 /mnt/t' 'pkg -R /mnt/t -P install games-text' 'pkg -R /mnt/t list' \
    'pkg -R /mnt/t remove games-text' 'pkg -R /mnt/t remove zork' 'echo ==T' 'pkg -R /mnt/t list' 'echo ==U' 'cd /' 'umount /mnt/t' \
    'pkg install doom' 'echo ==V' 'pkg list' 'echo ==W' 'pkg remove doom-32' 'pkg remove doom-shareware' 'echo ==X' 'pkg list' 'echo ==Y' 'exit' > $W/inq.txt
  timeout 1800 "$Q" $kvm -machine vmport=off -m ${QEMU_MEM:-768} -display none -no-reboot -serial file:$W/serialq.txt \
    -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel c4pc.elf -append "-s --mmu -m 256" \
    -drive file=$W/tq.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive,$W/inq.txt stdin" > $W/qemu.err 2>&1
  o=$W/outq.txt
  tr -d '\r' < $W/serialq.txt > $o
  sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
  grep -qE "^  bsdgames-32:ix32 " $o && ok "pkg list -a: the CD's packages, through the boot disk's /etc/pkg.conf (the disc mounted by pkg)" || bad "list -a on c4pc"
  # base's pkg.conf asks https://pkgs.jaithe.dev/ after the CD (2026-12-26),
  # which this machine (no network card) cannot reach: one line, no fetch's
  grep -qx 'repo https://pkgs.jaithe.dev/' $o && [ "$(sec L M | grep -c 'pkgs.jaithe.dev')" = 1 ] \
    && sec L M | grep -q "^pkg: https://pkgs.jaithe.dev/: .*(the other repositories' packages only)$" && ! sec L M | grep -q '^fetch:' \
    && ok "... the public repository, not reached with no network: one line, and the CD's packages" || bad "list -a, the public repository unreached: $(sec L M | grep 'jaithe\|^fetch' | head -3 | tr '\n' '|')"
  grep -qx "@done games-text" $o && grep -qE "^i bsdgames-32:ix32 " $o && ok "games-text from the CD onto the machine's disk" || bad "games-text on c4pc"
  sec T U | grep -q "^i bsdgames-32:ix32" && ! sec T U | grep -q "zork\|games-text" && ok "games-text and zork removed from it" || bad "removing on c4pc"
  sec V W | grep -q "^i doom-32:ix32" && sec V W | grep -q "^i doom-shareware:all" && ! sec X Y | grep -q doom \
    && ok "doom on the running c4pc, and removed" || bad "doom on the running c4pc"
  echo; python3 -I $HERE/pkgcheck.py has $W/tq.img $(pk bsdgames-32) || fail=1
  python3 -I $HERE/pkgcheck.py gone $W/tq.img $(pk zork) > $W/goneq.txt && ok "zork gone from the disk" || { cat $W/goneq.txt; bad "zork left on the disk"; }
  PATH=$PATH:/sbin e2fsck -fn $W/tq.img > $W/fsckq.txt 2>&1 && ok "e2fsck: the machine's disk is clean" || bad "e2fsck: $(tail -3 $W/fsckq.txt)"
}

# The desktop (P4): c4pc-host with a display, booted from c4pc's boot disk
# (.c4pc/disk.tar: this tree's desktop and pkg), the packages on hd0. Go >
# Accessories opened (vi and btop listed); a Terminal; vi installed and
# removed there (/bin/vi gone, its line out of /etc/desktop.apps); Go >
# Accessories opened again, without restarting the desktop: btop, no vi.
# The strings the display draws (--texts) say what each opening showed.
rundesk () {
  echo "  ---   the desktop's Go menu, read again when a package changes it"
  for f in .c4pc/disk.tar .c4pc/kernel/c4ix32.c4r; do [ -f $f ] || { echo "  skip  no $f (make .c4pc/disk.tar)"; return; }; done
  tar -tf .c4pc/disk.tar | grep -q '^./c4ix-pkg.c4r$' || { echo "  skip  the boot disk has no pkg"; return; }
  # (the desktop's 800x600 here) Go at the taskbar's left; Accessories its
  # 10th row (no hypervisor, no Install or Upgrade here: shell.c's
  # start_items, GO_ROW 26, the menu 386 high over the 30 of the taskbar);
  # the Terminal's icon the second (12 + 72 a row); a click is two packets.
  # Late enough for the boot's root archive (its splash) and a shell's start
  local ev=$W/desk-events.txt go="move 30 585" acc="move 100 416" away="move 600 150"
  {
    echo "8000 mouse"
    echo "30000 $go"; echo "30100 packet 1 0 1"; echo "30150 packet 0 1 0"
    echo "31000 $acc"; echo "31100 packet 1 0 1"; echo "31150 packet 0 1 0"
    echo "32500 shot $W/desk-1.png"
    echo "33000 $away"; echo "33100 packet 1 0 1"; echo "33150 packet 0 1 0"
    echo "34000 move 40 115"; echo "34100 packet 1 0 1"; echo "34150 packet 0 1 0"; echo "34250 packet 1 0 1"; echo "34300 packet 0 -1 0"
    echo "42000 type mount hd0 /mnt/r|"
    echo "44000 type pkg --repo /mnt/r install vi|"
    echo "64000 type pkg remove vi-32|"
    echo "78000 shot $W/desk-term.png"
    echo "79000 $go"; echo "79100 packet 1 0 1"; echo "79150 packet 0 1 0"
    echo "80000 $acc"; echo "80100 packet 1 0 1"; echo "80150 packet 0 1 0"
    echo "81500 shot $W/desk-2.png"
    echo "82000 quit"
  } > $ev
  timeout 900 ./c4pc-host $HOSTF -s --mmu -m 256 --gui 800x600 --events $ev --texts $W/desk-texts.txt \
    --tar .c4pc/disk.tar --disk $W/repo.img .c4pc/kernel/c4ix32.c4r --desktop > $W/desk.out 2> $W/desk.err
  local t=$W/desk-texts.txt
  # each opening of Accessories draws its rows together: the first's and the last's
  local first last
  first=$(grep -n " Resource Monitor (btop)$" $t | head -1 | cut -d: -f1)
  last=$(grep -n " Resource Monitor (btop)$" $t | tail -1 | cut -d: -f1)
  if [ -z "$first" ] || [ "$first" = "$last" ]; then bad "Go > Accessories was not drawn twice (desk-1.png, desk-2.png)"; return; fi
  sed -n "$((first > 6 ? first - 6 : 1)),$((first + 6))p" $t | grep -q " Text Editor (vi)$" && ok "Go > Accessories at first: vi and btop" || bad "Go > Accessories at first has no vi"
  sed -n "$((last - 6)),$((last + 6))p" $t | grep -q " Text Editor (vi)$" && bad "Go > Accessories after pkg remove vi-32 still lists vi" \
    || ok "Go > Accessories after pkg remove vi-32, the desktop still running: btop, no vi"
}

# pkg's crypto with the accelerators on and off (plan-or1kpkg K0)
runplain () {
  local b host disk kern big how f o P=$W/plain
  # a repository of its own, signed by a key made here (as mkpkg --sign signs):
  # the INDEX, its signature, the key, the biggest package, and pkg itself
  rm -rf $P && mkdir -p $P/r
  openssl genpkey -algorithm ed25519 -out $P/test.pem 2> /dev/null || { bad "openssl: no Ed25519 key"; return; }
  local pub kid
  pub=$(openssl pkey -in $P/test.pem -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  kid=$(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub)
  cp $REPO/INDEX $P/r/INDEX
  echo "ed25519 $kid $(openssl pkeyutl -sign -rawin -inkey $P/test.pem -in $P/r/INDEX | od -An -tx1 | tr -d ' \n')" > $P/r/INDEX.sig
  echo "ed25519 $kid $pub" > $P/r/test.pub
  big=$(cd $REPO && ls -S */*.pkg | head -1)
  cp $REPO/$big $P/r/big.pkg
  cp $W/repo/pkg32.c4r $P/r/; [ -f $W/repo/pkg64.c4r ] && cp $W/repo/pkg64.c4r $P/r/
  mke2fs -q -t ext2 -b 4096 -d $P/r $P/plain.img $(( $(du -sm $P/r | cut -f1) * 5 / 4 + 16 ))M
  echo "  ---   pkg's crypto: its own repository, signed by a key made now ($kid); big.pkg is $big, $(stat -c %s $P/r/big.pkg) bytes"
  for b in 32 64; do
    if [ $b = 32 ]; then host=./c4pc-host disk=$IMAGES/disk kern=$IMAGES/c4ix32.c4r
    else host=./c4pc-host64w disk=.c4pc/disk64 kern=.c4pc/disk64/c4ix.c4r
         [ -f $W/repo/pkg64.c4r ] || { bad "no .c4pc/disk64/c4ix-pkg.c4r"; continue; }; fi
    for how in on off; do
      echo "  ---   pkg's crypto, $b bits, accelerators $how"
      f=; [ $how = off ] && f=--no-osaccel
      o=$W/outp$b$how.txt
      printf '%s\n' 'mount hd0 /mnt/r' "cp /mnt/r/pkg$b.c4r /bin/pkg" 'mkdir /etc/pkg' 'mkdir /etc/pkg/keys' \
        'cp /mnt/r/test.pub /etc/pkg/keys/test.pub' \
        'pkg selftest /mnt/r/INDEX' 'pkg selftest /mnt/r/big.pkg' 'echo ==I' 'pkg --repo /mnt/r info zork' 'echo ==J' \
        'cd /' 'umount /mnt/r' 'exit' > $W/inp$b$how.txt
      timeout 900 $host $HOSTF $f --mmu -m 192 -d $disk --disk $P/plain.img $kern < $W/inp$b$how.txt > $o 2>&1
      tr -d '\r' < $o > $o.t && mv $o.t $o
      [ "$(grep -c '^selftest: 0 failed$' $o)" = 2 ] && ok "$b bits, $how: pkg selftest, every check" \
        || bad "$b bits, $how: pkg selftest: $(grep 'FAILED\|failed' $o | head -3 | tr '\n' ' ')"
      if [ $how = off ]; then
        grepo $o "selftest: the crypto accelerators are off or absent" && ! grepo $o "(accelerated)" \
          && ok "$b bits, off: only the plain C" || bad "$b bits, off: the accelerators were not off"
      else
        grepo $o "(accelerated): ok" && grepo $o "(plain C): ok" && ok "$b bits, on: accelerated and plain C, the same results" \
          || bad "$b bits, on: not both ways"
      fi
      grepo $o "the signature of /mnt/r/INDEX (plain C): good" && ok "$b bits, $how: the INDEX's signature checks in plain C" \
        || bad "$b bits, $how: the INDEX's signature in plain C"
      awk '/^==I$/{on=1;next} /^==J$/{on=0} on' $o | grep -qx "name: zork" && ! grepo $o "cannot be checked" \
        && ok "$b bits, $how: the repository read, its signature checked" || bad "$b bits, $how: pkg info zork from the repository"
      grep -E "^selftest: (sha256 of|the signature of) .* ms$" $o | sed "s/^selftest: /  time  $b bits, $how: /"
    done
  done
}

case $WHICH in 32) run32 ;; 64) run64 ;; base) runbase 32; runbase 64 ;; lib32) runlib32 ;; guard) runguard ;; plain) runplain ;; cd) runcd ;; qemu) runqemu ;; desk) rundesk ;;
  *) run32; run64; runbase 32; runbase 64; runlib32; runguard; runplain; runcd; runqemu; rundesk ;; esac
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg: OK" || { echo "test-pkg: FAILED (logs in $W)"; exit 1; }
