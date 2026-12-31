#!/bin/bash
# build.sh DL XGCC OPT OUT -- PostgreSQL 17.12 for Linux-on-OpenRISC guests (plan-or1kpg O2),
# cross-built by the cross gcc src/c4pc/or1k/gcc builds, for the package postgres-or1k
# (plan-or1kpkg): prefix /opt/pgsql, on the guest's own disk.
#
#   DL    the downloads folder (on helios ~/git/or1k-dl): userland/postgresql-17.12.tar.bz2
#         and zlib-1.2.8.tar.gz, checked against SHA256SUMS here
#   XGCC  xgcc.tar.gz, the cross gcc src/c4pc/or1k/gcc's build.sh keeps (or1k-gcc b1a601a26d)
#   OPT   -Os (C4IX's PostgreSQL's level) or -O2
#   OUT   where root.tar.gz (opt/pgsql, stripped), files.txt, config.txt and the logs go
#
# zlib is built only to build against: the guests have libz.so.1 from the same 1.2.8. It is
# built without readline, ICU, OpenSSL, LLVM, zstd and lz4, as C4IX's is. Its time zones are
# compiled by this machine's zic (PostgreSQL's own, cross-built, cannot run here). It builds
# in WORK (default a new folder under $HOME), removed at the end unless KEEP=1.
set -u
# run from c4's make (make or1k-pg), PostgreSQL's own make must still be the top level:
# its Makefile.global builds the generated headers (utils/errcodes.h ...) only when
# MAKELEVEL is 0, and the outer make's MAKEFLAGS would carry its options and jobserver
unset MAKELEVEL MAKEFLAGS MFLAGS MAKEOVERRIDES
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 4 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$(cd "$1" && pwd) || exit 1
XG=$(cd "$(dirname "$2")" && pwd)/$(basename "$2") || exit 1
OPT=$3
case $OPT in -Os|-O2) ;; *) echo "build.sh: OPT is -Os or -O2"; exit 2 ;; esac
mkdir -p "$4" && OUT=$(cd "$4" && pwd) || exit 1
die () { echo "build.sh: $*" >&2; exit 1; }
( cd "$DL/userland" && sha256sum --quiet -c "$K/SHA256SUMS" ) || die "an archive in $DL/userland is not the one SHA256SUMS names"
command -v zic > /dev/null || [ -x /usr/sbin/zic ] || die "no zic on this machine (tzdata's)"
ZIC=$(command -v zic || echo /usr/sbin/zic)
WORK=${WORK:-$(mktemp -d "$HOME/or1k-pg.XXXXXX")} || die "no work folder"
mkdir -p "$WORK" && cd "$WORK" || die "cannot use $WORK"
[ "${KEEP:-0}" = 1 ] || trap 'rm -rf "$WORK"' EXIT
J=-j${JOBS:-$(nproc)}
: > "$OUT/steps.txt"
step () { echo "== $* ($(date -u +%T) UTC)" | tee -a "$OUT/steps.txt"; }
run () { local n=$1; shift; "$@" >> "$OUT/$n.log" 2>&1 || { tail -40 "$OUT/$n.log" >&2; die "$n failed (see $OUT/$n.log)"; }; }
H=or1k-linux-musl
S=$WORK/staging                    # what is built against, not shipped
D=$WORK/dest                       # what is shipped: DESTDIR, prefix /opt/pgsql
P=/opt/pgsql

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

step "zlib 1.2.8, to build against"
mkdir zlib && tar -xzf "$DL/userland/zlib-1.2.8.tar.gz" -C zlib --strip-components=1 || die "no zlib"
( cd zlib && run zlib env CC=$H-gcc AR=$H-ar RANLIB=$H-ranlib CFLAGS=-O2 ./configure --prefix=/usr \
  && run zlib make $J && run zlib make install DESTDIR="$S" ) || exit 1

step "PostgreSQL 17.12 ($OPT)"
mkdir pg && tar -xjf "$DL/userland/postgresql-17.12.tar.bz2" -C pg --strip-components=1 || die "no postgresql"
cd pg
# the cross ld finds a library's own libraries only where it is told (its built-in paths are
# the 4.9.1 toolchain's build host's)
CONF=(--build="$(gcc -dumpmachine)" --host=$H --prefix=$P
      --without-readline --without-icu --without-openssl --without-llvm --without-zstd --without-lz4
      --with-zlib --disable-rpath)
