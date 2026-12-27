#!/usr/bin/env python3
# compat-screen.py -- test-c4pc-compat.sh's look at QEMU's screendumps (PPM,
# P6, 8 bits a channel). No libraries. One line for each:
#   colours A          the distinct colours of A
#   diff A B           the share of pixels that differ, in per cent
#   white A            the share of near-white pixels (all three > 220), per cent
#   newwhite A B       the share of pixels near white in B and not in A, per cent
import sys

def ppm(path):
    b = open(path, "rb").read()
    f, i = [], 0
    while len(f) < 4:
        while b[i:i + 1].isspace():
            i += 1
        if b[i:i + 1] == b"#":
            while b[i:i + 1] != b"\n":
                i += 1
            continue
        j = i
        while not b[j:j + 1].isspace():
            j += 1
        f.append(b[i:j]); i = j
    if f[0] != b"P6" or f[3] != b"255":
        sys.exit("%s: not an 8-bit P6 PPM" % path)
    w, h = int(f[1]), int(f[2])
    return w, h, b[i + 1:i + 1 + w * h * 3]

def white(d, k):
    return d[k] > 220 and d[k + 1] > 220 and d[k + 2] > 220

op = sys.argv[1]
w, h, a = ppm(sys.argv[2])
n = w * h
if op == "colours":
    print(len({a[k:k + 3] for k in range(0, n * 3, 3)}))
elif op == "white":
    print("%.1f" % (100.0 * sum(1 for k in range(0, n * 3, 3) if white(a, k)) / n))
else:
    w2, h2, b = ppm(sys.argv[3])
    if (w2, h2) != (w, h):
        print("100.0"); sys.exit(0)
    if op == "diff":
        print("%.1f" % (100.0 * sum(1 for k in range(0, n * 3, 3) if a[k:k + 3] != b[k:k + 3]) / n))
    elif op == "newwhite":
        print("%.1f" % (100.0 * sum(1 for k in range(0, n * 3, 3) if white(b, k) and not white(a, k)) / n))
    else:
        sys.exit("compat-screen.py: colours|diff|white|newwhite")
