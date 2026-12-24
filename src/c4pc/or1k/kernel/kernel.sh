#!/bin/bash
# kernel.sh DL OUT -- the guests' kernel into OUT (make or1k-kernel's rule)
#
# DL is the downloads folder (on helios ~/git/or1k-dl): kernel.org's
# linux-5.8.tar.xz and the or1k-linux-musl gcc 4.9.1 toolchain
# (or1k-gcc-musl-4.9.1.tbz), and DL/build, a cache shared by every worktree.
# A kernel is cached under the sha256 of this folder's recipe (every file but
# README.md; SHA256SUMS pins the tarball and the toolchain), so a worktree
# whose recipe matches gets it in seconds, and only a changed recipe builds
# (build.sh, about 4 minutes; its tree, 1.7 GB, goes under $HOME, never /tmp).
set -u
K=$(cd "$(dirname "$0")" && pwd)
[ $# = 2 ] || { sed -n '2,/^set -u/p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 2; }
DL=$1; OUT=$2
if [ ! -f "$DL/linux-5.8.tar.xz" ] || [ ! -f "$DL/or1k-gcc-musl-4.9.1.tbz" ]; then
  echo "kernel.sh: no $DL/linux-5.8.tar.xz or $DL/or1k-gcc-musl-4.9.1.tbz." >&2
  echo "  The guests' kernel is built from them (src/c4pc/or1k/kernel/README.md)." >&2
  echo "  On helios they are in ~/git/or1k-dl; elsewhere make that folder (or set OR1K_DL) with" >&2
  echo "  https://cdn.kernel.org/pub/linux/kernel/v5.x/linux-5.8.tar.xz and the toolchain" >&2
  echo "  (andrakis/openrisc-toolchain's release), whose sha256s are in $K/SHA256SUMS." >&2
  exit 1
fi
key=$(cd "$K" && ls | grep -v -x README.md | LC_ALL=C sort | xargs sha256sum | sha256sum | cut -c1-16)
C=$DL/build/linux-$key
mkdir -p "$OUT" || exit 1
if [ ! -f "$C/vmlinux.bin" ]; then
  echo "kernel.sh: no kernel for this recipe ($key) in $DL/build: building it"
  mkdir -p "$DL/build" || exit 1
  T=$DL/build/.new-$key-$$
  rm -rf "$T"
  case "${TMPDIR:-/tmp}" in "$HOME"/*) ;; *) export TMPDIR=$HOME ;; esac
  bash "$K/build.sh" "$DL/linux-5.8.tar.xz" "$DL/or1k-gcc-musl-4.9.1.tbz" "$T" || { rm -rf "$T"; exit 1; }
  rm -f "$T/vmlinux"          # 60 MB with its symbols: System.map is enough
  # a worktree building the same recipe at the same time made the same bytes
  mv -T "$T" "$C" 2>/dev/null || rm -rf "$T"
fi
cp "$C/vmlinux.bin" "$C/vmlinux.gz" "$C/config" "$C/System.map" "$OUT/" || exit 1
echo "kernel.sh: $OUT/vmlinux.bin is $C's ($(sha256sum < "$OUT/vmlinux.bin" | cut -c1-16)...)"
