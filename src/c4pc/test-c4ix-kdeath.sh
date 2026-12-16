#!/bin/bash
# test-c4ix-kdeath.sh -- the machine ends when the kernel task has died
# (docs/c4ix-design.md, "When the kernel task dies"), at 32 bits (c4pc-host,
# this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64). Run by
# test-c4pc.sh, or alone (make test-c4ix-kdeath).
#
# wildk (src/c4ix/tests/wildk.c) writes over the kernel task's record, as any
# program may where there is no MMU: the kernel task dies on an illegal opcode
# as it wakes to shut the machine down. The machine then says so and halts,
# both when the last program ends and on one SIGTERM, c4pc-host's power button.
# (2026-12-13: it spun, its power button of no use, for 3 hours, holding
# test-c4pc-hostnet's ports.) And `kill 1` ends nothing: the kernel's tasks
# take no signals, and the machine shuts down clean.
set -u
IMAGES=${KDEATH_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/kdeath
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null; then
  echo "  skip  the kernel task's death (no e2fsprogs)"
  exit 0
fi
rm -rf $W; mkdir -p $W

run () {
  local bits=$1 cc host disk kern
  if [ $bits = 32 ]; then cc=./c4sc-host32 host=./c4pc-host disk=$IMAGES/disk kern=$IMAGES/c4ix32.c4r
  else cc=./c4sc-host host=./c4pc-host64w disk=$D64 kern=$D64/c4ix.c4r; fi
  mkdir -p $W/src$bits
  $cc compile -O -I src/c4ix src/c4ix/tests/wildk.c $W/src$bits/wildk.c4r > $W/cc$bits.log 2>&1
  [ -s $W/src$bits/wildk.c4r ] || { bad "$bits bits: wildk.c did not compile ($W/cc$bits.log)"; return; }
  chmod 755 $W/src$bits/wildk.c4r
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $W/disk$bits.img 4M
  local m="$host -m 64 -d $disk --disk $W/disk$bits.img $kern" o st pid n

  # the last program ends
  o=$W/end$bits.txt
  printf '%s\n' 'mount hd0 /mnt/a' '/mnt/a/wildk.c4r' 'echo == on' 'exit' > $W/end.in
  timeout -k 5 120 $m < $W/end.in > $o 2>&1; st=$?
  grep -qa "the kernel task's record written over" $o && grep -qa '^== on' $o &&
    ok "$bits bits: the kernel task written over, the shell went on" || bad "$bits bits: wildk did not find the kernel task ($o)"
  grep -qa 'task 1 hit illegal opcode 77777' $o && grep -qa 'in the kernel, before pc 0x' $o && grep -qa 'panic: the kernel task has died' $o && [ $st = 255 ] &&
    ok "$bits bits: the last program's end: the kernel task dies, and the machine halts" ||
    bad "$bits bits: the last program's end: status $st, not a panic's 255 ($o)"

  # one press of the power button, the shell waiting for a FIFO's writer
  o=$W/term$bits.txt
  printf '%s\n' 'mount hd0 /mnt/a' '/mnt/a/wildk.c4r' 'mkfifo /tmp/f' 'echo == on' 'cat /tmp/f' > $W/term.in
  $m < $W/term.in > $o 2>&1 &
  pid=$!
  n=0; while [ $n -lt 600 ] && ! grep -qa '^== on' $o; do sleep 0.2; n=$((n + 1)); done
  sleep 1
  kill -TERM $pid
  n=0; while [ $n -lt 150 ] && kill -0 $pid 2> /dev/null; do sleep 0.2; n=$((n + 1)); done
  if kill -0 $pid 2> /dev/null; then
    kill -KILL $pid; wait $pid 2> /dev/null
    bad "$bits bits: one SIGTERM: still running 30 s later ($o)"
  else
    wait $pid; st=$?
    grep -qa 'the power button: shutting down' $o && grep -qa 'panic: the kernel task has died' $o && [ $st = 255 ] &&
      ok "$bits bits: one SIGTERM: the machine halts" || bad "$bits bits: one SIGTERM: status $st, not a panic's 255 ($o)"
  fi

  # signals to the kernel's tasks
  o=$W/kill$bits.txt
  printf '%s\n' 'kill 1' 'kill -9 1' 'kill -9 0' 'echo == on' 'exit' > $W/kill.in
  timeout -k 5 120 $m < $W/kill.in > $o 2>&1; st=$?
  grep -qa '^== on' $o && grep -qa 'shutdown complete, 0 tasks remain' $o && ! grep -qa 'panic' $o && [ $st = 0 ] &&
    ok "$bits bits: kill 1 ends nothing, and the machine shuts down clean" || bad "$bits bits: kill 1: status $st ($o)"
}

run 32
if [ -f $D64/c4ix.c4r ] && [ -x ./c4pc-host64w ]; then run 64; else echo "  skip  64 bits ($D64 or c4pc-host64w not built)"; fi
exit $fail
