#!/bin/bash
# test-c4pc-mixed.sh -- 32-bit and 64-bit machines in one hypervisor
# (plan-mixedword; docs/c4pc-hypervisor.md "Two words"; make
# test-c4pc-mixed), in QEMU as test-c4pc-place.sh runs: c4pcw64.elf --hv
# with KVM on 4 processors, VM 0 the 64-bit C4IX at its text console on
# COM1, the C4PC disc in its CD drive. Driven over COM1 (qser.py):
#   - b, 64-bit C4IX at its text console (vm create), and a, the 32-bit
#     one (vm create ... bits=32: the 32-bit systems copied from the disc
#     then, vm.cfg's bits 32): both up at once, INFO says each one's word
#     (bits 32, bits 64), each answers at its console
#   - a's disk (vm mkdisk): mkfs, a file written and read back, by a
#   - the switch: a pings b, b pings a
#   - both stopped, a started again: it answers, its file still there
#   - a game, 32-bit: Doom's demo in a, attached (the games' accelerators
#     are the 32-bit engine's): its frames a second from the 30 s reports
#   - two of 2 CPUs at once, p 32-bit and q 64-bit: both started, both
#     answer
#   - vm games (the desktop's Games icon): machine games made, a 32-bit
#     C4IX at its desktop (384 MB, no disk), started, and Machines asked for
#     its view; again: shown, not made again; vm games --dos: games-dos, the
#     32-bit C4DOS, made and started
# Needs c4pcw64.elf (with the 32-bit engine), c4pc.iso, .c4pc/disk64/c4ix.c4r
# and .c4pc/disk64.tar (make c4pc.iso), and QEMU with KVM.
#   QEMU=path    the emulator
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/mixed; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pcw64.elf c4pc.iso .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar; do
  [ -f $f ] || { echo "test-c4pc-mixed: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "32- and 64-bit machines in QEMU (no qemu-system-x86_64 with KVM)"; fi
accel="-accel kvm -cpu host"
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt; truncate -s 2G $W/hd.img
timeout 900 "$Q" $accel -smp 4 -m ${QEMU_MEM:-2048} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pcw64.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=120 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm create a 0 64 c4ix-text bits=32\\n" "expect:vm up a starts it" \
  "send:cat /vm/a/vm.cfg\\n" "expect:autostart" "sleep:1" \
  "send:vm up b\\n" "expect:b: c4ix-sh" "send:vm up a\\n" "expect:a: c4ix-sh" "sleep:2" \
  "send:vm info a\\n" "expect:bits " "sleep:1" "send:vm info b\\n" "expect:bits " "sleep:1" \
  "send:vm send a echo a-answers\\n" "expect:a: a-answers" \
  "send:vm send b echo b-answers\\n" "expect:b: b-answers" \
  "send:vm send a mkfs hd0\\n" "sleep:5" "send:vm send a mount hd0 /mnt\\n" "sleep:2" \
  "send:vm send a echo kept-by-a \">\" /mnt/f\\n" "sleep:1" "send:vm send a sync\\n" "sleep:1" \
  "send:vm send a cat /mnt/f\\n" "expect:a: kept-by-a" \
  "send:vm send a ping -c 3 b\\n" "expect:a: rtt min" \
  "send:vm send b ping -c 3 a\\n" "expect:b: rtt min" \
  "send:vm stop a\\n" "expect:a halted" "send:vm stop b\\n" "expect:b halted" "sleep:2" \
  "send:vm up a\\n" "expect:a: c4ix-sh" "sleep:2" \
  "send:vm send a mount hd0 /mnt\\n" "sleep:2" "send:vm send a cat /mnt/f\\n" "expect:a: kept-by-a" \
  "send:vm send a doom\\n" "expect:a: I_InitGraphics: DOOM screen size" "note:attach a" "send:vm attach a\\n" "sleep:65" "note:attach a over" \
  "mon:sendkey ctrl-alt-home" "sleep:2" "send:vm stop a -f\\n" "expect:a halted" "sleep:1" \
  "send:vm create p 0 0 c4ix-text cpus=2 bits=32\\n" "expect:vm up p starts it" \
  "send:vm create q 0 0 c4ix-text cpus=2\\n" "expect:vm up q starts it" \
  "send:vm up p\\n" "expect:p: c4ix-sh" "send:vm up q\\n" "expect:q: c4ix-sh" "sleep:3" \
  "send:vm send p cat /proc/cpuinfo\\n" "sleep:2" "send:vm send q cat /proc/cpuinfo\\n" "sleep:2" \
  "send:vm send p echo p-answers\\n" "expect:p: p-answers" "send:vm send q echo q-answers\\n" "expect:q: q-answers" \
  "send:vm stop p\\n" "expect:p halted" "send:vm stop q\\n" "expect:q halted" "sleep:1" \
  "send:vm games\\n" "expect:vm: games: Machines shows it" "expect:games: desktop: running" "sleep:2" \
  "send:vm info games\\n" "expect:bits " "sleep:1" "send:cat /vm/games/vm.cfg\\n" "expect:autostart" "sleep:1" \
  "send:vm games\\n" "expect:vm: games: Machines shows it" "sleep:1" \
  "send:vm stop games -f\\n" "expect:games halted" "sleep:1" \
  "send:vm games --dos\\n" "expect:vm: games-dos: Machines shows it" "expect:games-dos: Welcome to C4DOS" "sleep:2" \
  "send:vm info games-dos\\n" "expect:bits " "sleep:1" \
  "send:vm stop games-dos -f\\n" "expect:games-dos halted" "sleep:1" \
  "send:shutdown\\n" "sleep:30" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
has "b, 64-bit, at its console" "b: c4ix-sh"
has "a, 32-bit, at its console" "a: c4ix-sh"
[ "$(grep -a -A40 "vm info a" $L | grep -am1 "^bits ")" = "bits 32" ] && ok "INFO: a's word is 32" || bad "INFO: a's word ($(grep -a -A40 "vm info a" $L | grep -am1 "^bits "))"
[ "$(grep -a -A40 "vm info b" $L | grep -am1 "^bits ")" = "bits 64" ] && ok "INFO: b's word is 64" || bad "INFO: b's word ($(grep -a -A40 "vm info b" $L | grep -am1 "^bits "))"
sed -n '/cat \/vm\/a\/vm.cfg/,/^autostart/p' $L > $W/acfg.txt
grep -qax "bits 32" $W/acfg.txt && grep -qax "kernel /vm/images/c4ix32.c4r" $W/acfg.txt && ok "vm create ... bits=32: vm.cfg's bits 32, the 32-bit kernel" || bad "a's vm.cfg ($(tr '\n' ' ' < $W/acfg.txt))"
grep -qaF "vm: /vm/images/c4ix32.c4r (" $L && ok "the 32-bit systems copied from the disc the first time" || bad "no copy of /vm/images/c4ix32.c4r said"
has "a answers" "a: a-answers"
has "b answers" "b: b-answers"
[ "$(grep -ac "a: kept-by-a" $L)" -ge 2 ] && ok "a's disk: written, and read back after a's restart" || bad "a's file ($(grep -ac "a: kept-by-a" $L) times)"
has "a pinged b" "a: 3 packets transmitted, 3 received, 0% packet loss"
has "b pinged a" "b: 3 packets transmitted, 3 received, 0% packet loss"
# Doom in the 32-bit guest, attached: its display's frames a second (hv.c's
# report: "vmN drew F"), the reports while it was attached: between the
# "@@ attach a" and "@@ attach a over" lines qser wrote (Doom's output can
# split the echo of "vm attach a" itself)
id=$(sed -n '1,/^@@ attach a$/p' $L | grep -aoE "vm[0-9]+ a: " | tail -1 | grep -oE "[0-9]+")
f=$(sed -n '/^@@ attach a$/,/^@@ attach a over$/p' $L | grep -a "frames a second" | grep -oE "vm$id [0-9]+" | grep -oE "[0-9]+$" | sort -n | tail -1)
[ -n "$f" ] && [ "$f" -ge 10 ] && ok "Doom in the 32-bit guest, attached: $f frames a second" || bad "Doom in the 32-bit guest: frames a second '$f' (10 at least)"
has "p, 32-bit, of 2 CPUs" "p: c4ix-sh"
has "q, 64-bit, of 2 CPUs" "q: c4ix-sh"
has "p answers" "p: p-answers"
has "q answers" "q: q-answers"
grep -qaE "vm[0-9]+ p started, [0-9]+ MB" $L && grep -qaE "vm[0-9]+ q started, [0-9]+ MB" $L && ok "p and q started" || bad "p or q did not start"
has "vm games: made, started, shown" "vm: games: Machines shows it"
has "games: C4IX's desktop running" "games: desktop: running"
sed -n '/cat \/vm\/games\/vm.cfg/,/^autostart/p' $L > $W/gcfg.txt
grep -qax "system c4ix" $W/gcfg.txt && grep -qax "bits 32" $W/gcfg.txt && grep -qax "mb 384" $W/gcfg.txt && grep -qax "args --desktop --no-top" $W/gcfg.txt && ! grep -qa "^disk " $W/gcfg.txt \
  && ok "games: a 32-bit C4IX desktop, 384 MB, no disk of its own" || bad "games's vm.cfg ($(tr '\n' ' ' < $W/gcfg.txt))"
[ "$(grep -a -A40 "vm info games$" $L | grep -am1 "^bits ")" = "bits 32" ] && ok "INFO: games is 32-bit" || bad "INFO: games's word ($(grep -a -A40 "vm info games$" $L | grep -am1 "^bits "))"
[ "$(grep -ac "c4pc: hv: vm[0-9]* games made" $L)" = 1 ] && [ "$(grep -ac "vm: games: Machines shows it" $L)" -ge 2 ] && ok "vm games again: shown, not made again" || bad "vm games again ($(grep -ac "games made" $L) made)"
has "vm games --dos: games-dos made, started, shown" "vm: games-dos: Machines shows it"
has "games-dos: C4DOS at its console" "games-dos: Welcome to C4DOS"
[ "$(grep -a -A40 "vm info games-dos" $L | grep -am1 "^bits ")" = "bits 32" ] && ok "INFO: games-dos is 32-bit" || bad "INFO: games-dos's word ($(grep -a -A40 "vm info games-dos" $L | grep -am1 "^bits "))"
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)|did not boot|not 64-bit|not 32-bit" $L && { bad "a panic, a fault or a refusal:"; grep -aE "panic|fault|killing|did not boot|not 64-bit|not 32-bit" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-mixed: passed" || echo "test-c4pc-mixed: FAILED (the serial log: $L)"
exit $fail
