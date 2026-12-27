#!/usr/bin/env python3
# appwincheck.py [--under] SHOT.png -- appdemo's surface on the display (test-c4ix-appwin.sh):
# 320x200 pixels, (x, y) = red x, green y, blue 0x40 (its fill32, seed 0),
# somewhere in the picture, exactly (but its corner, under the resize grip). Prints where; exit 1 if it is not there.
import sys, zlib, struct

def png(path):
    d = open(path, 'rb').read()
    w, h = struct.unpack('>II', d[16:24])
    i, z = 8, b''
    while i < len(d):
        n, t = struct.unpack('>I4s', d[i:i + 8])
        if t == b'IDAT':
            z += d[i + 8:i + 8 + n]
        i += 12 + n
    raw = zlib.decompress(z)
    bpp = 4 if d[25] == 6 else 3
    stride, prev, rows = w * bpp, bytearray(w * bpp), []
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return w, h, lambda x, y: tuple(rows[y][x * bpp:x * bpp + 3])

under = len(sys.argv) > 2 and sys.argv[1] == '--under'
try:
    w, h, px = png(sys.argv[-1])
except Exception as e:
    print(f"no picture ({e})"); sys.exit(1)
if under:
    # --under: appdemo's d square (blue 255, green 40, red 0) at (20, 20) of its
    # surface, which appdemo's second window covers: not on the display there
    for y0 in range(h - 40):
        for x0 in range(w - 40):
            if px(x0, y0) == (0, 0, 0x40) and px(x0 + 1, y0) == (1, 0, 0x40) and px(x0, y0 + 1) == (0, 1, 0x40):
                shown = sum(1 for y in range(22, 29) for x in range(22, 29) if px(x0 + x, y0 + y) == (0, 40, 255))
                if shown:
                    print(f"the square under the second window shows through ({shown} pixels at {x0 + 22},{y0 + 22})"); sys.exit(1)
                print(f"a present under the second window leaves it on top (at {x0 + 22},{y0 + 22})")
                sys.exit(0)
    print("its surface is nowhere on the display"); sys.exit(1)
for y0 in range(h - 200):
    for x0 in range(w - 320):
        if px(x0, y0) == (0, 0, 0x40) and px(x0 + 1, y0) == (1, 0, 0x40) and px(x0, y0 + 1) == (0, 1, 0x40):
            # (the kit's resize grip is drawn over the client area's corner)
            bad = sum(1 for y in range(0, 200, 7) for x in range(0, 320, 5) if not (x >= 304 and y >= 184) and px(x0 + x, y0 + y) != (x & 255, y & 255, 0x40))
            if bad == 0:
                print(f"its 320x200 surface is on the display at {x0},{y0}, pixel for pixel")
                sys.exit(0)
            print(f"its surface at {x0},{y0} has {bad} wrong pixels"); sys.exit(1)
print("its surface is nowhere on the display"); sys.exit(1)
