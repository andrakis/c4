#!/bin/bash
# test-c4ix-longnames.sh -- file names up to 255 bytes and paths up to 1023
# (plan-longnames): ext2's and Linux's names, which C4IX keeps since M1 (a
# vnode holds a name of 31 bytes in itself, a longer one in a block of its
# own). Run by test-c4pc.sh, or alone (make test-c4ix-longnames).
#
# Names, in the RAM: of 31, 32, 63, 64, 200 and 255 bytes made, read back
# and renamed (short to long and back, long to long), one removed; one of
# 256 refused (ENAMETOOLONG) twice, nothing cut to fit made in its place
# (before M0, a second create made a second cut file). On a disk mke2fs
# makes with Linux's long names (two of 70 bytes alike for 63, one of
# 255, a directory holding only a long name): each read by its whole
# name; one renamed to another long name, one removed, one made; the
# directory holding only a long name not empty to rmdir.
#
# Listing them: ls, the shell's wildcards and cp -r (M4) every name whole;
# this tree's libc (over /lib/libc.c4s: the loader reads a library copied
# over again) through longls: readdir every name whole with its type
# (M2), scandir them sorted by alphasort; and as programs built before M2
# list, longls -o by the kernel's SYS_READDIR and -O by libc's readdir
# under its old name: only the names that fit 64 bytes, none cut.
#
# Paths (M3): four levels of 250-byte names in the RAM; a file read by its
# whole path, one past 1023 refused but read from its directory; the
# shell's pwd and getcwd the whole path; a disk mounted that deep (no
# directory cut short made on the way, M4), by its whole path in
# /proc/mounts, and unmounted; a disk's 600-byte link read, its 2000-byte
# one ENAMETOOLONG. Then debugfs finds every name where it should be,
# with its bytes, and e2fsck finds nothing wrong on either disk. Archives
# (M5): GNU's and POSIX's tarballs through C4IX's tar, packages of each
# through pkg, and persist's save and the boot after it, with long names.
#
# The kernel and disk are this tree's (LN_IMAGES, default src/c4bb/images;
# LN_KERNEL and LN_DISK one at a time), with LN_HOST (./c4pc-host).
set -u
IMAGES=${LN_IMAGES:-src/c4bb/images}
KERNEL=${LN_KERNEL:-$IMAGES/c4ix32.c4r}
DISK=${LN_DISK:-$IMAGES/disk}
HOST=${LN_HOST:-./c4pc-host}
HARGS=${LN_HOSTARGS---mmu}
W=${LN_WORK:-.c4pc/longnames}
# this tree's libc, and longls built against it
LIBC=${LN_LIBC:-.c4pc/lib/libc.c4s}
LONGLS=${LN_LONGLS:-.c4pc/bin/c4ix-longls.c4r}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if [ ! -f $KERNEL ] || [ ! -f $DISK/c4ix-mount.c4r ] || [ ! -x $HOST ] || [ ! -f $LIBC ] || [ ! -f $LONGLS ] || \
   ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  long names (no $KERNEL, $DISK/c4ix-mount.c4r, $HOST, $LIBC or $LONGLS, or no e2fsprogs)"
  exit 0
