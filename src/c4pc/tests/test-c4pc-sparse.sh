#!/bin/bash
# test-c4pc-sparse.sh -- a sparse guest image (plan-2gb A5; pc/hv.c above
# xmap_rw, vm.c's vm sparse), in QEMU as test-c4pc-flush.sh runs the
# hypervisor, on VM 0 disks of 512 MB (4 KB blocks) and 448 MB (1 KB):
#   - vm create makes a 200 MB image sparse: its size, next to none of VM 0's
#     disk. At 4 KB blocks an empty 100 GB one comes up at once (its holes a
#     run a call: SYS_FHOLE); at 1 KB a 20000 MB one is refused (past the
#     longest file 1 KB blocks map), and so is a --full one, before a zero
#     is written. At 4 KB, vm create with no DISK_MB makes C4IX's default
#     disk, 2048 MB and sparse; DISK_MB 0, none
#   - a ballast leaves VM 0 30 MB (vm create copied its systems first)
#   - the guest makes a filesystem, copies /bin/busybox, writes 1 MB of
#     random and 8 MB of it; mounted again, its cmp of the copy reads the disk
#   - it writes 40 MB of that: VM 0's disk fills, the guest is paused with the
#     line that says so, no error to it
#   - the ballast deleted and the machine stopped while so (vm stop): what it
#     held is asked for again and written; then vm start, with no vm up: the
#     helper is still there. The guest writes 8 MB more (late) and 20 MB of
#     zeros, which VM 0 is not asked for
#   - VM 0 shut down with the guest running: the helper stops it and puts
#     what it holds on the disk first
#   - read back here: busybox as the disk's, fill a prefix of its pattern
#     (the guest was stopped writing it), late whole, the zeros zeros, both
#     disks clean by e2fsck, the image's blocks what was written not zeros
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM. QEMU=path: the emulator.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/sparse; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/bin/c4ix-busybox.c4r; do
  [ -f $f ] || { echo "test-c4pc-sparse: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v debugfs > /dev/null; then skip_all "a sparse guest image, in QEMU (no qemu-system-x86_64 with KVM, or no debugfs)"; fi

# a session on a VM 0 disk of MB: KIND 4k (the 100 GB image) or 1k (the refusal)
session () {
  local mb=$1 kind=$2 n=$3 big
  if [ $kind = 4k ]; then
    big=("send:vm create big 32 100000 c4ix-text\\n" "expect:vm up big starts it" "send:vm up big\\n" "expect:big up"
         "send:vm info big\\n" "expect:disk /vm/big/disk0.img 100000 MB" "sleep:2" "send:vm stop big -f\\n" "sleep:5"
         "send:vm delete big -y\\n" "expect:big deleted"
         "send:vm create def 0 c4ix-text\\n" "expect:vm up def starts it" "send:busybox-mmu ls -l /vm/def\\n" "sleep:2"
         "send:cat /vm/def/vm.cfg\\n" "sleep:1" "send:vm create nod 0 0 c4ix-text\\n" "expect:vm up nod starts it"
         "send:busybox-mmu ls /vm/nod\\n" "send:cat /vm/nod/vm.cfg\\n" "sleep:2"
         "send:vm delete def -y\\n" "expect:def deleted" "send:vm delete nod -y\\n" "expect:nod deleted")
  else
    big=("send:vm create huge 32 20000 c4ix-text\\n" "expect:is longer than a file on VM 0's disk can be" "sleep:2"
         "send:vm create huge2 32 20000 c4ix-text --full\\n" "expect:MB with its blocks)" "sleep:2" "send:busybox-mmu ls /vm\\n" "sleep:2")
  fi
  rm -f $W/hd.img $W/ser.sock $W/s.txt; truncate -s ${mb}M $W/hd.img
  timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
    -serial unix:$W/ser.sock,server=on,wait=off \
    -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
  local q=$!
  sleep 1
  QSER_T=400 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
    "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" "send:dmesg | busybox-mmu grep made:\\n" "sleep:1" \
    "send:vm create sp 0 200 c4ix-text\\n" "expect:vm up sp starts it" \
    "send:busybox-mmu ls -l /vm/sp\\n" "sleep:2" "send:df\\n" "sleep:2" "${big[@]}" \
    "send:echo 'f=\$(df | busybox-mmu awk /hd0/{print\\\$5})' > /tmp/b.sh\\n" \
    "send:echo 'vm mkdisk /vm/ballast \$((f / 1024 - 30))' >> /tmp/b.sh\\n" \
    "send:ash /tmp/b.sh; echo bal-''done\\n" "expect:bal-done" "send:df\\n" "sleep:2" \
    "send:vm up sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
    "send:vm send sp mkfs hd0\\n" "sleep:5" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
    "send:vm send sp cp /bin/busybox /mnt/a/bb\\n" \
    "send:vm send sp 'busybox-mmu head -c 1048576 /dev/urandom > /mnt/a/r'\\n" "sleep:5" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r > /mnt/a/r8'\\n" \
    "send:vm send sp sync\\n" "send:vm send sp umount /mnt/a\\n" "send:vm send sp mount hd0 /mnt/a\\n" \
    "send:vm send sp 'busybox-mmu cmp /bin/busybox /mnt/a/bb && echo cmp-same'\\n" "send:vm send sp echo s1-''ok\\n" "expect:vm1 sp: s1-ok" \
    "send:df\\n" "sleep:2" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 /mnt/a/r8 /mnt/a/r8 /mnt/a/r8 /mnt/a/r8 > /mnt/a/fill'\\n" \
    "expect:paused, VM 0's disk is full" "sleep:3" "send:vm info sp\\n" "sleep:2" \
    "send:rm /vm/ballast\\n" "send:sync\\n" "sleep:2" "send:vm stop sp\\n" "expect:vm1 sp halted" "sleep:20" \
    "send:vm info sp\\n" "sleep:2" "send:vm start sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
    "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" "send:vm send sp busybox-mmu ls -l /mnt/a\\n" "sleep:3" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 > /mnt/a/late'\\n" \
    "send:vm send sp 'busybox-mmu head -c 20971520 /dev/zero > /mnt/a/z'\\n" "send:vm send sp sync\\n" \
    "send:vm send sp echo s2-''ok\\n" "expect:vm1 sp: s2-ok" "send:vm info sp\\n" "sleep:2" \
    "send:shutdown\\n" "expect:processors parked" "sleep:3" > $W/qser.out
  local st=$?
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/s.txt > $W/s-$n.txt
  local L="($mb MB, $kind)" T=$W/s-$n.txt
  [ $st = 0 ] && ok "$L the session, to the PC's end" || { bad "$L the session: $(cat $W/qser.out)"
    grep -v -E "^c4pc: hv: (the device lock|frames a second|vm[0-9] [a-z]+: [0-9]+k instructions)" $T | grep -n -A40 "mkdir /vm" | tail -60; }
  grep -q "made: .* blocks of $([ $kind = 4k ] && echo 4096 || echo 1024) bytes" $T && ok "$L VM 0's disk: blocks of $([ $kind = 4k ] && echo 4 || echo 1) KB" || bad "$L VM 0's disk: $(grep 'made:' $T | head -1)"
  grep -q "/vm/sp/disk0.img: 200 MB, sparse" $T && grep -qE "^-rw.* 209715200 .*disk0.img" $T && ok "$L vm create: 200 MB, sparse" || bad "$L vm create: $(grep disk0.img $T | head -2 | tr '\n' ' ')"
  if [ $kind = 4k ]; then
    grep -qE "^disk /vm/big/disk0.img 100000 MB, 0 MB of it on VM 0's disk \(sparse\)" $T && ok "$L an empty 100 GB image: up and mapped at once, none of VM 0's disk" || bad "$L the 100 GB image: $(grep /vm/big/disk0.img $T | tail -1)"
    grep -q "/vm/def/disk0.img: 2048 MB, sparse" $T && grep -qE "^-rw.* 2147483648 .*disk0.img" $T && grep -qx "disk /vm/def/disk0.img" $T &&
      ok "$L vm create with no DISK_MB: a 2048 MB disk, sparse, in its vm.cfg" || bad "$L vm create's default disk: $(grep -E '/vm/def|disk0.img' $T | grep -v /vm/sp | head -3 | tr '\n' ' ')"
    grep -q "vm up nod starts it" $T && ! grep -q "/vm/nod/disk0.img" $T && ! grep -q "^disk0.img" $T &&
      ok "$L vm create NAME MB 0: no disk (none made, none in vm.cfg)" || bad "$L DISK_MB 0: $(grep -E '/vm/nod|^disk0' $T | head -3 | tr '\n' ' ')"
  else
    grep -q "is longer than a file on VM 0's disk can be" $T && ! grep -q "/vm/huge/disk0.img: 20000 MB, sparse" $T && ok "$L a 20000 MB image refused: longer than 1 KB blocks map" || bad "$L the 20000 MB image: $(grep /vm/huge $T | head -1)"
    grep -q "/vm/huge2/disk0.img: 20000 MB is longer than a file on VM 0's disk can be (16448 MB with its blocks)" $T && ! grep -q "/vm/huge2/disk0.img: 64 of" $T &&
      ok "$L --full: refused too, up front (16448 MB at 1 KB blocks), no zero written" || bad "$L --full 20000 MB: $(grep /vm/huge2 $T | head -2 | tr '\n' ' ')"
  fi
  grep -qx "vm1 sp: cmp-same" $T && ok "$L the guest's cmp of its copy, the disk mounted again: the same" || bad "$L the guest's cmp: not the same"
  grep -q "paused, VM 0's disk is full (28)" $T && ok "$L VM 0's disk full: the guest paused, the line says so" || bad "$L no pause when VM 0's disk filled"
  if grep -E "^vm1 sp: .*(I/O|rror|failed|No space)" $T | grep -v mkfs > $W/err.txt; then bad "$L the guest saw an error: $(head -2 $W/err.txt)"; else ok "$L the guest saw no disk error"; fi
  # read back here
  e2fsck -fn $W/hd.img > $W/fsck0.txt 2>&1 && ok "$L e2fsck finds VM 0's disk clean" || { bad "$L e2fsck on VM 0's disk"; tail -4 $W/fsck0.txt; }
  rm -f $W/g.img $W/bb $W/r8 $W/fill $W/late $W/z
  debugfs -R "dump /sp/disk0.img $W/g.img" $W/hd.img 2> /dev/null
  local blocks; blocks=$(debugfs -R "stat /sp/disk0.img" $W/hd.img 2> /dev/null | sed -n 's/.*Blockcount: \([0-9]*\).*/\1/p' | head -1)
  e2fsck -fn $W/g.img > $W/fsck1.txt 2>&1 && ok "$L e2fsck finds the guest's image clean" || { bad "$L e2fsck on the guest's image"; tail -4 $W/fsck1.txt; }
  for f in bb r8 fill late z; do debugfs -R "dump /$f $W/$f" $W/g.img 2> /dev/null; done
  cmp -s $W/bb .c4pc/bin/c4ix-busybox.c4r && ok "$L the copy of busybox the same as the disk's" || bad "$L the copy of busybox: $(stat -c %s $W/bb 2> /dev/null) bytes, not the same"
  local nf; nf=$(stat -c %s $W/fill 2> /dev/null || echo 0)
  [ "$nf" -gt $((4 << 20)) ] && cat $W/r8 $W/r8 $W/r8 $W/r8 $W/r8 | cmp -s -n $nf - $W/fill && ok "$L fill, stopped while VM 0 was full: its $((nf >> 20)) MB its pattern's start, what was held written" ||
    bad "$L fill: $nf bytes, not its pattern's start"
  cmp -s $W/r8 $W/late && ok "$L late (after vm start, then VM 0 shut down): whole" || bad "$L late: $(stat -c %s $W/late 2> /dev/null) bytes, not r8"
  local nz; nz=$(stat -c %s $W/z 2> /dev/null || echo 0)
  [ "$nz" = 20971520 ] && cmp -s -n $nz $W/z /dev/zero && ok "$L the 20 MB of zeros read back zeros" || bad "$L the zeros: $nz bytes"
  # written not zeros: busybox, 1 + 8 MB, fill, late; the filesystem's own
  local want=$(( ( $(stat -c %s $W/bb 2> /dev/null || echo 0) + (9 << 20) + nf + (8 << 20) ) / 512 + 8 * 2048 ))
  [ -n "$blocks" ] && [ "$blocks" -lt $want ] && ok "$L the image's blocks: $((blocks / 2048)) MB of its 200, its 20 MB of zeros not among them" || bad "$L the image's blocks: '$blocks' sectors, $want at most"
  rm -f $W/hd.img $W/g.img $W/bb $W/r8 $W/fill $W/late $W/z
}
session 512 4k a
session 448 1k b
[ $fail = 0 ] || exit 1
exit 0
