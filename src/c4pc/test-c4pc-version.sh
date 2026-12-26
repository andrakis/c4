#!/bin/bash
# test-c4pc-version.sh -- c4pc's version and the host C4IX names
# (docs/c4pc.md, "Version"). Run by test-c4pc.sh, or alone (make
# test-c4pc-version).
#
# c4pc-host --version and c4pc-host64w --version say version.h's; c4pc.elf,
# c4pc64.elf and c4pcw64.elf say it in their first line on COM1, with their
# word and build, and ", hypervisor" with --hv. C4IX's boot names the
# program that is the machine (WHOST): "host: c4m (c4pc-host 1.0.0)" on
# c4pc-host, "(c4pc 1.0.0)" on c4pc.elf, "(libjs)" on libjs and on c4pc
# --as-libjs; /proc/version's last line and /proc/cpuinfo's model name too.
#   NO_QEMU=1   only c4pc-host and libjs
set -u
IMAGES=${IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/version
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
echo "  ---   c4pc's version, and the host C4IX names"

V=$(awk '/^#define C4PC_VERSION_(MAJOR|MINOR|PATCH) / { v = v (v == "" ? "" : ".") $3 } END { print v }' src/c4pc/version.h)
case "$V" in [0-9]*.[0-9]*.[0-9]*) ok "version.h: $V" ;; *) bad "version.h: no version ($V)"; exit 1 ;; esac

# ---- --version ----
o=$(./c4pc-host --version < /dev/null 2>&1)
[ "$o" = "c4pc-host $V (32-bit)" ] && ok "c4pc-host --version: $o" || bad "c4pc-host --version: $o"
if [ -x ./c4pc-host64w ]; then
  o=$(./c4pc-host64w --version < /dev/null 2>&1)
  [ "$o" = "c4pc-host $V (64-bit)" ] && ok "c4pc-host64w --version: $o" || bad "c4pc-host64w --version: $o"
fi

# ---- C4IX's boot, /proc/version and /proc/cpuinfo ----
printf '%s\n' 'echo == version' 'cat /proc/version' 'echo == cpuinfo' 'cat /proc/cpuinfo' 'echo == end' 'exit' > $W/in.txt
section () { awk -v t="== $2" -v e="== $3" '$0 == e { exit } p && !/^c4ix@[^ ]*\$ ?$/ { print } $0 == t { p = 1 }' "$1"; }
# names TAG OUT NAME: the boot's host line, /proc/version's and cpuinfo's say NAME
names () {
  local t=$1 o=$2 n=$3 nre
  nre=$(printf '%s' "$n" | sed 's/[.]/\\./g')
  tr -d '\r' < $o > $o.n
  grep -qE "^(\[[ 0-9.]*\] )?host: c4m \($nre\), (32|64)-bit words" $o.n && ok "$t: the boot says host: c4m ($n)" ||
    bad "$t: the boot's host line: $(grep -m1 'host: c4m' $o.n)"
  section $o.n version cpuinfo | grep -qx "host $n" && ok "$t: /proc/version: host $n" ||
    bad "$t: /proc/version: $(section $o.n version cpuinfo | tr '\n' '|')"
  section $o.n cpuinfo end | grep -qE $'^model name\t: c4m \\('"$nre"'\\), ' && ok "$t: /proc/cpuinfo: model name c4m ($n)" ||
    bad "$t: /proc/cpuinfo: $(section $o.n cpuinfo end | grep 'model name')"
}
timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in.txt > $W/host.out 2>&1
names "c4pc-host" $W/host.out "c4pc-host $V"
timeout 600 ./c4pc-host --as-libjs --mmu -m 64 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in.txt > $W/hostjs.out 2>&1
names "c4pc-host --as-libjs" $W/hostjs.out "libjs"
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then
  timeout 600 ./c4pc-host64w -m 64 -d $D64 $D64/c4ix.c4r < $W/in.txt > $W/host64.out 2>&1
  names "c4pc-host64w" $W/host64.out "c4pc-host $V"
else echo "  skip  c4pc-host64w (no c4pc-host64w or 64-bit disk)"; fi
if command -v node > /dev/null; then
  timeout 900 node libjs/cli.js --mmu -m 64 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in.txt > $W/libjs.out 2>&1
  names "libjs" $W/libjs.out "libjs"
else echo "  skip  libjs (no node)"; fi

# ---- c4pc on a PC: its first line, and C4IX's names ----
Q=${QEMU:-$(command -v qemu-system-i386 || echo ~/opt/pctools/bin/qemu-system-i386)}
Q64=${QEMU64:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
KVM=""; [ -z "${QEMU_TCG:-}" ] && [ -r /dev/kvm ] && [ -w /dev/kvm ] && KVM="-accel kvm -cpu host"
# first QEMU ELF WANT [ARGS]: c4pc's first line on COM1 is WANT. No modules:
# c4pc says it has no program, and the PC is off
first () {
  local q=$1 elf=$2 want=$3 args=${4:-} l
  rm -f $W/first.txt
  timeout 120 "$q" $KVM -machine vmport=off -m 256 -display none -no-reboot -serial file:$W/first.txt \
    -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel $elf ${args:+-append "$args"} < /dev/null > /dev/null 2>&1
  l=$(tr -d '\r' < $W/first.txt | head -1)
  [ "$l" = "$want" ] && ok "$elf${args:+ $args}: the first line is '$l'" || bad "$elf${args:+ $args}: the first line: '$l', not '$want'"
}
if [ -n "${NO_QEMU:-}" ]; then echo "  skip  c4pc on a PC (NO_QEMU)"
else
  if [ -x "$Q" ] && [ -f c4pc.elf ]; then
    first "$Q" c4pc.elf "c4pc: version $V (32-bit)"
    first "$Q" c4pc.elf "c4pc: version $V (32-bit, hypervisor)" "--hv"
    tar --format=ustar -C $IMAGES/disk -cf $W/disk.tar .
    rm -f $W/serial.txt
    timeout 900 "$Q" $KVM -machine vmport=off -m 512 -display none -no-reboot -serial file:$W/serial.txt \
      -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel c4pc.elf \
      -append "--no-cdrom --mmu -m 64" -initrd "$IMAGES/c4ix32.c4r,$W/disk.tar drive,$W/in.txt stdin" < /dev/null > /dev/null 2>&1
    names "c4pc.elf in QEMU" $W/serial.txt "c4pc $V"
    rm -f $W/disk.tar
  else echo "  skip  c4pc.elf (no qemu-system-i386 or c4pc.elf)"; fi
  if [ -x "$Q64" ]; then
    [ -f c4pc64.elf ] && first "$Q64" c4pc64.elf "c4pc: version $V (32-bit, x86-64)"
    [ -f c4pcw64.elf ] && first "$Q64" c4pcw64.elf "c4pc: version $V (64-bit)"
    [ -f c4pcw64.elf ] && first "$Q64" c4pcw64.elf "c4pc: version $V (64-bit, hypervisor)" "--hv"
  else echo "  skip  c4pc64.elf and c4pcw64.elf (no qemu-system-x86_64)"; fi
fi

[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes
[ $fail = 0 ] && echo "test-c4pc-version: OK" || { echo "test-c4pc-version: FAILED (its sessions in $W)"; exit 1; }
