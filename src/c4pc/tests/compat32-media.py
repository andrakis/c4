#!/usr/bin/env python3
# compat32-media.py FRAME.png SOUND.wav -- test-c4ix-compat32-doom.sh's look
# at what Doom left: the PNG's distinct colours (a picture has many, a
# blank or a wrong-word frame a few) and the WAV's loudest sample. One line:
# "N colours ok|few, sound ok|silent (peak P)". No libraries: zlib and wave.
import sys, zlib, struct, wave

def colours(path):
    b = open(path, "rb").read()
    if b[:8] != b"\x89PNG\r\n\x1a\n":
        return -1
    i, w, h, bd, ct, data = 8, 0, 0, 0, 0, b""
    while i < len(b):
        n = struct.unpack(">I", b[i:i + 4])[0]
        t = b[i + 4:i + 8]
        c = b[i + 8:i + 8 + n]
        if t == b"IHDR":
            w, h, bd, ct = struct.unpack(">IIBB", c[:10])
        elif t == b"IDAT":
            data += c
        i += 12 + n
    if bd != 8 or ct not in (2, 6):
        return -2
    bpp = 3 if ct == 2 else 4
    raw = zlib.decompress(data)
    stride = w * bpp
    prev = bytearray(stride)
    seen = set()
    p = 0
    for y in range(h):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            up = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1: line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + up) & 255
            elif f == 3: line[x] = (line[x] + ((a + up) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(up - c), abs(a - c), abs(a + up - 2 * c)
                pr = a if pa <= pb and pa <= pc else (up if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        for x in range(0, stride, bpp):
            seen.add(bytes(line[x:x + 3]))
        prev = line
    return len(seen)

def peak(path):
    try:
        w = wave.open(path, "rb")
    except Exception:
        return -1
    n = w.getnframes(); sw = w.getsampwidth()
    d = w.readframes(n)
    if sw != 2:
        return max(d) if d else 0
    m = 0
    for k in range(0, len(d) - 1, 2):
        v = abs(struct.unpack("<h", d[k:k + 2])[0])
        if v > m: m = v
    return m

c = colours(sys.argv[1])
s = peak(sys.argv[2])
print("%d colours %s, sound %s (peak %d)" % (c, "ok" if c >= 32 else "few", "ok" if s >= 256 else "silent", s))
