#!/bin/bash
# test-c4ix-space.sh -- a space per process, to its end (plan-procspace P5,
# P6; make test-c4ix-space): on the 64-bit C4IX (c4pc-host64w, three levels
# of tables), mmaptest space (src/c4ix/libc/tests/mmaptest.c) keeps maps,
# each's first and last page written and read back:
#   - a 64-bit program: four of 1536 MB, 6 GB of addresses in a 64 MB
#     machine (a map has no memory until it is touched): the first two below
#     4 GB, where a device register reaches (a space hands those out first,
#     plan-procspace P6), past 2 GB, where two levels of tables never
#     reached; the last past 4 GB, once those are full
#   - a 32-bit program (the 32-bit system's mmaptest, its libraries at
#     /lib32: plan-compat32): 512 MB at a time until one is refused, ENOMEM,
#     none of them past 2 GB, a 32-bit program's end (its ints)
#   - a 64-bit program after it, as before: the 32-bit one's end was its own
# and mmaptest room, /proc/meminfo's space and spacerun (the addresses left
# in the reading process's space, and their longest run): what a map of
# 256 MB takes from them and gives back, in a 64-bit program, a 32-bit one
# beside it, and a program of the 32-bit system at 512 MB, whose space is
# the window less the zone, 384 MB (perl's cc sizes c4sc's -C by it)
# Needs c4pc-host64w, c4pc-host, c4ix.c4r, .c4pc/disk64 (make
# .c4pc/disk64.tar) and the images' 32-bit disk and kernel (make c4bb-images).
set -u
cd "$(dirname "$0")/../../.."
I=${C4PC_IMAGES:-src/c4bb/images}
W=.c4pc/space
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4pc-host c4ix.c4r .c4pc/disk64/c4ix-mmaptest.c4r $I/disk/c4ix-mmaptest.c4r $I/disk/c4ix-libc.c4s $I/c4ix32.c4r; do
  [ -e $f ] || { echo "test-c4ix-space: $f is not built (make .c4pc/disk64.tar c4bb-images)"; exit 1; }
