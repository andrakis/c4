#!/bin/bash
# test-c4ix-forkrun.sh -- fork() when the heap has no run of memory for a copy
# of the program's code or stack (docs/c4ix-mmu.md, "fork"), at 32 bits
# (c4pc-host, this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64). Run
# by test-c4pc.sh, or alone (make test-c4ix-forkrun).
#
# forkrun (src/c4ix/libc/tests/forkrun.c) says what it does. A machine whose
# memory another program fills: its pages go out, and the children run. One
# whose memory is in pieces between files in /tmp: fork fails, ENOMEM, with
# nothing leaked and the parent going on; and there Busybox's hush, which
# forks for a ( ), runs it or says it cannot, and goes on. Until 2026-12-17 the
# children were made in both, their code a frame a page, and were killed at
# the first instruction across a page's end.
#
# FORKRUN_K32, FORKRUN_K64: another kernel than the images' own; FORKRUN_W:
# the work folder.
set -u
IMAGES=${FORKRUN_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=${FORKRUN_W:-.c4pc/forkrun}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
echo "  ---   fork with no run of memory for the code"
if ! command -v mke2fs > /dev/null; then echo "  skip  fork with no run of memory (no e2fsprogs)"; exit 0; fi
rm -rf "${W:?}"; mkdir -p $W
# what followed the line "== NAME" in a log, to the next "== "
part () { awk -v t="== $2" '/^== / { p = 0 } p && !/^c4ix@[^ ]*\$ ?$/ { print } $0 == t { p = 1 }' "$1"; }

run () {
  local bits=$1 cc ln host disk kern libc o=$W/out$1.txt l n p
  if [ $bits = 32 ]; then
    cc="./c4sc-host32 -c 400000" ln=./c4rlink32 libc=$IMAGES/build/lib/libc.c4s
    host="./c4pc-host --mmu" disk=$IMAGES/disk kern=${FORKRUN_K32:-$IMAGES/c4ix32.c4r}
  else
    cc=./c4sc-host ln=./c4rlink libc=.c4pc/d64/lib/libc.c4s
    host="./c4pc-host64w --mmu" disk=$D64 kern=${FORKRUN_K64:-$D64/c4ix.c4r}
  fi
  mkdir -p $W/src$bits
  $cc compile -O -conforming -fno-builtin -c -I src/c4ix/libc/include src/c4ix/libc/tests/forkrun.c $W/forkrun$bits.c4o > $W/cc$bits.log 2>&1 &&
    $ln $W/forkrun$bits.c4o -l $libc -o $W/src$bits/forkrun >> $W/cc$bits.log 2>&1
  [ -s $W/src$bits/forkrun ] || { bad "$bits bits: forkrun.c did not build ($W/cc$bits.log)"; return; }
  chmod 755 $W/src$bits/forkrun
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $W/disk$bits.img 4M
  printf '%s\n' 'wait 4' 'mount hd0 /mnt/a' \
    'echo == evict' '/mnt/a/forkrun evict' 'echo == nofit' '/mnt/a/forkrun nofit' \
    'echo == hush' "busybox-mmu hush -c '/mnt/a/forkrun fill; (echo sub); echo hush goes on'" \
    'echo == sh' 'echo a | cat' 'echo sh goes on' '/mnt/a/forkrun clear' \
    'echo == after' "busybox-mmu hush -c '(echo sub); echo hush goes on'" 'echo == end' 'exit' > $W/in$bits.txt
  timeout -k 5 600 $host -s -m 64 -d $disk --disk $W/disk$bits.img $kern < $W/in$bits.txt 2>&1 | tr -d '\r' > $o
  grep -qx "== end" $o || bad "$bits bits: the session did not come to its end"
  for p in evict nofit; do
    n=0
    while read -r l; do
      case $l in "ok "*) ok "$bits bits: ${l#ok }"; n=$((n + 1)) ;; "BAD "*) bad "$bits bits: ${l#BAD }" ;; esac
    done < <(part $o $p)
    [ $n = $([ $p = evict ] && echo 3 || echo 7) ] || bad "$bits bits: forkrun $p passed $n checks: $(part $o $p | tail -2 | tr '\n' '|')"
  done
  # (whether there is a run for hush's code depends on what else has just ended)
  l=$(part $o hush | grep -x "sub\|hush: fork: .*")
  [ -n "$l" ] && part $o hush | grep -qx "hush goes on" && ! part $o hush | grep -q "killed" && ok "$bits bits: hush there: $l, and it goes on" ||
    bad "$bits bits: hush there: $(part $o hush | head -4 | tr '\n' '|')"
  part $o sh | grep -qx "sh goes on" && ok "$bits bits: the shell goes on" || bad "$bits bits: the shell: $(part $o sh | head -3 | tr '\n' '|')"
  [ "$(part $o after | tr '\n' '|')" = "sub|hush goes on|" ] && ok "$bits bits: the files gone, hush's ( ) runs" || bad "$bits bits: hush afterwards: $(part $o after | head -3 | tr '\n' '|')"
  grep -a "page fault" $o | head -2
}

run 32
if [ -f $D64/c4ix.c4r ] && [ -x ./c4pc-host64w ]; then run 64; else echo "  skip  64 bits ($D64 or c4pc-host64w not built)"; fi
[ $fail = 0 ] && rm -f "${W:?}/disk32.img" "${W:?}/disk64.img" || echo "  (the sessions: $W/out32.txt, $W/out64.txt)"
exit $fail
