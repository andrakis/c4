#!/usr/bin/env python3
# blit32check.py SHOT.png -- what blit32test.c drew (test-c4ix-blit32.sh): its
# 64x32 surface, pixel (x, y) = red x*4, green y*8, blue 0x80, at the five
# places, exactly. Prints a line; exit 1 if anything differs.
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
    rows, stride, prev = [], w * bpp, bytearray(w * bpp)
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

try:
    w, h, px = png(sys.argv[1])
except Exception as e:
    print(f"no picture ({e})"); sys.exit(1)
want = lambda x, y: ((x * 4) & 255, (y * 8) & 255, 0x80)
bad = []
def area(name, x0, y0, ww, hh, f):
    n = 0
    for j in range(hh):
        for i in range(ww):
            if x0 + i < w and y0 + j < h and px(x0 + i, y0 + j) != f(i, j):
                n += 1
    if n: bad.append(f"{name}: {n} pixels differ")
area('as it is', 10, 10, 64, 32, want)
area('scaled 2x', 100, 10, 128, 64, lambda i, j: want(i // 2, j // 2))
area('a part', 300, 10, 32, 16, lambda i, j: want(i + 16, j + 8))
area('clipped', 600, 460, 40, 20, want)
area('refused', 10, 200, 64, 32, lambda i, j: (0, 0, 0))
if (w, h) != (640, 480): bad.append(f"the display is {w}x{h}")
if bad: print('; '.join(bad)); sys.exit(1)
print("the display holds the surface as it is, scaled, a part of it, clipped, and refused the unaligned one")
