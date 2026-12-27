#!/bin/bash
# test-c4pc-efimenu.sh -- which menu the UEFI GRUB takes when the boot disc and
# an installed C4IX disk are both there (make test-c4pc-efimenu; pc/grub-efi-early.cfg).
# The disc and an installed disk start the same GRUB (.c4pc/efi: c4si copies
# the disc's efi.img into the disk's partition 4), and each has a
# /boot/grub/grub-efi.cfg. Here a small CD (El Torito's EFI entry the real
# efi.img, its grub-efi.cfg saying MENU-CD) and a small disk laid out as c4si
# lays one out (partition 1 ext2 with a grub-efi.cfg saying MENU-DISK,
# partition 4 the EFI system partition holding efi.img) boot in QEMU with OVMF:
#   - the CD first, the disk there too: the CD's menu (before the fix, the
#     disk's: a machine with C4IX on its disk could not boot the disc to
#     reinstall or upgrade, Hyper-V's Generation 2 on 2026-12-26)
#   - the disk first, the CD there too: the disk's menu
#   - the CD alone, the disk alone: each its own
# Needs .c4pc/efi/efiboot.img (make c4pc-efi, where GRUB's x86_64-efi
# modules are), QEMU with KVM, OVMF, xorriso, sfdisk and mke2fs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
PATH=$PATH:/sbin:/usr/sbin:$HOME/opt/pctools/bin
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
CODE=${OVMF_CODE:-/usr/share/OVMF/OVMF_CODE_4M.fd}
VARS=${OVMF_VARS:-/usr/share/OVMF/OVMF_VARS_4M.fd}
EFI=.c4pc/efi/efiboot.img
W=.c4pc/efimenu; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
[ -f $EFI ] || { bad "no $EFI (make c4pc-efi where GRUB's x86_64-efi modules are)"; exit 1; }
[ -f "$CODE" ] && [ -f "$VARS" ] || { bad "no OVMF ($CODE, $VARS)"; exit 1; }
for t in xorriso sfdisk mke2fs; do command -v $t > /dev/null || { bad "no $t"; exit 1; }; done
# a menu that only says where it is, on COM1
menu () { printf '%s\n' "serial --unit=0 --speed=115200" "terminal_output --append serial" "echo \"$1 root=\$root\""; }
mkdir -p $W/cd/boot/grub $W/p1/boot/grub
cp $EFI $W/cd/boot/efi.img
menu MENU-CD > $W/cd/boot/grub/grub-efi.cfg
xorriso -as mkisofs -quiet -V C4PC -o $W/cd.iso -e boot/efi.img -no-emul-boot $W/cd > /dev/null 2>&1 || { bad "xorriso: the CD"; exit 1; }
menu MENU-DISK > $W/p1/boot/grub/grub-efi.cfg
n=$(( ($(stat -c %s $EFI) + 511) / 512 ))
truncate -s 32M $W/disk.img
# partitions 2 and 3 small and of no type: the ESP is partition 4, as c4si makes it
printf 'label: dos\nstart=2048, size=16384, type=83\nstart=18432, size=8, type=82\nstart=18440, size=8, type=83\nstart=18448, size=%d, type=ef\n' $n > $W/table
sfdisk -q $W/disk.img < $W/table || { bad "sfdisk: the disk"; exit 1; }
truncate -s 8M $W/p1.img
mke2fs -q -t ext2 -d $W/p1 $W/p1.img || { bad "mke2fs: partition 1"; exit 1; }
dd if=$W/p1.img of=$W/disk.img bs=512 seek=2048 conv=notrunc status=none
dd if=$EFI of=$W/disk.img bs=512 seek=18448 conv=notrunc status=none
rm -rf $W/cd $W/p1 $W/p1.img $W/table
# NAME WANT, then QEMU's drives: the first MENU- line on COM1 within 60 s
boot () {
  local name=$1 want=$2; shift 2
  nc=$(( nc + 1 )); local f=$W/case$nc
  cp "$VARS" $W/vars.fd
  "$Q" -accel kvm -m 256 -display none -no-reboot -nodefaults -serial file:$f.out \
    -drive if=pflash,format=raw,readonly=on,file=$CODE -drive if=pflash,format=raw,file=$W/vars.fd \
    -device ahci,id=ahci "$@" < /dev/null > $f.err 2>&1 &
  local q=$! t=0 got=
  while [ $t -lt 60 ]; do
    [ -f $f.out ] && got=$(tr -d '\r' < $f.out | grep -a -o -m1 'MENU-[A-Z]* root=[a-z0-9,]*' | head -1)
    [ -n "$got" ] && break
    sleep 1; t=$(( t + 1 ))
  done
  kill $q 2> /dev/null; wait $q 2> /dev/null
  case "$got" in "$want "*) ok "$name: $got" ;; *) bad "$name: wanted $want, got '${got:-nothing in 60 s}'" ;; esac
}
nc=0
CD="-drive if=none,id=cd,file=$W/cd.iso,media=cdrom,readonly=on"
HD="-drive if=none,id=hd,file=$W/disk.img,format=raw"
echo "test-c4pc-efimenu: $EFI's GRUB, a CD and a C4IX disk, by OVMF"
boot "the CD first, the disk there too" MENU-CD $CD $HD -device ide-cd,bus=ahci.0,drive=cd,bootindex=0 -device ide-hd,bus=ahci.1,drive=hd,bootindex=1
boot "the disk first, the CD there too" MENU-DISK $CD $HD -device ide-cd,bus=ahci.0,drive=cd,bootindex=1 -device ide-hd,bus=ahci.1,drive=hd,bootindex=0
boot "the CD alone" MENU-CD $CD -device ide-cd,bus=ahci.0,drive=cd,bootindex=0
boot "the disk alone" MENU-DISK $HD -device ide-hd,bus=ahci.0,drive=hd,bootindex=0
[ $fail = 0 ] && { rm -rf $W; echo "test-c4pc-efimenu: passed"; } || echo "test-c4pc-efimenu: FAILED ($W kept)"
exit $fail
