#!/usr/bin/env python3
# c4r-body.py -- the CRC-32 and the length of a C4R image without its
# source map, as "%08x %d", which is what C4IX's crc32 prints of a file:
# the image as the compiler writes it without -g.
#
# The images build-images.sh makes carry source maps (Makefile, IMG_G).
# What C4IX compiles inside itself does not, until its cc has -g (track
# S, S3). So the tests that hold a build inside C4IX to the host's image
# compare it with this.
#
# The map is a chunk of the extension trailer after S (docs/c4-explorer.md
# 2.1), tag SMAP, with the other chunks only an image with a map has:
# SVAR, the debugger's variables, and STUB, the calls c4rlink left out
# (2.7). Other chunks stay: a unit with a constructor priority
# has a "prio" chunk with or without -g, so cutting the whole trailer
# left libc.c4s (stdlib.c, stdio.c, unix.c, posix.c) 40 bytes short of
# the same library built inside C4IX (2027-01-02). With no chunk left,
# the trailer goes too: the compiler writes none then.
#
#   python3 -I libjs/tests/c4r-body.py FILE
import sys
import zlib

d = open(sys.argv[1], 'rb').read()
w = d[4] // 8


def word(at):
    return int.from_bytes(d[at:at + w], 'little', signed=True)


# signature, version, word size, MEMSZ; then entry and six lengths
code, data, patches, syms, cons, des = (word(13 + w * i) for i in range(1, 7))
# each segment after its marker word: C, D, P, c, d, then S
at = 13 + 7 * w + w + code * w + w + data + w + patches * 3 * w + w + cons * w + w + des * w + w
for _ in range(syms):
    # id, type, class, attributes; the name's length and the name; value
    at += 4 * w + 1 + d[at + 4 * w] + w
body = d[:at]
if at < len(d) and word(at) == ord('X'):
    # the trailer: tag, length, payload to the next word, ...; then 0
    p = at + w
    keep = b''
    while word(p) != 0:
        tag, n = d[p:p + 4], word(p + w)
        end = p + 2 * w + (n + w - 1) // w * w
        if tag not in (b'SMAP', b'SVAR', b'STUB'):
            keep += d[p:end]
        p = end
    if keep:
        body += d[at:at + w] + keep + d[p:p + w]
print('%08x %d' % (zlib.crc32(body) & 0xffffffff, len(body)))
