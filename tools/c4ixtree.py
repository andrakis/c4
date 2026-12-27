#!/usr/bin/env python3
# c4ixtree.py -- C4IX's tree as a disk gives it at boot (docs/c4ix-packages.md):
# what vfsload (src/c4ix/user/vfsload.c) makes of the disk's c4ix.vfs.txt,
# with the root archives (ARCHIVES and DEV_ARCHIVES) unpacked over it, as
# persist does. For tools/mkpkg.py, which cuts the system's own packages
# from it, and its test, which holds the games' packages to it.
#
#   modes(DISK) -> {'/PATH': MODE}, the files a line gives mode(NNNN), as
#   vfsload's take_mode reads it
#   tree(DISK) -> {'/PATH': ('file', SOURCE) | ('link', '/PATH') |
#                  ('tar', (ARCHIVE, MEMBER))}
#
# SOURCE is a file of DISK; a link is an ilink (a second name for the
# file); a tar member is one of an archive's files, read with member().
#   python3 c4ixtree.py DISK [PREFIX]   prints the tree (under PREFIX)
import os, re, sys, tarfile

def _vars(lines):
    v = {}
    for l in lines:
        m = re.match(r'^([A-Z_][A-Z0-9_]*)\s*=\s*(.*)$', l)
        if m:
            v[m.group(1)] = m.group(2).split()
    return v

def _expand(lines):
    """each($VAR): blocks expanded, $1 the word, at the block's indent"""
    out = []
    v = _vars(lines)
    k = 0
    while k < len(lines):
        raw = lines[k]
        s = raw.strip()
        m = re.match(r'each\(\$([A-Z_][A-Z0-9_]*)\):$', s)
        if not m:
            out.append(raw)
            k += 1
            continue
        depth = len(raw) - len(raw.lstrip('\t'))
        body = []
        k += 1
        while k < len(lines) and (not lines[k].strip() or lines[k].strip().startswith('#')
                                  or len(lines[k]) - len(lines[k].lstrip('\t')) > depth):
            body.append(lines[k])
            k += 1
        # the body is a tab deeper than each(): one tab off, at each()'s place
        for w in v.get(m.group(1), []):
            for b in body:
                if b.strip() and not b.strip().startswith('#'):
                    out.append(b[1:].replace('$1', w))
    return out

_MODE = re.compile(r'(?:^|\s+)mode\(([0-7]+)\)$')

def modes(disk):
    out = {}
    tree(disk, out)
    return out

def tree(disk, modes=None):
    lines = open(os.path.join(disk, 'c4ix.vfs.txt')).read().split('\n')
    v = _vars(lines)
    lines = _expand(lines)
    t = {}
    stack = []
    for n, raw in enumerate(lines, 1):
        s = raw.strip()
        if not s or s.startswith('#') or re.match(r'^[A-Z_][A-Z0-9_]*\s*=', s):
            continue
        depth = len(raw) - len(raw.lstrip('\t'))
        if s == '/: root':
            stack = []
            continue
        del stack[max(depth - 1, 0):]
        m = re.match(r'([^:\s]+?)(/)?(?::\s*(.*))?$', s)
        if not m:
            raise ValueError(f'c4ix.vfs.txt:{n}: cannot read "{s}"')
        name, isdir, val = m.group(1), m.group(2), (m.group(3) or '').strip()
        path = '/' + '/'.join(stack + [name])
        mm = _MODE.search(val)
        if mm:
            val = val[:mm.start()].strip()
            if modes is not None and not isdir:
                modes[path] = int(mm.group(1), 8)
        if isdir:
            hd = re.match(r'hostdir\((.*)\)$', val)
            if hd:
                top = os.path.join(disk, hd.group(1).rstrip('/'))
                if os.path.isdir(top):
                    for d, dirs, fs in os.walk(top):
                        for f in fs:
                            if f == '.c4ix-dir':
                                continue
                            src = os.path.join(d, f)
                            p = path + '/' + os.path.relpath(src, top)
                            t.setdefault(p, ('file', src))
            stack.append(name)
            continue
        # a second name (an ilink) or a symbolic link (symlink(), the games'
        # /usr/games/bin names): a link either way
        il = re.match(r'(?:ilink|symlink)\((.*)\)$', val)
        if il:
            t[path] = ('link', il.group(1))
        elif os.path.isfile(os.path.join(disk, val or name)):
            # (an entry whose file this disk has not -- the 64-bit disk's
            # wide splash -- is nothing C4IX could read there)
            t[path] = ('file', os.path.join(disk, val or name))
    # the minimal root archive (ARCHIVES), and what init --dev boots with
    # besides (DEV_ARCHIVES, plan-minroot, plan-devarch): c4ix-dev.tar,
    # /build, which the build package is cut from (the src and devel
    # packages are the disk's usr/, above, and the root archive's)
    for a in v.get('ARCHIVES', []) + v.get('DEV_ARCHIVES', []):
        ap = os.path.join(disk, a)
        if os.path.isfile(ap):
            with tarfile.open(ap) as tf:
                for m in tf.getmembers():
                    if m.isfile():
                        t['/' + m.name.lstrip('./')] = ('tar', (ap, m.name))
    return t

def member(src):
    ap, name = src
    with tarfile.open(ap) as tf:
        return tf.extractfile(name).read()

if __name__ == '__main__':
    pre = sys.argv[2] if len(sys.argv) > 2 else '/'
    for p, (k, s) in sorted(tree(sys.argv[1]).items()):
        if p.startswith(pre):
            print(k, p, s if k != 'tar' else s[1])
