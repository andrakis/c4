#!/bin/bash
# test-c4ix-zombie.sh -- a task's memory goes back as it ends, not when its
# parent reaps it (task.c, task_shed): at 32 bits (c4pc-host, this tree's
# images) and at 64 (c4pc-host64w, .c4pc/disk64), each with the MMU and
# without, at 200 MHz. Run by test-c4pc.sh, or alone (make test-c4ix-zombie).
#
# A script's sh reaps its jobs between commands, and waits for them with
# waitpid, so the kernel leaves their zombies to it: four jobs that each
# read a 230 KB file into a variable end while the script's foreground
# sleep runs, and a fifth reads the memory in use (/proc/meminfo's used)
# while they are zombies. Before 2026-12-27 those zombies held all their
# memory, about 13 MB at 32 bits and 19 MB at 64. Now under 7 MB at 32
# bits and 10 MB at 64 may stay above what was used before (the measuring
# job's own, and ps's), and all of it is back once they are reaped.
set -u
IMAGES=${ZB_IMAGES:-src/c4bb/images}
D64=${ZB_D64:-.c4pc/disk64}
W=.c4pc/zombie
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  zombie (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src
B=/usr/busybox/mmu/bin
seq 1 5000 | awk '{ printf "%08d %s\n", ($1 * 7919) % 30011, "abcdefghijklmnopqrstuvwxyz0123456789" }' > $W/src/big
cat > $W/src/t.sh << EOF
used() { while read k v rest; do [ "\$k" = used ] && { echo \$v; return; }; done < /proc/meminfo; }
u0=\$(used)
( $B/sleep 12; used > /tmp/u1; ps > /tmp/ps1 ) &
i=0; while [ \$i -lt 4 ]; do /bin/sh -c 'x=\$(cat /mnt/a/big); y="\$x\$x"; exit 0' & i=\$((i + 1)); done
$B/sleep 18
z=0; while read id pp st rest; do [ "\$st" = zombie ] && z=\$((z + 1)); done < /tmp/ps1
wait
u2=\$(used)
echo "zombies \$z"
echo "used \$u0 \$(cat /tmp/u1) \$u2"
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M
printf '%s\n' 'mount hd0 /mnt/a' 'echo "== t"' '/bin/sh /mnt/a/t.sh < /dev/null 2>&1' 'echo "== end"' 'exit' > $W/in.txt

run () {   # run BITS MMU LIMIT_KB
  local bits=$1 mmu=$2 lim=$3 o=$W/out$1$2.txt how z u0 u1 u2
  how=$([ -n "$mmu" ] && echo "with the MMU" || echo "no MMU")
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host -hz 200 $mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w -hz 200 $mmu -m 256 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  z=$(sed -n 's/^zombies \([0-9]*\)$/\1/p' $o)
  set -- $(sed -n 's/^used \([0-9]*\) \([0-9]*\) \([0-9]*\)$/\1 \2 \3/p' $o)
  u0=${1:-0} u1=${2:-0} u2=${3:-0}
  if [ "$z" != 4 ]; then
    echo "  FAIL  ($bits-bit, $how) zombies: $z of the 4 jobs were zombies when memory was read (want 4)"
    fail=1
  elif [ $((u1 - u0)) -ge $lim ] || [ $((u2 - u0)) -ge $lim ]; then
    echo "  FAIL  ($bits-bit, $how) zombies: $((u1 - u0)) KB more in use while 4 waited unreaped, $((u2 - u0)) KB after (want under $lim)"
    fail=1
  else
    echo "  ok    ($bits-bit, $how) 4 zombies hold $((u1 - u0)) KB more than before them (under $lim), $((u2 - u0)) KB once reaped"
  fi
}

echo "  ---   a task's memory back as it ends, while its parent has not reaped it"
if [ -f $IMAGES/c4ix32.c4r ]; then run 32 "" 7000; run 32 --mmu 7000; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64 "" 10000; run 64 --mmu 10000; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
