#!/bin/bash
# test-c4pc-uefi.sh -- c4pc.iso started by UEFI (plan-hvweb W10.1,
# ~/gate/plans/plan-hvweb-w10.md): QEMU with OVMF (UEFI's firmware) and KVM,
# the ISO's El Torito UEFI entry (/boot/efi.img: GRUB's x86_64-efi build,
# make c4pc-efi), its menu over COM1 to the hypervisor's NAT entry. Then:
#   - c4pc says multiboot2 started it, on UEFI; ACPI found (multiboot2's RSDP:
#     UEFI has none in the BIOS's places); the display GOP's framebuffer
#   - C4IX's shell; DHCP through QEMU's e1000 and the hypervisor's router, a
#     ping of the host, a file of 1 MB from the host over HTTP whole
#   - a machine (C4IX's text one) started on hd0's /vm, and its shell
#   test-c4pc-uefi.sh bios (make test-c4pc-isoboot): the same ISO, its UEFI
#   entry on it, booted by the BIOS instead (QEMU's SeaBIOS, from the CD:
#   GRUB's i386-pc): multiboot v1, as before; the same checks after.
#   test-c4pc-uefi.sh menu (make test-c4pc-menudef): c4pc-menu-1.0.iso
#   (tools/isomenu.sh: its menus' default the hypervisor's NAT entry) by
#   UEFI, no key sent: the entry starts by itself, the same checks after.
# Needs c4pc.iso with its UEFI entry (make c4pc-efi, then make c4pc.iso),
# QEMU with KVM, OVMF (OVMF_CODE, OVMF_VARS: /usr/share/OVMF's 4 MB pair).
set -u
BIOS=; [ "${1:-}" = bios ] && BIOS=1
MENU=; [ "${1:-}" = menu ] && MENU=1
ISO=c4pc.iso; [ -n "$MENU" ] && ISO=c4pc-menu-1.0.iso
nokey=; [ -n "$MENU" ] && nokey=" (its menu's own default: no key sent)"
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
CODE=${OVMF_CODE:-/usr/share/OVMF/OVMF_CODE_4M.fd}
VARS=${OVMF_VARS:-/usr/share/OVMF/OVMF_VARS_4M.fd}
W=.c4pc/uefi${BIOS:+-bios}${MENU:+-menu}; rm -rf $W; mkdir -p $W/www
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. src/c4pc/tests/skip.sh
[ -f $ISO ] || { echo "test-c4pc-uefi: $ISO is not built (make c4pc-efi, then make $ISO)"; exit 1; }
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "c4pc by UEFI (no qemu-system-x86_64 with KVM)"; fi
if [ -z "$BIOS" ] && { [ ! -f "$CODE" ] || [ ! -f "$VARS" ]; }; then skip_all "c4pc by UEFI (no OVMF: $CODE, $VARS; the package ovmf)"; fi
command -v xorriso > /dev/null && ! xorriso -indev $ISO -report_el_torito plain 2> /dev/null | grep -q "UEFI" &&
  { bad "$ISO has no UEFI boot entry (make c4pc-efi where GRUB's x86_64-efi is, then make c4pc.iso)"; echo "test-c4pc-uefi: FAILED"; exit 1; }
command -v xorriso > /dev/null && xorriso -indev $ISO -report_el_torito plain 2> /dev/null | grep -q "BIOS" &&
  ok "$ISO's El Torito entries: $(xorriso -indev $ISO -report_el_torito plain 2> /dev/null | grep -c 'boot img') ($(xorriso -indev $ISO -report_el_torito plain 2> /dev/null | grep 'boot img' | awk '{print $7}' | tr '\n' ' '))"
