#!/bin/bash
# test-c4pc-hvsoft.sh -- a request the hypervisor cannot meet fails, and the PC goes on (pc/soft.h,
# docs/c4pc-hypervisor.md "Failing softly"; make test-c4pc-hvsoft), in QEMU with KVM: c4pcw64.elf
# --hv --hv-trace 2 --hv-trace-test on 4 processors in 1280 MB, VM 0 the 64-bit C4IX on COM1. w
# (128 MB) runs throughout; after each failure VM 0 answers and so does w:
#   - big (900 MB) up: no room for it, refused
#   - t's start with its Nth allocation failing (vm trace fail start N t), for several N: each
#     refused, what it took given back
#   - a command failing (the SETUP that makes t): refused, t's slot as it was
#   - t's turn with an allocation failing (a file it opens), and with a CPU exception in c4pc
#     (vm trace fault t): t stopped, status 70
#   - then t up again, and the heap's free memory where it was before the failures
#   - last, a stop of c4pc's own (vm trace fatal) at VM 0's text console: the halt
#     screen on the display (QEMU's screendump), the PC held stopped
# Needs c4pcw64.elf, c4pc.iso, .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar, and QEMU with KVM.
#   HVT_ELF, HVT_ISO, HVT_KERNEL, HVT_DISK   other files than those (a trial)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/hvsoft; mkdir -p $W
ELF=${HVT_ELF:-c4pcw64.elf} ISO=${HVT_ISO:-c4pc.iso} K=${HVT_KERNEL:-.c4pc/disk64/c4ix.c4r} D=${HVT_DISK:-.c4pc/disk64.tar}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in $ELF $ISO $K $D; do
  [ -f $f ] || { echo "test-c4pc-hvsoft: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "failing softly in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt; truncate -s 2G $W/hd.img
timeout 1500 "$Q" -accel kvm -cpu host -smp 4 -m 1280 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=$ISO,media=cdrom,if=ide,index=2 \
  -kernel $ELF -append "--hv --mmu --no-store --gui 1024x768 --hv-trace 2 --hv-trace-test -- --no-top" \
  -initrd "$K,$D drive" 2> $W/qemu.err &
q=$!
# after each: VM 0 and w answer (a word of their own each time)
alive () { printf '%s\n' "send:\\n" "sleep:1" "send:echo vm0-\"$1\"\\n" "expect:vm0-$1" "send:vm send w echo w-\"$1\"\\n" "expect:w: w-$1" "sleep:1"; }
mapfile -t steps < <(
  printf '%s\n' "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm images\\n" "sleep:5" "send:echo images-\"done\"\\n" "expect:images-done" \
    "send:vm create w 128 0 c4ix-text\\n" "expect:vm up w starts it" \
    "send:vm create t 64 0 c4ix-text\\n" "expect:vm up t starts it" \
    "send:vm create big 900 0 c4ix-text\\n" "expect:vm up big starts it" \
    "send:vm up w\\n" "expect:w: c4ix-sh" "sleep:3" "note:heap before"
  printf '%s\n' "note:big" "send:vm up big\\n" "expect:big did not start" "sleep:2"; alive big
  for n in 1 2 3 5 8 12 20 30; do
    printf '%s\n' "note:start $n" "send:vm trace fail start $n t\\n" "expect:from now in a start fails" "send:vm up t\\n" "expect:c4ix@control" "sleep:8"
    printf '%s\n' "send:\\n" "send:vm stop t -f\\n" "sleep:3"; alive s$n
  done
  printf '%s\n' "note:command" "send:vm trace fail command 1 48\\n" "expect:from now in a command fails" "send:vm up t\\n" "expect:t was not made" "sleep:2" \
    "send:vm list\\n" "expect:control" "sleep:2"; alive cmd
  printf '%s\n' "note:turn" "send:vm up t\\n" "expect:t: c4ix-sh" "sleep:3" "send:vm trace fail turn 1 t\\n" "expect:from now in a turn fails" \
    "send:vm send t cat /etc/motd /etc/profile /bin/nc\\n" "sleep:2" "send:vm send t ls /usr/bin /lib\\n" "sleep:2" "send:vm send t hostname\\n" "expect:t halted, status 70" "sleep:2"; alive turn
  printf '%s\n' "note:fault" "send:vm up t\\n" "expect:t: c4ix-sh" "sleep:3" "send:vm trace fault t\\n" "expect:next turn faults" "expect:t halted, status 70" "sleep:2"; alive fault
  printf '%s\n' "note:again" "send:vm up t\\n" "expect:t: c4ix-sh" "sleep:3" "send:vm send t echo t-\"again\"\\n" "expect:t: t-again" \
    "send:vm stop t\\n" "expect:t halted" "sleep:3" "note:heap after" "send:vm list\\n" "expect:control" "sleep:2" \
    "note:halt" "send:vm trace fatal\\n" "expect:what failed is on the screen" "sleep:2" "mon:screendump $PWD/$W/halt.ppm" "sleep:2")
QSER_T=240 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "${steps[@]}" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
grep -a "^hvt [0-9]* [0-9]* c[0-9]* " $L | awk '!seen[$2]++' > $W/t.txt
T=$W/t.txt
[ $st = 0 ] && ok "every step's answer came (VM 0 and w answered after each failure)" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
n_alive=$(grep -ac "^vm[0-9]* w: w-" $L)
[ "$n_alive" -ge 12 ] && ok "w answered after each of the $n_alive failures" || bad "w answered $n_alive times (12 wanted)"
grep -qaE "no room for vm[0-9]+'s memory" $L && grep -qaE "big did not start: not memory enough" $L && ok "big: no room, refused" || bad "big's refusal"
ns=$(grep -ac " soft: start the start of vm[0-9] t: " $T)
nr=$(grep -ac " start vm[0-9] t: no room for its arena" $T)
[ $((ns + nr)) -ge 5 ] && ok "t's start failed softly $((ns + nr)) times ($ns in its steps, $nr its arena)" || bad "t's start failed softly $((ns + nr)) times (5 wanted)"
grep -qaE "soft: command the command SETUP: c4pc: out of host memory; refused \(-2\), the books as they were" $T && ok "a command failing: refused, the books as they were" || bad "no soft command line"
grep -qaE "t was not made \(-2" $L && ok "vm says the command was refused" || bad "vm's answer to the refused SETUP"
sed -n '/^@@ turn$/,/^@@ fault$/p' $L | grep -qaE "soft: turn vm[0-9] t: c4pc: out of host memory; it is stopped, status 70" && ok "t's turn: an allocation failed, t stopped (70)" || bad "t's turn failure"
sed -n '/^@@ fault$/,/^@@ again$/p' $L | grep -qaE "soft: turn vm[0-9] t: c4pc: CPU exception 6 \(invalid opcode\)" && ok "t's turn: a CPU exception in c4pc, t stopped" || bad "t's CPU exception"
sed -n '/^@@ again$/,$p' $L | grep -qaE "^vm[0-9]+ t: t-again" && ok "t up again afterwards" || bad "t did not come up again"
# the heap: what the failures took was given back -- the free memory below 4 GB once t's slot is
# deleted (its image and boot archive with it) the same after every failure as after big's
f0=$(grep -aE " deleted vm[0-9] big" $T | head -1 | grep -aoE "low free [0-9]+" | grep -oE "[0-9]+")
grep -aE " deleted vm[0-9] t" $T | grep -aoE "low free [0-9]+" | grep -oE "[0-9]+" > $W/dels.txt
nd=$(wc -l < $W/dels.txt); lo=$(sort -n $W/dels.txt | head -1)
[ -n "$f0" ] && [ "$nd" -ge 8 ] && [ $((f0 - lo)) -le 4 ] && ok "the heap: $f0 MB free before the failures, at least $lo MB after each of $nd" || bad "the heap: before '$f0', after ($(tr '\n' ' ' < $W/dels.txt)) MB"
sed -n '1,/^@@ heap after$/p' $L | grep -aqE "other processors parked|Halting" && { bad "the PC stopped:"; grep -aE "other processors parked|Halting" $L | head -3; }
grep -aqE "panic" $L && { bad "a panic:"; grep -a panic $L | head -3; }
hs=$(python3 src/c4pc/tests/halt-screen.py $W/halt.ppm 2>&1) && ok "a stop of c4pc's own: the halt screen on the display, at VM 0's text console ($hs)" || bad "the halt screen ($hs)"
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] && echo "test-c4pc-hvsoft: passed" || echo "test-c4pc-hvsoft: FAILED (the serial log: $L)"
exit $fail
