#!/bin/bash
# test-pkg-keep.sh -- a person's files through an upgrade of the system's
# base package (docs/c4ix-packages.md, "What is yours"), in C4IX on
# c4pc-host at 32 bits. make test-pkg-keep.
#
# A small base-32 (pkgcheck.py system), version 1 then 2: 2 has no
# /etc/shadow (nor two files under /usr/share), a new /etc/group, and other
# bytes in /etc/issue, /etc/motd and a program. Four disks with version 1:
#   A  an account added to /etc/passwd, a password in /etc/shadow, a
#      /etc/group and an /etc/issue of one's own, a file under /usr/share
#      changed; upgraded
#   B  the same, its record as c4si writes one when it copies a system:
#      everything on the disk, /home and a machine in /vm too; upgraded
#   C  the pkg from before the guard (built from OLDREV's source), and the
#      one with the first guard alone (MIDREV's), which are refused version
#      2, then installs pkg-new from the real packages,
#      whose /usr/lib/pkg/pkg does the upgrade
#   D  that old pkg with version 2 as it would be without the guard: what
#      it does to /etc/passwd and /etc/shadow, so that C's checks are seen
#      to mean something
set -u
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
OLDREV=${OLDREV:-e2462e13}      # the pkg before any guard
MIDREV=${MIDREV:-0b4a16c9}      # the one with the first, which left programs 0644
HERE=$(dirname "$0")
W=.c4pc/pkgkeep
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
PATH=$PATH:/sbin
command -v mke2fs > /dev/null && command -v debugfs > /dev/null || { echo "test-pkg-keep: skipped, no e2fsprogs"; exit 0; }
[ -f $REPO/INDEX ] || { echo "test-pkg-keep: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
rm -rf $W && mkdir -p $W/r/real/ix32
python3 -I $HERE/pkgcheck.py system $W/r || exit 1
cp .c4pc/bin/c4ix-pkg.c4r $W/r/pkg.c4r
# the real pkg-new-32, alone in a repository (unsigned, a directory's)
awk 'BEGIN{RS="";ORS="\n\n"} /^name: pkg-new-32\n/' $REPO/INDEX > $W/r/real/INDEX
cp $REPO/ix32/pkg-new-32_*.pkg $W/r/real/ix32/ 2> /dev/null || bad "there is no pkg-new-32 in $REPO"
old=yes
if git cat-file -e $OLDREV:src/c4ix/user/pkg.c 2> /dev/null; then
  git show $OLDREV:src/c4ix/user/pkg.c > $W/oldpkg.c
  git show $MIDREV:src/c4ix/user/pkg.c > $W/midpkg.c
  for p in old mid; do
    ./c4sc-host32 -c 400000 compile -O -c -D C4IX_SHARED -I src/c4ix/include $W/${p}pkg.c $W/${p}pkg.c4o > /dev/null &&
      ./c4rlink32 $W/${p}pkg.c4o -l $IMAGES/build/lib/libarc.c4s -l .c4pc/lib/libc4ix.c4s -o $W/r/$p.c4r > /dev/null || { bad "the $p pkg did not build"; old=no; }
  done
else echo "  skip  the old pkg: no commit $OLDREV here"; old=no; fi
mke2fs -q -t ext2 -b 1024 -d $W/r $W/repo.img 16M
for d in a b c d; do mke2fs -q -t ext2 -b 1024 $W/$d.img 8M; done
# a person's changes to the disk at $1
mine () {
  printf '%s\n' "echo ann:x:1000:1000::/home/ann:/bin/sh >> $1/etc/passwd" "echo root:HASH::::::: > $1/etc/shadow" \
    "echo ann:x:1000: > $1/etc/group" "echo mine > $1/etc/issue" "echo mine too > $1/usr/share/t/mine.txt" \
    "mkdir $1/home" "mkdir $1/home/ann" "echo hi > $1/home/ann/x" "mkdir $1/vm" "echo disk > $1/vm/m1.img"
}
{
  printf '%s\n' 'mount hd0 /mnt/r' 'cp /mnt/r/pkg.c4r /bin/pkg'
  [ $old = yes ] && printf '%s\n' 'cp /mnt/r/old.c4r /tmp/old' 'cp /mnt/r/mid.c4r /tmp/mid'
  i=1
  for d in a b c d; do
    # C's and D's version 1 as their own pkg puts it there, records in /var
    p=pkg; case $d in c|d) [ $old = yes ] && p=/tmp/old ;; esac
    printf '%s\n' "mount hd$i /mnt/$d" "$p -R /mnt/$d --repo /mnt/r/v1 install base-32"; mine /mnt/$d; i=$((i + 1))
  done
  # A's records where the Pi kept them, until pkg moved them itself
  R=/mnt/a/usr/lib/pkg/records
  printf '%s\n' 'mkdir /mnt/a/etc/pkg' 'mkdir /mnt/a/etc/pkg/records' "cp $R/base-32.pkg $R/base-32.files $R/base-32.links $R/base-32.apps /mnt/a/etc/pkg/records" \
    'rm -r /mnt/a/usr/lib/pkg'
  # B's record, as c4si's copying wrote it, where it did
  printf '%s\n' 'rm -r /mnt/b/usr/lib/pkg' 'mkdir /mnt/b/var' 'mkdir /mnt/b/var/lib' 'mkdir /mnt/b/var/lib/pkg'
  P=/mnt/b/var/lib/pkg/base-32
  printf '%s\n' "echo name: base-32 > $P.pkg" "echo version: 0 >> $P.pkg" "echo arch: ix32 >> $P.pkg" "echo installed-by: install >> $P.pkg" \
    "echo /etc/passwd 71 - > $P.files" "echo /etc/shadow 17 - >> $P.files" "echo /etc/group 12 - >> $P.files" "echo /etc/issue 5 - >> $P.files" \
    "echo /etc/motd 4 - >> $P.files" "echo /bin/tool 9 - >> $P.files" "echo /home/ann/x 3 - >> $P.files" "echo /vm/m1.img 5 - >> $P.files" \
    "echo /usr/share/t/gone.txt 4 - >> $P.files"
  printf '%s\n' 'echo ==A' 'pkg -R /mnt/a --repo /mnt/r/v2 upgrade' 'echo ==B' 'pkg -R /mnt/b remove base-32' 'pkg -R /mnt/b --repo /mnt/r/v2 upgrade'
  [ $old = yes ] && printf '%s\n' 'echo ==C' '/tmp/old -R /mnt/c --repo /mnt/r/v2 upgrade' '/tmp/old -R /mnt/c --repo /mnt/r/v2 install base-32' \
    'echo ==CM' '/tmp/mid -R /mnt/c --repo /mnt/r/v2 upgrade' \
    'echo ==C1' 'cat /mnt/c/etc/passwd' 'cat /mnt/c/etc/shadow' 'cat /mnt/c/bin/tool' 'echo ==C2' \
    '/tmp/old -R /mnt/c --repo /mnt/r/real install pkg-new' '/mnt/c/usr/lib/pkg/pkg -R /mnt/c --repo /mnt/r/v2 upgrade' \
    'echo ==D' '/tmp/old -R /mnt/d --repo /mnt/r/v2x upgrade'
  printf '%s\n' 'echo ==E' 'cd /' 'umount /mnt/a' 'umount /mnt/b' 'umount /mnt/c' 'umount /mnt/d' 'umount /mnt/r' 'exit'
} > $W/in.txt
timeout -k 10 900 ./c4pc-host --mmu -m 192 -d $IMAGES/disk --disk $W/repo.img --disk $W/a.img --disk $W/b.img --disk $W/c.img --disk $W/d.img \
  $IMAGES/c4ix32.c4r < $W/in.txt > $W/out.raw 2>&1
