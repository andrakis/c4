#!/bin/bash
# test-c4pc-answerbuf.sh -- a hypervisor command whose answer buffer is not
# memory is answered -1 and not done (pc/hv.c's command: dev_dma_probe's
# result, which was ignored: INFO said its length into nowhere). QEMU with
# KVM, c4pc.elf --hv with VM 0 a plain machine (no MMU: there a buffer past
# its memory is the probe's refusal; under the MMU it is the task's page
# fault, test-c4pc-ce's hvprobe). tools/ce/answerbuf.c, built by C4IX's cc
# from hd0, asks INFO, NETINFO and LOG into its own buffer (their answers)
# and past VM 0's memory (-1 each).
# Needs c4pc.elf, c4ix32.c4r, disk.tar (make c4pc.iso), QEMU with KVM, e2fsprogs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/answerbuf; rm -rf $W; mkdir -p $W/src
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. src/c4pc/tests/skip.sh
for f in c4pc.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-answerbuf: $f is not built (make c4pc.iso)"; exit 1; }
done
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the answer buffer in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v mke2fs > /dev/null || skip_all "the answer buffer (no e2fsprogs)"
cp tools/ce/answerbuf.c $W/src/
mke2fs -q -t ext2 -b 1024 -d $W/src $W/hd.img 4M
timeout 600 "$Q" -accel kvm -cpu host -smp 2 -m 768 -machine pc,vmport=off -display none -no-reboot \
  -nic user,model=e1000 -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 \
  -kernel c4pc.elf -append "--hv --hv-nommu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=240 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:3" \
  "cmd:mkdir /mnt/a" "cmd:mount hd0 /mnt/a" \
  "send:cc -o /tmp/ab.c4r /mnt/a/answerbuf.c ; /tmp/ab.c4r\\n" "expect:answerbuf: log, no memory" "sleep:2" \
  "send:shutdown\\n" "sleep:8" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
rm -f $W/hd.img
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
grep -aq "^c4pc: 64 MB arena\|^c4pc: [0-9]* MB arena\|MMU" $L >/dev/null
grep -aq "^c4pc: .* arena with an MMU" $L && bad "VM 0 has the MMU: not the plain machine this needs" || ok "VM 0 a plain machine (no MMU)"
for c in info netinfo log; do
  g=$(sed -n "s/^answerbuf: $c, its own buffer: \(-\?[0-9]*\)$/\1/p" $L | head -1)
  n=$(sed -n "s/^answerbuf: $c, no memory: \(-\?[0-9]*\)$/\1/p" $L | head -1)
  [ -n "$g" ] && [ "$g" -ge 0 ] && ok "$c into its own buffer: $g" || bad "$c into its own buffer: '$g'"
  [ "$n" = -1 ] && ok "$c into no memory: -1, not done" || bad "$c into no memory: '$n' (wanted -1)"
done
[ $fail = 0 ] && echo "test-c4pc-answerbuf: passed" || echo "test-c4pc-answerbuf: FAILED"
exit $fail
