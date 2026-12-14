#!/bin/bash
# test-c4ix-mv.sh -- moving files (SYS_RENAME, the shell's mv): on a disk
# mke2fs makes, mounted in C4IX on c4pc-host, and between it and the RAM.
# Run by test-c4pc.sh, or alone (make test-c4ix-mv).
#
# On the disk: a file into a directory (written DIR and DIR/), a file to a
# new name in another directory, a rename in place, a file over another,
# several into a directory, a directory into another (its ".." the new
# parent: ls .. and cd .. from inside it), a directory into itself
# (refused). Across the mount, which the kernel refuses with EXDEV: mv
# copies, a file and a directory, and removes what it copied: between the
# RAM and the disk, and between two disks (hd0 at /mnt/a, hd1 at /mnt/b).
# Busybox's mv (/bin/busybox, through libc's rename()) the same way: into a
# directory, in place, over a file, from the RAM, disk to disk, onto the
# RAM, and a directory into itself refused. Then e2fsck finds nothing
# wrong with either disk (".." entries, link counts, and the blocks of
# extended attributes that names which went had: freed), and debugfs finds
# each name where it went with its bytes.
#
# The kernel and shell are this tree's (MV_IMAGES, default src/c4bb/images):
# not the IMAGES test-c4pc is given, which may be another tree's with its
# games (C4PC_IMAGES in a worktree's gate).
set -u
IMAGES=${MV_IMAGES:-src/c4bb/images}
W=.c4pc/mv
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if [ ! -f $IMAGES/c4ix32.c4r ] || [ ! -f $IMAGES/disk/c4ix-mount.c4r ] || ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  mv (no $IMAGES/c4ix32.c4r or c4ix-mount.c4r, or no e2fsprogs)"
  exit 0
fi
echo "  ---   mv: on a disk, and across a mount"
rm -rf $W && mkdir -p $W/src/sub $W/src/d1 $W/src/d2 $W/src/dd/deep $W/src/bbd/in $W/src2/bbd2/in
for f in f1 f2 f3 a b bb1 bb2 xb; do echo "$f here" > $W/src/$f.txt; done
echo keep > $W/src/keep.txt; echo old > $W/src/old.txt; echo inner > $W/src/d1/inner.txt
echo keepb > $W/src/keepb.txt; echo oldb > $W/src/oldb.txt
echo zed > $W/src/dd/deep/z.txt; echo bbin > $W/src/bbd/in/x.txt
echo hello > $W/src2/hello.txt; echo bbx > $W/src2/bbx.txt; echo bbq > $W/src2/bbd2/in/q.txt
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
mke2fs -q -t ext2 -b 1024 -d $W/src2 $W/disk2.img 2M
# blocks of extended attributes, as mke2fs -d gives every file on a share
# with ACLs (talos runs this in helios's tree over NFS: system.nfs4_acl):
# on names that go (replaced, moved off the disk: freed with them) and on
# f1.txt, which only moves (kept)
head -c 200 /dev/zero | tr '\0' x > $W/ea.val
for f in /f1.txt /f3.txt /old.txt /oldb.txt /xb.txt /dd /dd/deep/z.txt /bbd; do debugfs -w -R "ea_set -f $W/ea.val $f user.c4test" $W/disk.img > /dev/null 2>&1; done
for f in /hello.txt /bbx.txt; do debugfs -w -R "ea_set -f $W/ea.val $f user.c4test" $W/disk2.img > /dev/null 2>&1; done
eas=$(for f in /f3.txt /old.txt /oldb.txt /xb.txt /dd /dd/deep/z.txt /bbd; do debugfs -R "stat $f" $W/disk.img 2> /dev/null | sed -n 's/^File ACL: \([1-9][0-9]*\).*/\1/p'; done)
eas2=$(for f in /hello.txt /bbx.txt; do debugfs -R "stat $f" $W/disk2.img 2> /dev/null | sed -n 's/^File ACL: \([1-9][0-9]*\).*/\1/p'; done)
# (cat /tmp/... after each move off the disk: what is there, or an error)
printf '%s\n' 'mount hd0 /mnt/a' 'cd /mnt/a' \
  'mv f1.txt sub' 'mv f2.txt sub/' 'mv f3.txt sub/g3.txt' 'mv sub/g3.txt sub/h3.txt' \
  'mv keep.txt old.txt' 'mv a.txt b.txt sub' 'mv d1 d2' \
  'cd /mnt/a/d2/d1' 'ls ..' 'cd ..' 'pwd' 'cd /mnt/a' \
  'mv d2 d2/d1' 'mv nothing.txt sub' 'mv sub/f1.txt nowhere/' \
  'echo tmp > /tmp/t.txt' 'mv /tmp/t.txt /mnt/a/sub' 'cat /tmp/t.txt' \
  'mkdir /tmp/td' 'mkdir /tmp/td/deeper' 'echo why > /tmp/td/deeper/y.txt' 'mv /tmp/td /mnt/a' 'cat /tmp/td/deeper/y.txt' \
  'mv /mnt/a/sub/h3.txt /tmp' 'cat /tmp/h3.txt' 'cat /mnt/a/sub/h3.txt' \
  'mount hd1 /mnt/b' \
  'mv /mnt/a/xb.txt /mnt/b' 'mv /mnt/a/dd /mnt/b' 'mv /mnt/b/hello.txt /mnt/a/sub' \
  'busybox mv /mnt/a/bb1.txt /mnt/a/sub' 'busybox mv /mnt/a/bb2.txt /mnt/a/bbn.txt' \
  'busybox mv /mnt/a/keepb.txt /mnt/a/oldb.txt' \
  'echo bbt > /tmp/bbt.txt' 'busybox mv /tmp/bbt.txt /mnt/a/sub' 'cat /tmp/bbt.txt' \
  'busybox mv /mnt/a/bbd /mnt/b' 'busybox mv /mnt/b/bbx.txt /tmp' 'cat /tmp/bbx.txt' \
  'busybox mv /mnt/b/bbd2 /mnt/b/bbd2/in' \
  'cd /' 'umount /mnt/b' 'umount /mnt/a' 'exit' > $W/in.txt
timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img --disk $W/disk2.img $IMAGES/c4ix32.c4r < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
dbg () { debugfs -R "$1" $W/disk.img 2> /dev/null; }
has () { dbg "cat $1" | grep -qxF "$2"; }
gone () { ! dbg "stat $1" | grep -q "Inode:"; }
dbg2 () { debugfs -R "$1" $W/disk2.img 2> /dev/null; }
has2 () { dbg2 "cat $1" | grep -qxF "$2"; }
gone2 () { ! dbg2 "stat $1" | grep -q "Inode:"; }
has /sub/f1.txt "f1 here" && gone /f1.txt && ok "mv FILE DIR: into it" || bad "mv FILE DIR"
has /sub/f2.txt "f2 here" && gone /f2.txt && ok "mv FILE DIR/: into it" || bad "mv FILE DIR/"
# (sub/h3.txt goes on to /tmp, below: its bytes are checked there)
gone /f3.txt && gone /sub/g3.txt && grep -qxF "f3 here" $o && ok "to a new name in another directory, then renamed in place" || bad "a new name, and in place"
has /old.txt keep && gone /keep.txt && ok "a file over another: replaced" || bad "a file over another"
has /sub/a.txt "a here" && has /sub/b.txt "b here" && ok "two into a directory" || bad "two into a directory"
has /d2/d1/inner.txt inner && gone /d1 && ok "a directory into another, with what is in it" || bad "a directory into another"
d2=$(dbg "stat /d2" | sed -n 's/^Inode: \([0-9]*\).*/\1/p')
dd=$(dbg "ls -l /d2/d1" | awk '$NF == ".." {print $1}')
[ -n "$d2" ] && [ "$d2" = "$dd" ] && ok "its .. on the disk is its new parent (inode $d2)" || bad "the moved directory's .. ($dd, want $d2)"
grep -qxF "d1/" $o && grep -qxF "/mnt/a/d2" $o && ok "ls .. and cd .. from inside it: the new parent" || bad "ls .. and cd .. from the moved directory"
grep -qF "mv: cannot move d2 to d2/d1/d2: a directory cannot go into itself" $o && has /d2/d1/inner.txt inner && ok "a directory into itself: refused, and left" || bad "a directory into itself"
grep -qF "mv: cannot move nothing.txt to sub/nothing.txt: no such file or directory" $o && grep -qF "mv: no directory nowhere/" $o && ok "what is not there: said so" || bad "the messages for what is not there"
has /sub/t.txt tmp && ! grep -qxF tmp $o && ok "a file from the RAM onto the disk (EXDEV): copied, and gone from /tmp" || bad "a file from the RAM onto the disk"
has /td/deeper/y.txt why && ! grep -qxF why $o && ok "a directory from the RAM onto the disk: copied whole, and gone" || bad "a directory from the RAM onto the disk"
grep -qxF "f3 here" $o && gone /sub/h3.txt && ok "a file off the disk into /tmp: there, and gone from the disk" || bad "a file off the disk into /tmp"
has2 /xb.txt "xb here" && gone /xb.txt && ok "a file from one disk onto another: copied, and gone" || bad "a file from one disk onto another"
has2 /dd/deep/z.txt zed && gone /dd && ok "a directory from one disk onto another: copied whole, and gone" || bad "a directory from one disk onto another"
has /sub/hello.txt hello && gone2 /hello.txt && ok "and a file back the other way" || bad "a file from the second disk onto the first"
has /sub/bb1.txt "bb1 here" && gone /bb1.txt && ok "busybox mv FILE DIR: into it" || bad "busybox mv FILE DIR"
has /bbn.txt "bb2 here" && gone /bb2.txt && ok "busybox mv: a rename in place" || bad "busybox mv in place"
has /oldb.txt keepb && gone /keepb.txt && ok "busybox mv: a file over another, replaced" || bad "busybox mv over a file"
has /sub/bbt.txt bbt && ! grep -qxF bbt $o && ok "busybox mv: a file from the RAM onto the disk (EXDEV), copied and gone" || bad "busybox mv from the RAM onto the disk"
has2 /bbd/in/x.txt bbin && gone /bbd && ok "busybox mv: a directory from one disk onto another, copied whole and gone" || bad "busybox mv of a directory disk to disk"
grep -qxF bbx $o && gone2 /bbx.txt && ok "busybox mv: a file off a disk onto the RAM" || bad "busybox mv off a disk onto the RAM"
grep -qF "mv: can't rename '/mnt/b/bbd2'" $o && has2 /bbd2/in/q.txt bbq && ok "busybox mv: a directory into itself refused, and left" || bad "busybox mv of a directory into itself"
# (one left behind is a block e2fsck finds marked but no inode's; one
# freed may already be a later file's, so they are not looked at here)
if [ "$(echo $eas $eas2 | wc -w)" = 9 ]; then
  ok "9 names that go had blocks of extended attributes (e2fsck below: each freed)"
  dbg "ea_get /sub/f1.txt user.c4test" | grep -q xxxx && ok "a file moved on the disk keeps its extended attributes" || bad "the moved file's extended attributes"
else
  echo "  skip  extended attributes (debugfs has no ea_set: $(echo $eas $eas2 | wc -w) of 9 made)"
fi
e2fsck -fn $W/disk.img > $W/fsck.txt 2>&1 && ok "e2fsck finds nothing wrong with the disk" || { bad "e2fsck on the disk"; tail -8 $W/fsck.txt; }
e2fsck -fn $W/disk2.img > $W/fsck2.txt 2>&1 && ok "e2fsck finds nothing wrong with the second disk" || { bad "e2fsck on the second disk"; tail -8 $W/fsck2.txt; }
[ $fail = 0 ] || { echo "  (C4IX's session: $o)"; exit 1; }
exit 0
