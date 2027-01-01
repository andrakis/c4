#!/bin/bash
# cedb.sh GCCOUT OUT -- cedb (src/c4ix/ce) for Linux on OpenRISC 1000 (make or1k-cedb)
#
# tools/ce/cedb-host.sh's own build, as it stands. NATIVE_CC is the guests' cross gcc
# (GCCOUT/cache.txt: make or1k-gcc's xgcc.tar.gz), linked static (the guest's musl is
# not the cross gcc's). CE_HOST_ANY=1, so cedb serves on every address: its client is
# the guest's host, through the hypervisor's router. OUT is stripped. The cross gcc is
# unpacked once, into .c4pc/or1kxgcc, which key.txt ties to its cache. Run from c4's
# top folder.
set -u
[ $# = 2 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
G=$1; OUT=$2
die () { echo "cedb.sh: $*" >&2; exit 1; }
GC=$(cat "$G/cache.txt" 2>/dev/null) && [ -f "$GC/xgcc.tar.gz" ] || die "no xgcc.tar.gz in make or1k-gcc's cache ($G/cache.txt)"
[ -f tools/ce/cedb-host.sh ] || die "run from c4's top folder"
H=or1k-linux-musl
X=$PWD/.c4pc/or1kxgcc
if [ "$(cat "$X/key.txt" 2>/dev/null)" != "$GC" ]; then
  rm -rf "$X" && mkdir -p "$X/tc" "$X/lib" && tar -xzf "$GC/xgcc.tar.gz" -C "$X/tc" || die "cannot unpack $GC/xgcc.tar.gz"
  echo "$GC" > "$X/key.txt"
fi
export PATH=$X/tc/$H/bin:$PATH
# the 4.9.1 cross gcc's cc1 wants libmpfr.so.4; a newer host has .6 (as build.sh of or1k/pg)
for so in libmpfr.so.4:libmpfr.so.6; do
  old=${so%%:*}; new=${so##*:}
  ldconfig -p 2>/dev/null | grep -q "$old " && continue
  f=$(ldconfig -p 2>/dev/null | awk -v n="$new" '$1 == n { print $NF; exit }')
  [ -n "$f" ] && ln -sf "$f" "$X/lib/$old"
done
export LD_LIBRARY_PATH=$X/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
mkdir -p "$(dirname "$OUT")" && rm -f "$OUT" "$OUT.new"
NATIVE_CC="$H-gcc -static" CE_HOST_ANY=1 bash tools/ce/cedb-host.sh "$OUT.new" > /dev/null || die "cedb-host.sh did not build it"
$H-strip "$OUT.new" || die "cannot strip $OUT.new"
$H-readelf -h "$OUT.new" | grep -q 'OpenRISC 1000' || die "$OUT.new is not an OpenRISC program"
$H-readelf -d "$OUT.new" 2>/dev/null | grep -q NEEDED && die "$OUT.new is not static"
mv "$OUT.new" "$OUT"
echo "cedb.sh: $OUT, $(stat -c %s "$OUT") bytes, static, $($H-gcc --version | head -1)"
