#!/bin/bash
# test-c4ix-longnames.sh -- file names up to 255 bytes (plan-longnames):
# ext2's and Linux's limit, which C4IX keeps since M1 (a vnode holds a
# name of 31 bytes in itself, a longer one in a block of its own). Run by
# test-c4pc.sh, or alone (make test-c4ix-longnames).
#
# In the RAM: names of 31, 32, 63, 64, 200 and 255 bytes made, read back
# and renamed (short to long and back, long to long), one removed; a
# 256-byte name refused (ENAMETOOLONG) twice, with nothing cut to fit made
# in its place (before M0, a second create made a second cut file).
# On a disk mke2fs makes with Linux's long names (two of 70 bytes that
# share their first 63, one of 255, a directory holding only a long
# name): each read by its whole name; one renamed to another long name,
# one removed, one made; the directory holding only a long name not empty
# to rmdir. Both places: the old SYS_READDIR (ls, built for its 64 bytes)
# lists the names that fit and none of the longer ones, nor anything cut
# from them. Then this tree's libc goes over /lib/libc.c4s (M2): longls,
# built against it, gets every name whole from readdir, with its type,
# and from scandir sorted by alphasort; Busybox, built before M2 and
# calling the old readdir by its old name, gets only the names that fit
# 64 bytes, none cut. Then debugfs finds every name where it should be,
# with its bytes, and e2fsck finds nothing wrong.
# Paths up to 1023 bytes (M3): four levels of 250-byte names in the RAM,
# a file read by its whole path and one past 1023 refused; getcwd's whole
# path; a disk mounted that deep, by its whole path in /proc/mounts; a
# disk's 600-byte link read, its 2000-byte one ENAMETOOLONG.
#
# Paths stay under 256 bytes (PATH_MAX until M3): the long names are used
# from their own directory.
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
# this tree's libc, and longls built against it (M2): copied over the
# disk's /lib/libc.c4s in C4IX, which loads it again for the next program
LIBC=${LN_LIBC:-.c4pc/lib/libc.c4s}
LONGLS=${LN_LONGLS:-.c4pc/bin/c4ix-longls.c4r}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if [ ! -f $KERNEL ] || [ ! -f $DISK/c4ix-mount.c4r ] || [ ! -x $HOST ] || ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  long names (no $KERNEL, $DISK/c4ix-mount.c4r or $HOST, or no e2fsprogs)"
  exit 0
fi
rep () { head -c $2 /dev/zero | tr '\0' $1; }
# in the RAM
R31=$(rep f 31); R32=$(rep g 32); R63=$(rep a 63); R64=$(rep d 64)
R200=$(rep h 200); R255=$(rep i 255); R256=$(rep j 256)
RNEW=$(rep k 180); RL=$(rep p 230)                       # R200, R31 renamed to these
# on the disk (Linux's)
N63=$(rep a 63)
B63=$(rep b 63); L1=${B63}1234567; L2=${B63}7654321      # two that cut to one
L255=$(rep e 255); LMV=$(rep m 210); LMK=$(rep n 240)
echo "  ---   long names: up to 255 bytes, in the RAM and on a disk"
rm -rf $W && mkdir -p $W/src/only $W/src/keep
echo n63 > $W/src/$N63; echo one > $W/src/$L1; echo two > $W/src/$L2
echo max > $W/src/$L255; echo deep > $W/src/only/$L1; echo k > $W/src/keep/short.txt
LIBCRUN=
if [ -f $LIBC ] && [ -f $LONGLS ]; then
  mkdir -p $W/src/x && cp $LIBC $W/src/x/libc.c4s && cp $LONGLS $W/src/x/longls.c4r
  LIBCRUN=1
