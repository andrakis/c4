# mkfont.py -- the display's faces for c4pc (gui.c, font.c), as C tables.
#
#   python3 -I src/c4pc/mkfont.py OUT.c FONT.ttf...
#
# libjs's page draws TEXT and TEXT2 in the browser's fonts (display.js
# FONTS); a bare PC has none, so c4pc carries outlines of its own: each
# face's glyphs for the characters 0-255 (Latin-1, as TEXT2's bytes are),
# their quadratic curves flattened here into line segments in font units,
# which font.c scales to any size and fills with coverage (anti-aliased).
# The faces are free ones (Liberation: SIL OFL 1.1; DejaVu: the Bitstream
# Vera licence), read from the system's fonts at build time; each one's
# copyright and licence lines go into OUT.c beside its data.
#
#   python3 -I src/c4pc/mkfont.py --c4f DIR [--map PKG EXTRA] [--licence FILE] NAME=FONT.ttf...
#
# writes each face as DIR/NAME.c4f instead, for programs that draw text of
# their own beyond Latin-1 (NetSurf's frontends/framebuffer/font_c4.c): the
# characters of RANGES below that the face has, their outlines flattened the
# same way, and DIR/README with the faces' copyright and licence lines. With
# --map, a family's: DIR/PKG.map, the font list's piece for these faces --
# a line each, face|FILE|FAMILY|STYLE|WEIGHT|ITALIC|MONO, then EXTRA's lines
# (its aliases and the generic families it serves: ports/fonts) -- and the
# README as DIR/PKG.README, with FILE's text (the licence's) after it.
# A .c4f is C4F2 (src/c4pc/c4f.h, which reads it, says the bytes; it reads
# C4F1, which this wrote before, too): the face's family and style names,
# CSS weight, italic and monospaced flags, its metrics, each glyph by its
# character, and the points of each glyph's contours, each a delta from the
# one before, one byte a coordinate when it fits (plan-fonts).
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

def c4f(outdir, specs, version=2, mapname=None, mapextra=None, licence=None):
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
        for lo, hi in RANGES:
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
    rest, mapname, mapextra, licence = files[1:], None, None, None
    while rest and rest[0] in ('--map', '--licence'):
        if rest[0] == '--map':
            mapname, mapextra, rest = rest[1], rest[2], rest[3:]
        else:
            licence, rest = rest[1], rest[2:]
    c4f(files[0], rest, 1 if out == '--c4f1' else 2, mapname, mapextra, licence)
    sys.exit(0)

lines = ['/* generated by src/c4pc/mkfont.py: do not edit */', '#include "c4pc.h"', '#include "font.h"', '']
faces = []
for fi, path in enumerate(files):
    f = TTFont(path)
    name = f['name']
    notice = [name.getDebugName(0) or '', name.getDebugName(13) or '']
    lines.append('/* %s: %s */' % (path.split('/')[-1], ' '.join(x.replace('*/', '* /') for x in notice if x)[:600]))
    upem = f['head'].unitsPerEm
    asc, desc = f['hhea'].ascent, f['hhea'].descent
    cmap = f.getBestCmap()
    glyf = f['glyf']
    hmtx = f['hmtx']
    gs = f.getGlyphSet()
    adv, start, ncont, pts, cnt = [], [], [], [], []
    for ch in range(256):
        g = cmap.get(ch)
        if g is None:
            g = cmap.get(0x3f) if ch >= 0x20 and ch not in (0x7f,) and not (0x80 <= ch < 0xa0) else None
        if g is None:
            adv.append(0); start.append(len(cnt)); ncont.append(0)
            continue
        adv.append(hmtx[g][0])
        start.append(len(cnt))
        coords, ends, flags = glyf[g].getCoordinates(glyf)
        k = 0
        n = 0
        for e in ends:
            c = [tuple(coords[j]) for j in range(k, e + 1)]
            o = [bool(flags[j] & 1) for j in range(k, e + 1)]
            k = e + 1
            poly = flatten(c, o)
            if len(poly) >= 2:
                cnt.append(len(poly))
                pts.extend(poly)
                n += 1
        ncont.append(n)
    cstart = []
    acc = 0
    for c in cnt:
        cstart.append(acc); acc += c
    p = 'f%d' % fi
    lines.append('static const u16 %s_adv[256] = {%s};' % (p, ','.join(map(str, adv))))
    lines.append('static const u16 %s_first[256] = {%s};' % (p, ','.join(map(str, start))))
    lines.append('static const u8 %s_ncont[256] = {%s};' % (p, ','.join(map(str, ncont))))
    lines.append('static const u16 %s_cnt[%d] = {%s};' % (p, max(1, len(cnt)), ','.join(map(str, cnt)) or '0'))
    lines.append('static const u32 %s_cstart[%d] = {%s};' % (p, max(1, len(cstart)), ','.join(map(str, cstart)) or '0'))
    flat = []
    for x, y in pts:
        flat += [x, y]
    lines.append('static const i16 %s_pts[%d] = {%s};' % (p, max(1, len(flat)), ','.join(map(str, flat)) or '0'))
    lines.append('')
    faces.append('  {%d, %d, %d, %s_adv, %s_first, %s_ncont, %s_cnt, %s_cstart, %s_pts}' % (upem, asc, desc, p, p, p, p, p, p))
lines.append('const font_face font_faces[%d] = {\n%s\n};' % (len(faces), ',\n'.join(faces)))
lines.append('const int font_nfaces = %d;' % len(faces))
open(out, 'w').write('\n'.join(lines) + '\n')
