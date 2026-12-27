#!/usr/bin/env python3
# src/c4pc/tests/tls-manifest.py IN OUT PATH=HOSTFILE...: the disk manifest IN
# (c4ix.vfs.txt) with files added under /etc, for test-tls and
# test-tls-internet (docs/c4ix-tls.md). PATH is under /etc, in a directory
# the manifest has:
#   hosts=c4ix-tls-hosts  ssl/certs/local/test-ca.pem=c4ix-tls-testca.pem
import sys

lines = open(sys.argv[1]).read().split('\n')
def depth(l):
    return len(l) - len(l.lstrip('\t'))
def find(name, start, end, d):
    for i in range(start, end):
        if lines[i].strip() == name + '/:' and depth(lines[i]) == d:
            return i
    sys.exit('tls-manifest: no %s/ in %s' % (name, sys.argv[1]))
for a in sys.argv[3:]:
    path, _, host = a.partition('=')
    *dirs, name = path.split('/')
    i = find('etc', 0, len(lines), 1)
    for d in dirs:
        n = depth(lines[i])
        e = i + 1
        while e < len(lines) and (not lines[e].strip() or depth(lines[e]) > n):
            e += 1
        i = find(d, i + 1, e, n + 1)
    lines.insert(i + 1, '\t' * (depth(lines[i]) + 1) + name + ': ' + host)
open(sys.argv[2], 'w').write('\n'.join(lines))
