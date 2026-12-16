#!/bin/bash
# test-c4ix-modes.sh -- modes and owners, stored and said (docs/c4ix-files.md,
# plan-basics F3; checked by nobody yet: plan-users' U): on a disk mke2fs
# makes and in the RAM, at 32 bits (c4pc-host, this tree's images) and at 64
# (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-modes).
#
# The shell's umask, 022 at first: what Busybox's touch and mkdir make has
# 0644 and 0755, and under umask 077 0600 and 0700; a file the shell's > makes
# is as before; chmod's twelve bits (setuid, sticky) as ls -l shows them;
# chown and chgrp, big ids too (the inode's high halves), and chown -h of a
# link leaves its file; in the RAM as on the disk; after a new mount the
# disk's are what C4IX set, debugfs agrees, and e2fsck finds nothing wrong.
#
# The kernel and tools are this tree's (MODES_IMAGES, default
# src/c4bb/images; .c4pc/disk64 at 64 bits), not test-c4pc's IMAGES.
set -u
IMAGES=${MODES_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/modes
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  modes (no e2fsprogs)"
  exit 0
fi
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }

run () {   # run BITS: the session, then the checks
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img
  rm -rf $W/src$bits && mkdir -p $W/src$bits
  echo old > $W/src$bits/old.txt
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $img 4M
  printf '%s\n' 'mount hd0 /mnt/a' 'cd /mnt/a' \
    'echo == umask' 'umask' \
    'busybox touch f1' 'busybox mkdir d1' 'echo == f1' 'busybox stat -c %a f1' 'echo == d1' 'busybox stat -c %a d1' \
    'umask 077' 'busybox touch f2' 'busybox mkdir d2' 'echo == f2' 'busybox stat -c %a f2' 'echo == d2' 'busybox stat -c %a d2' \
    'echo == umask2' 'umask' 'umask 022' \
    'echo y > f3' 'echo == f3' 'ls -l f3' \
    'busybox chown 1000:100 f1' 'echo == own' 'busybox stat -c "%u %g" f1' \
    'busybox chmod 4755 f1' 'echo == suid' 'ls -l f1' \
    'busybox chown 70000:70001 f2' 'echo == big' 'busybox stat -c "%u %g" f2' \
    'busybox chgrp 42 f3' 'echo == chgrp' 'busybox stat -c "%u %g" f3' \
    'busybox chmod 1777 d1' 'echo == sticky' 'busybox stat -c %A d1' \
    'ln -s f1 lk' 'busybox chown -h 7:8 lk' 'echo == lchown' 'busybox stat -c "%u %g" lk' 'echo == lfile' 'busybox stat -c "%u %g" f1' \
    'echo x > /tmp/r' 'busybox chown 5:6 /tmp/r' 'busybox chmod 640 /tmp/r' 'echo == ram' 'busybox stat -c "%a %u %g" /tmp/r' \
    'echo == lsown' 'ls -l f1' \
    'echo == fstatvfs' 'unixtest statvfs /mnt/a/f1' \
    'cd /' 'umount /mnt/a' 'mount hd0 /mnt/a' 'echo == again' 'busybox stat -c "%a %u %g" /mnt/a/f1' \
    'umount /mnt/a' 'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $img $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  dbg () { debugfs -R "$1" $img 2> /dev/null; }
  b="($bits-bit)"
  [ "$(after $o umask)" = 0022 ] && [ "$(after $o umask2)" = 0077 ] && ok "$b the shell's umask: 0022, and set" || bad "$b umask: $(after $o umask) $(after $o umask2)"
  [ "$(after $o f1)" = 644 ] && [ "$(after $o d1)" = 755 ] && ok "$b under umask 022: a file 644, a directory 755" || bad "$b umask 022: $(after $o f1) $(after $o d1)"
  [ "$(after $o f2)" = 600 ] && [ "$(after $o d2)" = 700 ] && ok "$b under umask 077: a file 600, a directory 700" || bad "$b umask 077: $(after $o f2) $(after $o d2)"
  after $o f3 | grep -qE '^-rw-r--r-- ' && ok "$b a file the shell's > makes: 644, as before" || bad "$b the shell's >: $(after $o f3)"
  after $o suid | grep -qE '^-rwsr-xr-x ' && ok "$b chmod 4755: setuid, as ls -l shows it" || bad "$b setuid: $(after $o suid)"
  [ "$(after $o own)" = "1000 100" ] && [ "$(after $o big)" = "70000 70001" ] && [ "$(after $o chgrp)" = "0 42" ] && ok "$b chown, a big id, and chgrp" || bad "$b chown: $(after $o own) / $(after $o big) / $(after $o chgrp)"
  [ "$(after $o sticky)" = drwxrwxrwt ] && ok "$b chmod 1777 of a directory: sticky" || bad "$b sticky: $(after $o sticky)"
  [ "$(after $o lchown)" = "7 8" ] && [ "$(after $o lfile)" = "1000 100" ] && ok "$b chown -h: the link's own, its file left" || bad "$b chown -h: $(after $o lchown) / $(after $o lfile)"
  [ "$(after $o ram)" = "640 5 6" ] && ok "$b in the RAM too" || bad "$b in the RAM: $(after $o ram)"
  after $o lsown | grep -qE '^-rwsr-xr-x +1 1000 +users ' && ok "$b ls -l: the owner and group" || bad "$b ls -l's owner: $(after $o lsown)"
  if [ $bits = 32 ]; then
    after $o fstatvfs | grep -qE '^statvfs /mnt/a/f1: blocks 4[0-9][0-9][0-9] free [0-9]+, fstatvfs the same 1$' && ok "$b fstatvfs of a disk's file: the disk's counts, as statvfs's (F4)" || bad "$b fstatvfs: $(after $o fstatvfs)"
  fi
  [ "$(after $o again)" = "4755 1000 100" ] && ok "$b mounted again: the disk kept them" || bad "$b after a new mount: $(after $o again)"
  dbg "stat /f1" | grep -q "Mode:  04755" && dbg "stat /f1" | grep -qE "User: +1000 +Group: +100" && dbg "stat /f2" | grep -qE "User: +70000 +Group: +70001" &&
    ok "$b debugfs: the inodes' modes and ids, high halves too" || bad "$b debugfs: $(dbg 'stat /f2' | grep -E 'User|Mode')"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }
}

rm -rf $W && mkdir -p $W
echo "  ---   modes and owners, stored and said"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-touch.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-touch.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
