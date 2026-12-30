#!/bin/bash
# test-ce-import -- the code engine's host importer (docs/codeengine.md,
# plan-codeengine M1.1). The 64-bit disk's C4IX programs go into a CES1
# store as build 1, twice: the two stores must be byte-identical. The store
# is checked against its own rules and, image by image, against
# libjs/c4r.js (tools/ce/ce-check.mjs). Then the refusals: a game's image,
# a private game's, and a build written twice. Then --games: the game in,
# build.txt's games: yes, the private one still skipped; ce-check passes it,
# and fails the same build without that line; --games with --skip-games
# refused. plan-cegcc C1: a corpus compiled two ways by ce-corpus.sh, as two
# builds of a set with build.txt's compiler, cflags and set; --skip and
# --skipped; the new keys' refusals; --drop and --gc; and gcc's
# configurations refused until gcc writes source maps.
set -u
cd "$(dirname "$0")/../.."
IMAGES=${CE_IMAGES:-.c4pc/disk64}
W=.ce-import
rm -rf $W; mkdir -p $W
fail=0
ok()  { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }

[ -d "$IMAGES" ] || { bad "no $IMAGES (make .c4pc/disk64.tar)"; exit 1; }

# ---- build 1, twice ----
for s in a b; do
  if node tools/ce/ce-import.mjs --images $IMAGES --db $W/$s --id 1 --skip-games > $W/$s.out 2>&1; then
    [ $s = a ] && ok "import: $(tail -1 $W/$s.out | sed 's/^ce-import: //')"
  else
    bad "import into $W/$s"; tail -5 $W/$s.out
  fi
done
skips=$(grep -c '^ce-import: skip ' $W/a.out)
echo "        skipped, each named: $skips ($(grep '^ce-import: skip ' $W/a.out | sed 's/^ce-import: skip //; s/:.*//' | tr '\n' ' '))"
if diff -r $W/a $W/b > $W/diff.out 2>&1; then ok "two imports of the same images are byte-identical"
else bad "two imports differ"; head -5 $W/diff.out; fi

# ---- the store's rules, and the images as the explorer reads them ----
node tools/ce/ce-check.mjs $W/a --images $IMAGES || fail=1

# ---- refusals ----
mkdir -p $W/game $W/private
# Since the minimal root (c4pc 6a51891b) the 64-bit disk holds no games, so
# the refusal is tried on one of the 32-bit games' images when none is there.
game=$(grep '^ce-import: skip .*: a game ' $W/a.out | head -1 | sed 's/^ce-import: skip //; s/:.*//')
if [ -n "$game" ]; then gsrc="$IMAGES/$game"
elif [ -f src/c4bb/images/games/hangman.c4r ]; then game=hangman.c4r; gsrc=src/c4bb/images/games/$game
fi
if [ -n "$game" ]; then
  cp "$gsrc" $W/game/
  if node tools/ce/ce-import.mjs -q --images $W/game --db $W/g --id 1 > $W/g.out 2>&1; then bad "a game's image ($game) was imported"
  else grep -q 'games are refused' $W/g.out && ok "a game's image is refused ($game)" || { bad "refused, but not as a game"; cat $W/g.out; }; fi
else
  bad "no game's image among $IMAGES to try the refusal on"
fi
prog=$(ls $IMAGES | grep '^c4ix-echo.c4r$' || ls $IMAGES | grep '\.c4r$' | head -1)
cp "$IMAGES/$prog" $W/private/c4ix-bloodreg.c4r
if node tools/ce/ce-import.mjs --images $W/private --db $W/p --id 1 --skip-games > $W/p.out 2>&1 && [ -e $W/p/MANIFEST ]; then
  bad "a private game's name was imported"
else
  grep -q "private game" $W/p.out && ok "a private game's image is never stored" || { bad "private: $(cat $W/p.out)"; }
