#!/usr/bin/env python3
# vfs-games.py IN OUT GAME... -- C4IX's manifest with the games that are
# on the disk: each one's own block (GAME/c4ix.vfs.txt) where #@games is,
# at its indent, and its programs' names, a symbolic link to each
# (symlink(), vfsload.c: the one program, not a copy of it), where
# #@game-names is (/usr/games/bin, on the shell's PATH; games/README.md):
# every NAME.c4r its block puts in its directory, or else the game's own
# name; and each "#@name NAME PROG" line's NAME, another name for PROG.c4r
# (games/doom's tdoom, its -term). With none, both go.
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
# the games'; it has no directory or names under /usr/games. A line
# "#@in DIR" in its block starts lines that go elsewhere: where the manifest
# has "#@ports-in DIR" (ncurses's terminfo: #@in /usr/share), or, for /etc,
# which #@desktop-apps makes, there (nano's nanorc). A DIR the manifest has no
# mark for stops the build.
#
# And what the installer offers (plan-installer.md 2.4): c4ix-components.txt
# beside OUT, /usr/share/install/components.txt, from
# src/c4bb/fs/c4ix.components.txt: its stanzas for this disk, each game's
# and port's with the paths it puts there and its Go menu lines, those of
# games and ports not here left out, and /bin names this disk has not;
# and each one's package, NAME-WORD (the packages carry the word: doom-32,
# doom-64), WORD C4IX_WORD's (32 if not set; disk64.sh says 64).
import os, re, sys

src, out, given = sys.argv[1], sys.argv[2], sys.argv[3:]
ports = [g for g in given if os.path.basename(os.path.dirname(g.rstrip('/'))) == 'ports']
games = [g for g in given if g not in ports]
def block(g):
    return open(os.path.join(g, 'c4ix.vfs.txt')).read().rstrip('\n').split('\n')
def game_progs(g):
    # (its name in /usr/games/bin, the program it is): every NAME.c4r the block
    # puts in its directory, or else the game's own name; then each #@name line's
    n = os.path.basename(g.rstrip('/'))
    progs = [l.strip().split(':')[0][:-4] for l in block(g)
             if not l.startswith('#') and l.strip().split(':')[0].endswith('.c4r')] or [n]
    names = [(p, p) for p in progs]
    for l in block(g):
        if l.startswith('#@name '):
            w = l[len('#@name '):].split()
            if len(w) != 2 or w[1] not in progs:
                sys.exit(f'vfs-games: {g}/c4ix.vfs.txt: "{l}": #@name NAME PROG, PROG one of {progs}')
            names.append((w[0], w[1]))
    return names
def sections(g):
    # a port's block by where its lines go: '/bin' first, then each #@in DIR's
    secs, cur = {'/bin': []}, '/bin'
    for l in block(g):
        if l.startswith('#@in '):
            cur = l[len('#@in '):].strip().rstrip('/')
            secs.setdefault(cur, [])
            continue
        secs[cur].append(l)
    return secs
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
# The servers' own users (plan-nonroot.md NR1), each with a group of its own,
# no shell and no password: www the web server's (httpd, and the code
# engine's API it runs), cedb the code engine's database server's, ftp the
# FTP server's anonymous logins'; and greeter the graphical login's box
# (desktop --greeter, run by session -g: NR4)
open(os.path.join(disk, 'c4ix-shadow'), 'w').write('root:*:::::::\nwww:*:::::::\ncedb:*:::::::\nftp:*:::::::\ngreeter:*:::::::\n')
open(os.path.join(disk, 'c4ix-passwd'), 'w').write('root:x:0:0:root:/root:/bin/sh\n'
                                                    'www:x:80:80:the web server:/nonexistent:/bin/false\n'
                                                    'cedb:x:81:81:the code engine database:/nonexistent:/bin/false\n'
                                                    'ftp:x:82:82:anonymous FTP:/nonexistent:/bin/false\n'
                                                    'greeter:x:83:83:the graphical login:/nonexistent:/bin/false\n'
                                                    'nobody:x:65534:65534:nobody:/nonexistent:/bin/false\n')
# /etc/group: Linux's numbers (docs/c4ix-users.md, U4); wheel is who doas
# will let act as root (U5)
open(os.path.join(disk, 'c4ix-group'), 'w').write(
    'root:x:0:\nadm:x:4:\ntty:x:5:\nwheel:x:10:root\nwww:x:80:\ncedb:x:81:\nftp:x:82:\ngreeter:x:83:\nusers:x:100:\nnogroup:x:65534:\n')
# /etc/doas.conf: doas lets the wheel group act as root after they give
# their own password (plan-users.md U5, OpenDoas)
open(os.path.join(disk, 'c4ix-doas.conf'), 'w').write(
    '# /etc/doas.conf (man doas.conf): by default the wheel group may\n'
    '# act as anyone, after giving their own password (U5), which doas\n'
    '# then asks again only after 5 minutes in that session (persist,\n'
    '# plan-nonroot NR5).\n'
    'permit persist :wheel\n')
