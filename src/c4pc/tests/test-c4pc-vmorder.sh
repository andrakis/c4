#!/bin/bash
# test-c4pc-vmorder.sh -- the order machines start in at boot, and forwards
# kept by name (docs/c4pc-hypervisor.md, vmd; make test-c4pc-vmorder), in
# QEMU as test-c4pc-mixed.sh runs: c4pcw64.elf --hv with KVM, VM 0 the
# 64-bit C4IX at its text console on COM1, the C4PC disc in its CD drive,
# a user-mode network card (the router a forward needs). Driven over COM1
# (qser.py):
#   - c, a and b made in that order (so /vm's own order is not a, b, c),
#     each with autostart; vm order a 1, vm order b 2, c none
#   - vm forward tcp 2300 c:23 --keep while c is not made: kept in its
#     vm.cfg, not made
#   - vm autostart: a, b and c up in that order, so vm1, vm2 and vm3; c's
#     kept forward made to vm3 (10.4.0.4)
#   - all three stopped, a deleted, vm up c: c in slot 1 now, and its kept
#     forward follows it (10.4.0.2), where before it stayed at 10.4.0.4
#   - vm forward -d tcp 2300: the forward and its kept line gone
#   - vm order b -: its line gone
# Needs c4pcw64.elf, c4pc.iso, .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar
# (make c4pc.iso), and QEMU with KVM.
#   QEMU=path    the emulator
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/vmorder; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pcw64.elf c4pc.iso .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar; do
  [ -f $f ] || { echo "test-c4pc-vmorder: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the machines' start order in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt; truncate -s 1G $W/hd.img
timeout 600 "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-1536} -machine pc,vmport=off -display none -no-reboot \
  -nic user,model=e1000 \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pcw64.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=120 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create c 0 0 c4ix-text autostart\\n" "expect:vm up c starts it" \
  "send:vm create a 0 0 c4ix-text autostart\\n" "expect:vm up a starts it" \
  "send:vm create b 0 0 c4ix-text autostart\\n" "expect:vm up b starts it" \
  "send:vm order a 1\\n" "expect:in order 1" "send:vm order b 2\\n" "expect:in order 2" \
  "send:vm forward tcp 2300 c:23 --keep\\n" "expect:forwarded when it starts" \
  "send:cat /vm/c/vm.cfg\\n" "sleep:1" "send:echo cfg1-end\\n" "expect:cfg1-end" \
  "note:autostart" "send:vm autostart\\n" "expect:c: c4ix-sh" "sleep:2" "note:autostart over" \
  "send:vm forward\\n" "expect:forward tcp 2300" "sleep:1" "note:forward1 over" \
  "send:vm stop a\\n" "expect:a halted" "send:vm stop b\\n" "expect:b halted" "send:vm stop c\\n" "expect:c halted" "sleep:1" \
  "send:vm delete a -y\\n" "expect:a deleted" \
  "note:up c" "send:vm up c\\n" "expect:c: c4ix-sh" "sleep:2" \
  "send:vm forward\\n" "expect:forward tcp 2300" "sleep:1" "note:forward2 over" \
  "send:vm forward -d tcp 2300\\n" "expect:no longer forwarded" "sleep:1" \
  "send:cat /vm/c/vm.cfg\\n" "sleep:1" "send:echo cfg2-end\\n" "expect:cfg2-end" \
  "send:vm order b -\\n" "expect:b has no order" "send:cat /vm/b/vm.cfg\\n" "sleep:1" "send:echo cfg3-end\\n" "expect:cfg3-end" \
  "send:vm forward\\n" "sleep:1" "send:echo fwd3-end\\n" "expect:fwd3-end" \
  "send:vm stop c -f\\n" "expect:c halted" "send:shutdown\\n" "sleep:20" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
part () { sed -n "/^@@ $1\$/,/^@@ $2\$/p" $L; }
sed -n '/cat \/vm\/c\/vm.cfg/,/^cfg1-end/p' $L | grep -qax "forward tcp 2300 23" \
  && ok "--keep with c not made: the line kept in c's vm.cfg" || bad "c's vm.cfg has no 'forward tcp 2300 23'"
part autostart "autostart over" > $W/auto.txt
order=$(grep -aoE "^vm [0-9]+: [abc] up" $W/auto.txt | tr '\n' ',')
[ "$order" = "vm 1: a up,vm 2: b up,vm 3: c up," ] && ok "vm autostart: a, b, c by their order lines, so vm1, vm2, vm3" || bad "the start order: '$order'"
grep -qaF "vm: c: tcp 2300 forwarded to its port 23 (kept)" $W/auto.txt && ok "c's kept forward made when it started" || bad "c's kept forward not said at its start"
part "autostart over" "forward1 over" | grep -qaF "forward tcp 2300 10.4.0.4:23" \
  && ok "the forward to c at vm3's address (10.4.0.4)" || bad "the forward after autostart ($(grep -a "forward tcp 2300" $L | head -1))"
part "up c" "forward2 over" > $W/upc.txt
grep -qaE "^vm 1: c up" $W/upc.txt && ok "a deleted: c made again in slot 1" || bad "c's slot after a was deleted ($(grep -aoE '^vm [0-9]+: c up' $W/upc.txt))"
grep -qaF "forward tcp 2300 10.4.0.2:23" $W/upc.txt && ok "the kept forward followed c to 10.4.0.2" || bad "the forward after c moved ($(grep -a 'forward tcp 2300' $W/upc.txt))"
sed -n '/vm forward -d tcp 2300/,/^cfg2-end/p' $L > $W/del.txt
grep -qaF "c's kept forward of tcp 2300 taken out" $W/del.txt && ! sed -n '/cat \/vm\/c\/vm.cfg/,/^cfg2-end/p' $W/del.txt | grep -qa "^forward " \
  && ok "vm forward -d: the kept line taken out of c's vm.cfg" || bad "vm forward -d and c's vm.cfg ($(tr '\n' ' ' < $W/del.txt | cut -c1-300))"
! sed -n '/^cfg3-end/,/^fwd3-end/p' $L | grep -qa "forward tcp 2300 10" && ok "no forward of tcp 2300 left" || bad "a forward of tcp 2300 left"
! sed -n '/cat \/vm\/b\/vm.cfg/,/^cfg3-end/p' $L | grep -qa "^order " && ok "vm order b -: its line gone" || bad "b's order line still there"
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-vmorder: passed" || echo "test-c4pc-vmorder: FAILED (the serial log: $L)"
exit $fail
