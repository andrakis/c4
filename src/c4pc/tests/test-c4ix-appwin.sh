#!/bin/bash
# test-c4ix-appwin.sh -- app windows at both word sizes (plan-native-windows
# N2; make test-c4ix-appwin): the 64-bit desktop (c4pc-host64w, .c4pc/disk64),
# built here from this tree with its libc4ix and libgui, runs
# src/c4ix/examples/appdemo.c twice: built 64-bit, and built 32-bit on the 64-bit
# kernel (compat32: its libc4ix at /lib32). Each connects, opens its window,
# hears its size and that its frame was read, and a key, and ends by q; the
# display's picture holds its surface, pixel for pixel. Then a second window
# over it, and a present of a square of the first under the second's edge:
# the second stays on top (a present is drawn at once only when nothing
# covers its window, N3b). And NetSurf, the 32-bit disk's (compat32), in
# its window on the 64-bit desktop: its title, menus and the page's colours
# on the screen, drawn in the faces (plan-native-windows N9); Ctrl+Q ends it.
# Only the records
# cross between the words: they are 4-byte words either way. test-desktop-appwin.mjs
# is the 32-bit desktop's test, in full. AW_KEEP=1 keeps .c4pc/appwin64.
# appdemo a third time, built -mlp64 (plan-lp64 L8d): an LP64 program, its
# int 4 bytes and its word 8, which its WA_HELLO says. Each one's 8-bit
# surface too, through its palette (ints: 4 bytes an entry in the 32-bit and
# the LP64 program, 8 in the ILP64 one). PORTS_LP64=1: the desktop itself
# LP64 (disk64.sh's), against the LP64 libgui, libarc and libc4ix (/lib/lp64).
set -u
D64=${AW_D64:-.c4pc/disk64}
IMAGES=${AW_IMAGES:-src/c4bb/images}
W=.c4pc/appwin64
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in ./c4pc-host64w ./c4sc-host ./c4rlink ./c4sc-host32 ./c4rlink32 $D64/c4ix.c4r $D64/c4ix-libarc.c4s $IMAGES/disk/c4ix-libc4ix.c4s; do
  [ -e $f ] || { echo "  skip  app windows at 64 bits (no $f)"; exit 0; }
