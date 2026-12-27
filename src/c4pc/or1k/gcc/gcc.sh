#!/bin/bash
# gcc.sh DL OUT -- the guests' gcc and binutils into OUT/root (make or1k-gcc)
#
# Like the kernel's kernel.sh: DL (OR1K_DL, outside the tree) has the archives
# SHA256SUMS here names, and DL/build a cache shared by every worktree, keyed
# by the sha256 of build.sh and SHA256SUMS, which decide it. A recipe in the
# cache is unpacked in seconds; a new one is built once with build.sh (about
# 25 minutes on 3 processors; 4 GB under $HOME, never /tmp: build it on
# a build host with the room).
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 2 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$1; OUT=$2
for f in $(awk '{ print $2 }' "$K/SHA256SUMS"); do
  [ -f "$DL/$f" ] && continue
  echo "gcc.sh: no $DL/$f." >&2
  echo "  The guests' gcc and binutils are built from the archives $K/SHA256SUMS names" >&2
  echo "  (src/c4pc/or1k/gcc/README.md says where each comes from). On helios they are in" >&2
  echo "  ~/git/or1k-dl; elsewhere make that folder (or set OR1K_DL) with them." >&2
  exit 1
done
key=$(cd "$K" && sha256sum build.sh SHA256SUMS | sha256sum | cut -c1-16)   # what decides the result
C=$DL/build/gcc-$key
if [ ! -f "$C/root.tar.gz" ]; then
  echo "gcc.sh: no gcc for this recipe ($key) in $DL/build: building it"
  mkdir -p "$DL/build" || exit 1
  T=$DL/build/.new-gcc-$key-$$
  rm -rf "$T"
  case "${TMPDIR:-/tmp}" in "$HOME"/*) W=$TMPDIR ;; *) W=$HOME ;; esac
  WORK=$(mktemp -d "$W/or1k-gcc.XXXXXX") bash "$K/build.sh" "$DL" "$T" || { rm -rf "$T"; exit 1; }
  mv -T "$T" "$C" 2>/dev/null || rm -rf "$T"
fi
rm -rf "$OUT/root" && mkdir -p "$OUT/root" || exit 1
tar -xmzf "$C/root.tar.gz" -C "$OUT/root" || exit 1   # -m: no times (a shared folder refuses them on symlinks)
cp "$C/files.txt" "$OUT/" && echo "$C" > "$OUT/cache.txt" && touch "$OUT/root.stamp"
echo "gcc.sh: $OUT/root is $C's ($(grep -c . "$OUT/files.txt") files and links)"