fi
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M
# the disk mounted deep (M3), with Linux's symbolic links: a target of 600
# bytes, and one of 2000 (Linux's go to 4095, a block's less one), longer
# than C4IX's PATH_MAX: ENAMETOOLONG
mkdir -p $W/src2 && ln -s $(rep t 600) $W/src2/lk600 && ln -s $(rep u 2000) $W/src2/lk2000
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
  "mv $RNEW back.txt" "cat back.txt" \
  'mount hd0 /mnt/a' 'cd /mnt/a' \
  'echo DISK-LIST' 'ls -l' 'echo DISK-END' \
  "cat $N63" "cat $L1" "cat $L2" "cat $L255" \
  "mv $L2 $LMV" "rm $L1" "echo made > keep/$LMK" \
  'rmdir only' \
  "echo r256 > $R256" \
  'echo AFTER-LIST' 'ls -l' 'echo AFTER-END' > $W/in.txt
# libc's dirent (M2): this tree's libc in /lib; Busybox, built before M2
# against the disk's libc, lists with the old readdir's 64-byte names
[ -n "$LIBCRUN" ] && printf '%s\n' \
  'cp /mnt/a/x/libc.c4s /lib/libc.c4s' \
  'echo LL-LIST' '/mnt/a/x/longls.c4r /mnt/a /tmp/ln' 'echo LL-END' \
  'echo BB-LIST' 'busybox ls -1 /mnt/a' 'echo BB-MID' 'busybox ls -1 /tmp/ln' 'echo BB-END' >> $W/in.txt
# paths up to 1023 bytes (M3): four levels of 250-byte names in the RAM,
# made and entered one at a time; a file read by its whole path, and one
# whose path is past 1023 by its name in its directory but not by its path;
# the working directory's whole path (getcwd), and a disk mounted there,
# as /proc/mounts says
D1=$(rep q 250); D2=$(rep r 250); D3=$(rep s 250); D4=$(rep v 250); F30=$(rep y 30)
DEEP=/tmp/dp/$D1/$D2/$D3/$D4
printf '%s\n' 'cd /tmp' 'mkdir dp' 'cd dp' "mkdir $D1" "cd $D1" "mkdir $D2" "cd $D2" "mkdir $D3" "cd $D3" "mkdir $D4" "cd $D4" \
  'echo deepfile > f.txt' "echo deep30 > $F30" 'mkdir m' "cat $F30" >> $W/in.txt
[ -n "$LIBCRUN" ] && printf '%s\n' 'echo LD-LIST' '/mnt/a/x/longls.c4r +cwd' 'echo LD-END' >> $W/in.txt
printf '%s\n' 'cd /' 'echo DEEP-CAT' "cat $DEEP/f.txt" "cat $DEEP/$F30" 'echo DEEP-MOUNT' "mount hd1 $DEEP/m" \
  "echo inside > $DEEP/m/in.txt" 'cat /proc/mounts' 'echo DEEP-MEND' >> $W/in.txt
[ -n "$LIBCRUN" ] && printf '%s\n' 'echo LK-LIST' "/mnt/a/x/longls.c4r @$DEEP/m/lk600 @$DEEP/m/lk2000" 'echo LK-END' >> $W/in.txt
printf '%s\n' "umount $DEEP/m" \
  'cd /' 'umount /mnt/a' 'exit' >> $W/in.txt
timeout 600 $HOST $HARGS -m 64 -d $DISK --disk $W/disk.img --disk $W/deep.img $KERNEL < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
part () { sed -n "/^$1\$/,/^$2\$/p" $o; }
# ls -l's lines end in the name
named () { grep -c " $2\$" <<< "$1"; }
ram=$(part RAM-LIST RAM-END); disk=$(part DISK-LIST DISK-END); after=$(part AFTER-LIST AFTER-END)
dbg () { debugfs -R "$1" $W/disk.img 2> /dev/null; }
gone () { ! dbg "stat $1" | grep -q "Inode:"; }
[ -n "$ram" ] && [ -n "$after" ] || { bad "C4IX's listings are missing (see $o)"; tail -20 $o; exit 1; }
for w in r31 r32 r63 r64 r200 r255; do grep -qxF $w $o || bad "RAM: the ${w#r}-byte name was not read back"; done
grep -qxF r255 $o && grep -qxF r200 $o && ok "RAM: names of 31, 32, 63, 64, 200 and 255 bytes made and read back"
[ "$(grep -cxF r256 $o)" = 0 ] && [ "$(named "$ram" ${R256:0:255})" = 0 ] && [ "$(named "$ram" ${R256:0:63})" = 0 ] && ok "RAM: a 256-byte name refused, nothing cut made" || bad "RAM: a 256-byte name was made, or cut"
grep -qxF r200 <<< "$(sed -n '/RAM-END/,$p' $o)" && ok "RAM: a long name renamed to a long name, then to a short one, its bytes along" || bad "RAM: the renames"
# the old readdir: the names that fit, none longer, none cut
[ "$(named "$ram" $R63)" = 1 ] && [ "$(named "$ram" s.txt)" = 0 ] && [ "$(named "$ram" $R64)" = 0 ] && [ "$(named "$ram" ${R64:0:63})" = 0 ] && \
  [ "$(named "$ram" ${R255:0:63})" = 0 ] && [ "$(named "$ram" ${RNEW:0:63})" = 0 ] && [ "$(named "$ram" $R32)" = 0 ] && \
  ok "RAM: ls (the old readdir) lists the 63-byte name and no longer one, nor a cut one" || bad "RAM: ls's listing: $(echo "$ram" | wc -l) lines"