fi
rep () { head -c $2 /dev/zero | tr '\0' $1; }
# in the RAM
R31=$(rep f 31); R32=$(rep g 32); R63=$(rep c 63); R64=$(rep d 64)
R200=$(rep h 200); R255=$(rep i 255); R256=$(rep j 256)
RNEW=$(rep k 180); RL=$(rep p 230)                       # R200, R31 renamed to these
# on the disk (Linux's)
N63=$(rep a 63)
B63=$(rep b 63); L1=${B63}1234567; L2=${B63}7654321      # two that cut to one
L255=$(rep e 255); LMV=$(rep m 210); LMK=$(rep n 240)
# deep in the RAM
D1=$(rep q 250); D2=$(rep r 250); D3=$(rep s 250); D4=$(rep v 250); F30=$(rep y 30)
DEEP=/tmp/dp/$D1/$D2/$D3/$D4
LL=/mnt/a/x/longls.c4r
echo "  ---   long names: up to 255 bytes, paths up to 1023, in the RAM and on a disk"
rm -rf $W && mkdir -p $W/src/only $W/src/keep $W/src/x $W/src2
echo n63 > $W/src/$N63; echo one > $W/src/$L1; echo two > $W/src/$L2
echo max > $W/src/$L255; echo deep > $W/src/only/$L1; echo k > $W/src/keep/short.txt
cp $LIBC $W/src/x/libc.c4s && cp $LONGLS $W/src/x/longls.c4r
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M
# the disk mounted deep, with Linux's symbolic links: a target of 600 bytes,
# and one of 2000 (Linux's go to 4095, a block's less one), past PATH_MAX
ln -s $(rep t 600) $W/src2/lk600 && ln -s $(rep u 2000) $W/src2/lk2000
mke2fs -q -t ext2 -b 4096 -d $W/src2 $W/deep.img 2M
printf '%s\n' \
  'cd /tmp' 'mkdir ln' 'cd ln' \
  "echo r31 > $R31" "echo r32 > $R32" "echo r63 > $R63" "echo r64 > $R64" \
  "echo r200 > $R200" "echo r255 > $R255" \
  "echo r256 > $R256" "echo again > $R256" \
  "cat $R31" "cat $R32" "cat $R63" "cat $R64" "cat $R200" "cat $R255" \
  "mv $R31 $RL" "mv $R200 $RNEW" "echo short > s.txt" "mv s.txt $R64" \
  "cat $RNEW" "cat $RL" "rm $R32" \
  'echo RAM-LIST' 'ls -l' 'echo RAM-END' \
  'echo GLOB' 'echo i*' 'echo p*' 'echo GLOB-END' \
  "mv $RNEW back.txt" "cat back.txt" \
  'cp -r /tmp/ln /tmp/ln2' 'echo CP-LIST' 'ls /tmp/ln2' 'echo CP-END' "cat /tmp/ln2/$RL" \
  'mount hd0 /mnt/a' 'cd /mnt/a' \
  'echo DISK-LIST' 'ls -l' 'echo DISK-END' \
  "cat $N63" "cat $L1" "cat $L2" "cat $L255" \
  "mv $L2 $LMV" "rm $L1" "echo made > keep/$LMK" \
  'rmdir only' \
  "echo r256 > $R256" \
  'echo AFTER-LIST' 'ls -l' 'echo AFTER-END' \
  'cp /mnt/a/x/libc.c4s /lib/libc.c4s' \
  'echo LL-LIST' "$LL /mnt/a /tmp/ln" 'echo LL-END' \
  'echo OLD-LIST' "$LL -o /mnt/a -o /tmp/ln -O /mnt/a -O /tmp/ln" 'echo OLD-END' \
  'cd /tmp' 'mkdir dp' 'cd dp' "mkdir $D1" "cd $D1" "mkdir $D2" "cd $D2" "mkdir $D3" "cd $D3" "mkdir $D4" "cd $D4" \
  'echo deepfile > f.txt' "echo deep30 > $F30" 'mkdir m' "cat $F30" \
  'echo PWD' 'pwd' 'echo PWD-END' \
  'echo LD-LIST' "$LL +cwd" 'echo LD-END' \
  'cd /' 'echo DEEP-CAT' "cat $DEEP/f.txt" "cat $DEEP/$F30" 'echo DEEP-MOUNT' "mount hd1 $DEEP/m" \
  "echo inside > $DEEP/m/in.txt" 'cat /proc/mounts' 'echo DEEP-MEND' \
  'echo DP-LIST' 'ls /tmp/dp' 'echo DP-END' \
  'echo LK-LIST' "$LL @$DEEP/m/lk600 @$DEEP/m/lk2000" 'echo LK-END' \
  "umount $DEEP/m" 'echo UM-LIST' 'cat /proc/mounts' 'echo UM-END' \
  'cd /' 'umount /mnt/a' 'exit' > $W/in.txt
