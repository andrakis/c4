#!/bin/bash
# test-c4pc-view.sh -- Machines' view of a machine (docs/c4pc-hypervisor.md,
# "Machines", make test-c4pc-view), in QEMU as test-c4pc-place.sh runs:
# c4pc.elf --hv with KVM on 4 processors, VM 0 at its desktop (Machines
# open) with its console's shell on COM1 (qser.py), the PC's keyboard
# QEMU's monitor (sendkey), its screen QEMU's screendump.
#   - guest a (C4IX's text console): `vm view a` shows it in Machines: INFO
#     0's "view" names the rectangle VM 0's display drew it into, and its
#     "viewframes" count grows; the screendump has a's text screen there
#     (grey text on black)
#   - keys typed on the PC's keyboard reach a through the view: "echo
#     paneok" runs in a (its console says so on COM1)
#   - Ctrl+Alt+Home in the view lets go: keys typed after it do not reach a
#   - vm keys a ... (INPUT, as the view types) reaches a too
#   - Full Screen: `vm attach a`, c4pc's bar across the top of the screen
#     (the screendump: its amber foot); Ctrl+Alt+Home gives VM 0 back the
#     screen ("the screen is vm0's")
#   - a stopped: Machines saves its kept screen, /vm/a/screen.ppm, and
#     INFO's "kept" says c4pc has it
#   - guest b (C4IX's desktop): its screen in the view (not one colour),
#     its frames drawn again as it changes
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM (qemu-system-x86_64).
#   QEMU=path    the emulator
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/view; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-view: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the view in QEMU (no qemu-system-x86_64 with KVM)"; fi
accel="-accel kvm -cpu host"
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt $W/*.ppm; truncate -s 1G $W/hd.img
P=$(realpath $W)
# keys on the PC's keyboard (QEMU's sendkey): "echo WORD" and Enter, as qser steps in K
keys () { K=(); local c; for c in e c h o spc $(echo "$1" | sed 's/./& /g') ret; do K+=("mon:sendkey $c" "sleep:0.1"); done; }
keys paneok; K1=("${K[@]}"); keys leaked; K2=("${K[@]}")
# 1536 MB: two 32-bit guests, each 128 MB and its boot archive (103 MB
# since NetSurf and the fonts) beside VM 0 and disk.tar (as test-c4pc-net)
timeout 900 "$Q" $accel -smp 4 -m ${QEMU_MEM:-1536} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --desktop --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=90 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:4" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create a 0 0 c4ix-text\\n" "expect:vm up a starts it" \
  "send:vm up a\\n" "expect:vm1 a: c4ix-sh" "sleep:2" \
  "send:vm view a\\n" "expect:Machines shows a" "sleep:4" \
  "send:vm info 0\\n" "expect:viewframes " "sleep:1" "mon:screendump $P/a.ppm" "sleep:1" \
  "${K1[@]}" "expect:vm1 a: paneok" "sleep:1" \
  "mon:sendkey ctrl-alt-home" "sleep:2" "${K2[@]}" "sleep:3" \
  "send:vm keys a echo keysok\\n" "expect:vm1 a: keysok" \
  "send:vm info 0\\n" "expect:viewframes " "sleep:1" \
  "send:vm attach a\\n" "expect:returns to Machines" "sleep:2" "mon:screendump $P/full.ppm" \
  "mon:sendkey ctrl-alt-home" "expect:the screen is vm0's" "sleep:3" \
  "send:vm stop a\\n" "expect:vm1 a halted" "sleep:5" \
  "send:ls /vm/a\\n" "expect:screen.ppm" "send:vm info a\\n" "expect:kept " "sleep:1" \
  "send:vm create b 0 0\\n" "expect:vm up b starts it" "send:vm up b\\n" "expect:vm2 b started" "sleep:30" \
  "send:vm view b\\n" "expect:Machines shows b" "sleep:5" \
  "send:vm info 0\\n" "expect:viewframes " "sleep:1" "mon:screendump $P/b.ppm" "sleep:6" \
  "send:vm info 0\\n" "expect:viewframes " "sleep:1" \
  "send:vm stop b -f\\n" "expect:vm2 b halted" \
  "send:shutdown\\n" "sleep:20" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
has "keys typed on the PC's keyboard reached a through Machines' view" "vm1 a: paneok"
grep -qaF "vm1 a: leaked" $L && bad "keys typed after Ctrl+Alt+Home still reached a" || ok "Ctrl+Alt+Home let go of the keys"
has "vm keys reached a" "vm1 a: keysok"
has "Full Screen said how to come back" "Ctrl+Alt+Home returns to Machines"
has "Ctrl+Alt+Home gave VM 0 the screen back" "the screen is vm0's"
has "Machines saved a's kept screen" "screen.ppm"
grep -qaE "^kept [0-9]+ [0-9]+" $L && ok "c4pc kept a's screen ($(grep -aE '^kept ' $L | head -1))" || bad "no kept screen of a (INFO's kept)"
# the views INFO 0 named, and the screendumps there (src/c4pc/tests/viewcheck.py)
python3 src/c4pc/tests/viewcheck.py $L $W || fail=1
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-view: OK" || echo "test-c4pc-view: FAILURES"
exit $fail