# /etc/pkg.conf: pkg's repositories (docs/c4ix-packages.md), the install
# CD's packages, which pkg mounts at /mnt/c4pc when it is not, then the
# public repository over https (since 2026-12-26, the user: "default to
# the HTTPS source"): base's pkg.conf is this file, so an installed disk's
# is as base wrote it and pkg verify finds it so. Its comment is c4si's
# and pkg repo's (MARK_PUB in c4si.c and pkg.c); with no network pkg says
# one line for it and goes on with the others'
open(os.path.join(disk, 'c4ix-pkg.conf'), 'w').write(
    '# /etc/pkg.conf: where pkg finds packages, a "repo DIR|URL" line each, in order\n'
    '# (docs/c4ix-packages.md). The boot disk\'s own (the page\'s, cli.js\'s: make disk-pkgs):\n'
    'repo /usr/share/pkgs\n'
    '# the install CD\'s, mounted at /mnt/c4pc when it is not:\n'
    'repo /mnt/c4pc/pkgs\n'
    '# the public repository, https (pkg repo --http: plain http, faster; --off: none)\n'
    'repo https://pkgs.jaithe.dev/\n'
    '# a repository over HTTP, as: repo http://HOST:PORT\n')
# /etc/pkg/keys/c4pkg.pub: the key a repository's INDEX.sig is checked with
# (src/c4ix/pkg-keys, docs/c4ix-packages.md)
_keys = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'c4ix', 'pkg-keys', 'c4pkg.pub')
open(os.path.join(disk, 'c4ix-c4pkg.pub'), 'w').write(open(_keys).read())
# /etc/ssl/certs: the roots TLS trusts (docs/c4ix-tls.md), Mozilla's, from
# third_party/ca-certificates, for everyone to read; local/ for the
# machine's own CAs
_roots = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..',
                      'third_party', 'ca-certificates', 'ca-certificates.crt')
open(os.path.join(disk, 'c4ix-ca-certificates.crt'), 'wb').write(open(_roots, 'rb').read())
if apps:
    open(apps_file, 'w').write(''.join(a + '\n' for a in apps))
elif os.path.exists(apps_file):
    os.remove(apps_file)
lines = []
placed = set()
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
            for p, prog in game_progs(g):
                if p in owner:
                    sys.exit(f'vfs-games: {owner[p]} and {n} both have a program named {p}')
                owner[p] = n
                lines.append(f'{pad}{p}: symlink(/usr/games/{n}/{prog}.c4r)')
    elif mark == '#@ports' or mark.startswith('#@ports-in '):
        where = '/bin' if mark == '#@ports' else mark[len('#@ports-in '):].strip().rstrip('/')
        placed.add(where)
        for g in ports:
            for l in sections(g).get(where, []):
                if not l.startswith('#@'):
                    lines.append(pad + l if l else l)
    elif mark == '#@desktop-apps':
        lines.append(f'{pad}etc/:')
        lines.append(f'{pad}\tpasswd: c4ix-passwd')
        lines.append(f'{pad}\tgroup: c4ix-group')
        lines.append(f'{pad}\tshadow: c4ix-shadow mode(0600)')
        lines.append(f'{pad}\tdoas.conf: c4ix-doas.conf mode(0600)')
        lines.append(f'{pad}\tpkg.conf: c4ix-pkg.conf')
        lines.append(f'{pad}\tpkg/:')
        lines.append(f'{pad}\t\tkeys/:')
        lines.append(f'{pad}\t\t\tc4pkg.pub: c4ix-c4pkg.pub')
        lines.append(f'{pad}\tssl/:')
        lines.append(f'{pad}\t\tcerts/:')
        lines.append(f'{pad}\t\t\tca-certificates.crt: c4ix-ca-certificates.crt')
        lines.append(f'{pad}\t\t\tlocal/:')
        if apps:
            lines.append(f'{pad}\tdesktop.apps: c4ix-desktop.apps')
        # ... and a port's settings (#@in /etc): nano's nanorc
        placed.add('/etc')
        for g in ports:
            for l in sections(g).get('/etc', []):
                if l and not l.startswith('#'):
                    lines.append(f'{pad}\t{l}')
    else:
        lines.append(line)
for g in ports:
    for where, ls in sections(g).items():
        if where not in placed and any(l and not l.startswith('#') for l in ls):
            sys.exit(f'vfs-games: {g}/c4ix.vfs.txt has lines for {where}, which {src} has no #@ports-in for')
open(out, 'w').write('\n'.join(lines))

# ---- the installer's components (c4ix.components.txt's own comment) ----
COMPKEYS = ('name', 'group', 'summary', 'description', 'required', 'default', 'depends',
            'service', 'paths', 'game', 'port', 'package', 'hidden', 'word')
WORD = os.environ.get('C4IX_WORD', '32')
if WORD not in ('32', '64'):
    sys.exit(f'vfs-games: C4IX_WORD is 32 or 64, not {WORD}')
GROUPS = ('system', 'desktop', 'services', 'tools', 'development', 'games-3d',
          'games-arcade', 'games-cards-puzzles', 'games-text')
