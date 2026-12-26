#!/bin/bash
# test-c4ix-longnames.sh -- names longer than a vnode holds (plan-longnames
# M0): C4IX keeps 63 bytes of a name (VN_NAME_MAX, its 0 too). Run by
# test-c4pc.sh, or alone (make test-c4ix-longnames).
#
# In the RAM: a 63-byte name is made and listed; a 64-byte and a 70-byte
# name are refused (ENAMETOOLONG), twice each, and nothing cut to 63 bytes
# is made in their place. Before, the walk cut the name to fit, and a
# second create of the same long name made a second file of the cut name.
# On a disk mke2fs makes, with Linux's long names: two of 70 bytes that
# share their first 63, one of 255, and a directory holding only a long
# name. The listing has neither long name nor anything cut from them
# (before, both came out as one cut name, which nothing could remove);
# the 63-byte name lists, opens and is removed; the directory holding
# only a long name is not empty to rmdir; a long name made in C4IX is
# refused, with nothing cut made. Then debugfs finds every Linux name as
# it was, and e2fsck finds nothing wrong.
#
# The kernel and disk are this tree's (LN_IMAGES, default src/c4bb/images;
# LN_KERNEL and LN_DISK one at a time), at 32 bits (LN_HOST: c4pc-host).
set -u
IMAGES=${LN_IMAGES:-src/c4bb/images}
KERNEL=${LN_KERNEL:-$IMAGES/c4ix32.c4r}
DISK=${LN_DISK:-$IMAGES/disk}
HOST=${LN_HOST:-./c4pc-host}
W=${LN_WORK:-.c4pc/longnames}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if [ ! -f $KERNEL ] || [ ! -f $DISK/c4ix-mount.c4r ] || [ ! -x $HOST ] || ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  long names (no $KERNEL, $DISK/c4ix-mount.c4r or $HOST, or no e2fsprogs)"
  exit 0
fi
rep () { head -c $2 /dev/zero | tr '\0' $1; }
N63=$(rep a 63)                    # fits
N64=$(rep d 64)                    # one too many
C70=$(rep c 70); C63=$(rep c 63)   # C70 cut to fit is C63
B63=$(rep b 63); L1=${B63}1234567; L2=${B63}7654321   # two that cut to one
L255=$(rep e 255)
echo "  ---   long names: refused, not cut (M0)"
rm -rf $W && mkdir -p $W/src/only $W/src/keep
echo n63 > $W/src/$N63; echo one > $W/src/$L1; echo two > $W/src/$L2
echo max > $W/src/$L255; echo deep > $W/src/only/$L1; echo k > $W/src/keep/short.txt
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
printf '%s\n' \
  "echo r63 > /tmp/$N63" "echo r64 > /tmp/$N64" "echo again > /tmp/$N64" \
  "echo r70 > /tmp/$C70" "echo again > /tmp/$C70" \
  'echo RAM-LIST' 'ls -l /tmp' 'echo RAM-END' "cat /tmp/$N63" \
  'mount hd0 /mnt/a' \
  'echo DISK-LIST' 'ls -l /mnt/a' 'echo DISK-END' \
  "cat /mnt/a/$N63" "rm /mnt/a/$N63" \
  'rmdir /mnt/a/only' 'echo ONLY-LIST' 'ls -l /mnt/a' 'echo ONLY-END' \
  "echo m64 > /mnt/a/$N64" "echo m70 > /mnt/a/keep/$C70" "echo again > /mnt/a/keep/$C70" \
  "echo ok63 > /mnt/a/keep/$N63" \
  'echo KEEP-LIST' 'ls -l /mnt/a/keep' 'echo KEEP-END' \
  'dmesg' 'cd /' 'umount /mnt/a' 'exit' > $W/in.txt
timeout 600 $HOST --mmu -m 64 -d $DISK --disk $W/disk.img $KERNEL < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
part () { sed -n "/^$1\$/,/^$2\$/p" $o; }
# ls -l's lines end in the name
named () { grep -c " $2\$" <<< "$1"; }
ram=$(part RAM-LIST RAM-END); disk=$(part DISK-LIST DISK-END); only=$(part ONLY-LIST ONLY-END); keep=$(part KEEP-LIST KEEP-END)
dbg () { debugfs -R "$1" $W/disk.img 2> /dev/null; }
[ -n "$ram" ] && [ -n "$keep" ] || { bad "C4IX's listings are missing (see $o)"; tail -20 $o; exit 1; }
[ "$(named "$ram" $N63)" = 1 ] && grep -qxF r63 $o && ok "RAM: a 63-byte name made, listed and read" || bad "RAM: the 63-byte name"
[ "$(named "$ram" $N64)" = 0 ] && [ "$(named "$ram" ${N64:0:63})" = 0 ] && ok "RAM: a 64-byte name refused, nothing cut made" || bad "RAM: a 64-byte name was made or cut"
[ "$(named "$ram" $C63)" = 0 ] && ok "RAM: a 70-byte name made twice: refused, no cut file (before: two)" || bad "RAM: the 70-byte name made $(named "$ram" $C63) cut files"
[ "$(named "$disk" $N63)" = 1 ] && grep -qxF n63 $o && ok "disk: Linux's 63-byte name listed and read" || bad "disk: the 63-byte name"
[ "$(named "$disk" $B63)" = 0 ] && [ "$(named "$disk" $L1)" = 0 ] && [ "$(named "$disk" ${L255:0:63})" = 0 ] && ok "disk: Linux's 70- and 255-byte names not listed, nothing cut (before: one cut name for two)" || bad "disk: a long name listed or cut"
grep -q "has a name longer than 63 bytes: not listed" $o && ok "disk: the kernel says a name was not listed" || bad "disk: no klog line for the long names"
[ "$(named "$only" only)" = 1 ] && ok "disk: a directory holding only a long name: not removed" || bad "disk: rmdir removed a directory that held a long name"
[ "$(named "$keep" $N63)" = 1 ] && [ "$(named "$keep" $C63)" = 0 ] && [ "$(named "$keep" short.txt)" = 1 ] && ok "disk: a 63-byte name made; a 70-byte one refused, nothing cut" || bad "disk: making names in keep/"
# the disk afterwards: Linux's long names as they were, C4IX's 63 there, no cut names
[ "$(dbg "cat /$L1")" = one ] && [ "$(dbg "cat /$L2")" = two ] && [ "$(dbg "cat /$L255")" = max ] && [ "$(dbg "cat /only/$L1")" = deep ] && ok "debugfs: Linux's long names all there, their bytes intact" || bad "debugfs: a long name lost"
! dbg "stat /$N63" | grep -q "Inode:" && ok "debugfs: the 63-byte name removed" || bad "debugfs: the 63-byte name is still there"
[ "$(dbg "cat /keep/$N63")" = ok63 ] && ! dbg "stat /keep/$C63" | grep -q "Inode:" && ! dbg "stat /$B63" | grep -q "Inode:" && ! dbg "stat /${N64:0:63}" | grep -q "Inode:" && ok "debugfs: C4IX's 63-byte name there, no cut name anywhere" || bad "debugfs: keep/ or a cut name"
if e2fsck -fn $W/disk.img > $W/fsck.txt 2>&1; then ok "e2fsck: nothing wrong"; else bad "e2fsck: $(grep -v '^Pass\|^e2fsck\|blocks$' $W/fsck.txt | head -3 | tr '\n' ' ')"; fi
[ $fail = 0 ] && rm -rf $W
exit $fail
