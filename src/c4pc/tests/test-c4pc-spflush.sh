#!/bin/bash
# test-c4pc-spflush.sh -- a guest's sync while its sparse disk's helper is
# gone (plan-spflush fix 4: dev.c's BLK_CMD 11, C4IX blk.c's blk_flush). In
# QEMU, as test-c4pc-hvrace.sh runs the hypervisor: a 200 MB sparse guest;
# VM 0's helper (`vm sparse`) killed; the guest copies /bin/busybox into its
# holes, which the hypervisor holds with no one to make room, and syncs.
# Checks:
#   - the guest's flush answered "not yet": its kernel says it waits (5 s),
#     then that its sync failed (60 s) -- and the guest runs on, answering;
#     the hypervisor never paused it for the flush (no "sparse pause")
#   - the helper started again by hand: the guest's second copy and sync
#     done, the flush not failed again
#   - VM 0 shut down; read back here: VM 0's disk and the guest's image clean
#     by e2fsck, both copies as written (the first held, not dropped, while
#     the sync failed)
# A hypervisor and kernel of before: the guest paused at its first sync until
# a helper came, so its sync never answered.
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar, QEMU with KVM, debugfs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/spflush; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/bin/c4ix-busybox.c4r; do
  [ -f $f ] || { echo "test-c4pc-spflush: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v debugfs > /dev/null || ! command -v mke2fs > /dev/null; then skip_all "a guest's sync with its sparse disk's helper gone, in QEMU (no qemu-system-x86_64 with KVM, or no e2fsprogs)"; fi

rm -f $W/hd.img $W/ser.sock $W/s.txt
mke2fs -q -t ext2 -b 4096 $W/hd.img 512M || { echo "  FAIL  mke2fs"; exit 1; }
timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -pidfile $W/qemu.pid \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err < /dev/null &
q=$!
sleep 1
# the guest up, its disk made and mounted (the helper serving), synced; the
# helper killed; the first copy and its sync, which waits and fails; the
# helper again; the second copy and sync; VM 0 shut down (the helper puts
# what is held on the disk first)
QSER_T=300 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create sp 0 200 c4ix-text\\n" "expect:vm up sp starts it" \
  "send:vm up sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
  "send:vm send sp mkfs hd0\\n" "sleep:5" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
  "send:vm send sp 'sync; echo s0-''done'\\n" "expect:vm1 sp: s0-done" "sleep:2" \
  "send:kill -9 \$(cat /vm/sp/sparse.pid) && echo helper-''killed\\n" "expect:helper-killed" "sleep:2" \
  "send:vm send sp 'cp /bin/busybox /mnt/a/h1; sync; echo s1-''done'\\n" "expect:vm1 sp: s1-done" \
  "send:vm send sp echo alive-''ok\\n" "expect:vm1 sp: alive-ok" \
  "send:ash -c 'vm sparse 1 sp /vm/sp/disk0.img > /dev/null 2>&1 & echo \$! > /vm/sp/sparse.pid; echo helper-''again'\\n" "expect:helper-again" "sleep:3" \
  "send:vm send sp 'cp /bin/busybox /mnt/a/h2; sync; echo s2-''done'\\n" "expect:vm1 sp: s2-done" "sleep:2" \
  "send:vm send sp 'dmesg | busybox-mmu grep flush'\\n" "sleep:2" \
  "send:shutdown\\n" "expect:processors parked" "sleep:3" > $W/qser.out
st=$?
[ -f $W/qemu.pid ] && kill "$(cat $W/qemu.pid)" 2> /dev/null; wait $q 2> /dev/null; rm -f $W/qemu.pid
tr -d '\r' < $W/s.txt > $W/t.txt
T=$W/t.txt
[ $st = 0 ] && ok "the session, to VM 0's end" || { bad "the session: $(cat $W/qser.out)"; grep -v -E "^c4pc: hv: (the device lock|frames a second|vm[0-9] [a-z]+: [0-9]+k instructions)" $T | tail -30; }
grep -q "helper-killed" $T && ok "the helper killed" || bad "the helper was not killed"
grep -q "vm1 sp: .*its flush waits on the machine's host" $T && ok "the guest's flush answered not yet: its kernel says it waits" || bad "no wait line from the guest's kernel"
n=$(grep -c "vm1 sp: .*its flush not done in 60 s: the sync fails" $T)
[ "$n" -ge 1 ] && ok "the guest's sync failed after 60 s, said so" || bad "no failed-sync line from the guest's kernel"
grep -q "^vm1 sp: s1-done" $T && grep -q "^vm1 sp: alive-ok" $T && ok "the guest ran on after its sync failed" || bad "the guest did not answer after its sync"
if grep -E "sparse pause" $T > $W/pause.txt; then bad "hv paused the guest: $(head -2 $W/pause.txt | tr '\n' ' ')"; else ok "hv never paused the guest for its flush"; fi
grep -q "^vm1 sp: s2-done" $T && [ "$(grep -c 'its flush not done' $T)" = "$n" ] && ok "the helper again: the second sync done, not failed" || bad "the second sync: $(grep -c 'its flush not done' $T) failures"
e2fsck -fn $W/hd.img > $W/fsck0.txt 2>&1 && ok "e2fsck finds VM 0's disk clean" || { bad "e2fsck on VM 0's disk"; tail -3 $W/fsck0.txt; }
rm -f $W/g.img $W/f
debugfs -R "dump /sp/disk0.img $W/g.img" $W/hd.img 2> /dev/null
e2fsck -fn $W/g.img > $W/fsck1.txt 2>&1 && ok "e2fsck finds the guest's image clean" || { bad "e2fsck on the guest's image"; tail -3 $W/fsck1.txt; }
for f in h1 h2; do
  rm -f $W/f; debugfs -R "dump /$f $W/f" $W/g.img 2> /dev/null
  cmp -s .c4pc/bin/c4ix-busybox.c4r $W/f && ok "$f read here: as the guest wrote it" || bad "$f read here: $(stat -c %s $W/f 2> /dev/null) bytes, not busybox"
done
rm -f $W/hd.img $W/g.img $W/f
[ $fail = 0 ] || exit 1
exit 0
