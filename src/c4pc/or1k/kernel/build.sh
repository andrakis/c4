#!/bin/bash
# build.sh LINUX_TAR TOOLCHAIN OUT -- Linux for c4or1k, by jor1k's 2020 recipe
#
# Builds mainline Linux 5.8 (kernel.org's linux-5.8.tar.xz, checked against
# SHA256SUMS here) the way jor1k's or1k-toolchain Makefile does (its target
# "linux", August 2020): defconfig, four seds, this folder's CONFIG_LINUX,
# or1ksim.dts and opencores-kbd.c, and its four patches; then c4pc.config's
# lines after CONFIG_LINUX's (SysV IPC). See README.md.
#
#   LINUX_TAR  linux-5.8.tar.xz
#   TOOLCHAIN  the or1k-linux-musl gcc 4.9.1 toolchain: its folder (with
#              bin/or1k-linux-musl-gcc) or its archive (or1k-gcc-musl-4.9.1.tbz)
#   OUT        where vmlinux.bin (what c4or1k and c4pc load), vmlinux.gz,
#              vmlinux (with symbols), System.map, .config and build.log go
#
# The tree is built in WORK (default a new folder under $TMPDIR or /tmp, about
# 1.7 GB), removed at the end unless KEEP=1. JOBS processors (default all).
# The result does not depend on when, where or by whom it is built: the build's
# user, host and time are fixed (KBUILD_BUILD_*), and with no git tree no "+".
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 3 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
TAR=$1; TC=$2; OUT=$3
die () { echo "build.sh: $*" >&2; exit 1; }
[ -f "$TAR" ] || die "no $TAR"
mkdir -p "$OUT" && OUT=$(cd "$OUT" && pwd) || die "cannot make $OUT"
want=$(awk '$2 == "linux-5.8.tar.xz" { print $1 }' "$K/SHA256SUMS")
have=$(sha256sum < "$TAR" | cut -d' ' -f1)
[ "$have" = "$want" ] || die "$TAR is not kernel.org's linux-5.8.tar.xz (sha256 $have)"
if [ -f "$TC" ]; then
  want=$(awk '$2 == "or1k-gcc-musl-4.9.1.tbz" { print $1 }' "$K/SHA256SUMS")
  have=$(sha256sum < "$TC" | cut -d' ' -f1)
  [ "$have" = "$want" ] || die "$TC is not the or1k-gcc-musl-4.9.1.tbz this recipe names (sha256 $have)"
fi
WORK=${WORK:-$(mktemp -d "${TMPDIR:-/tmp}/or1k-linux.XXXXXX")} || die "no work folder"
mkdir -p "$WORK" || die "cannot make $WORK"
[ "${KEEP:-0}" = 1 ] || trap 'rm -rf "$WORK"' EXIT
LOG=$OUT/build.log; : > "$LOG"
step () { echo "== $* ($(date -u +%T) UTC)" | tee -a "$LOG"; }

step "toolchain"
if [ -f "$TC" ]; then
  tar -xjf "$TC" -C "$WORK" || die "cannot unpack $TC"
  TC=$WORK/or1k-linux-musl
fi
[ -x "$TC/bin/or1k-linux-musl-gcc" ] || die "no $TC/bin/or1k-linux-musl-gcc"
export PATH=$TC/bin:$PATH
# its cc1 was linked on Ubuntu 14.04 against libmpfr.so.4; newer systems have .so.6
mkdir -p "$WORK/lib"
for so in libmpfr.so.4:libmpfr.so.6; do
  old=${so%%:*}; new=${so##*:}
  ldconfig -p 2>/dev/null | grep -q "$old " && continue
  f=$(ldconfig -p 2>/dev/null | awk -v n="$new" '$1 == n { print $NF; exit }')
  [ -n "$f" ] && ln -sf "$f" "$WORK/lib/$old"
done
export LD_LIBRARY_PATH=$WORK/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
echo 'int main(void) { return 0; }' > "$WORK/t.c"
or1k-linux-musl-gcc -c "$WORK/t.c" -o "$WORK/t.o" || die "or1k-linux-musl-gcc does not run"
or1k-linux-musl-gcc --version | head -1 | tee -a "$LOG"

step "linux-5.8"
tar -xJf "$TAR" -C "$WORK" || die "cannot unpack $TAR"
cd "$WORK/linux-5.8" || die "no linux-5.8 in $TAR"
M="make ARCH=openrisc CROSS_COMPILE=or1k-linux-musl-"

step "the recipe"
$M defconfig >> "$LOG" 2>&1 || die "defconfig failed (see $LOG)"
sed -i -e "s/depends on ARCH_LPC32XX/#/g" drivers/input/touchscreen/Kconfig
sed -i -e "s/depends on ARCH_LPC32XX/#/g" drivers/rtc/Kconfig
sed -i -e "s/default 100 if HZ_100/default 50 if HZ_100/g" kernel/Kconfig.hz
sed -i -e "s/pr_notice(\"random:/\/\//g" drivers/char/random.c
cp "$K/CONFIG_LINUX" .config
cat "$K/c4pc.config" >> .config   # c4pc's own lines after the recipe's (README.md)
cp "$K/or1ksim.dts" arch/openrisc/boot/dts/
cp "$K/opencores-kbd.c" drivers/input/keyboard/
# jor1k's Makefile restores mm/fault.c after the first two (git checkout); the
# second only touches head.S, so this keeps exactly what it does
cp arch/openrisc/mm/fault.c "$WORK/fault.c"
for p in dummy_sound.diff move_protection_fault_new2.patch - linux-ptrace-peekuser.diff linux-ptrace-headers.diff; do
  if [ "$p" = - ]; then cp "$WORK/fault.c" arch/openrisc/mm/fault.c; continue; fi
  git apply "$K/$p" || die "$p does not apply"
  echo "applied $p" | tee -a "$LOG"
done

step "make"
export KBUILD_BUILD_USER=c4pc KBUILD_BUILD_HOST=c4pc KBUILD_BUILD_VERSION=1
export KBUILD_BUILD_TIMESTAMP="Sun Aug 2 14:19:28 PDT 2020"   # v5.8's own tag
$M olddefconfig >> "$LOG" 2>&1 || die "olddefconfig failed (see $LOG)"
$M -j"${JOBS:-$(nproc)}" >> "$LOG" 2>&1 || { tail -20 "$LOG" >&2; die "make failed (see $LOG)"; }
or1k-linux-musl-objcopy -O binary vmlinux "$OUT/vmlinux.bin" || die "objcopy failed"
gzip -9nc "$OUT/vmlinux.bin" > "$OUT/vmlinux.gz"
cp vmlinux System.map "$OUT/" && cp .config "$OUT/config"
strings vmlinux | grep -a -m1 "^Linux version" | tee -a "$LOG"
( cd "$OUT" && sha256sum vmlinux.bin vmlinux.gz ) | tee -a "$LOG"
step "done"