timeout 600 $HOST $HARGS -m 64 -d $DISK --disk $W/disk.img --disk $W/deep.img $KERNEL < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
part () { sed -n "/^$1\$/,/^$2\$/p" $o; }
# ls -l's lines end in the name
named () { grep -c " $2\$" <<< "$1"; }
ram=$(part RAM-LIST RAM-END); disk=$(part DISK-LIST DISK-END); after=$(part AFTER-LIST AFTER-END)
dbg () { debugfs -R "$1" $W/disk.img 2> /dev/null; }
gone () { ! dbg "stat $1" | grep -q "Inode:"; }
[ -n "$ram" ] && [ -n "$(part UM-LIST UM-END)" ] || { bad "C4IX's listings are missing (see $o)"; tail -20 $o; exit 1; }
# names
for w in r31 r32 r63 r64 r200 r255; do grep -qxF $w $o || bad "RAM: the ${w#r}-byte name was not read back"; done
grep -qxF r255 $o && grep -qxF r200 $o && ok "RAM: names of 31, 32, 63, 64, 200 and 255 bytes made and read back"
[ "$(grep -cxF r256 $o)" = 0 ] && [ "$(named "$ram" ${R256:0:255})" = 0 ] && [ "$(named "$ram" ${R256:0:63})" = 0 ] && ok "RAM: a 256-byte name refused, nothing cut made" || bad "RAM: a 256-byte name was made, or cut"
grep -qxF r200 <<< "$(sed -n '/RAM-END/,$p' $o)" && ok "RAM: a long name renamed to a long name, then to a short one, its bytes along" || bad "RAM: the renames"
grep -qxF one $o && grep -qxF two $o && grep -qxF max $o && grep -qxF n63 $o && ok "disk: Linux's 70- and 255-byte names (two alike for 63 bytes) read by their whole names" || bad "disk: reading Linux's long names"
[ "$(named "$after" only)" = 1 ] && ok "disk: a directory holding only a long name: not removed" || bad "disk: rmdir removed a directory that held a long name"
# this tree's tools (M4)
[ "$(named "$ram" $R63)" = 1 ] && [ "$(named "$ram" $R64)" = 1 ] && [ "$(named "$ram" $R255)" = 1 ] && [ "$(named "$ram" $RL)" = 1 ] && [ "$(named "$ram" $RNEW)" = 1 ] && \
  [ "$(named "$ram" ${R255:0:63})" = 0 ] && [ "$(named "$ram" $R32)" = 0 ] && ok "ls: the RAM's names whole (63, 64, 180, 230, 255 bytes)" || bad "ls: the RAM's listing: $(echo "$ram" | wc -l) lines"
[ "$(named "$disk" $N63)" = 1 ] && [ "$(named "$disk" $L1)" = 1 ] && [ "$(named "$disk" $L2)" = 1 ] && [ "$(named "$disk" $L255)" = 1 ] && [ "$(named "$disk" $B63)" = 0 ] && \
  ok "ls: a disk's names whole, Linux's 70- and 255-byte ones, none cut" || bad "ls: the disk's listing"
g=$(part GLOB GLOB-END); grep -qx "$R255" <<< "$g" && grep -qx "$RL" <<< "$g" && ok "sh: wildcards match the 255- and 230-byte names" || bad "sh: wildcards: $(echo "$g" | wc -l) lines"
c=$(part CP-LIST CP-END); grep -qx "$R255" <<< "$c" && grep -qx "$RL" <<< "$c" && grep -qx "$R64" <<< "$c" && [ "$(grep -cx r31 $o)" -ge 2 ] && \
  ok "cp -r: a directory of long names copied, each read back" || bad "cp -r: $(echo "$c" | wc -l) lines"
# libc
ll=$(part LL-LIST LL-END)
lld=$(sed -n '\|^D /mnt/a$|,\|^D /tmp/ln$|p' <<< "$ll"); llr=$(sed -n '\|^D /tmp/ln$|,$p' <<< "$ll")
grep -qx "longls: NAME_MAX 255 PATH_MAX 1024" <<< "$ll" && grep -qx "longls: done" <<< "$ll" && ok "libc: NAME_MAX 255, PATH_MAX 1024, and longls ran with this tree's libc" || bad "libc: longls did not run ($(grep -m1 -i 'longls\|cannot\|symbol' $o))"
grep -qx "R 8 255 $L255" <<< "$lld" && grep -qx "R 8 210 $LMV" <<< "$lld" && grep -qx "R 8 63 $N63" <<< "$lld" && grep -qx "R 4 4 only" <<< "$lld" && \
  [ "$(grep -c '^R ' <<< "$lld")" = 9 ] && grep -qx "R 4 1 ." <<< "$lld" && ok "libc: readdir gives a disk's names whole (255, 210, 63 bytes), with their types" || bad "libc: readdir on the disk: $(grep -c '^R ' <<< "$lld") entries"