fi
# ---- --games: the game imported, the private one still never stored ----
if [ -n "$game" ]; then
  mkdir -p $W/gp
  cp "$gsrc" $W/gp/ && cp $W/private/c4ix-bloodreg.c4r $W/gp/
  if node tools/ce/ce-import.mjs --images $W/gp --db $W/gy --id 1 --games --label 'a game' > $W/gy.out 2>&1; then
    n=$(sed -n 's/^images: //p' $W/gy/snap/1/build.txt)
    grep -qx 'games: yes' $W/gy/snap/1/build.txt && grep -qx 'label: a game' $W/gy/snap/1/build.txt && [ "$n" = 1 ] && grep -q '^ce-import: skip c4ix-bloodreg.c4r: a private game' $W/gy.out \
      && ok "--games: the game imported ($game), build.txt says games: yes (and --label's label); the private one skipped" \
      || { bad "--games: $(cat $W/gy.out) / $(cat $W/gy/snap/1/build.txt)"; }
    node tools/ce/ce-check.mjs $W/gy > $W/gy-check.out 2>&1 && grep -q 'games (build.txt: games: yes), nothing private' $W/gy-check.out \
      && ok "ce-check: a games build passes, nothing private in it" || { bad "ce-check of the games build:"; grep -v '^  ok' $W/gy-check.out | head -8; }
    cp -r $W/gy $W/gn && sed -i '/^games: yes$/d' $W/gn/snap/1/build.txt
    node tools/ce/ce-check.mjs $W/gn > $W/gn-check.out 2>&1 && bad "ce-check passed games in a build whose build.txt does not say games" \
      || { grep -q 'FAIL.*no game.s image or source' $W/gn-check.out && ok "ce-check: the same games without build.txt's games line fail"; } || bad "gn: $(grep FAIL $W/gn-check.out | head -3)"
  else
    bad "--games: $(cat $W/gy.out)"
  fi
  node tools/ce/ce-import.mjs -q --images $W/gp --db $W/gb --id 1 --games --skip-games > $W/gb.out 2>&1 \
    && bad "--games with --skip-games was taken" || { grep -q 'not both' $W/gb.out && ok "--games and --skip-games together: refused"; } || bad "gb: $(cat $W/gb.out)"
fi

# ---- plan-cegcc C1: a corpus by compiler, build.txt's keys, --skip, --drop, --gc ----
if bash tools/ce/ce-corpus.sh --out $W/corpus --db $W/c --id 1 --set cmp-test lc lcO > $W/corpus.out 2>&1; then
  t1=$W/c/snap/1/build.txt t2=$W/c/snap/2/build.txt
  grep -q '^compiler: c4lc c4pc ' $t1 && grep -qx 'cflags: -O -mfuse -g' $t1 && grep -qx 'cflags: -O -g' $t2 \
    && grep -qx 'set: cmp-test' $t1 && grep -qx 'set: cmp-test' $t2 && grep -qx 'images: 16' $t1 && grep -qx 'images: 16' $t2 \
    && grep -qx 'label: c4lc -O -mfuse -g (32-bit), corpus' $t1 && grep -q 'build.txt.s compiler, cflags, set as the importers write them' $W/corpus/check.out \
    && ok "ce-corpus: c4lc's tests in two configurations, builds 1 and 2 of set cmp-test (16 images each, compiler, cflags, set, label), ce-check passes" \
    || { bad "ce-corpus's builds"; cat $t1 $t2; grep FAIL $W/corpus/check.out | head -5; }
  cmp -s $W/corpus/lc/tests/factorial.c4r $W/corpus/lcO/tests/factorial.c4r && bad "-O -mfuse and -O gave the same factorial.c4r" \
    || ok "the two configurations' code differs (factorial.c4r)"
else
  bad "ce-corpus"; tail -8 $W/corpus.out
fi
if node tools/ce/ce-import.mjs --images $W/corpus/lc --db $W/s --id 1 --skip tests/hello.c4r --skip tests/puts.c4r \
     --skipped 'tests/quake.c4r: gcc failed on d_scan.c' --skipped 'two' > $W/s.out 2>&1; then
  grep -qx 'images: 14' $W/s/snap/1/build.txt && grep -qx 'skipped: tests/quake.c4r: gcc failed on d_scan.c; two' $W/s/snap/1/build.txt \
    && grep -q '^ce-import: skip tests/hello.c4r: left out (--skip)' $W/s.out \
    && ok "--skip leaves an image out, with a line; --skipped's notes in one skipped line" || { bad "--skip: $(cat $W/s.out) / $(cat $W/s/snap/1/build.txt)"; }
