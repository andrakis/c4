#!/bin/bash
# test-c4pc-forkmem.sh -- fork on a machine with more memory than a 64-bit
# C4IX's user window leaves room for (plan-bigva; make test-c4pc-forkmem;
# docs/c4pc.md "768 MB at 64 bits, for now"). Busybox ash's $(...) forks:
#   - 64-bit, -m 1024: c4pc says it lays the machine out in 768 MB, C4IX
#     has 768 MB and its user window, and ash forks
#   - 64-bit, -m 1024 --all-memory: all 1024 MB, user addresses physical,
#     and fork refused (ENOSYS), as before the layout
#   - 64-bit, -m 768: no message, the window, ash forks
#   - 32-bit, -m 1024: no message (its window fits under 2 GB), ash forks
# Needs c4pc-host64w, c4ix.c4r and .c4pc/disk64 (make .c4pc/disk64.tar), and
# c4pc-host with the images' 32-bit disk and kernel.
set -u
cd "$(dirname "$0")/../../.."
I=${C4PC_IMAGES:-src/c4bb/images}
W=.c4pc/forkmem; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r .c4pc/disk64 c4pc-host $I/disk $I/c4ix32.c4r; do
  [ -e $f ] || { echo "test-c4pc-forkmem: $f is not built (make .c4pc/disk64.tar c4pc-host c4bb-images)"; exit 1; }
done
printf 'wait 3\nash -c "echo forked-\\$(echo yes)"\nexit\n' > $W/in.txt
run () {   # NAME HOST ARGS...: the boot's lines that matter, in $W/NAME.txt
  local n=$1; shift
  timeout 300 "$@" < $W/in.txt > $W/$n.txt 2>&1
  tr -d '\r' < $W/$n.txt > $W/$n.t && mv $W/$n.t $W/$n.txt
}
has () { grep -qaF -- "$2" $W/$1.txt; }
run m1024 ./c4pc-host64w --mmu -m 1024 -d .c4pc/disk64 c4ix.c4r
run all ./c4pc-host64w --mmu -m 1024 --all-memory -d .c4pc/disk64 c4ix.c4r
run m768 ./c4pc-host64w --mmu -m 768 -d .c4pc/disk64 c4ix.c4r
run k32 ./c4pc-host --mmu -m 1024 -d $I/disk $I/c4ix32.c4r
MSG="uses 768 MB of this machine's 1024 MB"
has m1024 "$MSG" && ok "64-bit, -m 1024: c4pc says it uses 768 MB" || bad "64-bit, -m 1024: no word of the 768 MB layout"
has m1024 "c4ix: 768 MB of memory" && ok "... and C4IX has 768 MB" || bad "64-bit, -m 1024: C4IX's memory ($(grep -a "MB of memory" $W/m1024.txt))"
has m1024 "mmu: user addresses are 256 MB from 0x30000000" && ok "... with its 256 MB user window" || bad "64-bit, -m 1024: no window ($(grep -a "^mmu: user\|^mmu: memory" $W/m1024.txt))"
has m1024 "forked-yes" && ! has m1024 "can't fork" && ok "... and ash forks" || bad "64-bit, -m 1024: ash's fork ($(grep -a "fork" $W/m1024.txt | head -2))"
has all "c4ix: 1024 MB of memory" && ! has all "$MSG" && ok "--all-memory: all 1024 MB, no layout message" || bad "--all-memory: $(grep -a "MB of memory\|uses 768" $W/all.txt)"
has all "user addresses are physical" && has all "can't fork: Function not implemented" && ok "... user addresses physical, fork refused, as before" || bad "--all-memory: $(grep -a "^mmu: \|fork" $W/all.txt | head -3)"
! has m768 "uses 768 MB" && has m768 "c4ix: 768 MB of memory" && has m768 "forked-yes" && ok "64-bit, -m 768: no message, 768 MB, ash forks" || bad "64-bit, -m 768: $(grep -a "uses 768\|MB of memory\|fork" $W/m768.txt | head -3)"
! has k32 "uses 768 MB" && has k32 "c4ix: 1024 MB of memory" && has k32 "forked-yes" && ok "32-bit, -m 1024: unchanged, 1024 MB, ash forks" || bad "32-bit, -m 1024: $(grep -a "uses 768\|MB of memory\|fork" $W/k32.txt | head -3)"
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/*.txt && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $W/*.txt | head -3; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4pc-forkmem: passed" || echo "test-c4pc-forkmem: FAILED (logs in $W)"
exit $fail