grep -qx "R 8 255 $R255" <<< "$llr" && grep -qx "R 8 230 $RL" <<< "$llr" && grep -qx "R 8 64 $R64" <<< "$llr" && grep -qx "R 8 8 back.txt" <<< "$llr" && \
  [ "$(grep -c '^R ' <<< "$llr")" = 7 ] && grep -qx "R 4 2 .." <<< "$llr" && ok "libc: readdir gives the RAM's names whole (255, 230, 64 bytes)" || bad "libc: readdir in the RAM: $(grep -c '^R ' <<< "$llr") entries"
s=$(grep '^S ' <<< "$lld" | cut -d' ' -f3); [ "$s" = "$(LC_ALL=C sort <<< "$s")" ] && [ "$(grep -c . <<< "$s")" = 9 ] && grep -qx "S 255 $L255" <<< "$lld" && \
  ok "libc: scandir and alphasort: all of them, whole, in order" || bad "libc: scandir's list"
# as programs built before M2 list: the names that fit 64 bytes, none longer or cut
od=$(part OLD-LIST OLD-END)
o1=$(grep '^O ' <<< "$od"); q1=$(grep '^Q ' <<< "$od")
for x in "$o1" "$q1"; do
  [ "$(grep -c " $N63\$" <<< "$x")" = 1 ] && [ "$(grep -c " only\$" <<< "$x")" = 1 ] && [ "$(grep -c " $R63\$" <<< "$x")" = 1 ] && [ "$(grep -c " back.txt\$" <<< "$x")" = 1 ] && \
    [ "$(grep -c . <<< "$x")" = 7 ] && ! grep -q " ${L255:0:63}\| ${LMV:0:63}\| ${R255:0:63}\| ${RL:0:63}\| ${R64:0:63}" <<< "$x" || { bad "old ABI: $(echo "$x" | head -1 | cut -c1-1) listing: $(grep -c . <<< "$x") entries"; x=; }
  [ -n "$x" ] && ok "old ABI ($(echo "$x" | head -1 | cut -c1-1)): only the names that fit 64 bytes, none cut"
