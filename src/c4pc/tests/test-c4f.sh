#!/bin/bash
# test-c4f.sh -- the faces' shared core, src/c4pc/c4f.c (plan-fonts F1; make
# test-c4f): Liberation Sans and Liberation Serif Bold Italic, as mkfont.py
# writes them (C4F2, and C4F1 as it wrote before), every glyph filled at
# three sizes by src/c4pc/tests/c4ftest.c built three ways -- gcc at 64 bits
# and at 32 bits (c4pc's), and c4lc at 32 bits, run in C4IX on c4pc-host
# (NetSurf's) -- whose CRCs of what they filled must all be the same; and
# C4F1's the same as C4F2's (the delta-coded points are the same points).
# Run from c4's root.
#   C4F_FONTDIR  the TrueType fonts (default: c4pc's, /usr/share/fonts/truetype)
#   IMAGES       the 32-bit kernel and disk (default src/c4bb/images)
#   C4F_LIBC     C4IX's libc to link with (default $IMAGES/build/lib/libc.c4s)
W=.c4pc/c4ftest
I=${IMAGES:-src/c4bb/images}
LIBC=${C4F_LIBC:-$I/build/lib/libc.c4s}
L=${C4F_FONTDIR:-${C4PC_FONTDIR:-/usr/share/fonts/truetype}}/liberation
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in ./c4pc-host ./c4sc-host32 ./c4rlink32 $I/c4ix32.c4r $I/disk/c4ix.vfs.txt $LIBC; do
  [ -e $f ] || { echo "test-c4f: $f is not there (make c4pc-host c4sc-host32 c4rlink32 c4bb-images)"; exit 1; }
done
rm -rf $W; mkdir -p $W/v1 $W/v2
FACES="sans=$L/LiberationSans-Regular.ttf serif-bolditalic=$L/LiberationSerif-BoldItalic.ttf"
python3 -I src/c4pc/mkfont.py --c4f $W/v2 $FACES || { echo "test-c4f: mkfont.py --c4f failed"; exit 1; }
python3 -I src/c4pc/mkfont.py --c4f1 $W/v1 $FACES || { echo "test-c4f: mkfont.py --c4f1 failed"; exit 1; }
ok "C4F2 $(cd $W/v2 && wc -c *.c4f | head -2 | awk '{printf "%s %d; ", $2, $1}')C4F1 $(cd $W/v1 && wc -c *.c4f | head -2 | awk '{printf "%s %d; ", $2, $1}')"
# the three builds
gcc -O2 -Wall -Isrc/c4pc -o $W/c4ftest64 src/c4pc/tests/c4ftest.c || bad "gcc (64-bit) build"
gcc -m32 -O2 -Wall -Isrc/c4pc -o $W/c4ftest32 src/c4pc/tests/c4ftest.c || bad "gcc -m32 build"
./c4sc-host32 -c 400000 compile -O -conforming -fno-builtin -c -I src/c4ix/libc/include -I src/c4pc \
  src/c4pc/tests/c4ftest.c $W/c4ftest.c4o > $W/cc.log 2>&1 &&
  ./c4rlink32 $W/c4ftest.c4o -l $LIBC -o $W/c4ix-c4ftest.c4r > $W/ld.log 2>&1 || { bad "c4lc build"; tail -3 $W/cc.log $W/ld.log; }
res () { sed -n 's/^c4ftest: [^ ]* \(v[12]\).*: \([0-9]* glyphs.*\)$/\2/p' | tr -d '\r'; }
# C4IX's disk: the images', as links, with /c4ftest named in its manifest
# (the program and the faces at the disk's top, as x-c4ftest-NAME)
mkdir -p $W/disk
for f in $(cd $I/disk && ls -A); do [ -d $I/disk/$f ] && cp -rs "$(realpath $I/disk/$f)" $W/disk/$f || ln -s "$(realpath $I/disk/$f)" $W/disk/$f; done
python3 -I - $W/disk $W/c4ix-c4ftest.c4r $W/v2/sans.c4f $W/v2/serif-bolditalic.c4f $W/v1/sans.c4f << 'PY'
import os, re, sys
d, files = sys.argv[1], sys.argv[2:]
block, sizes = '\tc4ftest/:\n', ''
for i, p in enumerate(files):
    name = ['c4ftest', 'sans.c4f', 'serif-bolditalic.c4f', 'sans1.c4f'][i]
    data = open(p, 'rb').read()
    open(os.path.join(d, 'x-c4ftest-' + name), 'wb').write(data)
    block += '\t\t%s: x-c4ftest-%s\n' % (name, name)
    sizes += '%d x-c4ftest-%s\n' % (len(data), name)
def put(n, text):
    os.remove(os.path.join(d, n))
    open(os.path.join(d, n), 'w').write(text)
m = open(os.path.join(d, 'c4ix.vfs.txt')).read()
if not re.search(r'(?m)^/: root\n', m): sys.exit('no "/: root" in the manifest')
put('c4ix.vfs.txt', re.sub(r'(?m)^/: root\n', lambda k: k[0] + block, m, count=1))
put('c4ix.sizes', open(os.path.join(d, 'c4ix.sizes')).read() + sizes)
PY
printf '/c4ftest/c4ftest /c4ftest/sans.c4f\n/c4ftest/c4ftest /c4ftest/serif-bolditalic.c4f\n/c4ftest/c4ftest /c4ftest/sans1.c4f\nshutdown\n' > $W/in.txt
timeout 900 ./c4pc-host -s --mmu -hz 200 -m 64 -d $W/disk $I/c4ix32.c4r < $W/in.txt > $W/c4ix.out 2> $W/c4ix.err
for face in sans serif-bolditalic; do
  a=$($W/c4ftest64 $W/v2/$face.c4f | res) b=$($W/c4ftest32 $W/v2/$face.c4f | res)
  c=$(grep -a "c4ftest: /c4ftest/$face.c4f " $W/c4ix.out | res)
  [ -n "$a" ] && [ "$a" = "$b" ] && [ "$a" = "$c" ] && ok "$face: gcc 64, gcc 32 and c4lc in C4IX fill alike ($a)" \
    || bad "$face: gcc 64 '$a', gcc 32 '$b', c4lc in C4IX '${c:-none}'"
done
a=$($W/c4ftest64 $W/v2/sans.c4f | res) b=$($W/c4ftest64 $W/v1/sans.c4f | res) c=$(grep -a "c4ftest: /c4ftest/sans1.c4f " $W/c4ix.out | res)
[ -n "$a" ] && [ "$a" = "$b" ] && [ "$a" = "$c" ] && ok "sans as C4F1: the same glyphs as C4F2's, in gcc and in C4IX" || bad "C4F1 '$b' (C4IX '${c:-none}'), C4F2 '$a'"
$W/c4ftest64 $W/v2/sans.c4f | grep -q " v2 Liberation Sans Regular: " && ok "C4F2 names its face: Liberation Sans, Regular" || bad "the face's names: $($W/c4ftest64 $W/v2/sans.c4f)"
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4f: passed" || echo "test-c4f: FAILED (in $W)"
exit $fail
