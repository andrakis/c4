#!/bin/bash
# test-c4pc-hvtrace.sh -- the hypervisor's trace (pc/hvt.h, docs/c4pc-hypervisor.md
# "The trace"; make test-c4pc-hvtrace), and the `vm up` that stopped Cyron's PC
# (2027-01-01), in QEMU with KVM: c4pcw64.elf --hv --hv-trace 2 --hv-trace-test on 4
# processors in 2560 MB, VM 0 the 64-bit C4IX on COM1, driven by qser.py:
#   - w (512 MB) up; r (768 MB: a 1 GB arena) up and stopped; s (64 MB) started in the
#     room r left; r up again: it starts (until 2027-01-01 s's arena could take the
#     hole r's left, pc_room said there was room all told, and machine_new stopped the
#     PC: "out of host memory", every processor halted)
#   - r up and down three times more: the heap's largest block and its free memory
#     the same after each (a start's MMU tables given back, the arena in its hole)
#   - p, 2 CPUs on processors of their own (placement off, w on 0): par_start_on
#   - each step of a start in the trace, in order, with its processor; each command
#     with its answer; `vm trace` shows the ring; at level 2 each line on COM1 too,
#     at level 0 none
#   - vm trace fatal (--hv-trace-test), w attached to the screen: the PC stops as
#     plat_fatal stops it, COM1 has the reason, the trace's last lines and the heap,
#     and the screen (QEMU's screendump) the halt screen, painted over w's
# Needs c4pcw64.elf, c4pc.iso, .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make
# c4pc.iso), and QEMU with KVM.
#   QEMU=path    the emulator
#   HVT_ELF, HVT_ISO, HVT_KERNEL, HVT_DISK   other files than those (a trial)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/hvtrace; mkdir -p $W
ELF=${HVT_ELF:-c4pcw64.elf} ISO=${HVT_ISO:-c4pc.iso} K=${HVT_KERNEL:-.c4pc/disk64/c4ix.c4r} D=${HVT_DISK:-.c4pc/disk64.tar}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in $ELF $ISO $K $D; do
  [ -f $f ] || { echo "test-c4pc-hvtrace: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the hypervisor's trace in QEMU (no qemu-system-x86_64 with KVM)"; fi
rm -f $W/hd.img $W/ser.sock $W/mon.sock $W/s.txt; truncate -s 2G $W/hd.img
timeout 1500 "$Q" -accel kvm -cpu host -smp 4 -m 2560 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=$ISO,media=cdrom,if=ide,index=2 \
  -kernel $ELF -append "--hv --mmu --no-store --gui 1024x768 --hv-trace 2 --hv-trace-test -- --no-top" \
  -initrd "$K,$D drive" 2> $W/qemu.err &
q=$!
up () { printf '%s\n' "send:\\n" "sleep:1" "send:vm up $1\\n" "expect:$1: c4ix-sh" "sleep:3"; }
down () { printf '%s\n' "send:\\n" "sleep:1" "send:vm stop $1\\n" "expect:$1 halted" "sleep:3"; }
mapfile -t steps < <(
  printf '%s\n' "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm images\\n" "sleep:5" "send:echo images-\"done\"\\n" "expect:images-done" \
    "send:vm create w 512 0 c4ix-text\\n" "expect:vm up w starts it" \
    "send:vm create r 768 0 c4ix-text\\n" "expect:vm up r starts it" \
    "send:vm create s 64 0 c4ix-text\\n" "expect:vm up s starts it" \
    "send:vm create p 64 0 c4ix-text cpus=2\\n" "expect:vm up p starts it"
  up w
  printf '%s\n' "note:r first"; up r; down r
  printf '%s\n' "note:s in r's room"; up s
  printf '%s\n' "note:r again"; up r; down r; down s
  for i in 1 2 3; do printf '%s\n' "note:cycle $i"; up r; down r; done
  printf '%s\n' "note:p" "send:vm place off\\n" "sleep:1" "send:vm place w 0\\n" "sleep:2"; up p; down p
  printf '%s\n' "send:vm place auto\\n" "sleep:2"
  printf '%s\n' "note:level 0" "send:vm trace 0\\n" "expect:trace level 0" "sleep:1"; up s; down s
  printf '%s\n' "send:vm trace 2\\n" "expect:trace level 2" "note:level 2" "sleep:1"
  printf '%s\n' "send:vm trace\\n" "expect:polled commands not kept" "sleep:2"
  printf '%s\n' "note:fatal" "send:vm trace fatal 8\\n" "expect:trace fatal in 8 s" "send:vm attach w\\n" "sleep:2" "expect:(end of the trace)" "expect:what failed is on the screen" "sleep:2" \
    "mon:screendump $PWD/$W/halt.ppm" "sleep:2")
QSER_T=300 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "${steps[@]}" > $W/qser.out
st=$?
sleep 2
kill -0 $q 2> /dev/null && { held=1; kill $q; } || held=0
wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
# the trace's own lines: the first copy of each (the fatal dump writes them again)
grep -a "^hvt [0-9]* [0-9]* c[0-9]* " $L | awk '!seen[$2]++' > $W/t.txt
T=$W/t.txt
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaE -- "$2" $T && ok "$1" || bad "$1 ('$2')"; }
[ "$(wc -l < $T)" -gt 40 ] && ok "the trace on COM1: $(wc -l < $T) lines" || bad "the trace on COM1: $(wc -l < $T) lines"
id_r=$(grep -aoE "made vm[0-9]+ r:" $T | head -1 | grep -oE "[0-9]+")
id_s=$(grep -aoE "made vm[0-9]+ s:" $T | head -1 | grep -oE "[0-9]+")
id_p=$(grep -aoE "made vm[0-9]+ p:" $T | head -1 | grep -oE "[0-9]+")
# a start's steps, in order: r's first
sed -n "/ start vm$id_r r: 768 MB/,/ first slice vm$id_r r/{p;/ first slice vm$id_r r/q}" $T | awk '
  / stall: / || / cmd / { next }
  / start vm[0-9]+ r: 768 MB/ { printf "asked|"; next } / start vm[0-9]+ r: arena at/ { printf "arena|"; next }
  / start vm[0-9]+ r: mmu / { printf "mmu|"; next } / start vm[0-9]+ r: booting/ { printf "image|"; next }
  / started vm[0-9]+ r/ { printf "running|"; next } / first slice vm[0-9]+ r/ { printf "first|"; next } { printf "?|" }' > $W/order.txt
