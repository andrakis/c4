#!/bin/bash
# test-c4ix-perm.sh -- file permissions (plan-users.md U2; docs/c4ix-users.md):
# what root and two users may do with files, the kernel's checks (vfs.c
# vfs_may). Run by test-c4pc.sh, or alone (make test-c4ix-perm).
#
# permtest (src/c4ix/libc/tests/permtest.c) makes files of root's and of
# alice's with their modes, then runs itself as alice (1000, groups 1000
# and 50) and as bob (1001), each trying to read, write, list, make,
# remove, rename and link files, change modes, owners and times, run
# programs (setuid and setgid ones too) and ask access(2); then root
# again. Its output, line by line, is permtest.txt:
#   - in the RAM (/tmp/pt), with the MMU and without;
#   - on a disk mke2fs made, mounted -o suid (/mnt/a/pt), after which a
#     new mount shows what the disk kept, debugfs agrees and e2fsck finds
#     nothing wrong.
# Then a disk mounted as mount mounts one by default, nosuid: a setuid
# program there runs as whoever ran it. And the system's own modes: /tmp
# 1777, /root 0700, /etc/shadow 0600.
#
# 32 bits (c4pc-host, this tree's images): libc's tests are not on the
# 64-bit disk (disk64.sh).
set -u
IMAGES=${PERM_IMAGES:-src/c4bb/images}
W=.c4pc/perm
EXP=src/c4ix/libc/tests/permtest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^permtest: start/,/^permtest: done/p'; }
same () {   # same OUT WHAT: OUT's permtest lines are permtest.txt's
  if cut_out "$1" | cmp -s - $EXP; then ok "$2"
  else bad "$2"; cut_out "$1" | diff - $EXP | head -12; fi
}

rm -rf $W && mkdir -p $W
echo "  ---   file permissions: root, alice and bob"
if [ ! -f $IMAGES/disk/c4ix-permtest.c4r ]; then echo "  skip  permtest (no c4ix-permtest.c4r in $IMAGES/disk)"; exit 0; fi

# in the RAM, with the MMU and without; and the system's own modes
printf '%s\n' 'wait 4' 'permtest /tmp/pt' \
  'echo == tmp' 'busybox stat -c %a /tmp' 'echo == root' 'busybox stat -c %a /root' \
  'echo == shadow' 'busybox stat -c "%a %u %g" /etc/shadow' 'exit' > $W/ram-in.txt
for f in --mmu --no-mmu; do
  timeout 900 ./c4pc-host -s $f --no-accel --no-osaccel -m 64 -c 8000000000 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/ram-in.txt > $W/ram$f.out 2>&1
  same $W/ram$f.out "c4pc-host $f: permtest in the RAM"
done
o=$W/ram--mmu.out
tr -d '\r' < $o > $o.txt
[ "$(after $o.txt tmp)" = 1777 ] && [ "$(after $o.txt root)" = 700 ] && [ "$(after $o.txt shadow)" = "600 0 0" ] &&
  ok "the system's own: /tmp 1777, /root 0700, /etc/shadow 0600" || bad "/tmp $(after $o.txt tmp), /root $(after $o.txt root), /etc/shadow $(after $o.txt shadow)"

# on a disk, mounted -o suid; then mounted again, nosuid as by default
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  on a disk (no e2fsprogs)"
else
  img=$W/disk.img
  mkdir -p $W/src && echo old > $W/src/old.txt
  cp $IMAGES/disk/c4ix-uhello.c4r $W/src/prog && echo not a program > $W/src/notprog && chmod 644 $W/src/prog $W/src/notprog
  mke2fs -q -t ext2 -b 1024 -d $W/src $img 8M
  printf '%s\n' 'wait 4' 'mount -o suid hd0 /mnt/a' 'permtest /mnt/a/pt' 'umount /mnt/a' \
    'echo == mount' 'mount hd0 /mnt/a' 'echo == again' 'busybox stat -c "%a %u %g" /mnt/a/pt/suid /mnt/a/pt/d-sg/sub /mnt/a/pt/f-own' \
    'permtest nosuid /mnt/a/ns' 'echo == prog' '/mnt/a/prog' 'echo == notprog' '/mnt/a/notprog' 'umount /mnt/a' 'exit' > $W/disk-in.txt
  timeout 900 ./c4pc-host -s --mmu --no-accel --no-osaccel -m 64 -c 8000000000 -d $IMAGES/disk --disk $img $IMAGES/c4ix32.c4r < $W/disk-in.txt > $W/disk.out 2>&1
  same $W/disk.out "permtest on a disk (mount -o suid)"
  tr -d '\r' < $W/disk.out > $W/disk.txt
  [ "$(after $W/disk.txt mount)" = "mount: hd0 on /mnt/a, nosuid" ] && ok "mount: nosuid unless -o suid" || bad "mount said: $(after $W/disk.txt mount)"
  [ "$(awk '/^== again/{p=1;next} p && !/^c4ix@/ && n<3 {print;n++}' $W/disk.txt | tr '\n' '/')" = "4755 0 0/2755 1000 50/600 1000 50/" ] &&
    ok "mounted again: the disk kept the modes, owners and groups" || bad "after a new mount: $(awk '/^== again/{p=1;next} p && !/^c4ix@/ && n<3 {print;n++}' $W/disk.txt | tr '\n' '/')"
  grep -q '^nosuid: uid 1000 1000 1000$' $W/disk.txt && ok "nosuid: a setuid program there runs as whoever ran it" || bad "nosuid: $(grep '^nosuid: uid' $W/disk.txt)"
  # a C4R program 0644, not read since the mount: root runs it as in the RAM
  [ -n "$(after $W/disk.txt prog)" ] && ! after $W/disk.txt prog | grep -qi "denied\|not found\|cannot\|==" && after $W/disk.txt notprog | grep -qi "denied" &&
    ok "root runs a C4R program on the disk with no x bit, and no other file" || bad "0644 on the disk: the program '$(after $W/disk.txt prog)', the other file '$(after $W/disk.txt notprog)'"
  dbg () { debugfs -R "$1" $img 2> /dev/null; }
  dbg "stat /pt/suid" | grep -q "Mode:  04755" && dbg "stat /pt/d-sg/sub" | grep -q "Mode:  02755" &&
    dbg "stat /pt/d-sg/sub" | grep -qE "User: +1000 +Group: +50" && dbg "stat /pt/d-1777" | grep -q "Mode:  01777" &&
    ok "debugfs: setuid, the setgid directory's group, sticky" || bad "debugfs: $(dbg 'stat /pt/d-sg/sub' | grep -E 'User|Mode')"
  e2fsck -fn $img > $W/fsck.txt 2>&1 && ok "e2fsck finds nothing wrong" || { bad "e2fsck"; tail -8 $W/fsck.txt; }
fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