# configure's answers where musl 1.1.6 differs from what PostgreSQL 17 expects:
# - syncfs: musl before 1.1.20 declares it void, not int, so it is taken as absent and
#   PostgreSQL syncs file by file, as on a system without it
# - the linker flags configure tries by running a program, which a cross build cannot (it
#   assumes no): --export-dynamic, without which the server's loadable modules (plpgsql,
#   the snowball dictionaries initdb loads) cannot find its symbols; and --as-needed, as a
#   native Linux build has
PGAC=(ac_cv_func_syncfs=no pgac_cv_prog_cc_LDFLAGS_EX_BE__Wl___export_dynamic=yes
      pgac_cv_prog_cc_LDFLAGS__Wl___as_needed=yes)
run configure env "${PGAC[@]}" CC=$H-gcc AR=$H-ar RANLIB=$H-ranlib STRIP=$H-strip \
  CFLAGS="$OPT" CPPFLAGS="-I$S/usr/include" \
  LDFLAGS="-L$S/usr/lib -Wl,-rpath-link,$S/usr/lib -Wl,-rpath-link,$WORK/tc/$H/$H/lib" \
  ./configure "${CONF[@]}"
# what configure found, for the README and the report (spinlocks, atomics, semaphores, shm)
grep -E '^#define (HAVE_SPINLOCKS|HAVE_ATOMICS|HAVE_GCC__SYNC|HAVE_GCC__ATOMIC|USE_.*SEMAPHORES|USE_.*SHARED_MEMORY|PG_INT64_TYPE|ALIGNOF_DOUBLE|SIZEOF_|WORDS_BIGENDIAN|HAVE_SPINLOCK)' \
  src/include/pg_config.h > "$OUT/config.txt" || true
grep -E 'spinlock|atomic|semaphore|shared memory' "$OUT/configure.log" | tail -20 >> "$OUT/config.txt"
run make make $J
run make make $J -C src/test/regress
step "install into DESTDIR (time zones by $ZIC)"
run install make install DESTDIR="$D" ZIC="$ZIC"
run install make -C src/test/regress install DESTDIR="$D" ZIC="$ZIC"
# pg_regress and its files, for the guest's regression run (plan-or1kpg O4)
mkdir -p "$D$P/lib/pgxs/src/test/regress" "$D$P/share/regress"
# (data/ for test_setup's COPYs, resultmap for the platforms' other expected files)
cp src/test/regress/pg_regress "$D$P/bin/" || die "no pg_regress"
cp -r src/test/regress/sql src/test/regress/expected src/test/regress/data src/test/regress/parallel_schedule \
  src/test/regress/resultmap "$D$P/share/regress/" || die "the regression tests' files are not all there"
cp src/test/regress/regress.so "$D$P/lib/" || die "no regress.so"
cp COPYRIGHT "$D$P/" || die "no COPYRIGHT"
cd "$WORK"

step "the shipped layout: stripped, no static libraries or headers"
find "$D$P" -name '*.a' -delete
rm -rf "$D$P/include"
find "$D$P/bin" "$D$P/lib" -type f | while read -r f; do
  $H-readelf -h "$f" > /dev/null 2>&1 && { $H-strip --strip-unneeded "$f" || die "cannot strip $f"; }
done
( cd "$D" && find opt -type f -o -type l | LC_ALL=C sort ) > "$OUT/files.txt"
( cd "$D" && tar --sort=name --mtime=2026-12-31T00:00:00Z --owner=0 --group=0 --numeric-owner -cf - opt | gzip -n9 ) > "$OUT/root.tar.gz"
$H-readelf -h "$D$P/bin/postgres" | grep -E 'Class|Data|Machine' | tee -a "$OUT/steps.txt"
$H-readelf -S "$D$P/bin/postgres" | grep -q '\.symtab' && die "postgres is not stripped"
$H-readelf --dyn-syms -W "$D$P/bin/postgres" | awk '$7 != "UND" && $8 == "palloc"' | grep -q . ||
  die "postgres does not export its symbols (palloc): its modules would not load"
$H-readelf -d "$D$P/bin/postgres" | grep NEEDED | tee -a "$OUT/steps.txt"
du -sh "$D$P" | tee -a "$OUT/steps.txt"
ls -l "$OUT/root.tar.gz" | tee -a "$OUT/steps.txt"
step "done"