done
# paths
dc=$(part DEEP-CAT DEEP-MOUNT); dm=$(part DEEP-MOUNT DEEP-MEND)
grep -qx deepfile <<< "$dc" && ok "paths: a file read by its whole path, ${#DEEP} bytes and more" || bad "paths: the ${#DEEP}-byte path"
[ "$(grep -cx deep30 $o)" = 1 ] && ! grep -qx deep30 <<< "$dc" && ok "paths: one past 1023 bytes refused; its file read from its directory" || bad "paths: the path past 1023 bytes"
grep -qx "$DEEP" <<< "$(part PWD PWD-END)" && ok "sh: pwd gives the whole ${#DEEP}-byte path" || bad "sh: pwd"
ld=$(part LD-LIST LD-END)
grep -qx "W ${#DEEP} $DEEP" <<< "$ld" && grep -qx "R 8 30 $F30" <<< "$ld" && [ "$(grep -c '^R ' <<< "$ld")" = 5 ] && ok "paths: getcwd gives the whole path, and opendir lists it" || bad "paths: getcwd, or its listing"
grep -qx "hd1 $DEEP/m ext2 rw\(,nosuid\)\?" <<< "$dm" && grep -q "^hd0 /mnt/a ext2 rw" <<< "$dm" && ok "paths: /proc/mounts gives a disk mounted ${#DEEP} bytes deep by its whole path" || bad "paths: /proc/mounts: $(grep -c '^hd' <<< "$dm") lines"
dp=$(part DP-LIST DP-END | grep -v '^DP-\|^c4ix@'); [ "$(grep -c . <<< "$dp")" = 1 ] && grep -qx "$D1/" <<< "$dp" && ok "mount: nothing cut short made on the way" || bad "mount: /tmp/dp holds $(grep -c . <<< "$dp") entries"
! grep -q "^hd1 " <<< "$(part UM-LIST UM-END)" && ok "umount: the deep disk unmounted by its whole path" || bad "umount: hd1 still mounted"
lk=$(part LK-LIST LK-END)
grep -qx "L 600 $(rep t 600)" <<< "$lk" && grep -qx "L errno 36" <<< "$lk" && ok "paths: a disk's link to 600 bytes read whole; one to 2000, ENAMETOOLONG" || bad "paths: readlink of Linux's long links"
[ "$(debugfs -R 'cat /in.txt' $W/deep.img 2> /dev/null)" = inside ] && ok "paths: a file written on the deep disk" || bad "paths: the deep disk's file"
# the disks afterwards
[ "$(dbg "cat /$LMV")" = two ] && gone /$L2 && ok "debugfs: a long name renamed to another long name" || bad "debugfs: the rename on the disk"
gone /$L1 && [ "$(dbg "cat /only/$L1")" = deep ] && ok "debugfs: a long name removed; its twin in only/ still there" || bad "debugfs: the removal on the disk"
[ "$(dbg "cat /keep/$LMK")" = made ] && [ "$(dbg "cat /$L255")" = max ] && [ "$(dbg "cat /$N63")" = n63 ] && ok "debugfs: a 240-byte name made by C4IX; the 255- and 63-byte names intact" || bad "debugfs: keep/ or the names left"
gone /${R256:0:255} && gone /${R256:0:63} && gone /$B63 && ok "debugfs: no 256-byte name, nothing cut" || bad "debugfs: a cut or too-long name"
if e2fsck -fn $W/deep.img > $W/fsck2.txt 2>&1; then ok "e2fsck: the deep mount's disk, nothing wrong"; else bad "e2fsck (deep): $(grep -v '^Pass\|^e2fsck\|blocks$' $W/fsck2.txt | head -3 | tr '\n' ' ')"; fi
if e2fsck -fn $W/disk.img > $W/fsck.txt 2>&1; then ok "e2fsck: nothing wrong"; else bad "e2fsck: $(grep -v '^Pass\|^e2fsck\|blocks$' $W/fsck.txt | head -3 | tr '\n' ' ')"; fi
# archives (M5): GNU's and POSIX's tarballs, their long names in 'L' and
# 'K' entries and pax headers, through C4IX's tar (libarc), listed and
# unpacked; packages of each kind installed by pkg and removed; long names
# saved by persist (a pax header for each), read back by the host's tar,
# and laid back over the system by the next boot
# (from nothing: a store a run before left -- its tar, its base -- makes
# this boot lay that session back first, and persist save then failed)
A=$W/arc; rm -rf $A; mkdir -p $A/x $A/store
DD=$(rep w 150); FF=$(rep z 200); NN=$(rep A 255); LK=$(rep K 20); TT=$(rep T 200); NB=$(rep B 240)
if [ "${LN_ARC:-1}" = 0 ]; then
  echo "  skip  archives (LN_ARC=0)"
