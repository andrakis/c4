#!/bin/bash
# test-c4ix-locks.sh -- advisory locks (docs/c4ix-files.md, plan-basics F7):
# Busybox's flock, at 32 bits (c4pc-host, this tree's images) and at 64
# (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-locks). Record locks between two processes are unixtest's.
#
# A holder takes the lock on a file, says so, and keeps it while it reads a
# FIFO no one has written yet; flock -n meanwhile cannot have it (exit 1), and a
# shared lock cannot either; once the FIFO's line comes the holder ends, the
# lock goes with it, and flock -n has it.
set -u
IMAGES=${LOCKS_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/locks
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }

run () {
  local bits=$1 o=$W/out$1.txt
  printf '%s\n' 'echo x > /tmp/l' 'mkfifo /tmp/go' \
    'busybox flock /tmp/l busybox hush -c "echo held > /tmp/ready; cat /tmp/go" > /tmp/held &' \
    'until test -f /tmp/ready; do :; done' \
    'busybox flock -n /tmp/l echo got-it-early || echo in-the-way' \
    'echo == shared' 'busybox flock -s -n /tmp/l echo shared-early || echo shared-in-the-way' \
    'echo let go > /tmp/go' 'wait' \
    'echo == after' 'busybox flock -n /tmp/l echo got-it-after || echo still-in-the-way' \
    'echo == held' 'cat /tmp/held' 'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  b="($bits-bit)"
  grep -qx in-the-way $o && ! grep -qx got-it-early $o && ok "$b flock -n: the holder's lock in the way" || bad "$b flock -n while held: $(grep -E 'in-the-way|got-it-early' $o | head -2)"
  grep -qx shared-in-the-way $o && ok "$b flock -s -n: a shared lock in an exclusive one's way too" || bad "$b a shared lock while held"
  grep -qx got-it-after $o && [ "$(after $o held)" = "let go" ] && ok "$b the holder ended: the lock went with it, flock -n has it" || bad "$b after the holder: $(grep -E 'got-it-after|still-in-the-way' $o | head -2), held: $(after $o held)"
}

rm -rf $W && mkdir -p $W
echo "  ---   locks: Busybox's flock"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-mkfifo.c4r ]; then run 32; else echo "  skip  32-bit (no c4ix-mkfifo.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix-mkfifo.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with mkfifo)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
