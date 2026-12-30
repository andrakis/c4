#!/bin/bash
# test-c4ix-compat32-doom.sh -- the 32-bit Doom on the 64-bit C4IX
# (plan-compat32 C5; make test-c4ix-compat32-doom): c4pc-host64w with a
# display boots the 64-bit kernel on the 64-bit disk, and the 32-bit system's
# c4ix-doom.c4r (its libc4ix.c4s at /lib32) plays its demo in a 32-bit task:
# the games' accelerators are the 32-bit engine's, its display ring and its
# sound's PCM blocks in its 4-byte words. Its last frame (--shot) must be a
# picture, not one colour, and its sound (--wav) not silence; ps names it
# "(32)".
#   DOOM_IMG, DOOM_LIBS, DOOM_WAD  the 32-bit image, the directory of the
#     32-bit system's shared libraries (c4ix-NAME.c4s, each /lib32/NAME.c4s)
#     and the shareware WAD (default: the images' and games/doom's)
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/compat32-doom
I=${C4PC_IMAGES:-src/c4bb/images}
IMG=${DOOM_IMG:-$I/disk/c4ix-doom.c4r}
LIBS=${DOOM_LIBS:-$I/disk}
WAD=${DOOM_WAD:-games/doom/data/doom1.wad}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r .c4pc/disk64 "$IMG" "$LIBS/c4ix-libc4ix.c4s" "$WAD"; do
  [ -e "$f" ] || { echo "test-c4ix-compat32-doom: $f is not there (make c4bb-images, the games' data)"; exit 1; }
done
rm -rf $W; mkdir -p $W
cp -rs "$(realpath .c4pc/disk64)" $W/disk
mkdir -p $W/disk/lib32 $W/disk/doom32
for l in "$LIBS"/c4ix-*.c4s; do n=$(basename "$l"); cp "$l" $W/disk/lib32/${n#c4ix-}; done
cp "$IMG" $W/disk/doom32/doom.c4r
cp "$WAD" $W/disk/doom32/doom1.wad
printf 'wait 4\ncp /doom32/doom1.wad /tmp/doom1.wad\n/doom32/doom.c4r -iwad /tmp/doom1.wad &\nsleep 20\nps\n' > $W/in.txt
timeout 600 ./c4pc-host64w --as-libjs -s --mmu -m 128 -c 12000000000 --gui 640x400 --shot $W/frame.png --wav $W/sound.wav -d $W/disk c4ix.c4r < $W/in.txt > $W/out.txt 2> $W/err.txt
L=$W/out.txt
grep -aqF "mmu: 32-bit programs run beside 64-bit ones" $L && ok "the boot says 32-bit programs run here" || bad "no compat32 line in the boot"
grep -aqE "doom.c4r? \(32\)|doom \(32\)" $L && ok "ps names the 32-bit Doom (32)" || bad "ps: no 32-bit doom ($(grep -a doom $L | tail -2 | tr '\n' ' '))"
grep -aqE "killed|not on the 64-bit kernel yet|panic|loader:" $L && { bad "a kill, a refusal or a loader's complaint:"; grep -aE "killed|not on the 64-bit kernel yet|panic|loader:" $L | head -5; }
r=$(python3 -I src/c4pc/tests/compat32-media.py $W/frame.png $W/sound.wav)
echo "  ($r)"
case "$r" in *"colours ok"*) ok "its last frame is a picture";; *) bad "its last frame: $r";; esac
case "$r" in *"sound ok"*) ok "its sound is not silence";; *) bad "its sound: $r";; esac
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4ix-compat32-doom: passed" || echo "test-c4ix-compat32-doom: FAILED (the log: $L)"
exit $fail
