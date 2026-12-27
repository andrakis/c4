#!/bin/bash
# user.sh DL GCCOUT SYSROOT OUT -- the rebuilt guests' programs into OUT/root (make or1k-user)
#
# Like gcc.sh: DL (OR1K_DL, outside the tree) has the archives (userland/), and
# DL/build a cache shared by every worktree, keyed by this folder's build.sh and
# SHA256SUMS and the gcc build they use (GCCOUT/cache.txt, make or1k-gcc's: its
# xgcc.tar.gz). A recipe not in the cache builds once (about 10 minutes; under
# $HOME, never /tmp: on a build host with the room).
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 4 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$1; G=$2; SR=$3; OUT=$4
GC=$(cat "$G/cache.txt" 2>/dev/null) && [ -f "$GC/xgcc.tar.gz" ] || { echo "user.sh: no xgcc.tar.gz in make or1k-gcc's cache ($G/cache.txt)" >&2; exit 1; }
for f in $(awk '{ print $2 }' "$K/SHA256SUMS"); do
  [ -f "$DL/userland/$f" ] || { echo "user.sh: no $DL/userland/$f (src/c4pc/or1k/userland/README.md)" >&2; exit 1; }
done
key=$( { cd "$K" && sha256sum build.sh SHA256SUMS; basename "$GC"; } | sha256sum | cut -c1-16)
C=$DL/build/user-$key
if [ ! -f "$C/root.tar.gz" ]; then
  echo "user.sh: no build of this recipe ($key) in $DL/build: building it"
  T=$DL/build/.new-user-$key-$$
  rm -rf "$T"
  case "${TMPDIR:-/tmp}" in "$HOME"/*) W=$TMPDIR ;; *) W=$HOME ;; esac
  WORK=$(mktemp -d "$W/or1k-user.XXXXXX") bash "$K/build.sh" "$DL" "$GC/xgcc.tar.gz" "$SR" "$T" || { rm -rf "$DL/build/failed-user-$key"; mv "$T" "$DL/build/failed-user-$key"; echo "user.sh: its logs: $DL/build/failed-user-$key" >&2; exit 1; }
  mv -T "$T" "$C" 2>/dev/null || rm -rf "$T"
fi
rm -rf "$OUT/root" && mkdir -p "$OUT/root" || exit 1
tar -xmzf "$C/root.tar.gz" -C "$OUT/root" || exit 1
cp "$C/files.txt" "$OUT/" && touch "$OUT/root.stamp"
echo "user.sh: $OUT/root is $C's ($(grep -c . "$OUT/files.txt") files and links)"