done
rm -rf $W; mkdir -p $W
cp -rs "$(realpath .c4pc/disk64)" $W/disk
mkdir -p $W/disk/lib32
for l in $I/disk/c4ix-*.c4s; do n=$(basename "$l"); cp "$l" $W/disk/lib32/${n#c4ix-}; done
cp $I/disk/c4ix-mmaptest.c4r $W/disk/mm32.c4r
printf '%s\n' 'wait 4' '/c4ix-mmaptest.c4r space 1536 4' 'echo s64 $?' '/mm32.c4r space 512 8' 'echo s32 $?' \
  '/c4ix-mmaptest.c4r space 1536 2' 'echo again $?' '/c4ix-mmaptest.c4r room 256' 'echo r64 $?' \
  '/mm32.c4r room 256' 'echo r32 $?' 'exit' > $W/in.txt
timeout 600 ./c4pc-host64w --as-libjs -s --mmu -m 64 -c 40000000000 -d $W/disk c4ix.c4r < $W/in.txt > $W/out.txt 2> $W/err.txt
tr -d '\r' < $W/out.txt > $W/o.t && mv $W/o.t $W/out.txt
# (the 32-bit system at 512 MB: a 512 MB window, its zone 128 MB)
printf '%s\n' 'wait 3' '/c4ix-mmaptest.c4r room 64' 'echo k32 $?' 'exit' > $W/in32.txt
timeout 600 ./c4pc-host --mmu -m 512 -d $I/disk $I/c4ix32.c4r < $W/in32.txt > $W/out32.txt 2>&1
tr -d '\r' < $W/out32.txt > $W/o.t && mv $W/o.t $W/out32.txt
L=$W/out.txt
has () { grep -qaF -- "$1" $L; }
has "mmu: three levels of tables, a space to 512 GB" && ok "the boot says three levels, a space to 512 GB" || bad "three levels ($(grep -a '^mmu:' $L | tr '\n' ' '))"
has "mmu: 32-bit programs run beside 64-bit ones" && ok "... and 32-bit programs beside" || bad "no 32-bit programs"
# the 64-bit program's four maps, the first session's lines
# (each program's lines: those after the status line before it, to its own)
s64=$(awk '/^s64 /{print; exit} /space: /{print}' $L)
[ "$(printf '%s\n' "$s64" | grep -c 'its ends kept: yes')" = 4 ] && printf '%s\n' "$s64" | grep -qF "space: map 0 of 1536 MB, its ends kept: yes, past 2 GB" &&
  printf '%s\n' "$s64" | grep -qF "space: map 1 of 1536 MB, its ends kept: yes, past 2 GB" &&
  printf '%s\n' "$s64" | grep -qF "space: 4 maps of 1536 MB; the highest ends past 4 GB" && printf '%s\n' "$s64" | grep -qF "s64 0" &&
  ok "a 64-bit program: four maps of 1536 MB, their ends kept: two past 2 GB and below 4 GB, then past 4 GB" || bad "64-bit: $(printf '%s\n' "$s64" | grep 'space:' | tr '\n' ' ')"
s32=$(awk 'f && /space: /{print} f && /^s32 /{print; exit} /^s64 /{f = 1}' $L)
n32=$(printf '%s\n' "$s32" | grep -c 'its ends kept: yes')
[ "$n32" -ge 1 ] && ! printf '%s\n' "$s32" | grep -q 'past 2 GB' && printf '%s\n' "$s32" | grep -qE "space: map $n32 of 512 MB: ENOMEM" && printf '%s\n' "$s32" | grep -qF "s32 0" &&
  ok "a 32-bit program: $n32 maps of 512 MB, then ENOMEM, none past 2 GB" || bad "32-bit: $(printf '%s\n' "$s32" | grep 'space:' | tr '\n' ' ')"
sa=$(awk 'f && /space: /{print} f && /^again /{print; exit} /^s32 /{f = 1}' $L)
printf '%s\n' "$sa" | grep -qF "space: 2 maps of 1536 MB; the highest ends past 2 GB" && ok "a 64-bit program after it: past 2 GB, below 4 GB, as before" || bad "64-bit after: $(printf '%s\n' "$sa" | grep 'space:' | tr '\n' ' ')"
room () {   # NAME LINES LO HI: space from LO to HI KB, the three checks yes
  local n=$1 r=$2 sp
  sp=$(printf '%s\n' "$r" | sed -n 's/^room: space \([0-9]*\) KB.*/\1/p' | head -1)
  [ -n "$sp" ] && [ "$sp" -ge $3 ] && [ "$sp" -le $4 ] && [ "$(printf '%s\n' "$r" | grep -c ': yes$')" = 3 ] && printf '%s\n' "$r" | grep -qE "^$n 0" &&
    ok "$5: space $sp KB; a map of $6 MB takes it and gives it back, the run within it" || bad "$5 room: $(printf '%s\n' "$r" | tr '\n' ' ')"
}
# (64-bit: a window to 512 GB less its zone of 1 GB, at most; 32-bit
# beside it: 2 GB less the zone, a quarter of what is below 2 GB)
room r64 "$(awk 'f && /^room: /{print} f && /^r64 /{print; exit} /^again /{f = 1}' $L)" 400000000 536870912 "a 64-bit program" 256
room r32 "$(awk 'f && /^room: /{print} f && /^r32 /{print; exit} /^r64 /{f = 1}' $L)" 1048576 2097152 "a 32-bit program beside it" 256
room k32 "$(awk '/^room: /{print} /^k32 /{print; exit}' $W/out32.txt)" 300000 393216 "the 32-bit system at 512 MB" 64
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L $W/out32.txt && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L $W/out32.txt | head -3; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4ix-space: passed" || echo "test-c4ix-space: FAILED (logs in $W)"
exit $fail