[ "$(named "$disk" $N63)" = 1 ] && [ "$(named "$disk" only)" = 1 ] && [ "$(named "$disk" $B63)" = 0 ] && [ "$(named "$disk" ${L255:0:63})" = 0 ] && \
  ok "disk: ls (the old readdir) lists Linux's 63-byte name, none longer, none cut" || bad "disk: ls's listing"
grep -qxF one $o && grep -qxF two $o && grep -qxF max $o && grep -qxF n63 $o && ok "disk: Linux's 70- and 255-byte names (two alike for 63 bytes) read by their whole names" || bad "disk: reading Linux's long names"
[ "$(named "$after" only)" = 1 ] && ok "disk: a directory holding only a long name: not removed" || bad "disk: rmdir removed a directory that held a long name"
# the disk afterwards
[ "$(dbg "cat /$LMV")" = two ] && gone /$L2 && ok "debugfs: a long name renamed to another long name" || bad "debugfs: the rename on the disk"
gone /$L1 && [ "$(dbg "cat /only/$L1")" = deep ] && ok "debugfs: a long name removed; its twin in only/ still there" || bad "debugfs: the removal on the disk"
[ "$(dbg "cat /keep/$LMK")" = made ] && [ "$(dbg "cat /$L255")" = max ] && [ "$(dbg "cat /$N63")" = n63 ] && ok "debugfs: a 240-byte name made by C4IX; the 255- and 63-byte names intact" || bad "debugfs: keep/ or the names left"
gone /${R256:0:255} && gone /${R256:0:63} && gone /$B63 && ok "debugfs: no 256-byte name, nothing cut" || bad "debugfs: a cut or too-long name"
# libc's dirent: this tree's, every name whole; the old one's, those that fit
if [ -n "$LIBCRUN" ]; then
  ll=$(part LL-LIST LL-END); bbd=$(part BB-LIST BB-MID); bbr=$(part BB-MID BB-END)
  lld=$(sed -n '\|^D /mnt/a$|,\|^D /tmp/ln$|p' <<< "$ll"); llr=$(sed -n '\|^D /tmp/ln$|,$p' <<< "$ll")
  grep -qx "longls: NAME_MAX 255 PATH_MAX 1024" <<< "$ll" && grep -qx "longls: done" <<< "$ll" && ok "libc: NAME_MAX 255, PATH_MAX 1024, and longls ran with this tree's libc" || bad "libc: longls did not run ($(grep -m1 -i 'longls\|cannot\|symbol' $o))"
  grep -qx "R 8 255 $L255" <<< "$lld" && grep -qx "R 8 210 $LMV" <<< "$lld" && grep -qx "R 8 63 $N63" <<< "$lld" && grep -qx "R 4 4 only" <<< "$lld" && \
    [ "$(grep -c '^R ' <<< "$lld")" = 7 ] && ok "libc: readdir gives a disk's names whole (255, 210, 63 bytes), with their types" || bad "libc: readdir on the disk: $(grep -c '^R ' <<< "$lld") entries"
  grep -qx "R 8 255 $R255" <<< "$llr" && grep -qx "R 8 230 $RL" <<< "$llr" && grep -qx "R 8 64 $R64" <<< "$llr" && grep -qx "R 8 8 back.txt" <<< "$llr" && \
    [ "$(grep -c '^R ' <<< "$llr")" = 5 ] && ok "libc: readdir gives the RAM's names whole (255, 230, 64 bytes)" || bad "libc: readdir in the RAM: $(grep -c '^R ' <<< "$llr") entries"
  s=$(grep '^S ' <<< "$lld" | cut -d' ' -f3); [ "$s" = "$(LC_ALL=C sort <<< "$s")" ] && [ "$(grep -c . <<< "$s")" = 7 ] && grep -qx "S 255 $L255" <<< "$lld" && \
    ok "libc: scandir and alphasort: all of them, whole, in order" || bad "libc: scandir's list"
  [ "$(grep -cx "$N63" <<< "$bbd")" = 1 ] && [ "$(grep -cx only <<< "$bbd")" = 1 ] && ! grep -q "^${L255:0:63}\|^${LMV:0:63}" <<< "$bbd" && \
    [ "$(grep -cx "$R63" <<< "$bbr")" = 1 ] && [ "$(grep -cx back.txt <<< "$bbr")" = 1 ] && ! grep -q "^${R255:0:63}\|^${RL:0:63}\|^${R64:0:63}" <<< "$bbr" && \
    ok "libc: Busybox built before M2 lists only the names that fit 64 bytes, none cut" || bad "libc: Busybox's listing: $(echo "$bbd" "$bbr" | wc -l) lines"
