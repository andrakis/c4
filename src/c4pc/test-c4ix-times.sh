#!/bin/bash
# test-c4ix-times.sh -- file times and setting the date (docs/c4ix-files.md,
# plan-basics F2): on a disk mke2fs makes and in the RAM, at 32 bits
# (c4pc-host, this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64).
# Run by test-c4pc.sh, or alone (make test-c4ix-times). SNTP against a
# server is test-c4pc-outside's (it needs a network to the host).
#
# A file Linux dated 2001 on the disk reads as dated so (ls -l, Busybox's
# stat); a file written in C4IX has today's date, on the disk's inode too
# (debugfs); touch -d, -r and @SECS set them, on the disk and in the RAM;
# touch makes a file that is not there, not with -c; ls -l prints the year
# for an old date, the time for a new one; after a new mount the disk's
# times are what C4IX set; date -s sets the date. e2fsck finds nothing
# wrong. /bin/sh, one of the system's lazy files (no time of its own), has
# the image's date: its disk's c4ix-root.tgz.date (SYS_CLOCK 3).
#
# The kernel and tools are this tree's (TIMES_IMAGES, default
# src/c4bb/images; .c4pc/disk64 at 64 bits), not test-c4pc's IMAGES.
set -u
IMAGES=${TIMES_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/times
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  times (no e2fsprogs)"
  exit 0
fi
OLD=981203696          # 2001-02-03 12:34:56 UTC
SET=1273129689         # 2010-05-06 07:08:09 UTC
# the line after the marker "== TAG" in OUT, the shell's prompts passed over
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }
near () { [ -n "$1" ] && [ -n "$2" ] && [ $(( $1 - $2 )) -le $3 ] && [ $(( $2 - $1 )) -le $3 ]; }

run () {   # run BITS: the session, then the checks
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img
  rm -rf $W/src$bits && mkdir -p $W/src$bits
  echo old > $W/src$bits/old.txt
  touch -d @$OLD $W/src$bits/old.txt
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $img 4M
  local hostnow=$(date +%s)
  printf '%s\n' 'echo == lssys' 'ls -l /bin/sh' 'echo == statsys' 'busybox stat -c %Y /bin/sh' \
    'mount hd0 /mnt/a' \
    'echo == lsold' 'ls -l /mnt/a/old.txt' 'echo == statold' 'busybox stat -c %Y /mnt/a/old.txt' \
    'echo == now' 'date +%s' \
    'echo new > /mnt/a/new.txt' 'echo == statnew' 'busybox stat -c %Y /mnt/a/new.txt' \
    'echo == lsnew' 'ls -l /mnt/a/new.txt' \
    'touch -d "2010-05-06 07:08:09" /mnt/a/new.txt' 'echo == touched' 'busybox stat -c %Y /mnt/a/new.txt' \
    'touch /mnt/a/made.txt' 'touch -c /mnt/a/notmade.txt' 'echo == made' 'ls /mnt/a' \
    'touch -d @1000000000 /tmp/r.txt' 'echo == ram' 'busybox stat -c %Y /tmp/r.txt' 'echo == lsram' 'ls -l /tmp/r.txt' \
    'touch -r /mnt/a/old.txt /tmp/r2.txt' 'echo == ref' 'busybox stat -c %Y /tmp/r2.txt' \
    'busybox touch -d "2010-05-06 07:08:09" /tmp/bb.txt' 'echo == bbtouch' 'busybox stat -c %Y /tmp/bb.txt' \
    'umount /mnt/a' 'mount hd0 /mnt/a' 'echo == again' 'busybox stat -c %Y /mnt/a/new.txt' \
    'umount /mnt/a' \
    'date -s @1500000000' 'echo == dateset' 'date +%s' 'echo x > /tmp/after.txt' 'echo == afterset' 'busybox stat -c %Y /tmp/after.txt' \
    'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $img $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  dbg () { TZ=UTC debugfs -R "$1" $img 2> /dev/null; }
  b="($bits-bit)"
  now=$(after $o now)
  # the image's date, as the disk booted has it
  if [ $bits = 32 ]; then idf=$IMAGES/disk/c4ix-root.tgz.date; else idf=$D64/c4ix-root.tgz.date; fi
  idate=$(head -1 $idf 2> /dev/null)
  if [ -z "$idate" ] || [ "$idate" = 0 ]; then echo "  skip  $b the system's files' date (no $idf)"
  else
    iday=$(date -u -d @$idate +'%b %e')
    after $o lssys | grep -qF " $iday " && ! after $o lssys | grep -q ' 1970 ' &&
      { grep -q "applet not found\|busybox: not found" $o || [ "$(after $o statsys)" = $idate ]; } &&
      ok "$b /bin/sh (lazy) has the image's date ($iday, $idate)" || bad "$b /bin/sh's date: $(after $o lssys) / $(after $o statsys), not $iday ($idate)"
  fi
  after $o lsold | grep -qE ' Feb  3  2001 /mnt/a/old\.txt$' && [ "$(after $o statold)" = $OLD ] && ok "$b a file Linux dated 2001: ls -l and stat say so" || bad "$b a Linux-dated file: $(after $o lsold) / $(after $o statold)"
  near "$now" "$hostnow" 120 && near "$(after $o statnew)" "$now" 5 && ok "$b a file written now has the date now ($now)" || bad "$b a new file's time: $(after $o statnew), the date $now, the host's $hostnow"
  after $o lsnew | grep -qE ' [A-Z][a-z][a-z] [ 0-9][0-9] [0-9][0-9]:[0-9][0-9] /mnt/a/new\.txt$' && ok "$b ls -l: a new file's time of day" || bad "$b ls -l of a new file: $(after $o lsnew)"
  [ "$(after $o touched)" = $SET ] && [ "$(after $o again)" = $SET ] && dbg "stat /new.txt" | grep -q "mtime: .* May  6 07:08:09 2010" && ok "$b touch -d on the disk: in the inode (debugfs), and after a new mount" || bad "$b touch -d on the disk: $(after $o touched), again $(after $o again)"
  sed -n '/^== made$/,/^== ram$/p' $o | grep -qx 'made.txt' && ! grep -qx 'notmade.txt' $o && ok "$b touch makes a file, touch -c does not" || bad "$b touch's making"
  [ "$(after $o ram)" = 1000000000 ] && after $o lsram | grep -qE ' Sep  9  2001 /tmp/r\.txt$' && ok "$b touch -d @SECS in the RAM, and ls -l's year" || bad "$b touch -d @SECS: $(after $o ram) $(after $o lsram)"
  [ "$(after $o ref)" = $OLD ] && ok "$b touch -r: another file's time" || bad "$b touch -r: $(after $o ref)"
  if grep -q "applet not found\|busybox: not found" $o; then echo "  skip  $b Busybox's touch (not there)"
  else [ "$(after $o bbtouch)" = $SET ] && ok "$b Busybox's touch -d" || bad "$b Busybox's touch -d: $(after $o bbtouch)"; fi
  near "$(after $o dateset)" 1500000000 5 && near "$(after $o afterset)" 1500000000 5 && ok "$b date -s: the date set, and a file written then has it" || bad "$b date -s: $(after $o dateset), a file then $(after $o afterset)"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }
}

rm -rf $W && mkdir -p $W
echo "  ---   file times, and the date set"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-touch.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-touch.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-touch.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with touch)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
