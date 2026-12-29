#!/usr/bin/env python3
# mtimes.py SRC TREE -- built.sh's: a copy of a build tool's fork (TREE,
# copied from SRC, the fork's checkout) given the release's file times
# (SRC/c4/mtimes, made at import: MTIME BLOB PATH). A file whose git blob
# is still the release's gets the release's time; every other file (C4's
# own, and what C4 changed) the last commit's, later than all of them.
# pdpmake takes a target as new as a prerequisite as out of date, so the
# release's order, not one time for all, keeps make from remaking
# aclocal.m4, configure, the Makefile.ins and the manuals (automake's
# rules, with tools C4IX has not).
import os, subprocess, sys
src, tree = sys.argv[1:3]
last = int(subprocess.run(['git', '-C', src, 'log', '-1', '--format=%ct'], capture_output=True, text=True, check=True).stdout)
blobs = {}
for l in subprocess.run(['git', '-C', src, 'ls-files', '-s', '-z'], capture_output=True, check=True).stdout.split(b'\0'):
    if l:
        meta, path = l.split(b'\t', 1)
        blobs[path.decode()] = meta.split()[1].decode()
rel = {}
mf = os.path.join(src, 'c4', 'mtimes')
if os.path.isfile(mf):
    for l in open(mf):
        if l.startswith('#') or not l.strip():
            continue
        t, b, p = l.rstrip('\n').split(' ', 2)
        rel[p] = (int(t), b)
kept = 0
for p, b in blobs.items():
    f = os.path.join(tree, p)
    if not os.path.lexists(f):
        continue
    t = last
    if p in rel and rel[p][1] == b:
        t = rel[p][0]
        kept += 1
    os.utime(f, (t, t), follow_symlinks=False)
for d, dirs, fs in os.walk(tree):
    os.utime(d, (last, last))
print(f'mtimes: {kept} of {len(blobs)} files the release\'s times, the rest {last}')
