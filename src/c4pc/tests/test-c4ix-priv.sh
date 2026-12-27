#!/bin/bash
# test-c4ix-priv.sh -- the calls that are root's, and what a user may do to
# another's tasks (plan-users.md U3; docs/c4ix-users.md). Run by
# test-c4pc.sh, or alone (make test-c4ix-priv).
#
# privtest (src/c4ix/libc/tests/privtest.c), line by line against
# privtest.txt, with the MMU and without: as alice (1000) every root-only
# call is refused, and root's, bob's and her own setuid task can be neither
# signalled (but the setuid one, hers to stop), reniced, pinned, given an fd
# nor looked into in /proc; as root they work. With the MMU besides: another
# task's memory mapped, the devices' registers kept by a program that was
# root, the display's registers for the seat's user. Then a disk: its
# sectors and the tools that want root.
#
# 32 bits (c4pc-host, this tree's images), as test-c4ix-perm.sh.
set -u
IMAGES=${PRIV_IMAGES:-src/c4bb/images}
W=.c4pc/priv
EXP=src/c4ix/libc/tests/privtest.txt
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
cut_out () { tr -d '\r' < "$1" | sed -n '/^privtest: start/,/^privtest: done/p'; }
run () {   # run IN OUT ARGS...: a session on c4pc-host
  local in=$1 out=$2; shift 2
  timeout 900 ./c4pc-host -s --no-accel --no-osaccel -m 64 -c 8000000000 -d $IMAGES/disk "$@" $IMAGES/c4ix32.c4r < $in 2>&1 | tr -d '\r' > $out
}
rm -rf $W && mkdir -p $W
echo "  ---   root's calls, and other users' tasks"
if [ ! -f $IMAGES/disk/c4ix-privtest.c4r ]; then echo "  skip  privtest (no c4ix-privtest.c4r in $IMAGES/disk)"; exit 0; fi

printf '%s\n' 'wait 4' 'privtest /tmp/pv' 'exit' > $W/in.txt
for f in --mmu --no-mmu; do
  run $W/in.txt $W/out$f.txt $f
  if cut_out $W/out$f.txt | cmp -s - $EXP; then ok "c4pc-host $f: privtest"
  else bad "c4pc-host $f: privtest"; cut_out $W/out$f.txt | diff - $EXP | head -12; fi
done

printf '%s\n' 'wait 4' 'privtest mmu /tmp/pv' 'exit' > $W/mmu-in.txt
run $W/mmu-in.txt $W/mmu.txt --mmu
has () { grep -qxF -- "$1" $W/$2 && ok "$3" || bad "$3 (wanted: $1)"; }
has "alice: her own task's memory mapped: 0" mmu.txt "SYS_MAPFROM of a user's own task"
has "alice: her setuid task's: -1" mmu.txt "... refused for a setuid one"
has "mmu: root, the disks' registers asked for: ended: 0" mmu.txt "root reads the disks' registers"
has "mmu: ... and then user 1000: ended: 1" mmu.txt "... and has them no more as somebody else"
has "mmu: user 1000, the display's: ended: 1" mmu.txt "the display's registers: not a user's"
has "mmu: ... the seat theirs: ended: 0" mmu.txt "... but the seat's user's"

# a disk: raw sectors; and what the tools tell a user (privtest as: no su yet)
if command -v mke2fs > /dev/null; then
  mkdir -p $W/src && echo old > $W/src/old.txt
  mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
  printf '%s\n' 'wait 4' 'privtest disk' 'mount hd0 /mnt/a' 'privtest as mount hd0 /mnt/b' 'privtest as umount /mnt/a' \
    'privtest as mkfs hd0' 'privtest as shutdown' 'privtest as hostname eve' 'privtest as date -s @1000000000' 'privtest as ifconfig gw 10.0.0.9' \
    'privtest as persist' 'privtest as vm list' 'privtest as df' 'privtest as mount' 'echo == still' 'cat /mnt/a/old.txt' 'umount /mnt/a' 'exit' > $W/disk-in.txt
  run $W/disk-in.txt $W/disk.txt --mmu --disk $W/disk.img
  has "root: a sector of hd0 read: 0" disk.txt "root reads a disk's sector"
  has "alice: a sector of hd0 read: -1" disk.txt "... a user does not"
  n=0
  for t in mount umount mkfs shutdown hostname date ifconfig persist vm; do grep -q "^$t: only root may " $W/disk.txt && n=$((n + 1)) || echo "        $t did not say so"; done
  [ $n = 9 ] && ok "mount, umount, mkfs, shutdown, hostname, date, ifconfig, persist and vm: only root may" || bad "$n of 9 tools said only root may"
  grep -qE '^hd0 ext2 .* /mnt/a$' $W/disk.txt && ! grep -qiE 'page fault|killed' $W/disk.txt && ok "df and mount list for a user, nothing faulted" || bad "df or mount for a user ($W/disk.txt)"
  has "old" disk.txt "the disk still mounted, the machine still up"
else echo "  skip  a disk (no e2fsprogs)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.txt)"; exit 1; }
exit 0
