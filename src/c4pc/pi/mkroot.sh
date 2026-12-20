#!/bin/bash
# mkroot.sh HOST KERNEL DISK.tar ISO OUT.img -- the Pi's root disk
# (docs/c4ix-pi.md): C4IX's own `c4si -y -m all -s 0` (its installer) run in c4pc-host (on the
# build machine, where it is fast) onto a blank 1 GB image, from a boot
# drive that is the 32-bit disk without the graphical games and the
# desktop. The image is sparse. No key and no name are on it: c4ix-pi init
# puts those there, on the Pi.
set -eu
HOST=$1 KERNEL=$2 TAR=$3 ISO=$4 OUT=$5
W=$(dirname "$OUT")/work
rm -rf "$W"; mkdir -p "$W/boot"
tar -xf "$TAR" -C "$W/boot"
# what draws on a screen: the graphical games and their data, the desktop
# (the text games stay: BSD games, frotz, advent, PDCurses' demos)
python3 "$(dirname "$0")/trim.py" "$W/boot" ace blood doom duke3d puzzles quake rott sbk sw tyrian wolf3d
rm -f "$OUT.tmp"
truncate -s 1G "$OUT.tmp"
printf 'c4si -y -m all -s 0 hd0\n' > "$W/in.txt"
"$HOST" -m 128 --mmu -d "$W/boot" --cdrom "$ISO" --disk "$OUT.tmp" "$KERNEL" < "$W/in.txt" > "$W/install.log" 2>&1 || true
tr -d '\r' < "$W/install.log" | grep -q '^ *c4si: done' || { echo "mkroot: c4si did not finish:"; tail -20 "$W/install.log"; exit 1; }
# partition 1's ext2, checked where e2fsck is
if command -v e2fsck > /dev/null || [ -x /sbin/e2fsck ]; then
  dd if="$OUT.tmp" of="$W/p1.img" bs=1M skip=1 status=none conv=sparse
  PATH=$PATH:/sbin e2fsck -fn "$W/p1.img" > "$W/fsck.log" 2>&1 || { echo "mkroot: e2fsck finds the ext2 unclean:"; tail -20 "$W/fsck.log"; exit 1; }
  rm -f "$W/p1.img"
fi
mv "$OUT.tmp" "$OUT"
rm -rf "$W/boot"
echo "mkroot: $OUT, $(du -h "$OUT" | cut -f1) used of $(du -h --apparent-size "$OUT" | cut -f1)"
