#!/usr/bin/env python3
# vfs-count.py MANIFEST [VFSLOAD.C] -- how many entries vfsload makes of a
# C4IX manifest (c4ix.vfs.txt, the disk's), as src/c4ix/user/vfsload.c counts
# them (add_entry): a file -- NAME: VALUE, or a NAME alone -- once, and once
# for each word of $LIST inside each($LIST). A directory (NAME/, NAME/:, or
# NAME/: hostdir(...)) is none; a hostdir's files are vfsload's other list.
# With VFSLOAD.C, the count against its MAX_ENTRIES: status 1 above 80% of
# it, so a manifest that grows nears the cap at build time, long before
# vfsload drops what is past it (2026-12-27: D11's /usr/bin took 619
# entries, and 600 dropped the last games' names).
import re, sys

lines = []
vars_ = {}
for raw in open(sys.argv[1], encoding='latin-1'):
    s = raw.rstrip('\n')
    t = s.lstrip('\t')
    if not t.strip() or t.startswith('#'):
        continue
    t = re.sub(r'\s+#.*$', '', t).rstrip()
    m = re.match(r'^([A-Z][A-Z0-9_]*)\s*=\s*(.*)$', t)
    if m and len(s) == len(t):
        vars_[m.group(1)] = m.group(2).split()
        continue
    lines.append((len(s) - len(s.lstrip('\t')), t))

def count(i, indent):
    # the lines from I at INDENT (deeper ones are their children): their
    # entries, and the index past them
    n = 0
    while i < len(lines) and lines[i][0] >= indent:
        ind, t = lines[i]
        if ind > indent:          # a deeper line no parent claimed
            i += 1
            continue
        key = t.split(':', 1)[0].strip()
        val = t.split(':', 1)[1].strip() if ':' in t else ''
        m = re.match(r'^each\(\$([A-Z][A-Z0-9_]*)\)$', key)
        if m:
            k, j = count(i + 1, indent + 1)
            n += k * len(vars_.get(m.group(1), []))
            i = j
        elif key.endswith('/'):
            k, j = count(i + 1, indent + 1)
            n += k
            i = j
        else:
            n += 1
            i += 1
    return n, i

total, _ = count(0, 0)
if len(sys.argv) > 2:
    src = open(sys.argv[2], encoding='latin-1').read()
    cap = int(re.search(r'MAX_ENTRIES = (\d+)', src).group(1))
    print(f'vfs-count: {sys.argv[1]}: {total} entries, MAX_ENTRIES {cap} ({100 * total // cap}%)')
    if total * 5 > cap * 4:
        print(f'vfs-count: more than 80% of vfsload\'s {cap}: raise MAX_ENTRIES (src/c4ix/user/vfsload.c) before it drops files')
        sys.exit(1)
else:
    print(total)
