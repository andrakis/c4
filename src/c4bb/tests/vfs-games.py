#!/usr/bin/env python3
# vfs-games.py IN OUT GAME... -- C4IX's manifest with the games that are
# on the disk: each one's own block (GAME/c4ix.vfs.txt) where #@games is,
# at its indent, and its programs' names, an ilink to each, where
# #@game-names is (/usr/games/bin, on the shell's PATH; games/README.md):
# every NAME.c4r its block puts in its directory, or else the game's own
# name. With none, both go.
#
# And what the desktop's Go menu lists: every "#@app LINE" in a block is a
# line of /etc/desktop.apps (games/README.md). They are written to
# c4ix-desktop.apps beside OUT, on the disk, and #@desktop-apps becomes its
# entry. With none, that goes too.
# "#@app-if PATH LINE" is such a line only where the disk (OUT's directory)
# has PATH: a game whose data may not be passed on is listed where its
# data was there to put on the disk (games/tyrian).
#
# A port (ports/NAME, ports/README.md) is named among the games, by its
# path. Its block goes where #@ports is, in /bin, and its #@app lines join
# the games'; it has no directory or names under /usr/games.
import os, sys

src, out, given = sys.argv[1], sys.argv[2], sys.argv[3:]
ports = [g for g in given if os.path.basename(os.path.dirname(g.rstrip('/'))) == 'ports']
games = [g for g in given if g not in ports]
def block(g):
    return open(os.path.join(g, 'c4ix.vfs.txt')).read().rstrip('\n').split('\n')
disk = os.path.dirname(out)
def app(l):
    if l.startswith('#@app '):
        return l[len('#@app '):]
    if l.startswith('#@app-if '):
        path, _, line = l[len('#@app-if '):].partition(' ')
        return line if os.path.exists(os.path.join(disk, path)) else None
    return None
apps = [a for g in games + ports for a in map(app, block(g)) if a]
apps_file = os.path.join(disk, 'c4ix-desktop.apps')
# /etc/shadow: root locked ("*": no password opens it) until passwd sets
# one; /etc/passwd: root, its password there ("x"), its home /root, where
# an SSH login starts and its keys are (.ssh/authorized_keys,
# docs/c4ix-ssh.md). Busybox's passwd rewrites both lines
open(os.path.join(disk, 'c4ix-shadow'), 'w').write('root:*:::::::\n')
open(os.path.join(disk, 'c4ix-passwd'), 'w').write('root:x:0:0:root:/root:/bin/sh\n')
# /etc/pkg.conf: pkg's repositories (docs/c4ix-packages.md), the install
# CD's packages, which pkg mounts at /mnt/c4pc when it is not
open(os.path.join(disk, 'c4ix-pkg.conf'), 'w').write(
    '# /etc/pkg.conf: where pkg finds packages, a "repo DIR|URL" line each, in order\n'
    '# (docs/c4ix-packages.md). The install CD\'s, mounted at /mnt/c4pc when it is not:\n'
    'repo /mnt/c4pc/pkgs\n'
    '# a repository over HTTP, as: repo http://HOST:PORT\n')
# /etc/pkg/keys/c4pkg.pub: the key a repository's INDEX.sig is checked with
# (src/c4ix/pkg-keys, docs/c4ix-packages.md)
_keys = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'c4ix', 'pkg-keys', 'c4pkg.pub')
open(os.path.join(disk, 'c4ix-c4pkg.pub'), 'w').write(open(_keys).read())
if apps:
    open(apps_file, 'w').write(''.join(a + '\n' for a in apps))
elif os.path.exists(apps_file):
    os.remove(apps_file)
lines = []
for line in open(src).read().split('\n'):
    mark = line.strip()
    pad = line[:len(line) - len(line.lstrip())]
    if mark == '#@games':
        for g in games:
            for l in block(g):
                if not l.startswith('#@'):
                    lines.append(pad + l if l else l)
    elif mark == '#@game-names':
        # one directory: a name two games both give a program would be the
        # second's, and the first's unreachable by name (the Ace of Penguins
        # and the BSD games each had a canfield)
        owner = {}
        for g in games:
            n = os.path.basename(g.rstrip('/'))
            progs = [l.strip().split(':')[0][:-4] for l in block(g)
                     if not l.startswith('#') and l.strip().split(':')[0].endswith('.c4r')] or [n]
            for p in progs:
                if p in owner:
                    sys.exit(f'vfs-games: {owner[p]} and {n} both have a program named {p}')
                owner[p] = n
                lines.append(f'{pad}{p}: ilink(/usr/games/{n}/{p}.c4r)')
    elif mark == '#@ports':
        for g in ports:
            for l in block(g):
                if not l.startswith('#@'):
                    lines.append(pad + l if l else l)
    elif mark == '#@desktop-apps':
        lines.append(f'{pad}etc/:')
        lines.append(f'{pad}\tpasswd: c4ix-passwd')
        lines.append(f'{pad}\tshadow: c4ix-shadow')
        lines.append(f'{pad}\tpkg.conf: c4ix-pkg.conf')
        lines.append(f'{pad}\tpkg/:')
        lines.append(f'{pad}\t\tkeys/:')
        lines.append(f'{pad}\t\t\tc4pkg.pub: c4ix-c4pkg.pub')
        if apps:
            lines.append(f'{pad}\tdesktop.apps: c4ix-desktop.apps')
    else:
        lines.append(line)
open(out, 'w').write('\n'.join(lines))
