#!/bin/bash
# test-c4pc-instbr.sh -- an installed disk boots the hypervisor bridged
# (make test-c4pc-instbr; docs/c4ix-install.md "On the hypervisor",
# docs/c4pc-network.md "Bridged"). One PC in QEMU with KVM on QEMU's user
# network (slirp leases each MAC its own address), driven over COM1:
#   0. the CD's menu (no boot): five lines at the top, its hypervisor
#      submenu every machine NAT and bridged (the x86-64 host's and the
#      64-bit system's bridged among them), as GRUB reads it
#   1. booted as the CD's bridged entry is (--hv --control-bridge), the
#      control installs C4IX onto the IDE disk (c4si -y -m all hd0): the
#      disk's menu has the bridged hypervisor entries and starts the bridged one
#   2. booted from that disk alone (GRUB's default, no CD, no -kernel): the
#      control comes up on the LAN with its own lease, as vm net says
#   3. booted as the CD's plain hypervisor entry (NAT), c4si -u -y -m short
#      hd0 upgrades the disk and keeps its menu's bridged default, the menu
#      made short: that entry and recovery
#   4. booted as the CD's bridged entry again, the disk blank, c4si -y -n
#      nat -m short hd0: -n says the NAT hypervisor, though the control is bridged
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM, python3 and debugfs.
#   QEMU=path    the emulator
#   QEMU_MEM=MB  the PC's memory, 512 if not said (the disk archive is past 330 MB)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/instbr; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-instbr: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "an installed disk, bridged, in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v debugfs > /dev/null || skip_all "an installed disk, bridged (no debugfs to read it)"
D=$W/hd.img
rm -f $D; truncate -s 2G $D

# one boot: NAME, how (cd-bridged, cd-nat or disk), then qser's steps;
# its serial log $W/NAME.lf, qser's status in $W/NAME.st
boot () {
  local n=$1 how=$2; shift 2
  local k=()
  case $how in
    cd-bridged) k=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf
                   -append "--hv --mmu --no-store --gui 1024x768 --control-bridge -- --no-top"
                   -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    cd-nat) k=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf
               -append "--hv --mmu --no-store --gui 1024x768 -- --no-top"
               -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    disk) k=(-boot c) ;;
  esac
  rm -f $W/$n.sock $W/$n.txt
  timeout 1500 "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-512} -machine pc,vmport=off -display none -no-reboot \
    -nic user,model=e1000 -serial unix:$W/$n.sock,server=on,wait=off \
    -drive file=$D,format=raw,if=ide,index=0 "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
# the disk's /boot/grub/grub.cfg, from partition 1 (its start from the MBR)
menu () {
  local lba
  lba=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+8:446+12])[0])' $D)
  debugfs -R "cat /boot/grub/grub.cfg" "$D?offset=$((lba * 512))" 2> /dev/null
}

# ---- 0: the CD's menu ----
G=src/c4pc/pc/grub.cfg
[ "$(grep -cE '^(menuentry|submenu) ' $G)" = 5 ] && ok "0: the CD's menu: five lines at the top" || bad "0: $(grep -cE '^(menuentry|submenu) ' $G) lines at the top: $(grep -E '^(menuentry|submenu) ' $G | tr '\n' '|')"
head -40 $G | grep -m1 -E '^(menuentry|submenu) ' | grep -qF 'menuentry "Start C4IX' && ok "0: ... the first, the one it starts, C4IX's desktop" || bad "0: the first: $(grep -m1 -E '^(menuentry|submenu) ' $G)"
hv=$(sed -n '/^submenu "C4PC hypervisor/,/^}/p' $G | sed -n 's/^ *multiboot \/boot\/\(c4pc[a-z0-9]*\.elf\) .*--hv --mmu\( --control-bridge\)\? --.*/\1\2/p' | tr '\n' '|')
[ "$hv" = "c4pc.elf|c4pc.elf --control-bridge|c4pc64.elf|c4pc64.elf --control-bridge|c4pcw64.elf|c4pcw64.elf --control-bridge|" ] \
  && ok "0: the hypervisor submenu: each machine NAT and bridged (x86-64 and 64-bit bridged too)" || bad "0: the hypervisor submenu's machines: '$hv'"
# VM 0's desktop is root's (plan-nonroot NR8): no hypervisor entry passes
# --live, which the desktop's own entry does (NR7)
nl=$(sed -n '/^submenu "C4PC hypervisor/,/^}/p' $G | grep -c -- '--live')
st=$(sed -n '/^menuentry "Start C4IX/,/^}/p' $G | grep -c -- '-- --live ')
[ "$nl" = 0 ] && [ "$st" = 1 ] && ok "0: the hypervisor's entries are root's (no --live), the desktop's is live's" \
  || bad "0: --live in the hypervisor submenu: $nl; in Start C4IX's: $st"
if command -v grub-script-check > /dev/null; then grub-script-check $G 2> $W/gsc && ok "0: GRUB can read it" || bad "0: grub.cfg: $(head -2 $W/gsc)"; fi