def comp_stanzas(path):
    res, cur, last = [], [], None
    for n, l in enumerate(open(path).read().split('\n'), 1):
        if l.startswith('#'):
            continue
        if not l.strip():
            if cur:
                res.append(cur)
            cur, last = [], None
            continue
        if l.startswith(' '):
            if not cur:
                sys.exit(f'{path}:{n}: a carried-on line with nothing before it')
            cur[-1][1] += ' ' + l.strip()
            continue
        k, sep, v = l.partition(':')
        if not sep or k not in COMPKEYS:
            sys.exit(f'{path}:{n}: no such key: {l}')
        cur.append([k, v.strip()])
    if cur:
        res.append(cur)
    return res
def bin_names():
    names = set()
    for l in lines:
        m = re.match(r'^(BIN_ALL|TOOLS|USERS) = (.*)', l)
        if m:
            names.update(m.group(2).split())
        # ... and a block's names ([ too: test's other name, plan-shtools)
        m = re.match(r'^\s+([A-Za-z0-9_.+\[-]+): ', l)
        if m:
            names.add(m.group(1))
    return names
def game_paths(g):
    n = os.path.basename(g.rstrip('/'))
    top = next((l.split('/')[0] for l in block(g) if not l.startswith('#') and re.match(r'^[A-Za-z0-9_.+-]+/', l)), n)
    return [f'/usr/games/{top}/'] + [f'/usr/games/bin/{p}' for p, _ in game_progs(g)]
def port_paths(g):
    # its /bin names, each other section's top entries (a directory's with its
    # /: all under it), and its sources
    paths = []
    for where, ls in sections(g).items():
        for l in ls:
            m = re.match(r'^([A-Za-z0-9_.+-]+)(/?):', l)
            if not l.startswith('#') and m and (where != '/bin' or not m.group(2)):
                paths.append(f'{where}/{m.group(1)}{m.group(2)}')
    return paths + [f'/usr/ports/{os.path.basename(g.rstrip("/"))}/']
comp_src = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'fs', 'c4ix.components.txt')
here = {os.path.basename(g.rstrip('/')): g for g in games}
here_ports = {os.path.basename(g.rstrip('/')): g for g in ports}
have = bin_names()
seen, named, outs = set(), set(), []
for st in comp_stanzas(comp_src):
    d = dict(st)
    name = d.get('name')
    if not name or not d.get('group') or not d.get('summary'):
        sys.exit(f'vfs-games: a component in {comp_src} without name, group or summary: {st}')
    if name in seen:
        sys.exit(f'vfs-games: two components named {name}')
    if d['group'] not in GROUPS:
        sys.exit(f'vfs-games: {name}: no such group {d["group"]}')
    seen.add(name)
    # word: 32 -- a component only that system has (build: /build is the
    # 32-bit root archive's alone)
    if d.get('word', WORD) != WORD:
        continue
    apps_of = []
    if 'game' in d:
        named.add(d['game'])
        if d['game'] not in here:
            continue
        paths = game_paths(here[d['game']])
        apps_of = [a for a in map(app, block(here[d['game']])) if a]
    elif 'port' in d:
        named.add(d['port'])
        if d['port'] not in here_ports:
            continue
        paths = port_paths(here_ports[d['port']])
        apps_of = [a for a in map(app, block(here_ports[d['port']])) if a]
    else:
        paths = [p for p in d.get('paths', '').split()
                 if not (p.startswith('/bin/') and '*' not in p and p[5:] not in have)]
        if not paths and name != 'base':
            continue
    o = []
    for k, v in st:
        if k in ('game', 'port', 'paths', 'package', 'word'):
            continue
        o.append(f'{k}: {v}')
    o.append(f'package: {d.get("package", name + "-" + WORD)}')
    o.append('paths: ' + ' '.join(paths))
    o += [f'app: {a}' for a in apps_of]
    outs.append('\n'.join(o))
# a game or port on this disk that c4ix.components.txt does not name: offered
# under its own name, so that nothing is quietly left out of what can be chosen
for n, g in sorted(here.items()):
    if n not in named:
        outs.append('\n'.join([f'name: {n}', 'group: games-arcade', f'summary: {n}', 'default: no',
                               f'package: {n}-{WORD}', 'paths: ' + ' '.join(game_paths(g))] + [f'app: {a}' for a in map(app, block(g)) if a]))
for n, g in sorted(here_ports.items()):
    if n not in named:
        outs.append('\n'.join([f'name: {n}', 'group: tools', f'summary: {n}',
                               f'package: {n}-{WORD}', 'paths: ' + ' '.join(port_paths(g))] + [f'app: {a}' for a in map(app, block(g)) if a]))
open(os.path.join(disk, 'c4ix-components.txt'), 'w').write(
    '# what the installer offers here (src/c4bb/fs/c4ix.components.txt, made by\n'
    '# src/c4bb/tests/vfs-games.py for this disk)\n\n' + '\n\n'.join(outs) + '\n')
