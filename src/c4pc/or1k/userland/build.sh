#!/bin/bash
# build.sh DL XGCC SYSROOT OUT -- the guests' programs rebuilt where the shipped ones' exact
# sources are gone (README.md): DirectFB 1.7.7 for 1.7.6, coremark 1.01 for 1.0;
# and links 2.8 and DirectFB-examples 1.6.0, the set's programs that use DirectFB,
# rebuilt against 1.7.7 from their own sources (1.7.6's builds crash on it)
#
#   DL    the downloads folder (on helios ~/git/or1k-dl): userland/ has the archives
#         SHA256SUMS here names, each checked against it
#   XGCC  xgcc.tar.gz, the cross gcc src/c4pc/or1k/gcc's build.sh keeps
#   SYSROOT  andrakis/c4-or1k-sysroot: its libts-1.0.so.0, which DirectFB's tslib
#         driver links against (with tslib 1.1's tslib.h): the guests' own
#   OUT   where root.tar.gz (what is installed, under usr/), files.txt and the
#         logs go
#
# libpng, libjpeg-turbo, freetype and openssl are built only to build against
# (the guests have them already, built from the same versions). It builds in WORK
# (default a new folder under $HOME), removed at the end unless KEEP=1.
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 4 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$(cd "$1" && pwd) || exit 1
XG=$(cd "$(dirname "$2")" && pwd)/$(basename "$2") || exit 1
SR=$(cd "$3" && pwd) || exit 1
mkdir -p "$4" && OUT=$(cd "$4" && pwd) || exit 1
die () { echo "build.sh: $*" >&2; exit 1; }
( cd "$DL/userland" && sha256sum --quiet -c "$K/SHA256SUMS" ) || die "an archive in $DL/userland is not the one SHA256SUMS names"
WORK=${WORK:-$(mktemp -d "$HOME/or1k-user.XXXXXX")} || die "no work folder"
mkdir -p "$WORK" && cd "$WORK" || die "cannot use $WORK"
[ "${KEEP:-0}" = 1 ] || trap 'rm -rf "$WORK"' EXIT
J=-j${JOBS:-$(nproc)}
: > "$OUT/steps.txt"
step () { echo "== $* ($(date -u +%T) UTC)" | tee -a "$OUT/steps.txt"; }
run () { local n=$1; shift; "$@" >> "$OUT/$n.log" 2>&1 || { tail -40 "$OUT/$n.log" >&2; die "$n failed (see $OUT/$n.log)"; }; }
# each tree gets gcc's own config.sub and config.guess (or1k-gcc's, in DL), which
# know or1k-linux-musl: the 2013 ones in these releases do not
mkdir -p "$WORK/cfg" && tar -xzf "$DL/or1k-gcc-b1a601a26d.tar.gz" -C "$WORK/cfg" --strip-components=1 --wildcards '*/config.sub' '*/config.guess' \
  && [ -f "$WORK/cfg/config.sub" ] || die "no config.sub from $DL/or1k-gcc-b1a601a26d.tar.gz"
