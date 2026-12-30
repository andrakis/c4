# mkfont.py -- faces as .c4f files, from TrueType fonts (plan-fonts).
#
#   python3 -I src/c4pc/mkfont.py --c4f DIR [--map PKG EXTRA] [--licence FILE] [--latin1] NAME=FONT.ttf...
#
# writes each face as DIR/NAME.c4f: the characters of RANGES below that the
# face has (with --latin1, only 0-255: c4pc's display, whose TEXT2 is
# bytes), their quadratic curves flattened into line segments in font units,
# and DIR/README with the faces' copyright and licence lines. With --map, a
# family's: DIR/PKG.map, the font list's piece for these faces -- a line
# each, face|FILE|FAMILY|STYLE|WEIGHT|ITALIC|MONO, then EXTRA's lines (its
# aliases and the generic families it serves: ports/fonts) -- and the
# README as DIR/PKG.README, with FILE's text (the licence's) after it.
# ports/fonts makes C4IX's faces so (/usr/share/fonts/c4ix: NetSurf's
# frontends/framebuffer/font_c4.c), and c4pc's (.fonts/c4pc, the boot
# module c4fonts.tar: font.c).
#
#   python3 -I src/c4pc/mkfont.py --fallback OUT.c FONT.ttf
#
# writes one face, 0-255, as a .c4f in a C array (font_fallback,
# font_fallback_len) with its copyright and licence lines: the face c4pc
# draws in when it was given no fonts (font.c), and draws a character in
# that the faces it was given have not got.
#
# A .c4f is C4F2 (src/c4pc/c4f.h, which reads it, says the bytes; it reads
# C4F1, which this wrote before, too): the face's family and style names,
# CSS weight, italic and monospaced flags, its metrics, each glyph by its
# character, and the points of each glyph's contours, each a delta from the
# one before, one byte a coordinate when it fits. The faces are free ones
# (Liberation: SIL OFL 1.1; DejaVu: the Bitstream Vera licence).
import sys, math
from fontTools.ttLib import TTFont

out, files = sys.argv[1], sys.argv[2:]

def flatten(pts, on):
    """a closed quadratic contour as a polygon: (x, y) in font units"""
    n = len(pts)
    if n == 0:
        return []
    # start at an on-curve point (or the midpoint of two off-curve ones)
    k0 = next((i for i in range(n) if on[i]), None)
    if k0 is None:
        a, b = pts[0], pts[1 % n]
        seq = [((a[0] + b[0]) / 2, (a[1] + b[1]) / 2, True)] + [(p[0], p[1], False) for p in pts[1:] + pts[:1]]
    else:
        seq = [(pts[(k0 + i) % n][0], pts[(k0 + i) % n][1], on[(k0 + i) % n]) for i in range(n)]
    # the implied on-curve points between two off-curve ones
    full = []
    for i, p in enumerate(seq):
        q = seq[(i + 1) % len(seq)]
        full.append(p)
        if not p[2] and not q[2]:
            full.append(((p[0] + q[0]) / 2, (p[1] + q[1]) / 2, True))
    poly = []
    cur = full[0]
    poly.append((cur[0], cur[1]))
    i = 1
    m = len(full)
    while i <= m:
        p = full[i % m]
        if p[2]:
            poly.append((p[0], p[1])); cur = p; i += 1
        else:
            e = full[(i + 1) % m]
            # segments by the curve's size: finer for a long one
            d = math.hypot(p[0] - cur[0], p[1] - cur[1]) + math.hypot(e[0] - p[0], e[1] - p[1])
            steps = max(2, min(12, int(d / 120) + 2))
            for s in range(1, steps + 1):
                t = s / steps
                x = (1 - t) ** 2 * cur[0] + 2 * (1 - t) * t * p[0] + t * t * e[0]
                y = (1 - t) ** 2 * cur[1] + 2 * (1 - t) * t * p[1] + t * t * e[1]
                poly.append((x, y))
            cur = e; i += 2
    if len(poly) > 1 and poly[-1] == poly[0]:
        poly.pop()
    return [(int(round(x)), int(round(y))) for x, y in poly]