else bad "--skip: $(cat $W/s.out)"; fi
r=0
node tools/ce/ce-import.mjs -q --images $W/corpus/lc --db $W/r1 --id 1 --skip tests/none.c4r > $W/r1.out 2>&1 && r=1 || grep -q 'no such image' $W/r1.out || r=1
node tools/ce/ce-import.mjs -q --images $W/corpus/lc --db $W/r2 --id 1 --set 'a b' > $W/r2.out 2>&1 && r=1 || grep -q '^ce-import: --set' $W/r2.out || r=1
node tools/ce/ce-import.mjs -q --images $W/corpus/lc --db $W/r3 --id 1 --skipped 'a;b' > $W/r3.out 2>&1 && r=1 || grep -q '^ce-import: --skipped' $W/r3.out || r=1
node tools/ce/ce-import.mjs -q --images $W/corpus/lc --db $W/r4 --id 1 --compiler "$(printf 'x%.0s' $(seq 81))" > $W/r4.out 2>&1 && r=1 || grep -q '^ce-import: --compiler' $W/r4.out || r=1
[ $r = 0 ] && [ ! -e $W/r1/MANIFEST ] && [ ! -e $W/r2/MANIFEST ] && [ ! -e $W/r3/MANIFEST ] && [ ! -e $W/r4/MANIFEST ] \
  && ok "refused, nothing written: --skip of no image, a bad --set, --skipped with a \";\", an 81-character --compiler" \
  || bad "the refusals: $(cat $W/r1.out $W/r2.out $W/r3.out $W/r4.out)"
if [ -d $W/c/snap/2 ]; then
  cp -r $W/c $W/cd
  node tools/ce/ce-import.mjs --drop 2 --db $W/cd > $W/drop.out 2>&1 && [ "$(cat $W/cd/MANIFEST)" = "$(printf 'CES1\nbuild 1 snap/1')" ] && [ -d $W/cd/snap/2 ] \
    && ok "--drop 2: the manifest names build 1 alone; snap/2 stays until --gc" || bad "--drop: $(cat $W/drop.out) / $(cat $W/cd/MANIFEST)"
  node tools/ce/ce-import.mjs --gc --db $W/cd > $W/gc.out 2>&1 && [ ! -e $W/cd/snap/2 ] && diff -r $W/c/snap/1 $W/cd/snap/1 > /dev/null && [ ! -e $W/cd/LOCK.host ] \
    && ok "--gc: snap/2 removed; build 1 byte for byte as it was; no lock left" || bad "--gc: $(cat $W/gc.out)"
  node tools/ce/ce-import.mjs -q --drop 2 --db $W/cd > $W/drop2.out 2>&1 && bad "--drop of a build not in the manifest was taken" \
    || { grep -q 'not in' $W/drop2.out && ok "--drop of a build not in the manifest: refused"; } || bad "drop2: $(cat $W/drop2.out)"
  node tools/ce/ce-check.mjs $W/cd > $W/cd-check.out 2>&1 && ok "ce-check: the store after --drop and --gc" || { bad "ce-check after --drop:"; grep FAIL $W/cd-check.out | head -5; }
fi
# gcc's configurations: refused until gcc writes source maps (C0), then imported
if [ -x "$HOME/opt/c4-gcc/bin/c4-elf-gcc" ] || [ -n "${C4_GCC:-}" ]; then
  if bash tools/ce/ce-corpus.sh --out $W/gcorpus --db $W/gc --id 1 gO2 > $W/gcorpus.out 2>&1; then
    ok "ce-corpus gO2: $(grep '^ce-corpus: build 1' $W/gcorpus.out | sed 's/^ce-corpus: //')"
  else
    grep -q 'writes no source maps' $W/gcorpus.out && ok "ce-corpus gO2: refused, gcc writes no source maps yet (plan-cegcc C0)" \
      || bad "ce-corpus gO2: $(tail -5 $W/gcorpus.out)"
  fi
fi
if node tools/ce/ce-import.mjs -q --images $IMAGES --db $W/a --id 1 --skip-games > $W/again.out 2>&1; then bad "build 1 written a second time"
else grep -q 'never rewritten' $W/again.out && ok "a build already in the manifest is never rewritten" || { bad "again: $(cat $W/again.out)"; }; fi

[ $fail = 0 ] && rm -rf $W
exit $fail
