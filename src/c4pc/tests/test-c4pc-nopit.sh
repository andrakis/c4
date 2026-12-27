#!/bin/bash
# test-c4pc-nopit.sh -- c4pc on a machine with no PIT (plan-hvweb W10.3,
# ~/gate/plans/plan-hvweb-w10.md: Hyper-V's Generation 2 has none, nor
# 8259s): --no-pit in QEMU with KVM, the hypervisor's NAT entry's flags.
# The local APIC's timer is the tick, the TSC the clock:
#   - c4pc.elf (32-bit) with QEMU's Hyper-V enlightenments (hv-frequencies):
#     timed by Hyper-V's frequency MSRs, as on Generation 2
#   - c4pc64.elf (64-bit), plain KVM: timed by the ACPI PM timer, and
#     no 8042 (i8042=off), as Generation 2: no keyboard or mouse there
# Each: the clock's line; C4IX's shell; a ping of the host and 1 MB from it
# over HTTP whole (the network's waits on the tick); a machine started; and
# C4IX's ping -c 11 (1 s apart: 10 s) against the host's clock (9-11 s: the tick and the TSC
# timed right). Needs c4pc.elf, c4pc64.elf, c4ix32.c4r and disk.tar
# (make c4pc.iso), QEMU with KVM.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/nopit; rm -rf $W; mkdir -p $W/www
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. src/c4pc/tests/skip.sh
for f in c4pc.elf c4pc64.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar c4pc.iso; do
  [ -f $f ] || { echo "test-c4pc-nopit: $f is not built (make c4pc.iso)"; exit 1; }
done
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "no PIT in QEMU (no qemu-system-x86_64 with KVM)"; fi
HP=${PORT:-$((19900 + $$ % 90))}
head -c 1048576 /dev/urandom > $W/www/m1.bin
want=$(python3 -c "import zlib,sys;print('%08x' % (zlib.crc32(open(sys.argv[1],'rb').read()) & 0xffffffff))" $W/www/m1.bin)
python3 -m http.server $HP --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
hs=$!
run () {   # NAME KERNEL CPU SOURCE [MACHINE]
  local n=$1 k=$2 cpu=$3 src=$4 mach=${5:-pc,vmport=off} d=$W/$1
  mkdir -p $d
  truncate -s 512M $d/hd.img
  echo "test-c4pc-nopit: $k --no-pit, -cpu $cpu, -machine $mach"
  timeout 900 "$Q" -accel kvm -cpu $cpu -smp 2 -m 768 -machine $mach -display none -no-reboot \
    -nic user,model=e1000 -serial unix:$d/ser.sock,server=on,wait=off \
    -drive file=$d/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
    -kernel $k -append "--hv --mmu --no-store --gui 1024x768 --no-pit -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $d/qemu.err &
  local q=$!
  # the host's clock against C4IX's sleep 10: when each mark is first on the line
  ( t0=; while sleep 0.1; do
      [ -f $d/s.txt ] || continue
      if [ -z "$t0" ] && grep -aq "mark-ok-a" $d/s.txt; then t0=$(date +%s.%N); fi
      if [ -n "$t0" ] && grep -aq "mark-ok-b" $d/s.txt; then echo "$t0 $(date +%s.%N)" > $d/marks; break; fi
    done ) &
  local wt=$!
  QSER_T=180 python3 src/c4pc/tests/qser.py $d/ser.sock $d/s.txt "expect:c4ix-sh" "sleep:2" \
    "send:ping -c 3 10.0.2.2\\n" "expect:rtt min" \
    "send:nettest get 10.0.2.2 $HP /m1.bin > /m1\\n" "sleep:6" "cmd:crc32 /m1" \
    "cmd:x=ok" "send:echo mark-\$x-a; ping -c 11 10.0.2.2 > /p11; echo mark-\$x-b\\n" "expect:mark-ok-b" "sleep:1" \
    "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
    "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:2" "send:shutdown\\n" "sleep:8" > $d/qser.out
  local st=$?
  kill $q $wt 2> /dev/null; wait $q 2> /dev/null; wait $wt 2> /dev/null
  rm -f $d/hd.img
  tr -d '\r' < $d/s.txt > $d/s.lf
  local L=$d/s.lf
  [ $st = 0 ] && ok "($n) every step's answer came" || bad "($n) a step's answer never came (qser: $(cat $d/qser.out))"
  grep -aq "^c4pc: the PIT: not used (--no-pit)" $L && ok "($n) the PIT not used (--no-pit)" || bad "($n) no '--no-pit' line"
  local cl=$(grep -a "^c4pc: the clock: " $L | head -1)
  echo "$cl" | grep -q "local APIC's timer the tick (no PIT): timed by $src" && ok "($n) ${cl#c4pc: }" || bad "($n) the clock: '$cl' (wanted: timed by $src)"
  grep -aq "rtt min" $L && ok "($n) a ping of the host" || bad "($n) no ping"
  grep -aq "$want" $L && ok "($n) 1 MB from the host over HTTP, whole (crc32 $want)" || bad "($n) the 1 MB file's crc32 ($want) not seen"
  if [ -f $d/marks ]; then
    local dt=$(awk '{printf "%.1f", $2 - $1}' $d/marks)
    awk -v t=$dt 'BEGIN { exit !(t >= 9 && t <= 11.5) }' && ok "($n) ping -c 11 (10 s by C4IX's timers) took $dt s by the host's clock" || bad "($n) ping -c 11 (10 s by C4IX's timers) took $dt s by the host's clock"
  else bad "($n) the sleep's marks not both seen"; fi
  grep -aq "vm1 b: c4ix-sh" $L && ok "($n) a machine (b) started, its shell" || bad "($n) machine b never reached its shell"
}
run hv32 c4pc.elf host,hv-relaxed,hv-vpindex,hv-time,hv-frequencies "Hyper-V's frequency MSRs"
run pm64 c4pc64.elf host "the ACPI PM timer" pc,vmport=off,i8042=off
kill $hs 2> /dev/null; wait $hs 2> /dev/null
[ $fail = 0 ] && echo "test-c4pc-nopit: passed" || echo "test-c4pc-nopit: FAILED"
exit $fail
