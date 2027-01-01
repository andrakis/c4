#!/usr/bin/env python3
# viewcheck.py LOG DIR -- test-c4pc-view.sh's screen checks. LOG is COM1's
# (vm info 0's "view ID X Y W H" and "viewframes N", four times), DIR has
# QEMU's screendumps: a.ppm (Machines' view of guest a, its text screen),
# full.ppm (a attached: c4pc's bar across the top), b.ppm (the view of
# guest b, C4IX's desktop). Prints ok/FAIL lines; exit 1 on a FAIL.
import re, sys

log, d = sys.argv[1], sys.argv[2]
text = open(log, 'rb').read().decode('latin1')
fail = 0
def ok(s): print('  ok    ' + s)
def bad(s):
    global fail
    print('  FAIL  ' + s); fail = 1

def ppm(path):
    b = open(path, 'rb').read()
    # P6, then width, height, 255, one whitespace, the pixels
    tok, i = [], 2
    while len(tok) < 3:
        while b[i:i + 1].isspace(): i += 1
        j = i
        while not b[j:j + 1].isspace(): j += 1
        tok.append(int(b[i:j])); i = j
    i += 1
    w, h = tok[0], tok[1]
    return w, h, b[i:i + w * h * 3]

def px(img, x, y):
    w, h, p = img
    k = (y * w + x) * 3
    return p[k] << 16 | p[k + 1] << 8 | p[k + 2]

views = [tuple(int(v) for v in m.groups()) for m in re.finditer(r'\nview (\d+) (\d+) (\d+) (\d+) (\d+)', text)]
frames = [int(m.group(1)) for m in re.finditer(r'\nviewframes (\d+)', text)]
print(f'  (views {views}, viewframes {frames})')
if len(frames) < 4 or len(views) < 4: bad(f'vm info 0 answered {len(frames)} times of 4'); sys.exit(1)

# a's view: its text screen, grey on black, where INFO 0 says
vid, x, y, w, h = views[0]
if vid == 1 and w >= 100 and h >= 60: ok(f"Machines' view of a: {w} x {h} at {x}, {y}")
else: bad(f"no view of a ({views[0]})")
try:
    img = ppm(d + '/a.ppm')
    cols = [px(img, xx, yy) for yy in range(y, y + h, 2) for xx in range(x, x + w, 2) if xx < img[0] and yy < img[1]]
    black = sum(1 for c in cols if c == 0) / max(1, len(cols))
    grey = sum(1 for c in cols if (c >> 16) == ((c >> 8) & 255) == (c & 255) and (c & 255) >= 0x90)
    if black > 0.5 and grey > 20: ok(f"the screendump has a's text screen in the view ({black:.0%} black, {grey} grey text pixels)")
    else: bad(f"the view's rectangle is not a's text screen ({black:.0%} black, {grey} grey)")
except OSError as e: bad(f'a.ppm: {e}')
if frames[1] > frames[0]: ok(f'the view was drawn again as a changed ({frames[0]} -> {frames[1]})')
else: bad(f'viewframes did not grow ({frames[0]} -> {frames[1]})')
# the control's rings (c4pc-dispwatch): commands and words, events and words, rising
rings = [tuple(int(v) for v in m.groups()) for m in re.finditer(r'\nring (\d+) (\d+) (\d+) (\d+)', text)]
if len(rings) >= 2 and rings[-1][0] > rings[0][0] and rings[-1][1] > rings[0][1] and rings[-1][1] >= 3 * rings[-1][0] and rings[-1][3] >= 3 * rings[-1][2]:
    ok(f"INFO 0's ring: commands and words rising ({rings[0][0]} in {rings[0][1]} words -> {rings[-1][0]} in {rings[-1][1]}), events {rings[-1][2]} in {rings[-1][3]}")
else: bad(f"INFO 0's ring lines: {rings}")

# Full Screen: the bar's amber foot, row 29, and its dark face
try:
    img = ppm(d + '/full.ppm')
    foot = sum(1 for xx in range(img[0]) if px(img, xx, 29) == 0xd89a2b) / img[0]
    face = sum(1 for xx in range(img[0]) if px(img, xx, 15) == 0x262626) / img[0]
    button = sum(1 for yy in range(5, 24) for xx in range(img[0] // 2, img[0]) if px(img, xx, yy) == 0x444444)
    text = sum(1 for yy in range(5, 24) for xx in range(0, img[0] // 2) if px(img, xx, yy) not in (0x262626, 0))
    if foot > 0.9 and face > 0.4: ok(f"Full Screen's bar across the top ({foot:.0%} of its foot amber)")
    else: bad(f"no bar across the top of the attached screen (foot {foot:.0%} amber, face {face:.0%})")
    if button > 500 and text > 100: ok(f"... its words and its Back to Machines button ({text} pixels of words, {button} of button)")
    else: bad(f"the bar has no words or no button ({text} pixels of words, {button} of button)")
except OSError as e: bad(f'full.ppm: {e}')

# b's view: C4IX's desktop, many colours
vid, x, y, w, h = views[2]
if vid == 2 and w >= 100 and h >= 60: ok(f"Machines' view of b: {w} x {h} at {x}, {y}")
else: bad(f"no view of b ({views[2]})")
try:
    img = ppm(d + '/b.ppm')
    cols = set(px(img, xx, yy) for yy in range(y, y + h, 3) for xx in range(x, x + w, 3) if xx < img[0] and yy < img[1])
    if len(cols) >= 8: ok(f"the screendump has b's desktop in the view ({len(cols)} colours)")
    else: bad(f"the view of b is {len(cols)} colours")
except OSError as e: bad(f'b.ppm: {e}')
if frames[3] > frames[2]: ok(f'the view of b drawn again ({frames[2]} -> {frames[3]})')
else: bad(f'the view of b was not drawn again ({frames[2]} -> {frames[3]})')
sys.exit(fail)
