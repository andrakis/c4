#!/bin/bash
# test-c4pc-trim.sh -- a sparse guest image gives back what its guest frees
# (plan-trim: dev.c BLK_CMD 4, C4IX's blk_discard and ext2's freed runs,
# fstrim, pc/hv.c xblk_discard, vm's helper and SYS_FPUNCH):
#   1. dev.c's discard on its own (c4pc-host --trim-selftest): a range inside
#      a disk reaches its hook as asked; one past its end, across it, with a
#      wrapping lba + n or none, and any to a read-only disk or one with no
#      hook, are refused and never reach it
#   2. in QEMU as test-c4pc-sparse.sh runs the hypervisor, on VM 0 disks of
#      512 MB (4 KB blocks) and 448 MB (1 KB): a 200 MB sparse guest writes
#      1 + 8 + 24 MB; what vm info says it takes of VM 0's disk (from the
#      image's own blocks, SYS_FMAP) grows. The 24 MB deleted and synced: it
#      drops by 16 MB or more, by the guest's ext2 alone. Then with that off
#      (fstrim --off), 16 MB written and deleted stay; fstrim -v gives them
#      back. Written again over what was given back, and read back the
#      same, the disk mounted again
#   3. (4 KB) a --full image's guest: its disk takes no discards (fstrim says so)
#   4. read back here: VM 0's disk and the guest's image clean by e2fsck,
#      the image's blocks (debugfs) what vm info said last, the files' bytes
# Needs c4pc-host, c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and
# .c4pc/disk.tar (make c4pc.iso), and QEMU with KVM. QEMU=path: the emulator.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/trim; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-trim: $f is not built (make c4pc-host c4pc.iso)"; exit 1; }
done

# 1. the range checks, no QEMU needed
st=$(./c4pc-host --trim-selftest 2>&1 < /dev/null); r=$?
[ $r = 0 ] && ok "dev.c's discard: $st" || bad "dev.c's discard: $st"

. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v debugfs > /dev/null; then skip_all "a sparse guest's discards, in QEMU (no qemu-system-x86_64 with KVM, or no debugfs)"; fi

# what vm info said of sp at mark M: the MB of VM 0's disk its image takes
use () { sed -n "/^mark-$2\$/,/^mark-/p" $1 | sed -n "s|^disk /vm/sp/disk0.img 200 MB, \([0-9]*\) MB of it on VM 0's disk.*|\1|p" | head -1; }

