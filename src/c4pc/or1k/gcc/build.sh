#!/bin/bash
# build.sh DL OUT -- the Linux guests' own gcc and binutils, from named sources
#
# Rebuilds the native (or1k-linux-musl hosted, or1k-linux-musl targeted) gcc
# 4.9.1 and binutils 2.24.51.20140817 that jor1k-sysroot ships, from exactly the
# commits they were built from (README.md here). First a cross gcc (this
# machine to or1k-linux-musl) from the same gcc commit, with Fortran, which the
# or1k-linux-musl gcc 4.9.1 toolchain lacks, is put in that toolchain's place;
# it builds the guests' gcc and compiles its libraries (libgcc, libstdc++,
# libgfortran, ...), so they too come from that commit. gcc's configure line is the shipped
# gcc's own (gcc -v there), with GMP 6.0.0, MPFR 3.1.2 and MPC 1.0.2 in its
# tree, as the shipped cc1 has them; zlib 1.2.8 is built only to build against
# (the guests have its libz.so.1 already).
#
#   DL   the downloads folder (on helios ~/git/or1k-dl): the archives SHA256SUMS
#        here names, each checked against it
#   OUT  where root.tar.gz (what is installed, under usr/), the logs,
#        files.txt (the installed files, with sizes) and xgcc.tar.gz (the cross
#        gcc of stage 3, with the 4.9.1 toolchain's binutils and sysroot, for
#        building more of the guests' programs: src/c4pc/or1k/userland) go
#
# It builds in WORK (default a new folder under $HOME, about 4 GB), removed at
# the end unless KEEP=1; with KEEP=1 and the same WORK a stage that finished is
# not run again. JOBS processors (default all).
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 2 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$(cd "$1" && pwd) || exit 1
mkdir -p "$2" && OUT=$(cd "$2" && pwd) || exit 1
die () { echo "build.sh: $*" >&2; exit 1; }
for f in $(awk '{ print $2 }' "$K/SHA256SUMS"); do
  [ -f "$DL/$f" ] || die "no $DL/$f"
done
( cd "$DL" && sha256sum --quiet -c "$K/SHA256SUMS" ) || die "an archive in $DL is not the one SHA256SUMS names"
WORK=${WORK:-$(mktemp -d "$HOME/or1k-gcc.XXXXXX")} || die "no work folder"
mkdir -p "$WORK" && cd "$WORK" || die "cannot use $WORK"
[ "${KEEP:-0}" = 1 ] || trap 'rm -rf "$WORK"' EXIT
J=-j${JOBS:-$(nproc)}
step () { echo "== $* ($(date -u +%T) UTC)" | tee -a "$OUT/steps.txt"; }
done_ () { [ -f "$WORK/.done-$1" ]; }
mark () { touch "$WORK/.done-$1"; }
run () {   # run NAME CMD...: its output in OUT/NAME.log; on failure, its tail
  local n=$1; shift
  "$@" >> "$OUT/$n.log" 2>&1 || { tail -40 "$OUT/$n.log" >&2; die "$n failed (see $OUT/$n.log)"; }
}
: > "$OUT/steps.txt"
D=$WORK/dest                       # what is installed: DESTDIR, prefix /usr
TC=$WORK/tc/or1k-linux-musl        # the cross toolchain, and zlib in its sysroot
export PATH=$TC/bin:$PATH
BUILD=$(gcc -dumpmachine)
# gcc 4.9's programs that run on this machine (the cross gcc, and the guests'
# gcc's generators) are compiled by this machine's own compiler, newer than
# they expect
HCC="gcc -std=gnu89 -fpermissive -fcommon -w"
HCXX="g++ -std=gnu++98 -fpermissive -w"
export CC_FOR_BUILD="$HCC" CXX_FOR_BUILD="$HCXX"

step "toolchain"
if ! done_ tc; then
  rm -rf "$WORK/tc" && mkdir -p "$WORK/tc" && tar -xjf "$DL/or1k-gcc-musl-4.9.1.tbz" -C "$WORK/tc" || die "cannot unpack the toolchain"
  mark tc
