#!/bin/bash
# test-c4pc-fonts.sh -- c4pc's display's faces (font.c; plan-fonts F3).
# Run alone (make test-c4pc-fonts) or by the suite (tools/check.txt).
#
# fonttest.c, built with gcc at 64 and 32 bits over font.c, c4f.c and the
# face compiled in (.c4pc/fontfallback.c): with no faces given only that
# one, DejaVu Sans Mono, and every family named is it; with c4fonts.tar
# (ports/fonts: .fonts/c4fonts.tar) its 20 faces, TEXT2's families found by
# name, weight and slant, a family it has not got the fallback's; the two
# builds print the same, glyph for glyph. Then c4pc on a PC (QEMU): the
# module "fonts" read at boot; and c4pc-host's --fonts refusing a path with
# no faces.
#   NO_QEMU=1   no QEMU
set -u
W=.c4pc/fontstest
T=${C4PC_FONTS_TAR:-.fonts/c4fonts.tar}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   c4pc's faces: font.c, c4fonts.tar, the boot module"
[ -f .c4pc/fontfallback.c ] || { echo "test-c4pc-fonts: no .c4pc/fontfallback.c (make .c4pc/fontfallback.c)"; exit 1; }
[ -f $T ] || { echo "test-c4pc-fonts: no $T (ports/fonts: make fonts-objs)"; exit 1; }
CF="-O2 -Wall -Wno-unused-parameter -fwrapv -fno-strict-aliasing -Isrc/c4pc"
for b in 64 32; do
  if ! gcc -m$b $CF src/c4pc/tests/fonttest.c src/c4pc/font.c .c4pc/fontfallback.c -o $W/fonttest$b > $W/cc$b.log 2>&1; then
    bad "fonttest at $b bits does not build ($W/cc$b.log)"; continue
  fi
  $W/fonttest$b > $W/none$b.txt 2>&1
  $W/fonttest$b $T > $W/tar$b.txt 2>&1
done
if [ -s $W/none64.txt ] && [ -s $W/tar64.txt ]; then
  head -1 $W/none64.txt | grep -qx "faces 1: DejaVu Sans Mono, Book" && ok "given none: one face, $(head -1 $W/none64.txt | cut -d: -f2-)" ||
    bad "given none: $(head -1 $W/none64.txt)"
  n=$(grep -c "^named .*: 0 DejaVu Sans Mono, Book$" $W/none64.txt)
  [ "$n" = 32 ] && ok "given none: every family named is the fallback (32 of 32)" || bad "given none: $n of 32 named the fallback"
  grep -qx "tar: 20 faces" $W/tar64.txt && ok "c4fonts.tar: 20 faces" || bad "c4fonts.tar: $(grep '^tar' $W/tar64.txt)"
  want () {
    grep -qx "named $1: [0-9]* $2" $W/tar64.txt && ok "named $1: $2" || bad "named $1: $(grep "^named $1:" $W/tar64.txt)"
  }
  want "Liberation Sans 400" "Liberation Sans, Regular"
  want "Liberation Sans 700" "Liberation Sans, Bold"
  want "Liberation Sans 700 italic" "Liberation Sans, Bold Italic"
  want "Liberation Mono 400" "Liberation Mono, Regular"
  want "DejaVu Sans 400" "DejaVu Sans, Book"
  want "DejaVu Sans 700" "DejaVu Sans, Bold"
  want "DejaVu Sans 700 italic" "DejaVu Sans, Bold"
  want "liberation serif 400 italic" "Liberation Serif, Italic"
  want "DejaVu Sans Mono 700 italic" "DejaVu Sans Mono, Bold Oblique"
  want "No Such Font 400" "DejaVu Sans Mono, Book"
  grep -q "^named No Such Font 400: 0 " $W/tar64.txt && ok "a family not given: face 0, the fallback" || bad "a family not given: $(grep '^named No Such Font 400:' $W/tar64.txt)"
  n=$(grep -c "^face .*, 324 glyphs" $W/tar64.txt)
  [ "$n" = 21 ] && ok "every face fills the string's 27 drawn characters at 12 sizes (21 faces)" || bad "faces filling every glyph: $n of 21 ($(grep '^face' $W/tar64.txt | grep -v ', 22 glyphs' | head -2 | tr '\n' '|'))"
  grep -qx "0x80: advance 0, glyph none" $W/tar64.txt && ok "a character no face has: nothing drawn" || bad "0x80: $(grep '^0x80' $W/tar64.txt)"
  a=$(sed -n 's/^i\/M in face 0: \([0-9]*\) \([0-9]*\)$/\1 \2/p' $W/tar64.txt)
  [ -n "$a" ] && [ "${a% *}" = "${a#* }" ] && ok "face 0 is monospaced (i and M: $a)" || bad "face 0's i and M: '$a'"
