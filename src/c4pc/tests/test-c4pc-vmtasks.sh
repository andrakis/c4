#!/bin/bash
# test-c4pc-vmtasks.sh -- guests' kernels report their tasks to VM 0 (C4IX
# sched.c's tr_tick, the hypervisor's C_TASKS 52) and `vm tasks` shows
# them (docs/c4pc-vmtop.md, plan-vmtop V2). In QEMU, c4pcw64.elf --hv as
# test-c4pc-mixed.sh runs it: VM 0 the 64-bit C4IX at its text console on
# COM1; a, a 32-bit guest, and b, a 64-bit one, on this tree's kernels; c, a
# 32-bit guest on the C4PC disc's kernel (an older one, which reports none).
# a and b run src/c4ix/tests/spin.c from their disks: a task that spins,
# and one named, and run with arguments, with terminal escapes. Checks:
#   - vm tasks a, b: a fresh record (under 3 s old), 32-bit and 64-bit; init
#     there as root; spin running, its command line; the escape-named task
#     cleaned to '?' in its name and command line; no escape of a guest's on
#     VM 0's console
#   - vm tasks c: "its kernel does not report them"
#   - b paused: its tasks as of the pause, said so, older than the pause
#   - a stopped: none (not running)
# Needs c4pcw64.elf, c4ix.c4r, .c4pc/kernel/c4ix32.c4r, .c4pc/disk64.tar,
# .c4pc/d64/lib, c4pc.iso and its files in .c4pc/iso/boot (VM 0's disk is
# given the disc's systems, so vm create copies none), QEMU with KVM, mke2fs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/vmtasks; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
I=.c4pc/iso/boot
for f in c4pcw64.elf c4ix.c4r .c4pc/kernel/c4ix32.c4r .c4pc/disk64.tar .c4pc/d64/lib/libc4ix.c4s .c4pc/lib/libc4ix.c4s c4pc.iso \
         $I/c4ix32.c4r $I/disk.tar $I/c4ix64.c4r $I/disk64.tar c4sc-host c4rlink c4sc-host32 c4rlink32; do
  [ -f $f ] || { echo "test-c4pc-vmtasks: $f is not built (make c4pcw64.elf c4ix.c4r .c4pc/kernel/c4ix32.c4r c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v mke2fs > /dev/null; then skip_all "guests' tasks for VM 0 (vm tasks), in QEMU (no qemu-system-x86_64 with KVM, or no e2fsprogs)"; fi

# spin at both words, each guest's disk with its own; vm as this tree has it
# (VM 0's /bin/vm is the disc's), the two kernels; VM 0's disk with them
# and the disc's systems
rm -rf $W/src $W/ga $W/gb $W/hd.img $W/ser.sock $W/s.txt; mkdir -p $W/src/images/or1k $W/ga $W/gb
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/spin.c $W/s32.c4o > /dev/null &&
  ./c4rlink32 $W/s32.c4o -l .c4pc/lib/libc4ix.c4s -o $W/ga/spin.c4r > /dev/null || { echo "  FAIL  spin (32) did not build"; exit 1; }
./c4sc-host -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/spin.c $W/s64.c4o > /dev/null &&
  ./c4rlink $W/s64.c4o -l .c4pc/d64/lib/libc4ix.c4s -o $W/gb/spin.c4r > /dev/null || { echo "  FAIL  spin (64) did not build"; exit 1; }
./c4sc-host -c 400000 compile -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/user/vm.c $W/vm.c4o > /dev/null &&
  ./c4rlink $W/vm.c4o -l .c4pc/d64/lib/libc4ix.c4s -o $W/src/vm.c4r > /dev/null || { echo "  FAIL  vm did not build"; exit 1; }
chmod 755 $W/ga/spin.c4r $W/gb/spin.c4r $W/src/vm.c4r
mke2fs -q -t ext2 -b 1024 -d $W/ga $W/src/ga.img 8M && mke2fs -q -t ext2 -b 1024 -d $W/gb $W/src/gb.img 8M || { echo "  FAIL  mke2fs (the guests' disks)"; exit 1; }
cp .c4pc/kernel/c4ix32.c4r $W/src/k32.c4r; cp c4ix.c4r $W/src/k64.c4r
# a's and b's kernels: a line put ahead of what vm create writes (the first
# kernel line is the one vm up reads; VM 0's busybox has no sed)
echo 'kernel /vm/k32.c4r' > $W/src/ka.txt; echo 'kernel /vm/k64.c4r' > $W/src/kb.txt
cp $I/c4ix32.c4r $W/src/images/c4ix32.c4r; cp $I/disk.tar $W/src/images/c4ix.tar
cp $I/c4ix64.c4r $W/src/images/c4ix64.c4r; cp $I/disk64.tar $W/src/images/c4ix64.tar
for f in c4ke32.c4r c4dos32.c4r c4dos.tar c4ke64.c4r c4ke64.tar c4dos64.c4r c4dos64.tar; do cp $I/images/$f $W/src/images/; done
cp $I/or1k/* $W/src/images/or1k/
mke2fs -q -t ext2 -b 4096 -d $W/src $W/hd.img 1G || { echo "  FAIL  mke2fs"; exit 1; }
timeout 900 "$Q" -accel kvm -cpu host -smp 4 -m ${QEMU_MEM:-2048} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -pidfile $W/qemu.pid \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pcw64.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd "c4ix.c4r,.c4pc/disk64.tar drive" 2> $W/qemu.err < /dev/null &
q=$!
sleep 1
V=/vm/vm.c4r
QSER_T=600 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create a 0 8 c4ix-text bits=32 --full\\n" "expect:vm up a starts it" \
  "send:vm create b 0 8 c4ix-text --full\\n" "expect:vm up b starts it" \
  "send:vm create c 0 4 c4ix-text bits=32 --full\\n" "expect:vm up c starts it" \
  "send:cp /vm/ga.img /vm/a/disk0.img && cp /vm/gb.img /vm/b/disk0.img && echo disks-''copied\\n" "expect:disks-copied" \
  "send:cat /vm/ka.txt /vm/a/vm.cfg > /vm/a/n.cfg && cp /vm/a/n.cfg /vm/a/vm.cfg && cat /vm/kb.txt /vm/b/vm.cfg > /vm/b/n.cfg && cp /vm/b/n.cfg /vm/b/vm.cfg && echo cfg-''done\\n" "expect:cfg-done" \
  "send:vm up a\\n" "expect:a: c4ix-sh" "send:vm up b\\n" "expect:b: c4ix-sh" "send:vm up c\\n" "expect:c: c4ix-sh" "sleep:2" \
  "send:vm send a mount hd0 /mnt\\n" "send:vm send b mount hd0 /mnt\\n" "sleep:2" \
  "send:vm send a '/mnt/spin.c4r &'\\n" "send:vm send a /mnt/spin.c4r evil\\n" "expect:a: spin: evil is" \
  "send:vm send b '/mnt/spin.c4r &'\\n" "send:vm send b /mnt/spin.c4r evil\\n" "expect:b: spin: evil is" "sleep:3" \
  "send:echo mark-''a; $V tasks a; echo mark-''aend\\n" "expect:mark-aend" \
  "send:echo mark-''b; $V tasks b; echo mark-''bend\\n" "expect:mark-bend" \
  "send:echo mark-''c; $V tasks c; echo mark-''cend\\n" "expect:mark-cend" \
  "send:vm pause b\\n" "sleep:5" \
  "send:echo mark-''p; $V tasks b; echo mark-''pend\\n" "expect:mark-pend" \
  "send:vm resume b\\n" "sleep:1" "send:vm stop a -f\\n" "expect:a halted" "sleep:2" \
  "send:echo mark-''s; $V tasks a; echo mark-''send\\n" "expect:mark-send" \
  "send:vm stop b -f\\n" "send:vm stop c -f\\n" "sleep:3" "send:shutdown\\n" "sleep:20" > $W/qser.out
st=$?
[ -f $W/qemu.pid ] && kill "$(cat $W/qemu.pid)" 2> /dev/null; wait $q 2> /dev/null; rm -f $W/qemu.pid
tr -d '\r' < $W/s.txt > $W/t.txt
T=$W/t.txt
part () { sed -n "/^mark-$1\$/,/^mark-$2\$/p" $T; }
[ $st = 0 ] && ok "the session" || { bad "the session: $(cat $W/qser.out)"; grep -v -E "^c4pc: hv: (the device lock|frames a second|vm[0-9] [a-z]+: [0-9]+k instructions)" $T | tail -30; }
for g in a b; do
  part $g ${g}end > $W/$g.txt
  [ $g = a ] && w=32 || w=64
  age=$(sed -n "s/^vm [0-9] $g: [0-9]* of [0-9]* tasks, $w-bit, [0-9]* CPUs, as of \([0-9]*\) ms ago\$/\1/p" $W/$g.txt)
  [ -n "$age" ] && [ "$age" -lt 3000 ] && ok "$g ($w-bit): its kernel's record, $age ms old" || bad "$g: $(head -2 $W/$g.txt | tr '\n' '|')"
  grep -qE ' 0 [RSD] +-?[0-9]+ +[0-9]+ +-?[0-9]+ init ' $W/$g.txt && ok "$g: init, root's" || bad "$g: no init: $(grep -c . $W/$g.txt) lines"
  grep -qE ' 0 R +-?[0-9]+ +[0-9]+ +-?[0-9]+ spin\.c4r +/mnt/spin\.c4r$' $W/$g.txt && ok "$g: spin running, its command line" || bad "$g: spin: $(grep spin $W/$g.txt | tr '\n' '|')"
  grep -qE ' 0 [RS] +-?[0-9]+ +[0-9]+ +-?[0-9]+ \?\[31mevil\? +/mnt/\?\[31mevil\? loop \?\]0;pwned\?$' $W/$g.txt &&
    ok "$g: the escape-named task, its name and command line cleaned" || bad "$g: the escape-named task: $(grep evil $W/$g.txt | tr '\n' '|')"
done
if grep -q "$(printf '\033')\]0;pwned" $T; then bad "a guest's escape reached VM 0's console"; else ok "no guest's escape on VM 0's console"; fi
part c cend > $W/c.txt
grep -qE '^vm [0-9] c: no tasks reported \(its kernel does not report them\)$' $W/c.txt && ok "c (the disc's kernel): does not report" || bad "c: $(tr '\n' '|' < $W/c.txt)"
part p pend > $W/p.txt
pa=$(sed -n 's/^vm [0-9] b: [0-9]* of [0-9]* tasks, 64-bit, [0-9]* CPUs, as of \([0-9]*\) ms ago, paused$/\1/p' $W/p.txt)
[ -n "$pa" ] && [ "$pa" -ge 4000 ] && grep -q 'spin\.c4r' $W/p.txt && ok "b paused: its tasks as of the pause, $pa ms old" || bad "b paused: $(head -2 $W/p.txt | tr '\n' '|')"
part s send > $W/s2.txt
grep -qE '^vm [0-9] a: no tasks reported \(not running\)$' $W/s2.txt && ok "a stopped: none" || bad "a stopped: $(tr '\n' '|' < $W/s2.txt)"
rm -f $W/hd.img
[ $fail = 0 ] || exit 1
exit 0
