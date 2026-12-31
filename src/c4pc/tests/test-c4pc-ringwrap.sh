#!/bin/bash
# test-c4pc-ringwrap.sh -- the display's command ring past 2^31 words (64-bit
# C4IX) and 2^32 (32-bit), in c4pc-host64w and c4pc-host (make
# test-c4pc-ringwrap). src/c4ix/tests/ringwrap.c starts the ring's counts a
# few rings short of the boundary and draws past it; the display must have
# read every word, and show the green it ended on. Before c4pc-dispwatch the
# host read and wrote the counts as 32 bits: the 64-bit guest was given a
# negative tail and drew nothing again, as the control on Cyron did after a
# day of its desktop (vm0-frozen-1229, -1231).
set -u
D64=${RW_D64:-.c4pc/disk64}
IMAGES=${RW_IMAGES:-src/c4bb/images}
W=.c4pc/ringwrap
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in ./c4pc-host64w ./c4pc-host ./c4sc-host ./c4rlink ./c4sc-host32 ./c4rlink32 $D64/c4ix.c4r $D64/c4ix-libc4ix.c4s $IMAGES/c4ix32.c4r $IMAGES/disk/c4ix-libc4ix.c4s; do
  [ -e $f ] || { [ "${C4_NO_SKIP:-0}" = 1 ] && { bad "no $f"; exit 1; }; echo "  skip  the display's ring past 2^31 words (no $f)"; exit 0; }
done
command -v mke2fs > /dev/null || { [ "${C4_NO_SKIP:-0}" = 1 ] && { bad "no mke2fs"; exit 1; }; echo "  skip  the display's ring past 2^31 words (no mke2fs)"; exit 0; }
rm -rf $W && mkdir -p $W/src
echo "  ---   the display's command ring past 2^31 words (64 bits) and 2^32 (32 bits)"
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include -I libjs/guest src/c4ix/tests/ringwrap.c $W/r64.c4o > $W/cc.log 2>&1 &&
./c4rlink $W/r64.c4o -l $D64/c4ix-libc4ix.c4s -o $W/src/ringwrap64.c4r > /dev/null 2>> $W/cc.log || { bad "ringwrap did not build at 64 bits ($W/cc.log)"; tail -3 $W/cc.log; exit 1; }
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include -I libjs/guest src/c4ix/tests/ringwrap.c $W/r32.c4o >> $W/cc.log 2>&1 &&
./c4rlink32 $W/r32.c4o -l $IMAGES/disk/c4ix-libc4ix.c4s -o $W/src/ringwrap32.c4r > /dev/null 2>> $W/cc.log || { bad "ringwrap did not build at 32 bits ($W/cc.log)"; tail -3 $W/cc.log; exit 1; }
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/dispprobe.c $W/d64.c4o >> $W/cc.log 2>&1 &&
./c4rlink $W/d64.c4o -l $D64/c4ix-libc4ix.c4s -o $W/src/dispprobe.c4r > /dev/null 2>> $W/cc.log || { bad "dispprobe did not build ($W/cc.log)"; tail -3 $W/cc.log; exit 1; }
chmod 755 $W/src/*.c4r
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M || { bad "mke2fs"; exit 1; }
green () {   # the shot's middle pixel, as R G B
  python3 - "$1" <<'PY'
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()
w, h, bd, ct = struct.unpack('>IIBB', d[16:26])
p, idat = 8, b''
while p < len(d):
    n = struct.unpack('>I', d[p:p+4])[0]; t = d[p+4:p+8]
    if t == b'IDAT': idat += d[p+8:p+8+n]
    p += 12 + n
raw = zlib.decompress(idat); bpp = 4 if ct == 6 else 3; st = w * bpp + 1
rows, prev = [], bytearray(w * bpp)
for y in range(h):
    f = raw[y*st]; line = bytearray(raw[y*st+1:(y+1)*st])
    for i in range(len(line)):
        a = line[i-bpp] if i >= bpp else 0; b = prev[i]; c = prev[i-bpp] if i >= bpp else 0
        if f == 1: line[i] = (line[i] + a) & 255
        elif f == 2: line[i] = (line[i] + b) & 255
        elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
        elif f == 4:
            pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
            line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    rows.append(line); prev = line
m = rows[h // 2][(w // 2) * bpp:(w // 2) * bpp + 3]
print(m[0], m[1], m[2])
PY
}
run () {   # run BITS KERNEL HOST OPTIONS...: the session, the kernel last
  local b=$1 k=$2 o=$W/out$1.txt px; shift 2
  { echo 'mount hd0 /mnt/a'; echo "/mnt/a/ringwrap$b.c4r"
    [ $b = 64 ] && { echo /mnt/a/dispprobe.c4r; echo 'cat /proc/kmsg'; }
    echo 'echo == end'; echo exit; } > $W/in$b.txt
  timeout 600 "$@" --gui 320x200 --shot $W/shot$b.png --disk $W/disk.img $k < $W/in$b.txt 2>&1 | tr -d '\r' > $o
  grep -qx "== end" $o || { bad "$b bits: the session did not come to its end"; tail -3 $o; return; }
  grep -q "^ringwrap: .*the counts from" $o || { bad "$b bits: ringwrap did not run"; grep ringwrap $o | head -3; return; }
  grep -q "^ringwrap: done" $o && ok "$b bits: the display read every word, $(sed -n 's/^ringwrap: written to .*: \([0-9-]*\) words past the start/\1/p' $o) past a count $(sed -n 's/^ringwrap: .*the counts from \([0-9-]*\)/\1/p' $o)" ||
    bad "$b bits: $(grep -m1 '^ringwrap: written' $o)"
  px=$([ -f $W/shot$b.png ] && green $W/shot$b.png)
  [ "$px" = "0 255 0" ] && ok "$b bits: the display shows the green it ended on" || bad "$b bits: the display's middle is '$px', not green"
  [ $b = 64 ] || return
  # the hand-over, seen from outside (DISP_INFO, DISP_NOTE, DISP_RECLAIM), and on the kernel's log
  grep -qx "dispprobe: ok" $o && ok "the display's holder, who gave way, a refused and a granted take-back, as dispprobe expects" || { bad "dispprobe"; grep "^dispprobe" $o | head -5; }
  grep -q "display: dispprobe.* (task [0-9]*) stands aside: holder [0-9]*, gave way [0-9]*" $o &&
    grep -q "display: dispprobe.* takes the display back: nobody has it" $o &&
    ok "the kernel's log says the desktop's aside and the take-back" || { bad "the kernel's log of the hand-over"; grep "display:" $o | head -5; }
}
run 64 $D64/c4ix.c4r ./c4pc-host64w --mmu -m 64 -d $D64
run 32 $IMAGES/c4ix32.c4r ./c4pc-host --mmu -m 32 -d $IMAGES/disk
[ $fail = 0 ] && echo "test-c4pc-ringwrap: OK" || { echo "test-c4pc-ringwrap: FAILED"; exit 1; }
