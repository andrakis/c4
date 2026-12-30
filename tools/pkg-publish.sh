#!/bin/bash
# pkg-publish.sh PUBLIC SRC COMMIT DEST [KEEP] -- make pkg-publish's sending
# (docs/c4ix-packages.md, "The public repository"; plan-pkghistory.md H1).
#
# PUBLIC (the publishing host: ~/c4pkgs/public) is the whole public repository in the
# layout tools/pkgsets.py keeps: every set published, its pool, sets/. The
# built set SRC (.c4pc/pkgs-public) is added to it as STAMP-COMMIT, the KEEP
# newest sets are kept (0, the default: all, until there is an archive), and
# then DEST (an rsync-only account: rrsync, or a directory for the tests)
# is made a copy of PUBLIC, in the order that never shows a reader an INDEX
# whose files are not there yet:
#   1. the package files;
#   2. sets/STAMP-COMMIT/ (each set's INDEX and its signature);
#   3. INDEX.sig, then INDEX;
#   4. sets/LIST;
#   5. --delete: what PUBLIC no longer has (the prune's) goes from DEST.
# PKG_RSH: rsync's -e (the key, IdentitiesOnly), for a remote DEST. PKG_KEY:
# the public key (as /etc/pkg/keys has it) every set's signature is checked by.
#
# A PUBLIC with no sets (the first publish in this layout) is refused unless
# PKG_PUBLIC_NEW=1: the last pass would delete from DEST every set PUBLIC has
# not, and the sets already out there go into PUBLIC first (H1b).
set -u
[ $# -ge 4 ] || { echo "usage: pkg-publish.sh PUBLIC SRC COMMIT DEST [KEEP]"; exit 2; }
PUBLIC=$1 SRC=$2 COMMIT=$3 DEST=$4 KEEP=${5:-0}
HERE=$(dirname "$0")
case $DEST in *: | */) ;; *) echo "pkg-publish: DEST ends with : or / (USER@HOST: or DIR/)"; exit 1 ;; esac
[ -f "$SRC/INDEX" ] && [ -f "$SRC/INDEX.sig" ] || { echo "pkg-publish: $SRC has no signed INDEX"; exit 1; }
if [ ! -f "$PUBLIC/sets/LIST" ] && [ "${PKG_PUBLIC_NEW:-}" != 1 ]; then
  echo "pkg-publish: $PUBLIC holds no sets: its first publish would delete from $DEST every set it has"
  echo "  not. Put those in $PUBLIC first, or say PKG_PUBLIC_NEW=1 to start the history at this set."
  exit 1
fi
python3 -I $HERE/pkgsets.py add "$PUBLIC" "$SRC" --commit "$COMMIT" --keep "$KEEP" || exit 1
python3 -I $HERE/pkgsets.py check "$PUBLIC" ${PKG_KEY:+--key "$PKG_KEY"} || exit 1
R=(rsync -a)
[ -n "${PKG_RSH:-}" ] && R+=(-e "$PKG_RSH")
"${R[@]}" --exclude=/INDEX --exclude=/INDEX.sig --exclude=/sets/ "$PUBLIC/" "$DEST" || exit 1
"${R[@]}" --exclude=/sets/LIST --include=/sets/ --include='/sets/**' --exclude='*' "$PUBLIC/" "$DEST" || exit 1
# (by their bytes, -c: a new INDEX.sig is the old one's size, and may be
# the same second's; the package files and sets/ are never changed once made)
"${R[@]}" -c "$PUBLIC/INDEX.sig" "$PUBLIC/INDEX" "$DEST" || exit 1
"${R[@]}" -c --include=/sets/ --include=/sets/LIST --exclude='*' "$PUBLIC/" "$DEST" || exit 1
"${R[@]}" --delete "$PUBLIC/" "$DEST" || exit 1
echo "pkg-publish: $DEST has $(grep -c '^name: ' "$PUBLIC/INDEX") packages, $(wc -l < "$PUBLIC/sets/LIST") sets"
