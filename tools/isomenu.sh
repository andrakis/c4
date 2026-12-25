#!/bin/bash
# isomenu.sh IN OUT DEFAULT -- a copy of c4pc.iso (IN) whose GRUB menus start
# DEFAULT by themselves after 1 s (plan-hvweb W10.4): GRUB's default, e.g.
# "1>1" the second submenu's second entry (the hypervisor, bridged). For a
# machine driven over its serial line (Cyron's Hyper-V test VMs), where the
# menu's keys sent in time cannot be counted on. Both menus are changed:
# /boot/grub/grub.cfg (the BIOS's GRUB) and grub-efi.cfg (UEFI's, where
# the ISO has it); the boot images and the rest are kept as they are
# (xorriso's replay). make c4pc-menu-1.1.iso does it.
set -eu
in=$1 out=$2 def=$3
t=$(mktemp -d "${TMPDIR:-/tmp}/isomenu.XXXXXX")
trap 'rm -rf "$t"' EXIT
files=grub.cfg
xorriso -indev "$in" -find /boot/grub/grub-efi.cfg 2> /dev/null | grep -q grub-efi.cfg && files="grub.cfg grub-efi.cfg"
maps=()
for f in $files; do
  xorriso -osirrox on -indev "$in" -extract /boot/grub/$f "$t/$f" > /dev/null 2>&1
  chmod u+w "$t/$f"
  grep -q '^set timeout=5$' "$t/$f" || { echo "isomenu: $f has no 'set timeout=5' line to follow" >&2; exit 1; }
  sed -i "s/^set timeout=5\$/set timeout=1\nset default=\"$def\"/" "$t/$f"
  maps+=(-map "$t/$f" /boot/grub/$f)
done
rm -f "$out"
xorriso -indev "$in" -outdev "$out" -boot_image any replay "${maps[@]}" -commit > "$t/log" 2>&1 || { cat "$t/log" >&2; exit 1; }
echo "isomenu: $out: $files start \"$def\" after 1 s"