order=$(cat $W/order.txt)
[ "$order" = "asked|arena|mmu|image|running|first|" ] \
  && ok "r's start in the trace: memory asked, arena, MMU and processor, image, running, first slice" || bad "r's start in the trace: '$order'"
has "its arena's size said, and the heap" "start vm$id_r r: 768 MB, its arena 1024 MB, cpus 1, from its archive; heap: low free [0-9]+ MB, largest [0-9]+ MB"
has "its processor and the pool's count" "start vm$id_r r: mmu yes; processor [23]; placement auto; the pool 2-3, on each:"
has "the first slice on a pool processor" "c[23] first slice vm$id_r r on processor [23]"
has "a command with its answer and time" "c0 cmd STOP\\(6\\) $id_r 0 0 0 \\(r running\\) -> 0 \\([0-9]+ ms\\)"
has "a stop said" "stop vm$id_r r: SIGTERM, to shut down; on processor [23]"
has "a halt said" "halted vm$id_r r: status 0"
# r again, after s started in the room r left: it starts
sed -n '/^@@ r again$/,/^@@ cycle 1$/p' $L > $W/again.txt
grep -qaE "vm$id_r r started, 768 MB" $W/again.txt && ! grep -qaE "no room|out of host memory" $W/again.txt \
  && ok "r up again after s started in the room it left: started" || bad "r up again after s: $(grep -aE "no room|out of host|started" $W/again.txt | head -3)"