# the characters a .c4f carries: Latin (to Latin Extended-B), Greek,
# Cyrillic, punctuation, currency, letterlike symbols, arrows, mathematical
# operators, box drawing, geometric shapes, and the replacement character
# (plan-fonts F2: and IPA, spacing modifiers, Cyrillic Supplement, Latin
# Extended Additional (Vietnamese), Greek Extended, super- and subscripts,
# number forms, technical symbols, block elements, symbols and dingbats;
# no combining marks or scripts that need shaping or right-to-left layout)
RANGES = [(0x20, 0x7e), (0xa0, 0x24f), (0x250, 0x2af), (0x2b0, 0x2ff), (0x370, 0x3ff),
          (0x400, 0x4ff), (0x500, 0x52f), (0x1e00, 0x1eff), (0x1f00, 0x1fff), (0x2000, 0x206f),
          (0x2070, 0x209f), (0x20a0, 0x20cf), (0x2100, 0x214f), (0x2150, 0x218f), (0x2190, 0x21ff),
          (0x2200, 0x22ff), (0x2300, 0x23ff), (0x2500, 0x257f), (0x2580, 0x259f), (0x25a0, 0x25ff),
          (0x2600, 0x26ff), (0x2700, 0x27bf), (0xfffd, 0xfffd)]

LATIN1 = [(0x20, 0x7e), (0xa0, 0xff)]

def c4f(outdir, specs, version=2, mapname=None, mapextra=None, licence=None, ranges=None):
    import os, struct
    os.makedirs(outdir, exist_ok=True)
    notes = ['The faces here are outlines read from these fonts (src/c4pc/mkfont.py in c4),',
             'flattened into line segments; each keeps its own licence:', '']
    maplines = ['# %s.map: the font list\'s piece for these faces (src/c4pc/mkfont.py --c4f)' % mapname]
    for spec in specs:
        name, path = spec.split('=', 1)
        f = TTFont(path)
        nm = f['name']
        notes += ['%s.c4f: %s' % (name, path.split('/')[-1])] + \
                 ['  ' + (nm.getDebugName(i) or '').replace('\n', ' ') for i in (0, 13, 14) if nm.getDebugName(i)] + ['']
        cmap, glyf, hmtx = f.getBestCmap(), f['glyf'], f['hmtx']
        glyphs, cnt, pts = [], [], []
        def nm_of(*ids):
            for i in ids:
                v = nm.getDebugName(i)
                if v: return v
            return ''
        family, style = nm_of(16, 1), nm_of(17, 2)
        os2, post = f['OS/2'], f['post']
        weight = os2.usWeightClass
        fflags = (1 if (os2.fsSelection & 1) or (f['head'].macStyle & 2) else 0) | (2 if post.isFixedPitch else 0)
        for lo, hi in (ranges or RANGES):
            for ch in range(lo, hi + 1):
                g = cmap.get(ch)
                if g is None:
                    continue
                coords, ends, flags = glyf[g].getCoordinates(glyf)
                first, n, k = len(cnt), 0, 0
                for e in ends:
                    poly = flatten([tuple(coords[j]) for j in range(k, e + 1)],
                                   [bool(flags[j] & 1) for j in range(k, e + 1)])
                    k = e + 1
                    if len(poly) >= 2:
                        cnt.append(len(poly))
                        pts.extend(poly)
                        n += 1
                glyphs.append((ch, hmtx[g][0], n, first))
        maplines.append('face|%s.c4f|%s|%s|%d|%d|%d' % (name, family, style, weight, fflags & 1, (fflags >> 1) & 1))
        # the points, glyph by glyph, each a delta from the one before (the
        # glyph's first from 0, 0): two bytes when both fit, else 0x80 and four
        pb, starts, at = bytearray(), [], 0
        for ch, adv, n, first in glyphs:
            starts.append(len(pb))
            npts = sum(cnt[first:first + n])
            px = py = 0
            for x, y in pts[at:at + npts]:
                dx, dy = x - px, y - py
                if -127 <= dx <= 127 and -127 <= dy <= 127:
                    pb += struct.pack('<bb', dx, dy)
                else:
                    pb += b'\x80' + struct.pack('<hh', dx, dy)
                px, py = x, y
            at += npts
        names = bytearray()
        for t in (family, style):
            e = t.encode('utf-8')[:63]
            names += bytes([len(e)]) + e
        names += b'\0' * (-len(names) % 4)
        if version == 1:
            b = bytearray(b'C4F1')
            b += struct.pack('<HhhH', f['head'].unitsPerEm, f['hhea'].ascent, f['hhea'].descent, 0)
            b += struct.pack('<III', len(glyphs), len(cnt), len(pts))
            for ch, adv, n, first in glyphs:
                b += struct.pack('<IHHI', ch, adv, n, first)
            for c in cnt:
                b += struct.pack('<H', c)
            if len(cnt) % 2:
                b += b'\0\0'
            for x, y in pts:
                b += struct.pack('<hh', x, y)
            open(os.path.join(outdir, name + '.c4f'), 'wb').write(bytes(b))
            continue
        b = bytearray(b'C4F2')
        b += struct.pack('<HhhhHH', f['head'].unitsPerEm, f['hhea'].ascent, f['hhea'].descent, f['hhea'].lineGap, weight, fflags)
        b += struct.pack('<IIII', len(glyphs), len(cnt), len(pts), len(pb))
        b += names
        for (ch, adv, n, first), st in zip(glyphs, starts):
            b += struct.pack('<IHHII', ch, adv, n, first, st)
        for c in cnt:
            b += struct.pack('<H', c)
        if len(cnt) % 2:
            b += b'\0\0'
        b += pb
        open(os.path.join(outdir, name + '.c4f'), 'wb').write(bytes(b))
    if mapname is None:
        open(os.path.join(outdir, 'README'), 'w').write('\n'.join(notes))
        return
    if mapextra:
        maplines += [l.rstrip('\n') for l in open(mapextra)]
    open(os.path.join(outdir, mapname + '.map'), 'w').write('\n'.join(maplines) + '\n')
    if licence:
        notes += ['', '-' * 72, ''] + open(licence).read().split('\n')
    open(os.path.join(outdir, mapname + '.README'), 'w').write('\n'.join(notes) + '\n')