# ---- 1: install from the bridged hypervisor ----
boot install cd-bridged "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si -y -m all hd0\\n" "expect:c4si: done" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/install.st)" = 0 ] && ok "1: c4si -y -m all hd0 ran to its end" || bad "1: c4si stopped ($(cat $W/install-qser.out | tail -2))"
grep -aF "c4si:   /boot/grub/grub.cfg" $W/install.lf | tail -1 | sed 's/^/        /'
menu > $W/menu1.cfg
head -1 $W/menu1.cfg | grep -qxF 'set default="C4PC hypervisor, the control on the LAN (bridged): the machines in /vm"' \
  && ok "1: the disk's menu starts the bridged hypervisor" || bad "1: the disk's menu starts '$(head -1 $W/menu1.cfg)'"
grep -qF 'menuentry "x86-64 host: C4PC hypervisor, the control on the LAN (bridged): the machines in /vm"' $W/menu1.cfg \
  && ok "1: ... and has the x86-64 bridged entry" || bad "1: no x86-64 bridged entry"
grep -qE 'multiboot /boot/c4pc.elf --gui \$c4pc_gui --hv --mmu --control-bridge -- --root UUID=[0-9a-f-]{36} ' $W/menu1.cfg \
  && ok "1: the bridged entry boots the disk's root (--root UUID=, its ext2's)" || bad "1: the bridged entry's multiboot line"

# ---- 2: the disk alone ----
boot disk disk "expect:c4ix-sh" "sleep:10" \
  "send:vm net\\n" "expect:0 control: bridge 1" "sleep:1" \
  "send:ifconfig\\n" "expect:RX packets" "sleep:1" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/disk.st)" = 0 ] && ok "2: the installed disk boots the hypervisor" || bad "2: a step's answer never came ($(cat $W/disk-qser.out | tail -2))"
ctl=$(grep -aoE "c4pc: net: DHCP for vm0 control: 10\.0\.2\.[0-9]+" $W/disk.lf | head -1 | sed 's/.*: //')
[ -n "$ctl" ] && ok "2: the control's own lease ($ctl)" || bad "2: the control had no lease"
grep -aqE "^0 control: bridge $ctl" $W/disk.lf && ok "2: vm net: the control bridged" || bad "2: vm net: '$(grep -a '^0 control: ' $W/disk.lf | head -1)'"
grep -aqF "        inet $ctl  netmask" $W/disk.lf && ok "2: ifconfig: the control's lease" || bad "2: ifconfig has not the lease"

# ---- 3: c4si -u from the NAT hypervisor keeps the bridged default ----
boot upgrade cd-nat "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si -u -y -m short hd0\\n" "expect:c4si: upgraded" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/upgrade.st)" = 0 ] && ok "3: c4si -u -y -m short hd0 ran to its end" || bad "3: c4si -u stopped ($(cat $W/upgrade-qser.out | tail -2))"
menu > $W/menu3.cfg
head -1 $W/menu3.cfg | grep -qxF 'set default="C4PC hypervisor, the control on the LAN (bridged): the machines in /vm"' \
  && ok "3: the upgrade kept the bridged default" || bad "3: the upgraded menu starts '$(head -1 $W/menu3.cfg)'"
[ "$(sed -n 's/^menuentry "\(.*\)" {$/\1/p' $W/menu3.cfg | tr '\n' '|')" = "C4PC hypervisor, the control on the LAN (bridged): the machines in /vm|C4IX recovery: text console, no boot script (/etc/rc)|" ] \
  && ok "3: -m short: the bridged entry and recovery, exactly" || bad "3: -m short's entries: '$(sed -n 's/^menuentry "\(.*\)" {$/\1/p' $W/menu3.cfg | tr '\n' '|')'"

# ---- 4: -n nat from the bridged hypervisor ----
# onto a blank disk, as 1 (the installed one's swap partition not in use)
rm -f $D; truncate -s 2G $D
boot natinst cd-bridged "expect:c4ix-sh" "sleep:2" "send:mount cdrom\\n" "sleep:2" \
  "send:c4si -y -n nat -m short hd0\\n" "expect:c4si: done" "sleep:2" \
  "send:shutdown\\n" "sleep:15"
[ "$(cat $W/natinst.st)" = 0 ] && ok "4: c4si -y -n nat -m short hd0 ran to its end" || bad "4: c4si stopped ($(cat $W/natinst-qser.out | tail -2))"
menu > $W/menu4.cfg
[ "$(head -1 $W/menu4.cfg)|$(sed -n 's/^menuentry "\(.*\)" {$/\1/p' $W/menu4.cfg | tr '\n' '|')" = 'set default="C4PC hypervisor: the machines in /vm (vm, vmd)"|C4PC hypervisor: the machines in /vm (vm, vmd)|C4IX recovery: text console, no boot script (/etc/rc)|' ] \
  && ok "4: -n nat: the NAT hypervisor first, and recovery, exactly" || bad "4: the menu: '$(head -1 $W/menu4.cfg)', '$(sed -n 's/^menuentry "\(.*\)" {$/\1/p' $W/menu4.cfg | tr '\n' '|')'"

rm -f $D
[ $fail = 0 ] && echo "test-c4pc-instbr: passed" || { echo "test-c4pc-instbr: FAILED (logs in $W)"; exit 1; }