else bad "fonttest gave nothing ($W)"; fi
if [ -s $W/tar32.txt ]; then
  cmp -s $W/tar64.txt $W/tar32.txt && cmp -s $W/none64.txt $W/none32.txt && ok "gcc -m32 prints the same, glyph for glyph ($(grep -m1 '^face 1 ' $W/tar64.txt | sed 's/.*crc //'))" ||
    bad "gcc -m32 differs: diff $W/tar64.txt $W/tar32.txt"
else echo "  skip  32 bits (gcc -m32 built nothing: $W/cc32.log)"; fi

# ---- c4pc-host --fonts
if [ -x ./c4pc-host ]; then
  o=$(./c4pc-host --fonts $W/none.d x.c4r < /dev/null 2>&1)
  [ "$o" = "c4pc: no faces in $W/none.d" ] && ok "c4pc-host --fonts with no such path: '$o'" || bad "c4pc-host --fonts $W/none.d: '$o'"
else echo "  skip  c4pc-host (none)"; fi

# ---- c4pc on a PC: the module "fonts"
Q=${QEMU:-$(command -v qemu-system-i386 || echo ~/opt/pctools/bin/qemu-system-i386)}
Q64=${QEMU64:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
KVM=""; [ -z "${QEMU_TCG:-}" ] && [ -r /dev/kvm ] && [ -w /dev/kvm ] && KVM="-accel kvm -cpu host"
# boot QEMU ELF: with c4fonts.tar alone, c4pc reads it, says so, has no
# program and is off
boot () {
  rm -f $W/serial.txt
  timeout 120 "$1" $KVM -machine vmport=off -m 256 -display none -no-reboot -serial file:$W/serial.txt \
    -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel $2 -initrd "$T fonts" < /dev/null > /dev/null 2>&1
  local kb=$(( $(stat -c %s $T) >> 10 ))
  tr -d '\r' < $W/serial.txt | grep -qx "c4pc: fonts: 20 faces, $kb KB" && ok "$2 in QEMU: the module read ('c4pc: fonts: 20 faces, $kb KB')" ||
    bad "$2 in QEMU: $(tr -d '\r' < $W/serial.txt | grep -m1 'fonts' || echo no fonts line)"
}
if [ -n "${NO_QEMU:-}" ]; then echo "  skip  c4pc on a PC (NO_QEMU)"
else
  if [ -x "$Q" ] && [ -f c4pc.elf ]; then boot "$Q" c4pc.elf; else echo "  skip  c4pc.elf (no qemu-system-i386 or c4pc.elf)"; fi
  if [ -x "$Q64" ] && [ -f c4pcw64.elf ]; then boot "$Q64" c4pcw64.elf; else echo "  skip  c4pcw64.elf (no qemu-system-x86_64 or c4pcw64.elf)"; fi
fi

[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes
[ $fail = 0 ] && echo "test-c4pc-fonts: OK" || { echo "test-c4pc-fonts: FAILED (its scratch in $W)"; exit 1; }