fi
# paths (M3)
dc=$(part DEEP-CAT DEEP-MOUNT); dm=$(part DEEP-MOUNT DEEP-MEND)
grep -qx deepfile <<< "$dc" && ok "paths: a file read by its whole path, ${#DEEP} bytes and more" || bad "paths: the ${#DEEP}-byte path"
[ "$(grep -cx deep30 $o)" = 1 ] && ! grep -qx deep30 <<< "$dc" && ok "paths: one past 1023 bytes refused; its file read from its directory" || bad "paths: the path past 1023 bytes"
grep -qx "hd1 $DEEP/m ext2 rw\(,nosuid\)\?" <<< "$dm" && grep -q "^hd0 /mnt/a ext2 rw" <<< "$dm" && ok "paths: /proc/mounts gives a disk mounted ${#DEEP} bytes deep by its whole path" || bad "paths: /proc/mounts: $(grep -c '^hd' <<< "$dm") lines"
[ "$(debugfs -R 'cat /in.txt' $W/deep.img 2> /dev/null)" = inside ] && ok "paths: a file written on that disk" || bad "paths: the deep disk's file"
if [ -n "$LIBCRUN" ]; then
  ld=$(part LD-LIST LD-END)
  grep -qx "W ${#DEEP} $DEEP" <<< "$ld" && grep -qx "R 8 30 $F30" <<< "$ld" && [ "$(grep -c '^R ' <<< "$ld")" = 3 ] && ok "paths: getcwd gives the whole ${#DEEP}-byte path, and opendir lists it" || bad "paths: getcwd, or its listing"
  lk=$(part LK-LIST LK-END)
  grep -qx "L 600 $(rep t 600)" <<< "$lk" && grep -qx "L errno 36" <<< "$lk" && ok "paths: a disk's link to 600 bytes read whole; one to 2000, ENAMETOOLONG" || bad "paths: readlink of Linux's long links"
fi
if e2fsck -fn $W/deep.img > $W/fsck2.txt 2>&1; then ok "e2fsck: the deep mount's disk, nothing wrong"; else bad "e2fsck (deep): $(grep -v '^Pass\|^e2fsck\|blocks$' $W/fsck2.txt | head -3 | tr '\n' ' ')"; fi
if e2fsck -fn $W/disk.img > $W/fsck.txt 2>&1; then ok "e2fsck: nothing wrong"; else bad "e2fsck: $(grep -v '^Pass\|^e2fsck\|blocks$' $W/fsck.txt | head -3 | tr '\n' ' ')"; fi
[ $fail = 0 ] && rm -rf $W
exit $fail
