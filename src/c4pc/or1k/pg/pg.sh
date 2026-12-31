#!/bin/bash
# pg.sh DL GCCOUT OPT OUT -- PostgreSQL 17.12 for the guests into OUT/root (make or1k-pg)
#
# Like user.sh: DL (OR1K_DL, outside the tree) has the archives (userland/), and
# DL/build a cache shared by every worktree, keyed by this folder's build.sh and
# SHA256SUMS, the gcc build they use (GCCOUT/cache.txt, make or1k-gcc's: its
# xgcc.tar.gz) and OPT (-Os or -O2). A recipe not in the cache builds once (about
# 2 minutes on 8 processors; under $HOME, never /tmp), in the folder or1k-pg-KEY there:
# configure records the build's paths (pg_config, postgres, Makefile.global, the .pc
# files), so two builds of a key by one user are the same bytes. One build of a key at
# a time (flock).
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 4 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$1; G=$2; OPT=$3; OUT=$4
case $OPT in -Os|-O2) ;; *) echo "pg.sh: OPT is -Os or -O2, not $OPT" >&2; exit 2 ;; esac
GC=$(cat "$G/cache.txt" 2>/dev/null) && [ -f "$GC/xgcc.tar.gz" ] || { echo "pg.sh: no xgcc.tar.gz in make or1k-gcc's cache ($G/cache.txt)" >&2; exit 1; }
for f in $(awk '{ print $2 }' "$K/SHA256SUMS"); do
  [ -f "$DL/userland/$f" ] || { echo "pg.sh: no $DL/userland/$f (src/c4pc/or1k/pg/README.md)" >&2; exit 1; }
done
key=$( { cd "$K" && sha256sum build.sh SHA256SUMS; basename "$GC"; echo "$OPT"; } | sha256sum | cut -c1-16)
C=$DL/build/pg-$key
case "${TMPDIR:-/tmp}" in "$HOME"/*) W=$TMPDIR ;; *) W=$HOME ;; esac
if [ ! -f "$C/root.tar.gz" ]; then
  exec 9> "$W/.or1k-pg-$key.lock" && flock 9 || { echo "pg.sh: cannot lock $W/.or1k-pg-$key.lock" >&2; exit 1; }
fi
if [ ! -f "$C/root.tar.gz" ]; then
  echo "pg.sh: no build of this recipe ($key, $OPT) in $DL/build: building it"
  T=$DL/build/.new-pg-$key-$$
  rm -rf "$T" "$W/or1k-pg-$key"
  WORK=$W/or1k-pg-$key bash "$K/build.sh" "$DL" "$GC/xgcc.tar.gz" "$OPT" "$T" || { rm -rf "$DL/build/failed-pg-$key"; mv "$T" "$DL/build/failed-pg-$key"; echo "pg.sh: its logs: $DL/build/failed-pg-$key" >&2; exit 1; }
  mv -T "$T" "$C" 2>/dev/null || rm -rf "$T"
fi
exec 9>&- 2>/dev/null; rm -f "$W/.or1k-pg-$key.lock"
rm -rf "$OUT/root" && mkdir -p "$OUT/root" || exit 1
tar -xmzf "$C/root.tar.gz" -C "$OUT/root" || exit 1
cp "$C/files.txt" "$C/config.txt" "$OUT/" && echo "$C" > "$OUT/cache.txt" && touch "$OUT/root.stamp"
echo "pg.sh: $OUT/root is $C's ($OPT, $(grep -c . "$OUT/files.txt") files and links)"
