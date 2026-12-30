#!/bin/bash
# qalp.sh: Alpine's virt ISO in QEMU/KVM, a blank 1 GB raw disk on each
# controller in turn (ide ahci virtio nvme), alp.txt's dd steps; $G/logs/alp-q-BUS.txt.
# The ISO is $G/alpine.iso (alpine-virt-3.25.0-x86_64.iso); G is $FASTDISK_DIR,
# default ~/gate/fastdisk.
set -u
G=${FASTDISK_DIR:-$HOME/gate/fastdisk}
H=$(cd "$(dirname "$0")" && pwd)
cd "$H/../.."
mkdir -p $G/logs
Q=$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)
mapfile -t steps < $H/alp.txt
for bus in ide ahci virtio nvme; do
  rm -f $G/araw.img $G/alp.sock; truncate -s 1G $G/araw.img
  case $bus in
    ide) d=(-drive file=$G/araw.img,format=raw,if=ide,index=0,cache=writeback) ;;
    ahci) d=(-device ahci,id=ahci0 -drive id=d0,file=$G/araw.img,format=raw,if=none,cache=writeback -device ide-hd,drive=d0,bus=ahci0.0) ;;
    virtio) d=(-drive file=$G/araw.img,format=raw,if=virtio,cache=writeback) ;;
    nvme) d=(-drive id=d0,file=$G/araw.img,format=raw,if=none,cache=writeback -device nvme,drive=d0,serial=fd1) ;;
  esac
  timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m 1024 -machine pc,vmport=off -display none -no-reboot \
    -serial unix:$G/alp.sock,server=on,wait=off "${d[@]}" \
    -drive file=$G/alpine.iso,media=cdrom,if=ide,index=2,readonly=on -boot d 2> $G/logs/alp-q-$bus.err &
  q=$!
  QSER_T=600 QSER_PROMPT=":~# " python3 src/c4pc/tests/qser.py $G/alp.sock $G/logs/alp-q-$bus.txt "${steps[@]}" > $G/logs/alp-q-$bus.qser
  kill $q 2> /dev/null; wait $q 2> /dev/null
  echo "== $bus"; tr -d '\r' < $G/logs/alp-q-$bus.txt | grep -a -E "^AL |^DISK"
done
rm -f $G/araw.img $G/alp.sock
echo BUILD-EXIT 0
