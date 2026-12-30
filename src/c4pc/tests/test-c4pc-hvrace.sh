#!/bin/bash
# test-c4pc-hvrace.sh -- VM 0's calls to the hypervisor, several programs at
# once (plan-trim follow-up: the sparse helper that died). In QEMU, as
# test-c4pc-sparse.sh runs the hypervisor: a 200 MB sparse guest, and on VM
# 0 a hammer -- `vm info` and `vm list` in a loop, as hvweb and Machines poll
# -- while the guest copies a file into its holes, a sync after each.
# Checks:
#   - hvprobe (src/c4ix/tests/hvprobe.c) on VM 0, a neighbour calling beside
#     it: its calls by the registers, a yield between its argument and CMD,
#     may be answered for the neighbour's arguments (said, not failed: where
#     they are, the race is shown); its calls in one store (hvcall.h's
#     records) never are, and the hypervisor took them; and machines made
#     beside another program making its own: by C_NAME, C_MB, C_ARGS and C_NEW
#     they may be made of what it staged (said), by C_SETUP's one record never
#   - the guest's writes all finish (a dead helper leaves it paused for good)
#   - the sparse helper (`vm sparse`, /vm/sp/sparse.pid) is still alive after
#   - hv says nothing of a helper that stopped asking
#   - read back here: VM 0's disk and the guest's image clean by e2fsck, the
#     guest's files as it wrote them (copies of /bin/busybox, known here)
# HV_HAMMER=N: N hammers (0, the default: none), HV_SECS of them. Needs c4pc.elf, c4pc.iso,
# .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar, QEMU with KVM, debugfs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/hvrace; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/bin/c4ix-busybox.c4r .c4pc/lib/libc4ix.c4s c4sc-host32 c4rlink32; do
  [ -f $f ] || { echo "test-c4pc-hvrace: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v debugfs > /dev/null || ! command -v mke2fs > /dev/null; then skip_all "VM 0's hypervisor calls at once, in QEMU (no qemu-system-x86_64 with KVM, or no e2fsprogs)"; fi

NF=${HV_FILES:-30}
HAM=${HV_HAMMER:-0}
WAITS=$(( ${HV_SECS:-0} + 5 ))
NP=${HV_PROBES:-2000}
NM=${HV_MAKES:-200}
# the guest: NF copies of /bin/busybox (735 KB, no zeros, known here), a sync after each
gw=()
for i in $(seq 1 $NF); do gw+=("send:vm send sp 'cp /bin/busybox /mnt/a/f$i; sync'\\n" "sleep:1"); done
# the hammer: HV_HAMMER loops of `vm info` and `vm list` at once, the test's
# HV_SECS of waiting while they run (they end with VM 0)
ham=()
NH=$HAM
SECS=${HV_SECS:-0}
if [ "$NH" -gt 0 ]; then
  ham=("send:echo 'i=0; while [ \$i -lt 1000000 ]; do vm info sp > /dev/null 2>&1; vm list > /dev/null 2>&1; i=\$((i + 1)); done' > /tmp/h.sh\\n")
  for k in $(seq 1 $NH); do ham+=("send:ash /tmp/h.sh > /dev/null 2>&1 &\\n" "sleep:1"); done
fi
# VM 0's disk: ext2 with the probe on it (as test-c4ix-writebehind builds wbhole)
rm -rf $W/src $W/hd.img $W/ser.sock $W/s.txt; mkdir -p $W/src
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/hvprobe.c $W/p.c4o > /dev/null &&
  ./c4rlink32 $W/p.c4o -l .c4pc/lib/libc4ix.c4s -o $W/src/hvprobe.c4r > /dev/null || { echo "  FAIL  hvprobe did not build"; exit 1; }
chmod 755 $W/src/hvprobe.c4r
mke2fs -q -t ext2 -b 4096 -d $W/src $W/hd.img 512M || { echo "  FAIL  mke2fs"; exit 1; }
timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -pidfile $W/qemu.pid \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err < /dev/null &
q=$!
sleep 1
# 1. the guest up, the hammer started, the writes; their end waited for
QSER_T=${HV_WAIT:-$(( WAITS + 420 ))} python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:/vm/hvprobe.c4r old $NP\\n" "expect:hvprobe old:" "send:/vm/hvprobe.c4r rec $NP\\n" "expect:hvprobe rec:" \
  "send:/vm/hvprobe.c4r mkold $NM\\n" "expect:hvprobe mkold: " "send:/vm/hvprobe.c4r mkset $NM\\n" "expect:hvprobe mkset: " \
  "send:vm create sp 0 200 c4ix-text\\n" "expect:vm up sp starts it" \
  "send:vm up sp\\n" "expect:vm1 sp: c4ix-sh" "sleep:3" \
  "send:vm send sp mkfs hd0\\n" "sleep:5" "send:vm send sp mount hd0 /mnt/a\\n" "sleep:2" \
  "send:ash -c 'echo helper-''was \$(cat /vm/sp/sparse.pid)'\\n" "sleep:1" \
  "${ham[@]}" "${gw[@]}" \
  "send:vm send sp 'sync; echo gw-''done'\\n" \
  "expect:vm1 sp: gw-done" "sleep:$WAITS" "send:vm send sp echo idle-''ok\\n" "expect:vm1 sp: idle-ok" > $W/qser1.out
st1=$?
# 2. whatever happened: is the helper alive, what hv said, then the end
QSER_T=120 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s2.txt "sleep:1" \
  "send:ash -c 'test -e /proc/\$(cat /vm/sp/sparse.pid)/cmdline && echo helper-al''ive || echo helper-de''ad'\\n" "expect:helper-" \
  "send:dmesg | busybox-mmu tail -5\\n" "sleep:2" \
  "send:vm stop sp -f\\n" "sleep:5" "send:shutdown\\n" "expect:processors parked" "sleep:3" > $W/qser2.out
st2=$?
[ -f $W/qemu.pid ] && kill "$(cat $W/qemu.pid)" 2> /dev/null; wait $q 2> /dev/null; rm -f $W/qemu.pid
cat $W/s.txt $W/s2.txt 2> /dev/null | tr -d '\r' > $W/t.txt
T=$W/t.txt
L="(hammers $HAM, ${SECS} s)"
po=$(grep -o "hvprobe old: [0-9]* calls, [0-9]* misdirected" $T | head -1); pr=$(grep -o "hvprobe rec: [0-9]* calls, [0-9]* misdirected, records [0-9]*" $T | head -1)
mo=$(echo "$po" | sed -n 's/.* \([0-9]*\) misdirected.*/\1/p'); mr=$(echo "$pr" | sed -n 's/.* \([0-9]*\) misdirected.*/\1/p')
if [ -n "$mo" ] && [ "$mo" -gt 0 ]; then ok "$L by the registers, a neighbour calling: $mo of $NP calls answered for its arguments (the race, shown)"
elif [ -n "$mo" ]; then echo "  info  $L by the registers: none of $NP misdirected here"; else bad "$L hvprobe old said nothing"; fi
ma=$(grep -o "hvprobe mkold: [0-9]* calls, [0-9]* misdirected" $T | head -1); ms=$(grep -o "hvprobe mkset: [0-9]* calls, [0-9]* misdirected" $T | head -1)
na=$(echo "$ma" | sed -n 's/.* \([0-9]*\) misdirected.*/\1/p')
if [ -n "$na" ] && [ "$na" -gt 0 ]; then ok "$L machines staged by four calls beside another's: $na of $NM made of what it staged (the race, shown)"
elif [ -n "$na" ]; then echo "  info  $L machines staged by four calls: none of $NM mixed here"; else bad "$L hvprobe mkold said nothing"; fi
[ "$ms" = "hvprobe mkset: $NM calls, 0 misdirected" ] && ok "$L machines made by C_SETUP beside another's staging: all $NM as asked" || bad "$L C_SETUP: '$ms' $(grep -o 'hvprobe mkset: made.*' $T | head -1)"
[ -n "$pr" ] && [ "$mr" = 0 ] && echo "$pr" | grep -q "records 1\$" && ok "$L in one store (records, the hypervisor took them): none of $NP misdirected" || bad "$L calls in one store: '$pr'"
[ $st1 = 0 ] && ok "$L the guest's $NF writes into holes, a sync after each, all done" || bad "$L the guest's writes did not finish: $(cat $W/qser1.out)"
grep -q "helper-alive" $T && ok "$L VM 0's sparse helper still alive after" || bad "$L VM 0's sparse helper: $(grep -oE 'helper-(alive|dead)' $T | head -1) (was $(grep -o 'helper-was [0-9]*' $T | head -1))"
if grep -E "sparse pause|has not asked" $T > $W/pause.txt; then bad "$L hv: $(head -2 $W/pause.txt | tr '\n' ' ')"; else ok "$L hv: no pause past 30 s, no silent helper"; fi
[ $st2 = 0 ] && ok "$L VM 0 shut down" || bad "$L the end: $(cat $W/qser2.out)"
e2fsck -fn $W/hd.img > $W/fsck0.txt 2>&1 && ok "$L e2fsck finds VM 0's disk clean" || { bad "$L e2fsck on VM 0's disk"; tail -3 $W/fsck0.txt; }
rm -f $W/g.img
debugfs -R "dump /sp/disk0.img $W/g.img" $W/hd.img 2> /dev/null
e2fsck -fn $W/g.img > $W/fsck1.txt 2>&1 && ok "$L e2fsck finds the guest's image clean" || { bad "$L e2fsck on the guest's image"; tail -3 $W/fsck1.txt; }
if [ $st1 = 0 ]; then
  bad_f=0
  for i in $(seq 1 $NF); do
    rm -f $W/f; debugfs -R "dump /f$i $W/f" $W/g.img 2> /dev/null
    cmp -s .c4pc/bin/c4ix-busybox.c4r $W/f || bad_f=$((bad_f + 1))
  done
  [ $bad_f = 0 ] && ok "$L the guest's $NF files, read here: as it wrote them" || bad "$L the guest's files read here: $bad_f of $NF not as written"
fi
rm -f $W/hd.img $W/g.img $W/f
[ $fail = 0 ] || exit 1
exit 0
