#!/bin/bash
# test-ce-importc -- ceimport, the code engine's importer in C
# (docs/codeengine.md, "ceimport"; plan-codeengine M2.1), in 64-bit C4IX on
# c4pc-host64w. The 64-bit disk's programs go into a store twice: here by
# the host importer (tools/ce/ce-import.mjs), and in the machine by
# ceimport from an ext2 disk (hd0) holding the same images and the source
# files the host found. The machine's snapshot, taken off the disk with
# debugfs, must be the host's file for file (build.txt but its source and
# tool lines). Then ceimport's refusals in the machine (a build again, a
# game, a private game) and --gc. Then --games: a game and a private game's
# name, imported here and there with --games, the private one skipped,
# the two snapshots file for file again (tools/ce/ce-importc-test.py).
#   CE_KEEP=1    keep the scratch, the disk and the console (.c4pc/ce-importc)
#   CE_BIN=FILE  a ceimport image to run from hd0 instead of /bin/ceimport
set -u
cd "$(dirname "$0")/../.."
W=.c4pc/ce-importc
fail=0
for t in python3 mke2fs debugfs node; do
  command -v $t > /dev/null || { echo "test-ce-importc: no $t (e2fsprogs: mke2fs makes the disk, debugfs reads the store back)"; exit 1; }
done
rm -rf $W; mkdir -p $W/stage/img $W/stage/src $W/stage/game $W/stage/private
REV=test-ce-importc MADE=2026-01-01T00:00:00Z IMGG=test
# plan-cegcc's keys and --skip, on both sides (the machine's line: ce-importc-test.py's KEYS)
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/host --id 1 --skip-games --rev $REV --made $MADE --img-g $IMGG \
     --compiler 'c4lc test' --cflags '-O -mfuse -g' --set cmp-test --skipped 'tests/quake.c4r: gcc failed' --skipped 'two' \
     --skip c4ix-echo.c4r > $W/host.out 2>&1; then
  echo "  ok    the host's import: $(tail -1 $W/host.out | sed 's/^ce-import: //')"
else
  echo "  FAIL  the host's import"; tail -5 $W/host.out; exit 1
fi
# the images, and the sources the host's import read (text, or changed since compiled)
cp .c4pc/disk64/*.c4[rsl] $W/stage/img/
# a second build for --drop and --gc in the machine: two small programs
mkdir -p $W/stage/img2 && cp .c4pc/disk64/c4ix-echo.c4r .c4pc/disk64/c4ix-cat.c4r $W/stage/img2/
node -e 'import(process.cwd() + "/tools/ce/ces1.mjs").then(({ readSnapshot }) => {
  const s = readSnapshot(process.argv[1]);
  for (const f of s.tables.files) if (f.flags & 9) console.log(s.str(f.path));
})' $W/host/snap/1 > $W/srcs.txt
while read -r f; do mkdir -p "$W/stage/src/$(dirname "$f")"; cp "$f" "$W/stage/src/$f"; done < $W/srcs.txt
echo "  ---   staged: $(ls $W/stage/img | wc -l) images, $(wc -l < $W/srcs.txt) source files"
cp .c4pc/disk64/c4ix-echo.c4r $W/stage/private/c4ix-bloodreg.c4r
# a game: refused, and with --games imported here and in the machine (with a
# private game's name beside it, skipped both times), its sources staged too
if [ -f src/c4bb/images/games/hangman.c4r ]; then
  cp src/c4bb/images/games/hangman.c4r $W/stage/game/
  mkdir -p $W/stage/gamep
  cp src/c4bb/images/games/hangman.c4r $W/stage/private/c4ix-bloodreg.c4r $W/stage/gamep/
  if node tools/ce/ce-import.mjs --images $W/stage/gamep --db $W/hostg --id 1 --games --label 'bsd games' --rev $REV --made $MADE --img-g $IMGG > $W/hostg.out 2>&1; then
    echo "  ok    the host's import of a game, --games: $(tail -1 $W/hostg.out | sed 's/^ce-import: //')"
  else
    echo "  FAIL  the host's import of a game, --games"; tail -5 $W/hostg.out; fail=1
  fi
  node -e 'import(process.cwd() + "/tools/ce/ces1.mjs").then(({ readSnapshot }) => {
    const s = readSnapshot(process.argv[1]);
    for (const f of s.tables.files) if (f.flags & 9) console.log(s.str(f.path));
  })' $W/hostg/snap/1 > $W/srcsg.txt
  while read -r f; do mkdir -p "$W/stage/src/$(dirname "$f")"; cp "$f" "$W/stage/src/$f"; done < $W/srcsg.txt
  echo "  ---   and the game's: $(wc -l < $W/srcsg.txt) source files"
fi
# CE_BIN=IMAGE: that ceimport, from hd0, in place of the disk's (while working on it)
[ -n "${CE_BIN:-}" ] && cp "$CE_BIN" $W/stage/ceimport.c4r
python3 tools/ce/ce-importc-test.py ./c4pc-host64w .c4pc/disk64/c4ix.c4r .c4pc/disk64 $W "$REV" "$MADE" "$IMGG" || fail=1
[ -z "${CE_KEEP:-}" ] && [ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-importc: OK" || { echo "test-ce-importc: FAILED (the machine's console: $W/m)"; exit 1; }
