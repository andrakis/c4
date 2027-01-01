#!/usr/bin/env python3
# halt-screen.py PPM -- a QEMU screendump (P6) of a stopped c4pc: its halt screen (pc.c
# pc_halt_show, screen.c screen_halt_paint) is on it -- most of it the dark red, white
# letters on it, a yellow first line. Prints what it found; 0 if it is the halt screen.
import sys
d = open(sys.argv[1], 'rb').read()
# header: P6, width, height, maxval, each a token, then one whitespace byte
tok, k = [], 0
while len(tok) < 4:
    while d[k:k + 1].isspace(): k += 1
    if d[k:k + 1] == b'#':
        while d[k:k + 1] != b'\n': k += 1
        continue
    j = k
    while not d[j:j + 1].isspace(): j += 1
    tok.append(d[k:j]); k = j
k += 1
if tok[0] != b'P6': sys.exit('halt-screen: not a P6 file')
w, h = int(tok[1]), int(tok[2])
px = d[k:k + w * h * 3]
red = white = yellow = 0
for i in range(0, len(px), 3):
    r, g, b = px[i], px[i + 1], px[i + 2]
    if r in range(0x60, 0x80) and g < 0x10 and b < 0x10: red += 1
    elif r > 0xe0 and g > 0xe0 and b > 0xe0: white += 1
    elif r > 0xe0 and g > 0xe0 and b < 0x80: yellow += 1
n = w * h
print('halt-screen: %dx%d, red %.1f%%, white %.2f%%, yellow %.2f%%' % (w, h, 100 * red / n, 100 * white / n, 100 * yellow / n))
# readable letters, not blots: the first line begins "C4PC" at (8, 8), 8 x 16 a letter
# (screen.c, a screen under 1800 wide): each cell some ink but not most of it, the two
# C's the same, the C and the 4 not
def cell(i):
    bits = []
    for y in range(8, 24):
        for x in range(8 + 8 * i, 16 + 8 * i):
            o = (y * w + x) * 3
            bits.append(px[o] > 0xe0 and px[o + 1] > 0xe0 and px[o + 2] < 0x80)
    return bits
cs = [cell(i) for i in range(4)]
dens = [sum(c) / len(c) for c in cs]
print('halt-screen: the first letters\' ink %s; C = C: %s; C != 4: %s' % (' '.join('%.0f%%' % (100 * d) for d in dens), cs[0] == cs[3], cs[0] != cs[1]))
letters = all(0.08 < d < 0.35 for d in dens) and cs[0] == cs[3] and cs[0] != cs[1]
sys.exit(0 if red > n * 0.6 and white > n * 0.005 and yellow > n * 0.0005 and letters else 1)