unpack () {
  rm -rf "$2" && mkdir -p "$2" && tar -xf "$DL/userland/$1" -C "$2" --strip-components=1 || die "cannot unpack $1"
  # with its own time kept: newer, it set make regenerating the build files for good (tslib)
  find "$2" -name config.sub -o -name config.guess | while read -r f; do
    t=$(stat -c %Y "$f"); cp "$WORK/cfg/$(basename "$f")" "$f" && touch -d "@$t" "$f"
  done
}
H=or1k-linux-musl
S=$WORK/staging                    # what is built against, not shipped
D=$WORK/dest                       # what is shipped: DESTDIR, prefix /usr
step "the cross gcc"
rm -rf tc && mkdir tc && tar -xzf "$XG" -C tc || die "cannot unpack $XG"
export PATH=$WORK/tc/$H/bin:$PATH
mkdir -p lib
for so in libmpfr.so.4:libmpfr.so.6; do
  old=${so%%:*}; new=${so##*:}
  ldconfig -p 2>/dev/null | grep -q "$old " && continue
  f=$(ldconfig -p 2>/dev/null | awk -v n="$new" '$1 == n { print $NF; exit }')
  [ -n "$f" ] && ln -sf "$f" "$WORK/lib/$old"
done
export LD_LIBRARY_PATH=$WORK/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
$H-gcc --version | head -1 | tee -a "$OUT/steps.txt"
export PKG_CONFIG_LIBDIR=$S/usr/lib/pkgconfig PKG_CONFIG_SYSROOT_DIR=$S
# rpath-link: the cross ld finds a library's own libraries (libstdc++ for DirectFB's)
# only where it is told: its built-in paths are the 4.9.1 toolchain's build host's
export CPPFLAGS="-I$S/usr/include" LDFLAGS="-L$S/usr/lib -Wl,-rpath-link,$S/usr/lib -Wl,-rpath-link,$WORK/tc/$H/$H/lib"
CONF="--build=$($H-gcc -dumpmachine >/dev/null; gcc -dumpmachine) --host=$H --prefix=/usr"

step "what DirectFB is built against: zlib, libpng, libjpeg-turbo, freetype; tslib's header and the set's libts"
unpack zlib-1.2.8.tar.gz zlib
( cd zlib && run deps env CC=$H-gcc AR=$H-ar RANLIB=$H-ranlib CFLAGS=-O2 ./configure --prefix=/usr && run deps make $J && run deps make install DESTDIR="$S" ) || exit 1
unpack libpng-1.6.2.tar.xz libpng
( cd libpng && run deps ./configure $CONF && run deps make $J && run deps make install DESTDIR="$S" ) || exit 1
unpack libjpeg-turbo-1.2.1.tar.gz jpeg
( cd jpeg && run deps ./configure $CONF --with-jpeg8 --without-simd && run deps make $J && run deps make install DESTDIR="$S" ) || exit 1
unpack freetype-2.5.0.1.tar.bz2 freetype
( cd freetype && run deps ./configure $CONF --without-harfbuzz --without-bzip2 --without-png && run deps make $J && run deps make install DESTDIR="$S" ) || exit 1
# tslib: its header, and the guests' own library (its build reran configure for
# good here); what DirectFB's driver then needs is exactly the guests' libts
unpack tslib-1.1.tar.gz tslib
cp tslib/src/tslib.h "$S/usr/include/" || die "no tslib.h"
bunzip2 -c "$SR/fs/usr/lib/libts-1.0.so.0.0.0.bz2" > "$S/usr/lib/libts-1.0.so.0.0.0" || die "no libts in $SR"
ln -sf libts-1.0.so.0.0.0 "$S/usr/lib/libts-1.0.so.0"; ln -sf libts-1.0.so.0.0.0 "$S/usr/lib/libts.so"
mkdir -p "$S/usr/lib/pkgconfig"
printf 'prefix=%s/usr\nlibdir=${prefix}/lib\nincludedir=${prefix}/include\n\nName: tslib\nDescription: touchscreen access\nVersion: 1.1.0\nLibs: -L${libdir} -lts\nCflags: -I${includedir}\n' "$S" > "$S/usr/lib/pkgconfig/tslib.pc"
cp "$S/usr/lib/pkgconfig/tslib.pc" "$S/usr/lib/pkgconfig/tslib-1.0.pc"
# the .la files would point the link at /usr/lib
find "$S" -name '*.la' -delete
sed -i "s|^prefix=/usr|prefix=$S/usr|" "$S"/usr/lib/pkgconfig/*.pc
export FREETYPE_CONFIG=$S/usr/bin/freetype-config LIBPNG_CONFIG=$S/usr/bin/libpng-config
sed -i "s|^prefix=/usr|prefix=$S/usr|; s|^exec_prefix=.*|exec_prefix=$S/usr|; s|^includedir=.*|includedir=$S/usr/include|; s|^libdir=.*|libdir=$S/usr/lib|" "$S/usr/bin/freetype-config" "$S/usr/bin/libpng-config" 2>/dev/null

step "DirectFB 1.7.7 (Debian's directfb_1.7.7.orig), by jor1k's own recipe for the shipped 1.7.6 (or1k-toolchain's progs.make, DirectFB)"
unpack directfb_1.7.7.orig.tar.gz directfb
( cd directfb && run directfb patch -Np1 -i "$K/directfb-sigval.patch" \
  && sed -i -e "s;PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;0;" lib/direct/os/linux/glibc/mutex.h \
  && run directfb env CFLAGS="-O2 -fpic -DDIRECT_BUILD_NO_SA_SIGINFO=1" LIBS=-lstdc++ ./configure $CONF --program-prefix= \
       --disable-network --disable-multicore --disable-x11 --with-gfxdrivers=none \
       --with-inputdrivers=tslib,keyboard,linuxinput --sysconfdir=/etc \
  && run directfb make $J && run directfb make install DESTDIR="$D" && run directfb make install DESTDIR="$S" ) || exit 1
find "$S" -name '*.la' -delete
sed -i "s|^prefix=/usr|prefix=$S/usr|" "$S"/usr/lib/pkgconfig/*.pc
grep -a -E "^ *(PNG|JPEG|FreeType|GIF|MPEG2|Video4Linux|zlib|Tslib|Linux FBDev|Generic /dev/mem)[^ ]* " "$OUT/directfb.log" | head -20 >> "$OUT/steps.txt"

step "openssl 1.0.1h (to build links against), by jor1k's recipe: its two patches, big-endian"
unpack openssl-1.0.1h.tar.gz openssl
( cd openssl && run openssl patch -Np1 -i "$K/linux-musl-libc-termios.patch" && run openssl patch -Np1 -i "$K/openssl-1.0.1h-fix_parallel_build-1.patch" \
  && run openssl ./Configure linux-generic32 shared --prefix=/usr --libdir=lib --openssldir=/etc/ssl zlib-dynamic -DB_ENDIAN \
  && run openssl make CC=$H-gcc AR="$H-ar r" RANLIB=$H-ranlib LD=$H-ld && run openssl make install_sw INSTALL_PREFIX="$S" ) || exit 1
find "$S" -name '*.la' -delete
sed -i "s|^prefix=/usr|prefix=$S/usr|" "$S"/usr/lib/pkgconfig/*.pc

step "links 2.8 against DirectFB 1.7.7, by jor1k's recipe (--enable-graphics --without-x --with-ssl --with-fb)"
unpack links-2.8.tar.bz2 links
( cd links && sed -i -e "s;*last_val;last_val;" dip.c \
  && run links env CC=$H-gcc ./configure $CONF --enable-graphics --without-x --with-ssl --with-fb \
  && run links make $J && run links make install DESTDIR="$D" ) || exit 1

step "DirectFB-examples 1.6.0 against DirectFB 1.7.7, by jor1k's recipe (-O2 -mhard-float)"
unpack DirectFB-examples-1.6.0.tar.gz dfbex
( cd dfbex && run dfbex env CFLAGS="-O2 -mhard-float -I$S/usr/include/directfb" ./configure $CONF \
  && run dfbex make $J && run dfbex make install DESTDIR="$D" ) || exit 1

step "coremark 1.01 (GitHub eembc/coremark v1.01), its linux port, as the shipped 1.0 was (-O2 -lrt)"
unpack coremark-1.01.tar.gz coremark
( cd coremark && run coremark make PORT_DIR=linux CC=$H-gcc link && mkdir -p "$D/usr/bin" && cp coremark.exe "$D/usr/bin/coremark" ) || exit 1

step "the shipped layout"
cd "$D/usr" || die "no $D/usr"
rm -rf include share/man lib/pkgconfig lib/*.la lib/*.a
find lib -name '*.la' -delete
find . -type f | LC_ALL=C sort | while read -r f; do
  [ "$(head -c 4 "$f" | od -An -c | tr -d ' ')" = '177ELF' ] || continue
  case $(readelf -h "$f" 2>/dev/null | awk '/Type:/ { print $2 }') in
    EXEC) $H-strip --strip-all "$f" ;;
    DYN) $H-strip --strip-unneeded "$f" ;;
  esac
done
# what they need must be in the set: report each NEEDED not ours (the set's)
find . -type f | while read -r f; do readelf -d "$f" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'; done | sort -u > "$OUT/needed.txt"
cd "$WORK"
step "the result"
( cd "$D" && find . -type f -printf '%s %p\n' | sort -k2 ) > "$OUT/files.txt"
( cd "$D" && find . -type l -printf 'link %p -> %l\n' | sort -k2 ) >> "$OUT/files.txt"
tar -czf "$OUT/root.tar.gz" -C "$D" usr || die "cannot write root.tar.gz"
grep -c . "$OUT/files.txt" | sed 's/$/ files and links/' | tee -a "$OUT/steps.txt"
step "done"
