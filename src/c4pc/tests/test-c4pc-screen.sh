#!/bin/bash
# test-c4pc-screen.sh -- hv.c's SCREEN (plan-hvweb W2, pc/tiles.h): c4pc.elf
# --hv in QEMU with KVM, VM 0 at its console on COM1 and a text guest b.
# hvweb screen asks SCREEN and unpacks what it gives (make test-c4pc-screen):
#   - VM 0's own display (1024x768): every tile, anew; the screen they make
#     against THUMB's 160 x 120 of it; a second ask at once, next to nothing
#   - b's text screen (640x400): the same, the second ask nothing at all
#   - a line echoed on b's screen (vm keys: its keyboard; vm send is its COM1):
#     the tiles that changed, not all 1000 (a full screen scrolls: most of them)
#   - INFO 0's screenpack and screenlock: the asks, the longest, and the time of it under the device lock
# (make test-c4pc-tiles first checks tiles.h itself on Linux.)
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar, QEMU with KVM.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/screen; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-screen: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "SCREEN in QEMU (no qemu-system-x86_64 with KVM)"; fi
echo "test-c4pc-screen: SCREEN of VM 0's display and of a text guest, in QEMU"
truncate -s 512M $W/hd.img
timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-768} -machine pc,vmport=off -display none -no-reboot \
  -nic user,model=e1000 -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=180 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:3" \
  "cmd:hvweb screen 0" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:4" \
  "cmd:hvweb screen 1" \
  "send:vm keys b echo screen-check-line\\n" "expect:vm1 b: screen-check-line" "sleep:3" \
  "cmd:hvweb screen 1 -k" "cmd:vm info b" "send:vm keys b echo screen-check-two\\n" "expect:vm1 b: screen-check-two" "sleep:3" "cmd:hvweb screen 1 -k -n" \
  "cmd:vm info control" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
rm -f $W/hd.img
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
grep -a "^hvweb: screen" $L | sed 's/^/  | /'
# hvweb: screen 0: 1024x768, frame N: T tiles (solid ...), B bytes in A asks, M ms, anew
l=$(grep -aE "^hvweb: screen 0: 1024x768, frame [0-9]+: [0-9]+ tiles" $L | head -1)
t=$(echo "$l" | sed -E 's/.*frame [0-9]+: ([0-9]+) tiles.*/\1/')
[ "$t" = 3072 ] && echo "$l" | grep -q ", anew$" && ok "VM 0's display: all 3072 tiles, anew ($(echo "$l" | sed -E 's/.*tiles \((.*)\), ([0-9]+) bytes.*/\1; \2 bytes/'))" || bad "VM 0's display: '$l'"
g=$(grep -aoE "^hvweb: screen 0: the thumbnail and the tiles agree at [0-9]+" $L | awk '{print $NF}')
[ -n "$g" ] && [ "$g" -ge 19000 ] && ok "... the screen the tiles make is THUMB's at $g of 19200 pixels" || bad "... the thumbnail agrees at '$g' of 19200"
a=$(grep -aoE "^hvweb: screen 0 again: -?[0-9]+ tiles" $L | awk '{print $5}')
[ -n "$a" ] && [ "$a" -ge 0 ] && [ "$a" -le 8 ] && ok "... asked again at once: $a tiles" || bad "... asked again: '$a' tiles"
l=$(grep -aE "^hvweb: screen 1: 640x400 \(text\), frame [0-9]+: [0-9]+ tiles" $L | head -1)
t=$(echo "$l" | sed -E 's/.*frame [0-9]+: ([0-9]+) tiles.*/\1/')
[ "$t" = 1000 ] && echo "$l" | grep -q ", anew$" && ok "b's text screen: all 1000 tiles, anew ($(echo "$l" | sed -E 's/.*tiles \((.*)\), ([0-9]+) bytes.*/\1; \2 bytes/'))" || bad "b's text screen: '$l'"
g=$(grep -aoE "^hvweb: screen 1: the thumbnail and the tiles agree at [0-9]+" $L | awk '{print $NF}')
[ "$g" = 19200 ] && ok "... the screen the tiles make is THUMB's, every pixel" || bad "... the thumbnail agrees at '$g' of 19200"
grep -aqE "^hvweb: screen 1 again: 0 tiles" $L && ok "... asked again at once: no tiles" || bad "... asked again: $(grep -a '^hvweb: screen 1 again' $L)"
l=$(grep -aE "^hvweb: screen 1 since: [0-9]+ tiles" $L | head -1)
t=$(echo "$l" | awk '{print $5}'); y0=$(echo "$l" | sed -nE 's/.* y ([0-9]+)-([0-9]+),.*/\1/p'); y1=$(echo "$l" | sed -nE 's/.* y ([0-9]+)-([0-9]+),.*/\2/p')
[ -n "$t" ] && [ "$t" -gt 0 ] && [ "$t" -lt 1000 ] && [ -n "$y0" ] && ok "a line echoed on b's screen: $t of 1000 tiles, rows $y0-$y1" || bad "a line echoed: '$l'"
# the second, into a buffer never touched (-n): its pages fault as SCREEN
# writes; hv.c probes them first, so SCREEN runs once and sends what changed
# (without the probe: run twice, the screen anew, all 1000 tiles)
l=$(grep -aE "^hvweb: screen 1 since: [0-9]+ tiles" $L | sed -n 2p)
t=$(echo "$l" | awk '{print $5}')
[ -n "$t" ] && [ "$t" -gt 0 ] && [ "$t" -lt 1000 ] && ! echo "$l" | grep -q ", anew)" && ok "a fresh buffer's ask (-n, its pages not there): $t tiles, not anew (SCREEN ran once)" || bad "a fresh buffer's ask: '$l'"
p=$(grep -aE "^screenpack [0-9]+ [0-9]+ [0-9]+ [0-9]+ [0-9]+" $L | tail -1)
l=$(grep -aE "^screenlock [0-9]+ [0-9]+" $L | tail -1)   # LAST MAX, then HELD-MS ASKS-MS PACKED
[ -n "$p" ] && ok "INFO 0: $(echo $p | awk '{print $2" asks, "$3" tiles, "$4" bytes; the longest ask "$6" us"}'), of it $(echo $l | awk '{print $3}') us under the device lock (the copy; packed after)" || bad "no screenpack line in INFO 0"
[ -n "$l" ] && ok "INFO 0: screenlock, the time held (the copy)" || bad "no screenlock line in INFO 0"
[ $fail = 0 ] && echo "test-c4pc-screen: passed" || echo "test-c4pc-screen: FAILED"
exit $fail