elif command -v python3 > /dev/null && python3 src/c4pc/tests/longnames-fix.py $A/x > /dev/null; then
  cp $LIBC $A/x/libc.c4s && cp $LONGLS $A/x/longls.c4r
  mke2fs -q -t ext2 -b 1024 -d $A/x $A/a.img 8M
  printf '%s\n' 'mount hd0 /mnt/a' 'cp /mnt/a/libc.c4s /lib/libc.c4s' \
    'mkdir /tmp/g' 'mkdir /tmp/p' 'tar x -C /tmp/g /mnt/a/g.tgz' 'tar x -C /tmp/p /mnt/a/p.tgz' \
    'echo TL-G' 'tar t /mnt/a/g.tgz' 'echo TL-P' 'tar t /mnt/a/p.tgz' 'echo TL-END' \
    "cat /tmp/g/$DD/$FF" "cat /tmp/g/$NN" "cat /tmp/p/$DD/$FF" "cat /tmp/p/$NN" \
    'echo AL' "/mnt/a/longls.c4r @/tmp/g/$LK @/tmp/p/$LK" 'echo AL-END' \
    'pkg install /mnt/a/lnt-gnu_1_all.pkg' 'pkg install /mnt/a/lnt-pax_1_all.pkg' \
    "cat /opt/lng/$DD/$FF" "cat /opt/lng/$NB" "cat /opt/lnp/$DD/$FF" "cat /opt/lnp/$NB" \
    'pkg remove lnt-gnu' 'pkg remove lnt-pax' 'echo PR' 'ls /opt/lng' 'ls /opt/lnp' 'echo PR-END' \
    'mkdir /keep' 'cd /keep' "echo kept255 > $NN" "mkdir $DD" "echo keptdeep > $DD/$FF" "ln -s $TT $LK" \
    'cp /mnt/a/longls.c4r /keep/ll.c4r' 'cd /' 'umount /mnt/a' \
    'until [ -f /var/persist/base ]; do spin 1 > /dev/null; done' 'spin 2 > /dev/null' 'persist save' 'exit' > $A/in1.txt
  # (the saved changes are laid over the tree after the shell is up: their last one waited for)
  printf '%s\n' 'until [ -f /keep/ll.c4r ]; do spin 1 > /dev/null; done' 'spin 2 > /dev/null' 'cd /keep' "cat $NN" "cat $DD/$FF" 'echo KL' "/keep/ll.c4r @/keep/$LK" 'echo KL-END' 'exit' > $A/in2.txt
  timeout 600 $HOST $HARGS -m 64 -d $DISK -w $A/store --disk $A/a.img $KERNEL < $A/in1.txt > $A/out1.txt 2>&1
  timeout 600 $HOST $HARGS -m 64 -d $DISK -w $A/store $KERNEL < $A/in2.txt > $A/out2.txt 2>&1
  a1=$A/out1.txt; a2=$A/out2.txt
  apart () { sed -n "/^$2\$/,/^$3\$/p" $1; }
  tl=$(apart $a1 TL-G TL-END)
  [ "$(grep -cx "$DD/$FF 5" <<< "$tl")" = 2 ] && [ "$(grep -cx "$NN 5" <<< "$tl")" = 2 ] && [ "$(grep -cx "$LK -> $TT" <<< "$tl")" = 2 ] && \
    ok "tar t: GNU's and POSIX's long names and link targets, whole" || bad "tar t: $(grep -c . <<< "$tl") lines"
  [ "$(grep -cx deep $a1)" = 2 ] && [ "$(grep -cx n255 $a1)" = 2 ] && grep -qx "L 200 $TT" <<< "$(apart $a1 AL AL-END)" && [ "$(apart $a1 AL AL-END | grep -cx "L 200 $TT")" = 2 ] && \
    ok "tar x: both kinds unpacked by their whole names (351 and 255 bytes), links to 200 bytes" || bad "tar x: deep $(grep -cx deep $a1), n255 $(grep -cx n255 $a1)"
  [ "$(grep -cx pkgdeep $a1)" = 2 ] && [ "$(grep -cx pkg240 $a1)" = 2 ] && ok "pkg: GNU's and POSIX's packages installed, their long names whole" || bad "pkg install: $(grep -i 'pkg:' $a1 | head -2 | tr '\n' '|')"
  ! grep -q "$NB\|$FF" <<< "$(apart $a1 PR PR-END)" && ok "pkg: both removed, their long names too" || bad "pkg remove left files"
  pt=$(tar tf $A/store/c4ix-persist*.tar 2>/dev/null)
  grep -q "keep/$NN\$" <<< "$pt" && grep -q "keep/$DD/$FF\$" <<< "$pt" && grep -q "keep/$LK\$" <<< "$pt" && \
    [ "$(tar tvf $A/store/c4ix-persist*.tar 2>/dev/null | grep -c " $(echo keep/$LK | sed 's/[]\/$*.^[]/\\&/g') -> $TT\$")" -ge 1 ] && \
    ok "persist save: long names and a 200-byte link target in its tar, as the host's tar reads them" || bad "persist's tar: $(grep -c . <<< "$pt") names"
  grep -qx kept255 $a2 && grep -qx keptdeep $a2 && grep -qx "L 200 $TT" <<< "$(apart $a2 KL KL-END)" && \
    ok "persist: the next boot lays them back, names and link whole" || bad "persist: after the boot ($(grep -a 'persist:' $a2 | head -2 | tr '\n' '|'))"
else
  bad "archives: no python3, or longnames-fix.py failed"
fi
[ $fail = 0 ] && rm -rf $W
exit $fail
