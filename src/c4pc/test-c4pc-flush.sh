#!/bin/bash
# test-c4pc-flush.sh -- what a guest is told is on its disk is on the PC's
# (pc/hv.c xblk_flush, release; pc/pc.c power_off), in QEMU as test-c4pc-net.sh
# is, by the commands QEMU's disk is sent (its ide_bus_exec_cmd trace):
#   - a guest of the hypervisor's, with a disk of its own (a file of VM 0's),
#     writes a file and says sync: the PC's disk is told to flush after the
#     last write. Until 2026-12-18 a guest's flush did nothing
#   - the PC is shut down with the guest still running, which writes as it
#     goes: the last thing the disk is told is to flush
#   - and the file is there whole, read back from the image on this machine
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM. QEMU=path: the emulator.
set -u
cd "$(dirname "$0")/../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/flush; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-flush: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "a guest's disk flushed, in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -f $W/hd.img $W/ser.sock $W/s.txt $W/ide.log $W/go1; truncate -s 512M $W/hd.img
timeout 400 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m 1536 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -trace ide_bus_exec_cmd -D $W/ide.log \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
# the disk's last write and last flush so far, by line: "W F"
last () { awk '/cmd 0x(ca|35|30|34|c5|39)/ { w = NR } /cmd 0x(e7|ea)/ { f = NR } END { print w + 0, f + 0 }' $W/ide.log; }
QSER_T=90 python3 src/c4pc/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create g 0 16 c4ix-text\\n" "expect:vm up g starts it" "send:vm up g\\n" "expect:vm1 g: c4ix-sh" \
  "send:vm send g mkfs hd0\\n" "sleep:3" "send:vm send g mount hd0 /mnt/a\\n" "sleep:1" "send:sync\\n" "sleep:2" \
  "send:vm send g cp /bin/sh /mnt/a/copy\\n" "send:vm send g sync\\n" "send:vm send g echo synced-''it\\n" "expect:vm1 g: synced-it" \
  "until:60:$W/go1" "send:vm send g cp /bin/busybox /mnt/a/late\\n" "sleep:1" "send:shutdown\\n" \
  "expect:every machine has shut down" "sleep:10" > $W/qser.out &
p=$!
for i in $(seq 1 300); do grep -qa "vm1 g: synced-it" $W/s.txt 2> /dev/null && break; kill -0 $p 2> /dev/null || break; sleep 1; done
sleep 1
read w f <<< "$(last)"
[ "$f" -gt "$w" ] && [ "$w" -gt 0 ] && ok "a guest's sync: the PC's disk flushed after its last write" || bad "a guest's sync: the disk's last write is command $w, its last flush $f"
touch $W/go1
wait $p; st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
[ $st = 0 ] && ok "the session, to the PC's end" || { bad "the session: $(cat $W/qser.out)"; tail -5 $W/s.txt; }
read w f <<< "$(last)"
[ "$f" -gt "$w" ] && ok "the PC shut down with the guest writing: the disk flushed last" || bad "the PC's shutdown: the disk's last write is command $w, its last flush $f"
# the guest's image out of VM 0's disk, and its files out of that
if command -v debugfs > /dev/null; then
  debugfs -R "dump /g/disk.img $W/g.img" $W/hd.img 2> /dev/null
  for x in copy:sh late:busybox; do
    debugfs -R "dump /${x%:*} $W/${x%:*}" $W/g.img 2> /dev/null
    cmp -s $W/${x%:*} src/c4bb/images/disk/c4ix-${x#*:}.c4r && ok "the guest's ${x%:*} is whole on the PC's disk" || bad "the guest's ${x%:*}: $(stat -c %s $W/${x%:*} 2> /dev/null) bytes, not /bin/${x#*:}"
  done
  e2fsck -fn $W/g.img > $W/fsck.txt 2>&1 && ok "e2fsck finds nothing wrong on the guest's disk" || { bad "e2fsck on the guest's disk"; tail -4 $W/fsck.txt; }
else bad "no debugfs: the guest's files not read back"; fi
rm -f $W/hd.img $W/g.img $W/copy $W/late
[ $fail = 0 ] || exit 1
exit 0
