#!/bin/bash
# test-c4ix-procpid.sh -- /proc/N (docs/c4ix-files.md, plan-basics F8), at 32
# bits (c4pc-host, this tree's images) and at 64 (c4pc-host64w,
# .c4pc/disk64). Run by test-c4pc.sh, or alone (make test-c4ix-procpid).
#
# ls /proc lists the processes by number; /proc/self is the caller (Busybox's
# readlink); Busybox's ps shows the shell; a spin started in the background
# is found by pgrep and pidof, and pkill ends it; /proc/self/fd lists 0, 1
# and 2; /proc/N/status names the shell. /proc/cpuinfo's and status's lines
# have tabs after their names, as Linux's do, and no backspace (c4lc's \t).
set -u
IMAGES=${PROC_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/procpid
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
section () { awk -v t="== $2" -v e="== $3" '$0 == e { exit } p && !/^c4ix@[^ ]*\$ ?$/ { print } $0 == t { p = 1 }' "$1"; }

run () {
  local bits=$1 o=$W/out$1.txt
  printf '%s\n' 'echo == ls' 'ls /proc' 'echo == self' 'busybox readlink /proc/self' 'echo == ps' 'busybox ps' \
    'spin 100000 > /dev/null &' 'echo == pgrep' 'busybox pgrep spin' 'echo == pidof' 'busybox pidof spin' \
    'busybox pkill spin' 'wait' 'echo == after' 'busybox pgrep spin || echo no-spin-left' \
    'echo == fd' 'ls /proc/self/fd' 'echo == status' 'busybox grep Name /proc/self/status' 'echo == cpuinfo' 'cat /proc/cpuinfo' 'echo == end' 'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  b="($bits-bit)"
  section $o ls self | grep -qE '^[0-9]+/$' && section $o ls self | grep -qx 'self@' && ok "$b ls /proc: the processes, and self" || bad "$b ls /proc: $(section $o ls self | tr '\n' ' ')"
  section $o self ps | grep -qE '^[0-9]+$' && ok "$b /proc/self: a number ($(section $o self ps))" || bad "$b /proc/self: $(section $o self ps)"
  section $o ps pgrep | grep -qE '^ *PID ' && section $o ps pgrep | grep -qE ' (c4ix-)?sh' && ok "$b Busybox's ps: the heading, and the shell" || bad "$b ps: $(section $o ps pgrep | head -4 | tr '\n' '|')"
  pg=$(section $o pgrep pidof | grep -E '^[0-9]+$' | head -1); pd=$(section $o pidof after | grep -E '^[0-9]+' | head -1)
  [ -n "$pg" ] && [ "$pg" = "$pd" ] && grep -qx no-spin-left $o && ok "$b pgrep and pidof find spin ($pg), pkill ends it" || bad "$b pgrep $pg, pidof $pd, after: $(section $o after fd | tr '\n' ' ')"
  [ "$(section $o fd status | tr '\n' ' ')" = "0@ 1@ 2@ " ] && ok "$b /proc/self/fd: 0, 1 and 2, links" || bad "$b /proc/self/fd: $(section $o fd status | tr '\n' ' ')"
  section $o status cpuinfo | grep -qE '^Name:[[:space:]]+(c4ix-)?(grep|busybox)' && ok "$b /proc/self/status: its name" || bad "$b status: $(section $o status cpuinfo)"
  section $o status cpuinfo | grep -q $'^Name:\t[^\t]' && section $o cpuinfo end | grep -qx $'processor\t: 0' \
    && section $o cpuinfo end | grep -q $'^model name\t: c4m' && section $o cpuinfo end | grep -q $'^flags\t\t:' \
    && ! section $o status end | grep -q $'\b' && ok "$b cpuinfo and status: tabs after the names, no backspace" \
    || bad "$b cpuinfo: $(section $o cpuinfo end | head -5 | cat -A | tr '\n' '|')"
}

rm -rf $W && mkdir -p $W
echo "  ---   /proc/N"
if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  skip  32-bit"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  skip  64-bit"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
