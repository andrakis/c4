#!/bin/bash
# test-c4ix-sigign.sh -- a signal ignored stays ignored across spawn, exec
# and fork (SYS_SIGIGN, c4ix.h; plan-shell's SIG_IGN step), as POSIX has
# it, so trap '' INT; prog leaves prog alone: at 32 bits (c4pc-host, this
# tree's images) and at 64 (c4pc-host64w, .c4pc/disk64), each with the
# MMU and without. Run by test-c4pc.sh, or alone (make test-c4ix-sigign).
#
# Under sh, after trap '' INT, kill -INT does not end:
# - Busybox's sleep, which sh spawned (rc 0, not 130);
# - sh -c 'exec sleep': the sh it spawned, then the program it became;
# - ( sleep ): the subshell, forked with the MMU or run in the shell
#   without it, and what it starts.
# A signal ignored on entry to a non-interactive shell is not trapped
# there: Busybox's ash (libc's sigaction says SIG_IGN; with the MMU only,
# as ash forks) runs no trap; sh
# keeps and lists the action (as ash does) and runs none. A trap the
# parent catches, and the default, are each the program's default: rc
# 130. Not ignored on entry, sh's and ash's traps take.
set -u
IMAGES=${SG_IMAGES:-src/c4bb/images}
D64=${SG_D64:-.c4pc/disk64}
W=.c4pc/sigign
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  sigign (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
cat > $W/src/t.sh << 'EOF'
S=/usr/busybox/mmu/bin/sleep
echo "-- ignored, through spawn"
trap '' INT
$S 2 & p=$!
kill -INT $p
wait $p; echo "sleep rc $?"
echo "-- ignored, through sh then exec"
/bin/sh -c "exec $S 2" & p=$!
kill -INT $p
wait $p; echo "exec rc $?"
echo "-- ignored, through a subshell"
( $S 2 ) & p=$!
kill -INT $p
wait $p; echo "subshell rc $?"
echo "-- ash: ignored on entry, its trap does not take"
[ -n "${NOASH:-}" ] || ash -c 'trap "echo caught" INT; /bin/sh -c "kill -INT \$PPID"; echo ash done'
echo "-- sh: ignored on entry, its trap does not take, but is listed"
/bin/sh -c 'trap "echo caught" INT; trap; kill -INT $$; echo sh done'
echo "-- caught here, the default in the program"
trap 'echo parent caught' INT
$S 5 & p=$!
kill -INT $p
wait $p; echo "caught sleep rc $?"
echo "-- the default"
trap - INT
$S 5 & p=$!
kill -INT $p
wait $p; echo "default sleep rc $?"
echo "-- not ignored on entry: the trap takes"
/bin/sh -c 'trap "echo caught" INT; kill -INT $$; echo sh done'
[ -n "${NOASH:-}" ] || ash -c 'trap "echo ash caught" INT; /bin/sh -c "kill -INT \$PPID"; echo ash done'
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
printf '%s\n' 'mount hd0 /mnt/a' 'echo "== t"' '/bin/sh /mnt/a/t.sh < /dev/null 2>&1' 'echo "== end"' 'exit' > $W/in--mmu.txt
printf '%s\n' 'mount hd0 /mnt/a' 'echo "== t"' 'NOASH=1 /bin/sh /mnt/a/t.sh < /dev/null 2>&1' 'echo "== end"' 'exit' > $W/in.txt
printf '%s\n' "-- ignored, through spawn" "sleep rc 0" "-- ignored, through sh then exec" "exec rc 0" \
  "-- ignored, through a subshell" "subshell rc 0" "-- ash: ignored on entry, its trap does not take" "ash done" \
  "-- sh: ignored on entry, its trap does not take, but is listed" "trap -- 'echo caught' INT" "sh done" \
  "-- caught here, the default in the program" "caught sleep rc 130" "-- the default" "default sleep rc 130" \
  "-- not ignored on entry: the trap takes" "caught" "sh done" "ash caught" "ash done" > $W/want--mmu.txt
# no MMU: no ash
sed -e '8d' -e '19,20d' $W/want--mmu.txt > $W/want.txt

run () {   # run BITS MMU: the session, then its lines against what they must be
  local bits=$1 mmu=$2 o=$W/out$1$2.txt g=$W/got$1$2.txt n how in=$W/in$2.txt want=$W/want$2.txt
  how=$([ -n "$mmu" ] && echo "with the MMU" || echo "no MMU")
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host $mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $in 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w $mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $in 2>&1 | tr -d '\r' > $o
  fi
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' > $g
  n=$(wc -l < $want)
  if cmp -s $want $g; then
    echo "  ok    ($bits-bit, $how) SIG_IGN kept across spawn, exec and subshells; on entry not trapped, $n lines"
  else
    echo "  FAIL  ($bits-bit, $how) SIG_IGN: not the lines wanted (<: wanted, >: C4IX)"
    diff $want $g | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   a signal ignored, across spawn, exec and fork"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32 ""; run 32 --mmu; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64 ""; run 64 --mmu; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