o=$W/out.txt; tr -d '\r' < $W/out.raw > $o
grep -qx '==E' $o || bad "C4IX did not get to the end ($W/out.txt)"
sec () { awk -v a="==$1" -v b="==$2" '$0==a{on=1;next} $0==b{on=0} on' $o; }
dcat () { debugfs -R "cat $2" $W/$1.img 2> /dev/null; }
has () { debugfs -R "stat $2" $W/$1.img 2> /dev/null | grep -q "Inode:"; }
PW=$'root:x:0:0:root:/root:/bin/sh\nann:x:1000:1000::/home/ann:/bin/sh'
# what a person has on disk $1, kept
kept () {
  [ "$(dcat $1 /etc/passwd)" = "$PW" ] && ok "$2: /etc/passwd keeps the account added" || bad "$2: /etc/passwd: $(dcat $1 /etc/passwd | tr '\n' ' ')"
  [ "$(dcat $1 /etc/shadow)" = "root:HASH:::::::" ] && ok "$2: /etc/shadow, which the new base has not, keeps its password" || bad "$2: /etc/shadow: '$(dcat $1 /etc/shadow)'"
  [ "$(dcat $1 /etc/group)" = "ann:x:1000:" ] && [ "$(dcat $1 /etc/group.pkgnew)" = "root:x:0:" ] && ok "$2: /etc/group kept, the package's beside it (.pkgnew)" || bad "$2: /etc/group: '$(dcat $1 /etc/group)', .pkgnew '$(dcat $1 /etc/group.pkgnew)'"
  [ "$(dcat $1 /etc/issue)" = mine ] && [ "$(dcat $1 /etc/issue.pkgnew)" = two ] && ok "$2: /etc/issue, changed by both: a person's kept, the package's beside it" || bad "$2: /etc/issue: '$(dcat $1 /etc/issue)', .pkgnew '$(dcat $1 /etc/issue.pkgnew)'"
  [ "$(dcat $1 /home/ann/x)" = hi ] && [ "$(dcat $1 /vm/m1.img)" = disk ] && [ "$(dcat $1 /usr/share/t/mine.txt)" = "mine too" ] && ok "$2: /home, /vm and a changed file the new base has not: kept" || bad "$2: /home/ann/x, /vm/m1.img or /usr/share/t/mine.txt"
  # (c4si's record cannot say that nobody changed /etc/motd: B keeps it)
  local motd=two new=; [ $1 = b ] && motd=one new=two
  [ "$(dcat $1 /etc/motd)" = $motd ] && [ "$(dcat $1 /etc/motd.pkgnew)" = "$new" ] && [ "$(dcat $1 /bin/tool)" = "tool two" ] && ok "$2: what nobody changed is the new version's${new:+ (/etc/motd beside the old: the record cannot say)}" ||
    bad "$2: /etc/motd '$(dcat $1 /etc/motd)', .pkgnew '$(dcat $1 /etc/motd.pkgnew)', /bin/tool '$(dcat $1 /bin/tool)'"
  dcat $1 /usr/lib/pkg/records/base-32.pkg | grep -qx 'version: 2' && ! has $1 /var/lib/pkg/base-32.pkg && ! has $1 /etc/pkg/records/base-32.pkg &&
    ok "$2: its record is version 2's, in /usr/lib/pkg/records and nowhere else" || bad "$2: the record"
}
echo "  ---   A: this pkg"
kept a A
has a /usr/share/t/gone.txt && bad "A: a file the new version has not, unchanged, is still there" || ok "A: a file the new version has not, unchanged, is gone"
has a /etc/passwd.pkgnew && bad "A: /etc/passwd.pkgnew, though the package's has not changed" || ok "A: no .pkgnew where the package's has not changed"
echo "  ---   B: a disk install filled by copying"
kept b B
sec B C | grep -qE "was copied here by (install|the installer)" && ok "B: remove refuses such a record" || bad "B: remove on such a record"
has b /usr/share/t/gone.txt && ok "B: nothing went for being in c4si's record" || bad "B: a file in c4si's record went"
if [ $old = yes ]; then
  echo "  ---   C: the pkg from before ($OLDREV), refused; pkg-new"
  sec C CM | grep -qF "pkg-new-second: no repository has it" && ok "C: the old pkg refuses the new base, naming pkg-new-second" || bad "C: the old pkg said '$(sec C CM | tail -3 | tr '\n' ' ')'"
  sec CM C1 | grep -qF "pkg-new-second: no repository has it" && ok "C: so does the pkg with the first guard alone ($MIDREV)" || bad "C: that pkg said '$(sec CM C1 | tail -3 | tr '\n' ' ')'"
  sec C1 C2 | grep -qx "ann:x:1000:1000::/home/ann:/bin/sh" && sec C1 C2 | grep -qx "root:HASH:::::::" && sec C1 C2 | grep -qx "tool one" && ok "C: ... and left everything as it was" || bad "C: the old pkg changed something"
  kept c "C (by pkg-new's)"
  echo "  ---   D: the old pkg without the guard"
  dcat d /etc/passwd | grep -q ann || has d /etc/shadow && bad "D: the old pkg kept the accounts after all: C shows nothing" || ok "D: the account and /etc/shadow are gone, as the guard is there to prevent"
fi
# the real packages: each of the system's has the guard, none has /etc/shadow
echo "  ---   the packages made here"
n=$(awk 'BEGIN{RS=""} /\nlicence: GPL-2.0 \(C4:/ && !/^name: pkg-new-/ && !/\ndepends: [^\n]*pkg-new-second/ {print $2}' $REPO/INDEX)
[ -z "$n" ] && awk 'BEGIN{RS=""} /^name: base-32\n/' $REPO/INDEX | grep -q '^depends: pkg-new-second' && ok "every package of the system's depends on pkg-new-second" || bad "without pkg-new-second: $n"
for p in $REPO/ix*/base-*.pkg; do tar -xzOf $p +FILES | grep -q '^/etc/shadow ' && bad "$p has /etc/shadow"; done; ok "base has no /etc/shadow"
for d in a b c d; do e2fsck -fn $W/$d.img > $W/fsck-$d.txt 2>&1 || bad "e2fsck $d: $(tail -2 $W/fsck-$d.txt | head -1)"; done
[ $fail = 0 ] && echo "test-pkg-keep: OK" || { echo "test-pkg-keep: FAILED (logs in $W)"; exit 1; }