if out in ('--c4f', '--c4f1'):
    # (--c4f1: C4F1, as it wrote before: test-c4f compares the two)
    rest, mapname, mapextra, licence, ranges = files[1:], None, None, None, None
    while rest and rest[0] in ('--map', '--licence', '--latin1'):
        if rest[0] == '--map':
            mapname, mapextra, rest = rest[1], rest[2], rest[3:]
        elif rest[0] == '--latin1':
            ranges, rest = LATIN1, rest[1:]
        else:
            licence, rest = rest[1], rest[2:]
    c4f(files[0], rest, 1 if out == '--c4f1' else 2, mapname, mapextra, licence, ranges)
elif out == '--fallback' and len(files) == 2:
    import os, tempfile
    with tempfile.TemporaryDirectory() as t:
        c4f(t, ['fallback=' + files[1]], ranges=LATIN1)
        b = open(os.path.join(t, 'fallback.c4f'), 'rb').read()
        notes = open(os.path.join(t, 'README')).read().strip()
    rows = [','.join(str(x) for x in b[i:i + 24]) for i in range(0, len(b), 24)]
    open(files[0], 'w').write(
        '/* generated by src/c4pc/mkfont.py --fallback: do not edit. c4pc\'s face\n'
        ' * when it was given none (font.c), characters 0-255, as a .c4f file.\n *\n * '
        + notes.replace('*/', '* /').replace('\n', '\n * ') + '\n */\n'
        'const unsigned char font_fallback[%d] = {\n%s\n};\n'
        'const unsigned long font_fallback_len = %d;\n' % (len(b), ',\n'.join(rows), len(b)))
else:
    sys.exit('usage: mkfont.py --c4f DIR [--map PKG EXTRA] [--licence FILE] [--latin1] NAME=FONT.ttf...\n'
             '       mkfont.py --fallback OUT.c FONT.ttf')