# the heap after each of r's halts: the same (no MMU tables left behind, the arena back in its hole)
grep -aE "released vm$id_r r" $T | sed -E 's/.*low free ([0-9]+) MB, largest ([0-9]+) MB.*/\1 \2/' > $W/rel.txt
# (the 3rd on: s stopped by then, as after the last)
n=$(wc -l < $W/rel.txt); f1=$(sed -n 3p $W/rel.txt | cut -d' ' -f1); fl=$(tail -1 $W/rel.txt | cut -d' ' -f1)
b1=$(sed -n 3p $W/rel.txt | cut -d' ' -f2); bl=$(tail -1 $W/rel.txt | cut -d' ' -f2)
[ "$n" -ge 5 ] && [ $((f1 - fl)) -le 2 ] && [ $((b1 - bl)) -le 2 ] \
  && ok "r's halts: the heap the same after each ($n halts: free $f1 then $fl MB, largest $b1 then $bl MB)" \
  || bad "r's halts: the heap ($(tr '\n' ',' < $W/rel.txt))"
has "p's CPUs on processors of their own" "start vm$id_p p: mmu yes; its CPUs on processors [23] [23]"
has "p's other CPU started on its processor" "par_start_on: its CPUs past 0 to their processors"
has "a move said" "moved vm[0-9]+ w from processor [0-9] to 0"
# level 0: nothing; level 2 again: said
sed -n '/^@@ level 0$/,/^@@ level 2$/p' $L | grep -a "^hvt " | grep -avE "^hvt [0-9]+ [0-9]+ c[0-9]+ (level [02]|cmd TRACE)" > $W/l0.txt
[ ! -s $W/l0.txt ] && ok "level 0: no line" || bad "level 0: $(wc -l < $W/l0.txt) lines ($(head -1 $W/l0.txt))"
has "level 2 said" "c0 level 2"
grep -qaE "^vm: trace level 2; [0-9]+ polled commands not kept" $L && ok "vm trace: the ring shown, its level and the polled commands' count" || bad "vm trace's last line"
grep -a -A400 -E "^(c4ix@control:/\\$ )?vm trace$" $L | grep -qaE "^hvt [0-9]+ [0-9]+ c0 start vm$id_r r: 768 MB" && ok "vm trace: r's start in the ring" || bad "vm trace: r's start not in what it showed"
# the PC stopped: the reason, the last lines, the heap on COM1
has "fatal: the reason, with the heap" "fatal: c4pc: hv: stopped by vm trace fatal \\(--hv-trace-test\\); heap: low free"
grep -qaF "hvt: the trace's last lines:" $L && grep -qaF "hvt: (end of the trace)" $L && ok "fatal: the trace's last lines on COM1" || bad "fatal: no dump of the trace"
grep -qaF "c4pc: stopped; what failed is on the screen" $L && [ $held = 1 ] && ok "fatal: the PC stopped, and stays so (no power-off taking the reason with it)" || bad "fatal: the PC did not stay stopped (held $held)"
hs=$(python3 src/c4pc/tests/halt-screen.py $W/halt.ppm 2>&1) && ok "fatal: the halt screen on the display, over the attached guest's ($(echo $hs | tr '\n' ' '))" || bad "fatal: the screen ($hs)"
sed -n '/^hvt: on the screen:$/,/^hvt: (end of the screen)$/p' $L > $W/screen.txt
grep -qaF "What failed:  c4pc: hv: stopped by vm trace fatal (--hv-trace-test)" $W/screen.txt && grep -qaE "^When: +20[0-9][0-9]-[01][0-9]-[0-3][0-9] [0-2][0-9]:[0-5][0-9]" $W/screen.txt && grep -qaE "cmd ATTACH\(7\) 1 0 0 0 \(w running\)" $W/screen.txt \
  && ok "fatal: the screen says what failed, when, and the last trace lines (the attach among them)" || bad "fatal: the screen's text ($(head -5 $W/screen.txt | tr '\n' '|'))"
grep -aqE "CPU exception|out of host memory|did not boot|panic" $L && { bad "an exception, no memory, or a panic:"; grep -aE "CPU exception|out of host memory|did not boot|panic" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] && echo "test-c4pc-hvtrace: passed" || echo "test-c4pc-hvtrace: FAILED (the serial log: $L)"
exit $fail
