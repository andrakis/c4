#!/bin/bash
# test-c4pc-sparse.sh -- a sparse guest image (plan-2gb A5; pc/hv.c above
# xmap_rw, vm.c's vm sparse), in QEMU as test-c4pc-flush.sh runs the
# hypervisor:
#   - vm create makes a 200 MB image sparse: its size, and next to none of
#     VM 0's disk (a 128 MB one, 40 MB of it a ballast file)
#   - the guest makes a filesystem on it and copies /bin/busybox there: VM 0
#     makes each MB it writes into as it goes (C_ALLOC_ASK, SYS_FALLOC)
#   - it writes 120 MB more: VM 0's disk fills, and the guest is paused with
#     the line that says so, its writes held, no error to it
#   - the ballast deleted and vm resume: the write ends, the guest's sync
#   - read back on this machine: the copy whole and the 120 MB there, VM 0's
#     disk and the guest's image clean by e2fsck, the image's blocks fewer
#     than its size's
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM. QEMU=path: the emulator.
set -u
cd "$(dirname "$0")/../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/sparse; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-sparse: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "a sparse guest image, in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -f $W/hd.img $W/ser.sock $W/s.txt $W/g.img $W/bb $W/fill; truncate -s 128M $W/hd.img
timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-768} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
sleep 1
QSER_T=300 python3 src/c4pc/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm mkdisk /vm/ballast 40\\n" "expect:/vm/ballast: 40 MB" "send:df\\n" "sleep:2" \
  "send:vm create sp 0 200 c4ix-text\\n" "expect:vm up sp starts it" \
  "send:busybox ls -l /vm/sp\\n" "sleep:2" "send:df\\n" "sleep:2" "send:echo made-''one\\n" "expect:made-one" \
  "send:vm up sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
  "send:vm send sp mkfs hd0\\n" "sleep:5" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
  "send:vm send sp cp /bin/busybox /mnt/a/bb\\n" "send:vm send sp sync\\n" "send:vm send sp echo s1-''ok\\n" "expect:vm1 sp: s1-ok" \
  "send:df\\n" "sleep:2" "send:echo df-''one\\n" "expect:df-one" \
  "send:vm send sp busybox dd if=/dev/zero of=/mnt/a/fill bs=1048576 count=120\\n" \
  "expect:paused, VM 0's disk is full" "sleep:3" "send:vm info sp\\n" "sleep:2" \
  "send:rm /vm/ballast\\n" "send:sync\\n" "sleep:2" "send:vm resume sp\\n" \
  "expect:vm1 sp: 120+0 records out" "send:vm send sp sync\\n" "send:vm send sp busybox ls -l /mnt/a\\n" \
  "send:vm send sp echo s2-''ok\\n" "expect:vm1 sp: s2-ok" "send:df\\n" "sleep:2" \
  "send:vm send sp umount /mnt/a\\n" "sleep:2" "send:vm stop sp\\n" "sleep:20" "send:sync\\n" "sleep:3" \
  "send:shutdown\\n" "expect:every machine has shut down" "sleep:10" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
tr -d '\r' < $W/s.txt > $W/s2.txt
[ $st = 0 ] && ok "the session, to the PC's end" || { bad "the session: $(cat $W/qser.out)"
  grep -v -E "^c4pc: hv: (the device lock|frames a second)" $W/s2.txt | grep -n -A60 "mkdir /vm" | head -120; }
grep -q "/vm/sp/disk0.img: 200 MB, sparse" $W/s2.txt && ok "vm create made the 200 MB image sparse" || bad "vm create: no sparse image said"
grep -qE "^-rw.* 209715200 .*disk0.img" $W/s2.txt && ok "its size: 209715200 bytes" || bad "its size: $(grep disk0.img $W/s2.txt | head -1)"
grep -q "paused, VM 0's disk is full" $W/s2.txt && ok "VM 0's disk full: the guest paused, and the line says so" || bad "no pause when VM 0's disk filled"
if grep -E "^vm1 sp: .*(I/O|error|rror |failed|No space)" $W/s2.txt | grep -v "mkfs" > $W/err.txt; then bad "the guest saw an error: $(head -2 $W/err.txt)"; else ok "the guest saw no disk error"; fi
grep -q "vm1 sp: 120+0 records out" $W/s2.txt && ok "after vm resume its 120 MB written whole" || bad "the 120 MB write did not end"
if command -v debugfs > /dev/null; then
  e2fsck -fn $W/hd.img > $W/fsck0.txt 2>&1 && ok "e2fsck finds VM 0's disk clean" || { bad "e2fsck on VM 0's disk"; tail -4 $W/fsck0.txt; }
  blocks=$(debugfs -R "stat /sp/disk0.img" $W/hd.img 2> /dev/null | sed -n 's/.*Blockcount: \([0-9]*\).*/\1/p' | head -1)
  [ -n "$blocks" ] && [ "$blocks" -lt $((200 * 2048)) ] && ok "the image's blocks: $((blocks / 2048)) MB of its 200" || bad "the image's blocks: '$blocks' sectors"
  debugfs -R "dump /sp/disk0.img $W/g.img" $W/hd.img 2> /dev/null
  e2fsck -fn $W/g.img > $W/fsck1.txt 2>&1 && ok "e2fsck finds the guest's image clean" || { bad "e2fsck on the guest's image"; tail -4 $W/fsck1.txt; }
  debugfs -R "dump /bb $W/bb" $W/g.img 2> /dev/null
  cmp -s $W/bb src/c4bb/images/disk/c4ix-busybox.c4r && ok "the guest's copy of busybox is whole" || bad "the guest's copy: $(stat -c %s $W/bb 2> /dev/null) bytes"
  debugfs -R "dump /fill $W/fill" $W/g.img 2> /dev/null
  n=$(stat -c %s $W/fill 2> /dev/null || echo 0)
  [ "$n" = 125829120 ] && cmp -s -n $n $W/fill /dev/zero && ok "its 120 MB, zeros, all there" || bad "its 120 MB: $n bytes"
else bad "no debugfs: nothing read back"; fi
rm -f $W/hd.img $W/g.img $W/bb $W/fill
[ $fail = 0 ] || exit 1
exit 0
