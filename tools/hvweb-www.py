#!/usr/bin/env python3
# hvweb-www.py OUT FILE... -- hvweb's page files (src/c4ix/user/hvweb/) as C
# for hvweb.c's #include "hvweb-www.h" (plan-hvweb W3): www_names (each
# "/" and its name), www_data and www_lens, ending in a 0 name. Each file a
# string, its lines one literal each; anything not plain ASCII, and \ and ",
# as three octal digits (no \x, whose digits run on).
import os, sys

out, files = sys.argv[1], sys.argv[2:]

def lit(b):
    s = []
    for c in b:
        ch = chr(c)
        if ch == '\\' or ch == '"' or c < 32 or c > 126 or ch == '?':
            s.append('\\%03o' % c)
        else:
            s.append(ch)
    return ''.join(s)

names, datas, lens = [], [], []
for f in files:
    b = open(f, 'rb').read()
    lines = b.split(b'\n')
    parts = []
    for k, l in enumerate(lines):
        if k < len(lines) - 1: l = l + b'\n'
        if l: parts.append('    "%s"' % lit(l))
    names.append('"/%s"' % os.path.basename(f))
    datas.append('\n'.join(parts) if parts else '    ""')
    lens.append(str(len(b)))

with open(out + '.new', 'w') as o:
    o.write('/* hvweb-www.h: made by tools/hvweb-www.py from src/c4ix/user/hvweb/; not to edit */\n')
    o.write('static char *www_names[] = { %s, 0 };\n' % ', '.join(names))
    o.write('static char *www_data[] = {\n%s\n};\n' % ',\n'.join(datas))
    o.write('static int www_lens[] = { %s };\n' % ', '.join(lens))
os.replace(out + '.new', out)
