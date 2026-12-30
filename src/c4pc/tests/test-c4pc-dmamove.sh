#!/bin/bash
# test-c4pc-dmamove.sh -- a device's access to a page C4IX is moving
# (make test-c4pc-dmamove; a few minutes).
#
# C4IX moves a task's page (src/c4ix/mmu.c mmu_move, as mmu_compact does
# when a task exits) by taking it out of the task's space while it copies,
# with the kernel lock held. A CPU's access that finds it gone faults, waits
# for the lock, finds the page back, and runs again. A device's -- the
# display reading a blit's pixels for a task on another CPU, as persist
# exited -- was not run again: splash was killed, "a device's read of ...
# (task c4ix-splash.c4r, not mapped)" (gate g31, once in 69 runs). Here
# c4pc-host --dma-transit N refuses every Nth device check that would have
# passed, its page "not mapped", which is what the device finds while the
# page moves; and the page is in the task's space when C4IX looks, as it is
# once the move is done. The desktop's boot, 32 and 64 bits, on one CPU and
# on four on threads: nobody is killed, splash ends and the desktop runs.
# And with N 1 every try is refused: C4IX's tries run out, and the task is
# killed as before -- an address the device can never use is not run again
# for ever.
set -u
W=.c4pc
mkdir -p $W/dmamove
T=$W/dmamove
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
printf '30000 quit\n' > $T/events.txt

# boot TAG HOST N CPUFLAGS -- KERNEL ARGS...: the desktop for 30 s of the
# machine's time, every Nth device check refused
boot () {
  local t=$1 host=$2 n=$3 cpus=$4; shift 4
  timeout -k 10 400 ./$host -s --mmu -m 256 $cpus --gui 1024x768 --events $T/events.txt --dma-transit $n \
    "$@" --desktop --no-top > $T/$t.out 2> $T/$t.err < /dev/null
  echo $?
}
refused () { sed -n 's/^c4pc: --dma-transit [0-9]*: \([0-9]*\) device checks refused.*/\1/p' $T/$1.err; }

# survive TAG HOST CPUFLAGS -- KERNEL ARGS...
survive () {
  local t=$1 host=$2 cpus=$3 st r; shift 3
  st=$(boot $t $host 5 "$cpus" "$@")
  r=$(refused $t)
  if [ "$st" = 0 ] && [ "${r:-0}" -gt 0 ] && grep -qa "c4ix-splash.c4r) exited 0" $T/$t.out &&
     grep -qa "desktop: running" $T/$t.out && ! grep -qa "; killed" $T/$t.out; then
    ok "$t: ${r} device checks refused as if their pages moved; nobody killed, splash ends, the desktop runs"
  else
    bad "$t: status $st, ${r:-no} checks refused ($T/$t.out)"
    grep -a "killed\|refused" $T/$t.out | head -5 | sed 's/^/        /'
  fi
}

echo "  ---   a device's access to a page on its way, run again"
survive desk32 c4pc-host "" $W/kernel/c4ix32.c4r --tar $W/disk.tar
survive par32 c4pc-host "--cpus 4 --parallel" $W/kernel/c4ix32.c4r --tar $W/disk.tar
if [ -x ./c4pc-host64w ] && [ -f $W/disk64/c4ix.c4r ]; then
  survive desk64 c4pc-host64w "" -d $W/disk64 $W/disk64/c4ix.c4r
  survive par64 c4pc-host64w "--cpus 4 --parallel" -d $W/disk64 $W/disk64/c4ix.c4r
else bad "no c4pc-host64w or .c4pc/disk64 (make c4pc64-test-deps)"; fi

echo "  ---   ... but not for ever"
st=$(boot stuck32 c4pc-host 1 "" $W/kernel/c4ix32.c4r --tar $W/disk.tar)
if [ "$st" = 0 ] && grep -qa "times running, though its space has it" $T/stuck32.out &&
   grep -qa "page fault: a device's .*not mapped.*; killed" $T/stuck32.out; then
  ok "every check refused: C4IX's tries run out, and the task is killed: $(grep -a -m1 'times running' $T/stuck32.out | sed 's/^c4ix: //')"
else
  bad "every check refused: status $st, no end to the tries ($T/stuck32.out)"
fi
[ $fail = 0 ] && rm -rf $T
exit $fail
