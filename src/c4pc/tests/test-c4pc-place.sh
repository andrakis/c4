#!/bin/bash
# test-c4pc-place.sh -- a running guest moved between the PC's processors
# (docs/c4pc-hypervisor.md, `vm place`, make test-c4pc-place), in QEMU as
# test-c4pc-net.sh runs: c4pc.elf --hv with KVM on 4 processors (VM 0 on
# 0 and 1, the machines' pool 2 and 3), VM 0 at its text console on COM1,
# guests a and b, C4IX at their text consoles. Driven over COM1 (qser.py):
#   - a starts on processor 2 (b on 3); `vm place a 0` moves it to 0, where
#     it runs in turn with VM 0: INFO says so, a answers, a pings b
#   - a onto 3, beside b: both answer
#   - refused: VM 0's processor 1, and one the PC does not have
#   - a moved four times while it pings b twelve times: every reply comes
#     (no slice lost or run twice: a guest's slice is one processor's at a
#     time, hv.c slice_take)
#   - the placement: c starts beside a (the pool full); attaching c gives
#     it processor 2 alone (a moved off to 3); `vm place off`, then b
#     attached: nothing moves; `vm place auto`, c stopped: a spread back
#     onto the empty 2. Detached by Ctrl+Alt+Home on the PC's keyboard
#     (QEMU's monitor): an attached guest takes the serial line's bytes
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM (~/opt/pctools: qemu-system-x86_64).
#   QEMU=path    the emulator
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/place; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-place: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the moves in QEMU (no qemu-system-x86_64 with KVM)"; fi
accel="-accel kvm -cpu host"
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt; truncate -s 512M $W/hd.img
timeout 600 "$Q" $accel -smp 4 -m ${QEMU_MEM:-2048} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=60 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create a 0 0 c4ix-text\\n" "expect:vm up a starts it" "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm up a\\n" "expect:vm1 a: c4ix-sh" "send:vm up b\\n" "expect:vm2 b: c4ix-sh" "sleep:1" \
  "send:vm info a\\n" "expect:cpuproc0 " "sleep:1" \
  "send:vm place a 0\\n" "expect:vm1 a moved from processor 2 to 0" \
  "send:vm send a echo ran-on-zero\\n" "expect:vm1 a: ran-on-zero" \
  "send:vm info a\\n" "expect:cpuproc0 0" "sleep:1" \
  "send:vm send a ping -c 3 b\\n" "expect:vm1 a: rtt min" \
  "send:vm place a 3\\n" "expect:vm1 a moved from processor 0 to 3" \
  "send:vm send a echo shares-three\\n" "expect:vm1 a: shares-three" \
  "send:vm send b echo b-too\\n" "expect:vm2 b: b-too" \
  "send:vm place a 1\\n" "expect:vm: place 1: no" \
  "send:vm place a 9\\n" "expect:vm: place 1: no" \
  "send:vm place a 2\\n" "expect:vm1 a moved from processor 3 to 2" \
  "send:vm send a ping -c 12 b\\n" "sleep:1" \
  "send:vm place a 0\\n" "sleep:1" "send:vm place a 3\\n" "sleep:1" "send:vm place a 0\\n" "sleep:1" "send:vm place a 2\\n" \
  "expect:vm1 a: 12 packets transmitted" \
  "send:vm send a echo a-after\\n" "expect:vm1 a: a-after" "send:vm send b echo b-after\\n" "expect:vm2 b: b-after" \
  "send:vm create c 0 0 c4ix-text\\n" "expect:vm up c starts it" "send:vm up c\\n" "expect:vm3 c: c4ix-sh" "sleep:1" \
  "send:vm attach c\\n" "expect:vm1 a moved from processor 2 to 3" "sleep:2" "mon:sendkey ctrl-alt-home" "sleep:2" \
  "send:vm place off\\n" "expect:placement off: machines stay" \
  "send:vm attach b\\n" "sleep:2" "mon:sendkey ctrl-alt-home" "sleep:2" \
  "send:vm place auto\\n" "expect:placement auto" \
  "send:vm stop c\\n" "expect:vm3 c halted" "expect:vm1 a moved from processor 3 to 2" \
  "send:vm send a ping -c 3 b\\n" "expect:vm1 a: rtt min" \
  "send:vm info 0\\n" "expect:sliceswaited" "sleep:1" \
  "send:shutdown\\n" "sleep:30" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
own () { grep -qa -- "^$2" $L && ok "$1" || bad "$1 ('$2')"; }
grep -qaE "vm1 a started, [0-9]+ MB, on processor 2$" $L && ok "a started on processor 2, the pool's first" || bad "a did not start on processor 2"
grep -qaE "vm2 b started, [0-9]+ MB, on processor 3$" $L && ok "b on processor 3" || bad "b did not start on processor 3"
has "a moved to processor 0" "vm1 a moved from processor 2 to 0"
own "INFO: a's CPU 0 on processor 0" "cpuproc0 0"
has "a ran on processor 0" "vm1 a: ran-on-zero"
has "a pinged b from processor 0" "vm1 a: 3 packets transmitted, 3 received, 0% packet loss"
has "a beside b on 3: a answers" "vm1 a: shares-three"
has "... and b" "vm2 b: b-too"
[ "$(grep -ac "^vm: place 1: no" $L)" -ge 2 ] && ok "refused: VM 0's processor 1, and processor 9" || bad "a refusal missing"
[ "$(grep -ac "vm1 a moved from processor" $L)" -ge 7 ] && ok "seven moves logged" || bad "fewer than seven moves ($(grep -ac "vm1 a moved from processor" $L))"
has "twelve pings while it moved: every reply" "vm1 a: 12 packets transmitted, 12 received, 0% packet loss"
has "a answers after the moves" "vm1 a: a-after"
has "b answers after the moves" "vm2 b: b-after"
grep -qaE "vm3 c started, [0-9]+ MB, on processor 2$" $L && ok "c started beside a, on 2 (the pool full)" || bad "c did not start on processor 2"
has "attaching c gave it processor 2 alone: a moved off" "vm1 a moved from processor 2 to 3"
has "placement off" "c4pc: hv: placement off: machines stay where they are"
grep -qa "vm2 b moved" $L && bad "b moved, attached with the placement off" || ok "b attached with the placement off: nothing moved"
has "placement auto again" "c4pc: hv: placement auto"
[ "$(grep -ac "vm1 a moved from processor 3 to 2" $L)" -ge 2 ] && ok "c halted: a spread back onto the empty processor 2" || bad "a not spread back after c halted"
[ "$(grep -ac "vm1 a: 3 packets transmitted, 3 received" $L)" -ge 2 ] && ok "a pings b after the placements" || bad "a's last ping"
grep -aE "^sliceswaited" $L | tail -1 | sed 's/^/        VM 0 /'
grep -aE "vm1 a: rtt min" $L | sed 's/^/        /'
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-place: passed" || echo "test-c4pc-place: FAILED (the serial log: $L)"
exit $fail