session () {
  local mb=$1 kind=$2 n=$3 full=()
  if [ $kind = 4k ]; then
    full=("send:vm create fu 0 16 c4ix-text --full\\n" "expect:vm up fu starts it" "send:vm up fu\\n" "expect:vm2 fu: c4ix-sh" "sleep:3"
          "send:vm send fu mkfs hd0\\n" "sleep:3" "send:vm send fu mount hd0 /mnt/a\\n" "sleep:2"
          "send:vm send fu fstrim -v /mnt/a\\n" "sleep:3" "send:vm send fu echo fu-''ok\\n" "expect:vm2 fu: fu-ok"
          "send:vm stop fu -f\\n" "sleep:5")
  fi
  # (vm info's lines, each after a mark echoed here, so use() finds them)
  local info=()
  for k in 0 1 2 3 4 5; do info[$k]="send:echo mark-''$k; vm info sp; echo mark-''end\\n"; done
  rm -f $W/hd.img $W/ser.sock $W/s.txt; truncate -s ${mb}M $W/hd.img
  timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
    -serial unix:$W/ser.sock,server=on,wait=off -pidfile $W/qemu.pid \
    -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err < /dev/null &
  local q=$!
  sleep 1
  QSER_T=400 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
    "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" "send:dmesg | busybox-mmu grep made:\\n" "sleep:1" \
    "send:vm create sp 0 200 c4ix-text\\n" "expect:vm up sp starts it" \
    "send:vm up sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
    "send:vm send sp mkfs hd0\\n" "sleep:5" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
    "send:vm send sp sync\\n" "send:vm send sp echo s0-''ok\\n" "expect:vm1 sp: s0-ok" "sleep:3" "${info[0]}" "expect:mark-end" \
    "send:vm send sp 'busybox-mmu head -c 1048576 /dev/urandom > /mnt/a/r'\\n" "sleep:3" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r /mnt/a/r > /mnt/a/r8'\\n" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 /mnt/a/r8 /mnt/a/r8 > /mnt/a/big'\\n" \
    "send:vm send sp sync\\n" "send:vm send sp echo s1-''ok\\n" "expect:vm1 sp: s1-ok" "sleep:3" "${info[1]}" "expect:mark-end" \
    "send:vm send sp rm /mnt/a/big\\n" "send:vm send sp sync\\n" "send:vm send sp echo s2-''ok\\n" "expect:vm1 sp: s2-ok" "sleep:3" \
    "${info[2]}" "expect:mark-end" \
    "send:vm send sp fstrim --off /mnt/a\\n" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 /mnt/a/r8 > /mnt/a/t'\\n" "send:vm send sp sync\\n" \
    "send:vm send sp rm /mnt/a/t\\n" "send:vm send sp sync\\n" "send:vm send sp echo s3-''ok\\n" "expect:vm1 sp: s3-ok" "sleep:3" \
    "${info[3]}" "expect:mark-end" \
    "send:vm send sp fstrim -v /mnt/a\\n" "send:vm send sp fstrim --on /mnt/a\\n" "send:vm send sp echo s4-''ok\\n" "expect:vm1 sp: s4-ok" "sleep:3" \
    "${info[4]}" "expect:mark-end" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 /mnt/a/r8 > /mnt/a/again'\\n" "send:vm send sp sync\\n" \
    "send:vm send sp umount /mnt/a\\n" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
    "send:vm send sp 'busybox-mmu cat /mnt/a/r8 /mnt/a/r8 | busybox-mmu cmp - /mnt/a/again && echo cmp-same'\\n" \
    "send:vm send sp sync\\n" "send:vm send sp echo s5-''ok\\n" "expect:vm1 sp: s5-ok" "sleep:3" "${info[5]}" "expect:mark-end" \
    "${full[@]}" \
    "send:vm stop sp\\n" "expect:vm1 sp halted" "sleep:5" \
    "send:shutdown\\n" "expect:processors parked" "sleep:3" > $W/qser.out
  local st=$?
  [ -f $W/qemu.pid ] && kill "$(cat $W/qemu.pid)" 2> /dev/null; wait $q 2> /dev/null; rm -f $W/qemu.pid
  tr -d '\r' < $W/s.txt > $W/s-$n.txt
  local L="($mb MB, $kind)" T=$W/s-$n.txt
  [ $st = 0 ] && ok "$L the session, to the PC's end" || { bad "$L the session: $(cat $W/qser.out)"
    grep -v -E "^c4pc: hv: (the device lock|frames a second|vm[0-9] [a-z]+: [0-9]+k instructions)" $T | grep -n -A40 "mkdir /vm" | tail -60; }
  grep -q "made: .* blocks of $([ $kind = 4k ] && echo 4096 || echo 1024) bytes" $T && ok "$L VM 0's disk: blocks of $([ $kind = 4k ] && echo 4 || echo 1) KB" || bad "$L VM 0's disk: $(grep 'made:' $T | head -1)"
  local u0 u1 u2 u3 u4 u5
  u0=$(use $T 0); u1=$(use $T 1); u2=$(use $T 2); u3=$(use $T 3); u4=$(use $T 4); u5=$(use $T 5)
  echo "        the image on VM 0's disk, MB: empty fs $u0, 33 MB written $u1, 24 deleted $u2, 16 more (no give-back) $u3, fstrim $u4, 16 again $u5"
  if [ -n "$u0" ] && [ -n "$u1" ] && [ -n "$u2" ] && [ -n "$u3" ] && [ -n "$u4" ] && [ -n "$u5" ]; then
    [ $u1 -ge $((u0 + 30)) ] && ok "$L 33 MB written: the image grew $((u1 - u0)) MB" || bad "$L 33 MB written: $u0 -> $u1 MB"
    [ $u2 -le $((u1 - 16)) ] && ok "$L 24 MB deleted: $((u1 - u2)) MB given back to VM 0's disk as they were freed" || bad "$L 24 MB deleted: $u1 -> $u2 MB, not given back"
    [ $u3 -ge $((u2 + 12)) ] && ok "$L fstrim --off: 16 MB written and deleted stay ($u2 -> $u3 MB)" || bad "$L fstrim --off: $u2 -> $u3 MB"
    [ $u4 -le $((u3 - 12)) ] && ok "$L fstrim: $((u3 - u4)) MB given back" || bad "$L fstrim: $u3 -> $u4 MB"
    [ $u5 -ge $((u4 + 12)) ] && ok "$L 16 MB written again over what was given back: $u4 -> $u5 MB" || bad "$L written again: $u4 -> $u5 MB"
  else bad "$L vm info's lines: '$u0' '$u1' '$u2' '$u3' '$u4' '$u5'"; fi
  grep -qE "^vm1 sp: /mnt/a: [0-9]+ blocks given back" $T && ok "$L fstrim -v: $(grep -E '^vm1 sp: /mnt/a: [0-9]+ blocks given back' $T | head -1 | sed 's/^vm1 sp: //')" || bad "$L fstrim -v said nothing"
  grep -qx "vm1 sp: cmp-same" $T && ok "$L written over what was given back, mounted again: read back the same" || bad "$L the guest's cmp: not the same"
  if [ $kind = 4k ]; then
    grep -q "^vm2 fu: fstrim: /mnt/a: no disk there takes discards" $T && ok "$L a --full image: its disk takes no discards" || bad "$L the --full image: $(grep '^vm2 fu: fstrim' $T | head -1)"
  fi
  if grep -E "^vm[12] [a-z]+: .*(I/O|rror|failed|No space)" $T | grep -v mkfs > $W/err.txt; then bad "$L a guest saw an error: $(head -2 $W/err.txt)"; else ok "$L the guests saw no disk error"; fi
  if grep -E "^c4pc: hv: vm1: (VM 0's blocks for a sparse MB|a sparse MB could not)" $T > $W/err.txt; then bad "$L hv: $(head -1 $W/err.txt)"; else ok "$L hv: every piece made and written at the first ask"; fi
  # read back here
  e2fsck -fn $W/hd.img > $W/fsck0.txt 2>&1 && ok "$L e2fsck finds VM 0's disk clean" || { bad "$L e2fsck on VM 0's disk"; tail -4 $W/fsck0.txt; }
  rm -f $W/g.img $W/r8 $W/again
  debugfs -R "dump /sp/disk0.img $W/g.img" $W/hd.img 2> /dev/null
  local blocks; blocks=$(debugfs -R "stat /sp/disk0.img" $W/hd.img 2> /dev/null | sed -n 's/.*Blockcount: \([0-9]*\).*/\1/p' | head -1)
  e2fsck -fn $W/g.img > $W/fsck1.txt 2>&1 && ok "$L e2fsck finds the guest's image clean" || { bad "$L e2fsck on the guest's image"; tail -4 $W/fsck1.txt; }
  for f in r8 again; do debugfs -R "dump /$f $W/$f" $W/g.img 2> /dev/null; done
  cat $W/r8 $W/r8 2> /dev/null | cmp -s - $W/again && [ "$(stat -c %s $W/r8 2> /dev/null)" = 8388608 ] && ok "$L r8 and again, read here: as written" || bad "$L r8/again read here: not as written"
  # (the image's blocks, data and the file's indirect ones, against vm info's data MB: 2 MB of room)
  [ -n "$blocks" ] && [ -n "$u5" ] && [ $((blocks / 2048)) -le $((u5 + 2)) ] && [ $((blocks / 2048 + 1)) -ge $u5 ] &&
    ok "$L the image's blocks on VM 0's disk: $((blocks / 2048)) MB, as vm info said ($u5)" || bad "$L the image's blocks: '$blocks' sectors, vm info $u5 MB"
  rm -f $W/hd.img $W/g.img $W/r8 $W/again
}
session 512 4k a
session 448 1k b
[ $fail = 0 ] || exit 1
exit 0