done
rm -rf $W && mkdir -p $W/o/lp64
CC="./c4sc-host -c 400000 compile -O"
CC32="./c4sc-host32 -c 400000 compile -O"
DLP=; [ "${PORTS_LP64:-}" = 1 ] && DLP=1
for f in $D64/c4ix-lp64-libarc.c4s; do [ -e $f ] || { echo "  skip  app windows at 64 bits (no $f)"; exit 0; }; done
build() {
  # the 64-bit libraries and desktop, as disk64.sh builds them: the
  # libraries in both models (lp64/: the LP64 copies, named as /lib/lp64's)
  local lp o
  for lp in "" -mlp64; do
    o=$W/o; [ -n "$lp" ] && o=$W/o/lp64
    for m in lib/libc4ix include/window include/wkapp include/cpustat; do
      $CC $lp -fpic -c -D C4IX_SHARED -I src/c4ix/include src/c4ix/$m.c $o/s_${m#*/}.c4o > $W/cc.log 2>&1 || return 1
    done
    ./c4rlink -r $o/s_libc4ix.c4o $o/s_window.c4o $o/s_wkapp.c4o $o/s_cpustat.c4o -o $o/libc4ix.c4s > /dev/null || return 1
    for m in gui snd; do $CC $lp -fpic -c -D C4IX_SHARED -I src/c4ix/include -I libjs/guest libjs/guest/$m.c $o/s_$m.c4o > $W/cc.log 2>&1 || return 1; done
    ./c4rlink -r $o/s_gui.c4o $o/s_snd.c4o -o $o/libgui.c4s > /dev/null || return 1
  done
  cp $D64/c4ix-libarc.c4s $W/o/libarc.c4s; cp $D64/c4ix-lp64-libarc.c4s $W/o/lp64/libarc.c4s
  local mods="shell tools host term files taskmgr apps edit hl explore wall machines netmgr installer pkgq pkggui appwin draw ui wmcore dialog look95 look31 textgrid savers calc notepad clock" m src
  lp=; o=$W/o; [ -n "$DLP" ] && { lp=-mlp64; o=$W/o/lp64; }
  for m in $mods; do
    src=src/c4ix/user/desktop/$m.c; [ -f $src ] || src=src/winkit/$m.c
    $CC $lp -c -D C4IX_SHARED -I src/c4ix/include -I src/c4ix/user/desktop -I src/winkit $src $W/o/d_$m.c4o > $W/cc.log 2>&1 || { echo "$m" >> $W/cc.log; return 1; }
  done
  $CC $lp -c src/c4ix/libc/fp.c $W/o/d_fp.c4o > /dev/null || return 1
  ./c4rlink $(for m in $mods fp; do echo $W/o/d_$m.c4o; done) -l $o/libgui.c4s -l $o/libarc.c4s -l $o/libc4ix.c4s -o $W/o/c4ix-desktop.c4r > $W/ld.log 2>&1 || return 1
  # appdemo, 64-bit (ILP64 and LP64) and 32-bit
  $CC -c -I src/c4ix/include src/c4ix/examples/appdemo.c $W/o/ad64.c4o > $W/cc.log 2>&1 || return 1
  ./c4rlink $W/o/ad64.c4o -l $W/o/libc4ix.c4s -o $W/o/appdemo64.c4r > /dev/null || return 1
  $CC -mlp64 -c -I src/c4ix/include src/c4ix/examples/appdemo.c $W/o/adlp.c4o > $W/cc.log 2>&1 || return 1
  ./c4rlink $W/o/adlp.c4o -l $W/o/lp64/libc4ix.c4s -o $W/o/appdemolp.c4r > /dev/null || return 1
  $CC32 -c -I src/c4ix/include src/c4ix/examples/appdemo.c $W/o/ad32.c4o > $W/cc.log 2>&1 || return 1
  ./c4rlink32 $W/o/ad32.c4o -l $IMAGES/disk/c4ix-libc4ix.c4s -o $W/o/appdemo32.c4r > /dev/null || return 1
}
echo "  ---   app windows on the 64-bit desktop$([ -n "$DLP" ] && echo ", LP64"): a 64-bit program (ILP64, LP64), and a 32-bit one"
build || { bad "building the 64-bit desktop or appdemo ($W/cc.log, $W/ld.log)"; tail -3 $W/cc.log; exit 1; }
# the disk: the 64-bit one's files, links, with this tree's desktop and
# libraries in place of its own (taken out first: the links are the disk's),
# their sizes as the VFS reads them; appdemo in /awtest; the 32-bit libc4ix in /lib32
cp -rs "$(realpath $D64)" $W/disk
for f in c4ix-desktop.c4r c4ix-libc4ix.c4s c4ix-libgui.c4s c4ix-lp64-libc4ix.c4s c4ix-lp64-libgui.c4s c4ix.sizes; do rm -f $W/disk/$f; done
cp $W/o/c4ix-desktop.c4r $W/disk/
cp $W/o/libc4ix.c4s $W/disk/c4ix-libc4ix.c4s; cp $W/o/libgui.c4s $W/disk/c4ix-libgui.c4s
cp $W/o/lp64/libc4ix.c4s $W/disk/c4ix-lp64-libc4ix.c4s; cp $W/o/lp64/libgui.c4s $W/disk/c4ix-lp64-libgui.c4s
python3 -I - "$(realpath $D64)/c4ix.sizes" $W/disk << 'PY'
import sys, os
src, d = sys.argv[1], sys.argv[2]
ls = open(src).read().split("\n")
for n in ("c4ix-desktop.c4r", "c4ix-libc4ix.c4s", "c4ix-libgui.c4s", "c4ix-lp64-libc4ix.c4s", "c4ix-lp64-libgui.c4s"):
    for i, l in enumerate(ls):
        if l.endswith(" " + n):
            ls[i] = "%d %s" % (os.path.getsize(os.path.join(d, n)), n)
open(os.path.join(d, "c4ix.sizes"), "w").write("\n".join(ls))
PY
mkdir -p $W/disk/awtest $W/disk/lib32
cp $W/o/appdemo64.c4r $W/o/appdemolp.c4r $W/o/appdemo32.c4r $W/disk/awtest/
# the 32-bit system's shared libraries, under both their names
for l in $IMAGES/disk/c4ix-*.c4s; do n=$(basename $l); cp $l $W/disk/lib32/$n; cp $l $W/disk/lib32/${n#c4ix-}; done
run() {   # run NAME PROGRAM WHAT
  local n=$1 p=$2 what=$3
  {
    echo "0 mouse"
    echo "3000 type $p|"
    for k in 1 2 3; do echo "4000 wait read 1 0"; done
    echo "6000 shot $W/$n.png"
    # its 8-bit surface, scaled to the window, through its palette
    echo "6100 key 56 56 0"
    for k in 1 2 3; do echo "6200 wait read 1 1"; done
    echo "7000 shot $W/$n-8.png"
    echo "7100 key 81 113 0"
    for k in 1 2; do echo "7200 wait done"; done
    echo "9000 quit"
  } > $W/$n.ev
  timeout 900 ./c4pc-host64w -s --mmu -hz 200 -m 256 --gui 800x600 --events $W/$n.ev --texts $W/$n.texts \
    -d $W/disk $D64/c4ix.c4r --desktop --no-top < /dev/null > $W/$n.out 2> $W/$n.err
  local T=$W/$n.texts
  grep -aqE "appdemo: [0-9]+ connected caps 1" $T && ok "($what) it connects, and the display has BLIT32" || bad "($what) no connection ($T, $W/$n.out)"
  grep -aqE "appdemo: [0-9]+ size 1 320 200" $T && grep -aqE "appdemo: [0-9]+ read 1 0" $T && ok "($what) its window: its size, and its frame read" || bad "($what) no size or read ($T)"
  grep -aqE "appdemo: [0-9]+ key 81 113" $T && grep -aqE "appdemo: [0-9]+ done" $T && ok "($what) a key reaches it, and q ends it" || bad "($what) no key, or it did not end ($T)"
  if r=$(python3 -I src/c4pc/tests/appwincheck.py $W/$n.png 2>&1); then ok "($what) $r"; else bad "($what) its picture: $r ($W/$n.png)"; fi
  if r=$(python3 -I src/c4pc/tests/appwincheck.py --pal $W/$n-8.png 2>&1); then ok "($what) $r"; else bad "($what) its 8-bit picture: $r ($W/$n-8.png)"; fi
  grep -aqE "killed|page fault|panic" $W/$n.out && { bad "($what) a kill or a fault:"; grep -aE "killed|page fault|panic" $W/$n.out | head -3; }
}
run p64 /awtest/appdemo64.c4r "a 64-bit program"
run plp /awtest/appdemolp.c4r "a 64-bit LP64 program"
run p32 /awtest/appdemo32.c4r "a 32-bit program, compat32"
# A second window over the first (n), then a square of the first's, under
# the second's edge, presented (d): the second must stay on top. appdemo is
# quiet, so that no Terminal under them draws what it says, which would
# draw the second over again and hide a present drawn wrongly over it.
zrun() {   # zrun NAME PROGRAM WHAT
  local n=$1 p=$2 what=$3
  {
    echo "0 mouse"
    echo "3000 type $p quiet|"
    for k in 1 2 3; do echo "4000 wait AppDemo"; done
    echo "5000 key 78 110 0"
    for k in 1 2; do echo "5100 wait AppDemo Two"; done
    echo "6000 key 68 100 0"
    echo "7500 shot $W/$n.png"
    echo "7600 key 81 113 0"
    echo "9000 quit"
  } > $W/$n.ev
  timeout 900 ./c4pc-host64w -s --mmu -hz 200 -m 256 --gui 800x600 --events $W/$n.ev --texts $W/$n.texts \
    -d $W/disk $D64/c4ix.c4r --desktop --no-top < /dev/null > $W/$n.out 2> $W/$n.err
  if r=$(python3 -I src/c4pc/tests/appwincheck.py --under $W/$n.png 2>&1); then ok "($what) $r"; else bad "($what) under another window: $r ($W/$n.png)"; fi
}
zrun z64 /awtest/appdemo64.c4r "a 64-bit program"
zrun zlp /awtest/appdemolp.c4r "a 64-bit LP64 program"
zrun z32 /awtest/appdemo32.c4r "a 32-bit program, compat32"
# NetSurf in /nsweb, named in the manifest (a folder it does not name can be
# opened by path but not stat'd, and NetSurf finds its resources by stat):
# the 32-bit disk's (AW_NETSURF another), its resources, its faces, a page
NSIMG=${AW_NETSURF:-$IMAGES/disk/c4ix-netsurf.c4r}
if [ -f "$NSIMG" ] && [ -f .fonts/c4ix/stamp ]; then
  printf '<html><head><title>Page N</title></head><body style="margin:0;background:#ffffff">%s%s%s</body></html>\n' \
    '<div style="width:200px;height:80px;background:#ff0000"></div>' '<div style="width:300px;height:60px;background:#0000ff"></div>' \
    '<p>Drawn by the 32-bit NetSurf on the 64-bit desktop.</p>' > $W/page.html
  python3 -I - $W/disk "$NSIMG" ports/netsurf/frontends/framebuffer/res .fonts/c4ix $W/page.html << 'PY'
import os, re, sys
d, prog, res, fonts, page = sys.argv[1:]
names = [(prog, 'netsurf'), (page, 'page.html')]
names += [(os.path.join(res, n), n) for n in 'Messages default.css adblock.css internal.css quirks.css welcome.html credits.html licence.html netsurf.png favicon.png'.split()]
names += [(os.path.join(fonts, n), n) for n in sorted(os.listdir(fonts)) if n.endswith('.c4f') or n.endswith('.map')]
block, sizes = '\tnsweb/:\n', ''
for path, name in names:
    data = open(path, 'rb').read()
    open(os.path.join(d, 'x-nsweb-' + name), 'wb').write(data)
    block += '\t\t%s: x-nsweb-%s\n' % (name, name)
    sizes += '%d x-nsweb-%s\n' % (len(data), name)
def put(n, text):   # in place of the link to the 64-bit disk's own
    open(os.path.join(d, n + '.new'), 'w').write(text)
    os.replace(os.path.join(d, n + '.new'), os.path.join(d, n))
m = open(os.path.join(d, 'c4ix.vfs.txt')).read()
put('c4ix.vfs.txt', re.sub(r'(?m)^/: root\n', lambda k: k[0] + block, m, count=1))
put('c4ix.sizes', open(os.path.join(d, 'c4ix.sizes')).read() + sizes)
PY
  {
    echo "0 mouse"
    echo "3000 type NETSURFRES=/nsweb/ /nsweb/netsurf -w 420 -h 300 file:///nsweb/page.html|"
    for k in 1 2 3 4 5 6; do echo "4000 wait Page N - NetSurf"; done
    echo "8000 shot $W/ns.png"
    echo "8100 key 81 113 2"
    echo "11000 quit"
  } > $W/ns.ev
  timeout 900 ./c4pc-host64w -s --mmu -hz 200 -m 256 --gui 800x600 --events $W/ns.ev --texts $W/ns.texts \
    -d $W/disk $D64/c4ix.c4r --desktop --no-top < /dev/null > $W/ns.out 2> $W/ns.err
  w="NetSurf, 32-bit on the 64-bit desktop"
  grep -aqF "Page N - NetSurf" $W/ns.texts && grep -aq "Navigate" $W/ns.texts && ok "($w) its window: titled by its page, its menu bar" \
    || bad "($w) no window ($W/ns.texts, $W/ns.out)"
  if r=$(python3 -I - $W/ns.png << 'PY'
import sys, zlib, struct
d = open(sys.argv[1], 'rb').read()
w, h = struct.unpack('>II', d[16:24])
raw, at = b'', 8
while at < len(d):
    n, t = struct.unpack('>I4s', d[at:at + 8])
    if t == b'IDAT': raw += d[at + 8:at + 8 + n]
    at += 12 + n
raw = zlib.decompress(raw)
bpp = 4 if d[25] == 6 else 3
red = blue = 0
for y in range(h):
    row = raw[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)]
    if row[0:0] or raw[y * (w * bpp + 1)] != 0: sys.exit('a filtered row: not read here')
    for x in range(w):
        p = row[x * bpp:x * bpp + 3]
        if p == b'\xff\x00\x00': red += 1
        elif p == b'\x00\x00\xff': blue += 1
print('the page on the screen: %d red pixels, %d blue (200x80 and 300x60 drawn)' % (red, blue))
sys.exit(0 if red >= 200 * 80 and blue >= 300 * 60 else 1)
PY
); then ok "($w) $r"; else bad "($w) $r ($W/ns.png)"; fi
  grep -aqE "killed|page fault|panic" $W/ns.out && { bad "($w) a kill or a fault:"; grep -aE "killed|page fault|panic" $W/ns.out | head -3; }
elif [ -f ports/netsurf/c4.mk ]; then
  bad "no NetSurf to run: no $NSIMG, or no .fonts/c4ix (make c4bb-images fonts-objs; ports/fonts)"
fi
# AW_KEEP=1: the disk and pictures kept, for a look by hand
[ $fail = 0 ] && [ -z "${AW_KEEP:-}" ] && rm -rf $W
exit $fail