if [ -n "$BIOS" ]; then FW="-boot d"; else cp "$VARS" $W/vars.fd; FW="-drive if=pflash,format=raw,readonly=on,file=$CODE -drive if=pflash,format=raw,file=$W/vars.fd"; fi
HP=${PORT:-$((19500 + $$ % 400))}
head -c 1048576 /dev/urandom > $W/www/m1.bin
want=$(python3 -c "import zlib,sys;print('%08x' % (zlib.crc32(open(sys.argv[1],'rb').read()) & 0xffffffff))" $W/www/m1.bin)
python3 -m http.server $HP --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
hs=$!
truncate -s 512M $W/hd.img
echo "test-c4pc-uefi: $ISO by ${BIOS:+the BIOS (its UEFI entry on it too)}${BIOS:-UEFI (OVMF)}, the hypervisor's NAT entry$nokey"
timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m 1024 -machine pc,vmport=off -display none -no-reboot \
  $FW \
  -nic user,model=e1000 -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=$ISO,media=cdrom,if=ide,index=2 2> $W/qemu.err &
q=$!
keys=("send:\\N" "sleep:1" "send:\\r" "sleep:2" "send:\\r")
[ -n "$MENU" ] && keys=("sleep:1")
QSER_T=240 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:automatically" "sleep:1" \
  "${keys[@]}" \
  "expect:c4ix-sh" "sleep:3" \
  "cmd:ifconfig" \
  "send:ping -c 3 10.0.2.2\\n" "expect:rtt min" \
  "send:nettest get 10.0.2.2 $HP /m1.bin > /m1\\n" "sleep:6" "cmd:crc32 /m1" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:2" \
  "cmd:vm info 0" "send:shutdown\\n" "sleep:10" > $W/qser.out
st=$?
kill $q $hs 2> /dev/null; wait $q 2> /dev/null; wait $hs 2> /dev/null
rm -f $W/hd.img $W/vars.fd
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
if [ -n "$BIOS" ]; then
  grep -aq "^c4pc: started by multiboot2" $L && bad "the BIOS's GRUB started it by multiboot2" || ok "the BIOS's GRUB (i386-pc) started c4pc by multiboot v1, as before"
  grep -aq "GNU GRUB" $L && ok "GRUB's menu over COM1" || bad "no GRUB menu seen"
else
  grep -aq "^c4pc: started by multiboot2, on UEFI" $L && ok "c4pc started by multiboot2, on UEFI (GRUB's x86_64-efi build)" || bad "no 'started by multiboot2, on UEFI' line ($(grep -a '^c4pc:' $L | head -3 | tr '\n' ' '))"
fi
if [ -n "$BIOS" ]; then where=" (the BIOS area)"; else where=": multiboot2's RSDP (none in the BIOS area on UEFI)"; fi
grep -aq "^c4pc: no ACPI" $L && bad "no ACPI found" || ok "ACPI found$where"
grep -aqE "^c4pc: a display of [0-9]+ x [0-9]+" $L && ok "the display: $(grep -aoE 'a display of [0-9]+ x [0-9]+' $L | head -1)$([ -n "$BIOS" ] || echo " (GOP)")" || bad "no display line"
grep -aqE "^c4pc: net: " $L && ok "the card: $(grep -a '^c4pc: net: ' $L | head -1 | cut -c12-80)" || bad "no network card"
grep -aq "rtt min" $L && ok "a ping of the host through the router" || bad "no ping"
grep -aq "$want" $L && ok "1 MB from the host over HTTP, whole (crc32 $want)" || bad "the 1 MB file's crc32 ($want) not seen"
grep -aq "vm1 b: c4ix-sh" $L && ok "a machine (b, C4IX's text one) started, its shell" || bad "machine b never reached its shell"
if [ -n "$MENU" ]; then
  grep -aq 'automatically in 1s' $L && ok "the menu's own default after 1 s (isomenu.sh), no key sent" || bad "no 1 s menu seen"
  grep -aq '^c4pc: hv: ' $L && ok "... its entry the hypervisor's (NAT)" || bad "the hypervisor never started"
fi
T=test-c4pc-uefi; [ -n "$BIOS" ] && T=test-c4pc-isoboot; [ -n "$MENU" ] && T=test-c4pc-menudef
[ $fail = 0 ] && echo "$T: passed" || echo "$T: FAILED"
exit $fail
