#!/usr/bin/env python3
# mksysroot.py: the Pages copy of the OpenRISC sysroot (c4's Linux on
# OpenRISC 1000, libjs/or1k) from andrakis/jor1k-sysroot, without what is not
# ours to give (Frontier: Elite II, the Monkey Island demo, the mikmod
# modules), into DST, a git repository (main) for andrakis/c4-or1k-sysroot.
import os, sys, json, shutil, bz2

SRC = os.path.expanduser('~/git/jorconsole/jor1k-sysroot')
DST = os.path.expanduser(sys.argv[1] if len(sys.argv) > 1 else '~/git/c4-or1k-sysroot')
DROP = ['usr/share/games/frontier', 'usr/share/games/monkey', 'usr/share/mikmod/mod']

if os.path.exists(DST):
    sys.exit(f'{DST} exists')
os.makedirs(DST)

def dropped(p):
    return any(p == d or p.startswith(d + '/') for d in DROP)

# the root filesystem, less DROP
n = 0
for d, dirs, files in os.walk(os.path.join(SRC, 'fs')):
    rel = os.path.relpath(d, os.path.join(SRC, 'fs'))
    rel = '' if rel == '.' else rel
    dirs[:] = [x for x in dirs if not dropped(os.path.join(rel, x) if rel else x)]
    os.makedirs(os.path.join(DST, 'fs', rel), exist_ok=True)
    for f in files:
        shutil.copy2(os.path.join(d, f), os.path.join(DST, 'fs', rel, f), follow_symlinks=False)
        n += 1

# scummvmrc without the Monkey Island demo's section
p = os.path.join(DST, 'fs/home/user/scummvmrc')
txt = open(p).read()
out, skip = [], False
for line in txt.splitlines(keepends=True):
    if line.startswith('['):
        skip = line.strip() == '[monkey-vga-demo-amiga]'
    if line.startswith('lastselectedgame=monkey'):
        continue
    if not skip:
        out.append(line)
open(p, 'w').write(''.join(out))
scummvmrc = len(''.join(out).encode())
# emulator_info as jor1k's own page ships it (the page writes its own at boot)
open(os.path.join(DST, 'fs/etc/emulator_info'), 'w').write('network:0\ncolumns:80\nrows:24\n')

# fs.json, less DROP, with those two files' sizes
t = json.load(open(os.path.join(SRC, 'fs.json')))
def walk(lst, path):
    keep = []
    for x in lst:
        q = f'{path}/{x["name"]}' if path else x['name']
        if dropped(q):
            continue
        if q == 'home/user/scummvmrc':
            assert not x.get('c'), 'scummvmrc compressed'
            x['size'] = scummvmrc
        if q == 'etc/emulator_info':
            x['size'] = 29
        if 'child' in x:
            x['child'] = walk(x['child'], q)
        keep.append(x)
    return keep
t['fs'] = walk(t['fs'], '')
json.dump(t, open(os.path.join(DST, 'fs.json'), 'w'), separators=(',', ':'))

# the kernel the page boots, busybox's base, the licence
os.makedirs(os.path.join(DST, 'or1k'))
for f in ['vmlinux.bin.bz2', 'basefs.json']:
    shutil.copy2(os.path.join(SRC, 'or1k', f), os.path.join(DST, 'or1k', f))
shutil.copytree(os.path.join(SRC, 'or1k/basefs'), os.path.join(DST, 'or1k/basefs'), symlinks=True)
shutil.copy2(os.path.join(SRC, 'LICENSE'), os.path.join(DST, 'LICENSE'))
open(os.path.join(DST, '.nojekyll'), 'w').write('')    # Pages: every file as it is (_*.py and the like)

# every file fs.json names is here, and nothing dropped is
missing = []
def check(lst, path):
    for x in lst:
        q = f'{path}/{x["name"]}' if path else x['name']
        if 'child' in x:
            check(x['child'], q)
        elif 'size' in x and 'path' not in x:
            f = os.path.join(DST, 'fs', x.get('src', q)) + ('.bz2' if x.get('c') else '')
            if not os.path.exists(f):
                missing.append(q)
check(t['fs'], '')
left = [d for d in DROP if os.path.exists(os.path.join(DST, 'fs', d))]
print(f'{n} files copied; fs.json names {len(missing)} missing: {missing[:10]}; dropped still here: {left}')
