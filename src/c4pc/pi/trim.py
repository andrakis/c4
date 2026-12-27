#!/usr/bin/env python3
# trim.py DIR GAME... -- the 32-bit boot disk in DIR without the games
# named (games/GAME) and without what only a screen shows (the desktop, the
# splash): their files deleted, and their lines taken out of c4ix.vfs.txt
# and c4ix.sizes, so that C4IX's installer (c4si) copies what is there and nothing
# else (src/c4pc/pi/mkroot.sh, docs/c4ix-pi.md)
import os, re, shutil, sys

top = sys.argv[1]
games = sys.argv[2:]
gone = ['c4ix-desktop.c4r', 'c4ix-splash.c4p.gz', 'c4ix-splash-wide.c4p.gz', 'c4ix-splash-hv.c4p.gz',
        'c4ix-splash-hv-wide.c4p.gz', 'c4ix-splash.c4r']
for g in games:
    shutil.rmtree(os.path.join(top, 'games', g), ignore_errors=True)
for f in os.listdir(top):
    # a game's files beside the rest: c4ix-GAME.c4r, c4ix-GAME-x.c4r, GAME-...
    for g in games:
        stem = {'ace': 'ace', 'puzzles': 'puz'}.get(g, g)
        if f.startswith('c4ix-' + stem + '.') or f.startswith('c4ix-' + stem + '-') or f.startswith(g + '-'):
            gone.append(f)
for f in ['1wolf14.zip', 'DUKE3DSW.GRP', 'DUKE.RTS', 'SW.RTS', 'SWSW.GRP', 'pak0.pak', 'doom1.wad', 'REMOTE1.RTS',
          'VENDOR.DOC', 'c4ix-bloodreg.c4r', 'c4ix-rottreg.c4r', 'c4ix-wolf3d6.c4r']:
    gone.append(f)
for f in os.listdir(top):
    if f.startswith('HUNTBGIN.') or re.match(r'DEMO.*_3\.DMO$', f):
        gone.append(f)
for f in set(gone):
    p = os.path.join(top, f)
    if os.path.isfile(p):
        os.remove(p)

have = set()
for d, _, fs in os.walk(top):
    for f in fs:
        have.add(f)
        have.add(os.path.relpath(os.path.join(d, f), top))

def there(name):
    return name in have or os.path.basename(name) in have

# c4ix.vfs.txt: an entry naming a file that is gone (NAME: FILE.EXT, or a
# bare FILE.EXT), a link into a game that is gone, the desktop and splash in
# BIN_ALL; then the directories whose every entry went. Templates ($1),
# hostdir(...) and directories are left as they are
def isfile(t):
    return '.' in t and '/' not in t and '$' not in t and '(' not in t
fn = os.path.join(top, 'c4ix.vfs.txt')
lines = open(fn).read().split('\n')
dropped = [False] * len(lines)
for k, line in enumerate(lines):
    s = line.strip()
    if not s or s.startswith('#'):
        continue
    m = re.match(r'([^#:\s][^:]*):\s+(\S+)$', s)
    if m:
        t = m.group(2)
        il = re.match(r'(?:ilink|symlink)\(/usr/games/([^/)]+)/', t)
        if (il and il.group(1) in games) or (isfile(t) and not there(t)):
            dropped[k] = True
    elif ':' not in s and '=' not in s and ' ' not in s and isfile(s) and not there(s):
        dropped[k] = True
    m = re.match(r'(BIN_ALL\s*=\s*)(.*)$', line)
    if m:
        lines[k] = m.group(1) + ' '.join(w for w in m.group(2).split() if there('c4ix-%s.c4r' % w) or there('%s.c4r' % w))

def indent(l):
    return len(l) - len(l.lstrip('\t'))
def entry(k):
    s = lines[k].strip()
    return s and not s.startswith('#')
# innermost first: a directory goes when it had entries and none is left
changed = True
while changed:
    changed = False
    for k, l in enumerate(lines):
        if dropped[k] or not entry(k) or not l.strip().endswith('/:'):
            continue
        kids = left = 0
        j = k + 1
        while j < len(lines) and (not entry(j) or indent(lines[j]) > indent(l)):
            if entry(j) and indent(lines[j]) == indent(l) + 1:
                kids += 1
                left += not dropped[j]
            j += 1
        if kids and not left:
            dropped[k] = True
            changed = True
open(fn, 'w').write('\n'.join(l for k, l in enumerate(lines) if not dropped[k]))

fn = os.path.join(top, 'c4ix.sizes')
if os.path.exists(fn):
    keep = [l for l in open(fn).read().split('\n') if not l.strip() or ' ' not in l or there(l.split(' ', 1)[1])]
    open(fn, 'w').write('\n'.join(keep))
print('trim: %s without %s' % (top, ' '.join(games)))