fi
mkdir -p "$WORK/lib"
for so in libmpfr.so.4:libmpfr.so.6; do
  old=${so%%:*}; new=${so##*:}
  ldconfig -p 2>/dev/null | grep -q "$old " && continue
  f=$(ldconfig -p 2>/dev/null | awk -v n="$new" '$1 == n { print $NF; exit }')
  [ -n "$f" ] && ln -sf "$f" "$WORK/lib/$old"
done
export LD_LIBRARY_PATH=$WORK/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
or1k-linux-musl-gcc --version | head -1 | tee -a "$OUT/steps.txt"

step "zlib 1.2.8 (to build against)"
if ! done_ zlib; then
  rm -rf zlib-1.2.8 && tar -xzf "$DL/zlib-1.2.8.tar.gz" || die "cannot unpack zlib"
  ( cd zlib-1.2.8 && run zlib env CC=or1k-linux-musl-gcc AR=or1k-linux-musl-ar RANLIB=or1k-linux-musl-ranlib CFLAGS=-O2 ./configure --prefix="$TC/or1k-linux-musl" \
    && run zlib make $J && run zlib make install ) || exit 1
  mark zlib
fi

step "binutils (binutils-gdb d2db64e9)"
if ! done_ binutils; then
  # the shipped binutils' layout (its programs name their sources ../../../src/binutils/...)
  rm -rf binutils-src binutils-build src/binutils build/binutils && mkdir -p src/binutils build/binutils
  tar -xzf "$DL/binutils-gdb-d2db64e9.tar.gz" -C src/binutils --strip-components=1 || die "cannot unpack binutils"
  ( cd build/binutils && run binutils ../../src/binutils/configure --build=$BUILD --host=or1k-linux-musl --target=or1k-linux-musl \
      --prefix=/usr --program-prefix= --enable-shared --disable-werror --with-system-zlib --with-sysroot \
      --disable-gdb --disable-sim --disable-readline --disable-libdecnumber \
    && run binutils make $J MAKEINFO=true && run binutils make install DESTDIR="$D" MAKEINFO=true ) || exit 1
  mark binutils
fi

step "gcc's sources (or1k-gcc b1a601a26d), with GMP 6.0.0, MPFR 3.1.2 and MPC 1.0.2 in its tree"
if ! done_ gccsrc; then
  rm -rf src/or1k-gcc && mkdir -p src/or1k-gcc
  tar -xzf "$DL/or1k-gcc-b1a601a26d.tar.gz" -C src/or1k-gcc --strip-components=1 || die "cannot unpack gcc"
  for p in gmp-6.0.0a.tar.bz2:gmp mpfr-3.1.2.tar.bz2:mpfr mpc-1.0.2.tar.gz:mpc; do
    a=${p%%:*}; d=${p##*:}
    mkdir -p src/or1k-gcc/$d && tar -xf "$DL/$a" -C src/or1k-gcc/$d --strip-components=1 || die "cannot unpack $a"
    # their config.sub predates OpenRISC: gcc's own knows or1k-linux-musl
    cp src/or1k-gcc/config.sub src/or1k-gcc/config.guess src/or1k-gcc/$d/
  done
  mark gccsrc
fi

step "the cross gcc ($BUILD to or1k-linux-musl, the same commit), in the toolchain's place"
if ! done_ xgcc; then
  rm -rf build/xgcc && mkdir -p build/xgcc
  ( cd build/xgcc && run xgcc env CC="$HCC" CXX="$HCXX" ../../src/or1k-gcc/configure \
      --build=$BUILD --host=$BUILD --target=or1k-linux-musl --prefix="$TC" \
      --disable-libssp --enable-shared=libstdc++,libgomp,libatomic,libsupc++ \
      --enable-languages=c,fortran,c++ --enable-threads=posix --disable-libquadmath --disable-libmudflap \
      --disable-multilib --disable-bootstrap --disable-libsanitizer --disable-nls --disable-lto \
      --with-target-libiberty=no \
    && run xgcc make $J MAKEINFO=true && run xgcc make install MAKEINFO=true ) || exit 1
  mark xgcc
fi
or1k-linux-musl-gfortran --version | head -1 | tee -a "$OUT/steps.txt"

step "the guests' gcc"
if ! done_ gcc; then
  rm -rf build/gcc && mkdir -p build/gcc
  # the shipped gcc's own configure line (its gcc -v), from the same place
  ( cd build/gcc && run gcc ../../src/or1k-gcc/configure --build=$BUILD \
      --target=or1k-linux-musl --host=or1k-linux-musl --prefix=/usr --program-prefix= --disable-debug \
      --disable-libssp --enable-shared=libstdc++,libgomp,libatomic,libsupc++ --srcdir=../../src/or1k-gcc \
      --enable-languages=c,fortran,c++ --enable-threads=posix --disable-libquadmath --disable-libmudflap \
      --disable-multilib --disable-bootstrap --disable-libsanitizer --disable-nls --disable-lto \
      --with-system-zlib --disable-docs --with-target-libiberty=no \
    && run gcc make $J MAKEINFO=true && run gcc make install DESTDIR="$D" MAKEINFO=true ) || exit 1
  mark gcc
fi

step "the shipped layout"
# what jor1k-sysroot's gcc and binutils are: stripped programs and shared
# libraries; c++ and ld symlinks; no target-prefixed copies, tool folder,
# libtool files, static copies of the shared libraries, gdb scripts or bfd
# headers. libgcc_s.so.1 is the cross gcc's (the same commit: this gcc's own
# configure line builds libgcc static only, and the guests' C++ programs need
# it). libgfortran.a, which the shipped set lacks, is kept: gfortran links.
cd "$D/usr" || die "no $D/usr"
rm -rf share/info share/man share/gcc-4.9.1 or1k-linux-musl bin/or1k-linux-musl-* \
  lib/*.la lib/gcc/or1k-linux-musl/4.9.1/*.la lib/libstdc++.so.6.0.20-gdb.py \
  lib/libstdc++.a lib/libsupc++.a lib/libgomp.a lib/libatomic.a lib/libbfd.a lib/libopcodes.a \
  include/ansidecl.h include/bfd.h include/bfdlink.h include/dis-asm.h include/plugin-api.h include/symcat.h
ln -sf /usr/bin/g++ bin/c++ && ln -sf /usr/bin/ld.bfd bin/ld
cp "$TC/or1k-linux-musl/lib/libgcc_s.so.1" lib/ && ln -sf libgcc_s.so.1 lib/libgcc_s.so || die "no libgcc_s.so.1 from the cross gcc"
find . -type f | LC_ALL=C sort | while read -r f; do
  [ "$(head -c 4 "$f" | od -An -c | tr -d ' ')" = '177ELF' ] || continue
  case $(readelf -h "$f" 2>/dev/null | awk '/Type:/ { print $2 }') in
    EXEC) or1k-linux-musl-strip --strip-all "$f" ;;
    DYN) or1k-linux-musl-strip --strip-unneeded "$f" ;;
  esac
done
or1k-linux-musl-strip -g lib/libgfortran.a
cd "$WORK"

step "the result"
( cd "$D" && find . -type f -printf '%s %p\n' | sort -k2 ) > "$OUT/files.txt"
( cd "$D" && find . -type l -printf 'link %p -> %l\n' | sort -k2 ) >> "$OUT/files.txt"
tar -czf "$OUT/root.tar.gz" -C "$D" usr || die "cannot write root.tar.gz"
tar -czf "$OUT/xgcc.tar.gz" -C "$WORK/tc" or1k-linux-musl || die "cannot write xgcc.tar.gz"
ls -l "$OUT/xgcc.tar.gz" | awk '{ print "xgcc.tar.gz: " $5 " bytes" }' | tee -a "$OUT/steps.txt"
grep -c . "$OUT/files.txt" | sed 's/$/ files and links/' | tee -a "$OUT/steps.txt"
du -sh "$D" | tee -a "$OUT/steps.txt"
step "done"
