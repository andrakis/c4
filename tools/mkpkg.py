#!/usr/bin/env python3
# mkpkg.py -- C4IX's packages, cut from the built disks (docs/c4ix-packages.md,
# pkgs/README.md):
#
#   mkpkg.py --disk32 DIR [--disk64 DIR] --out DIR [--public DIR]
#            [--deny-hashes FILE]... [--list DIR] pkgs/*.txt
#
# Each pkgs/NAME.txt names a game's or port's c4ix.vfs.txt block (the one
# src/c4bb/tests/vfs-games.py splices into the disk's manifest) and says which
# of its entries go in which package. mkpkg resolves those entries against the
# flat disk build-images.sh made (--disk32) and disk64.sh's (--disk64), and
# writes into --out, for each package and arch, NAME_VERSION_ARCH.pkg: a
# gzipped ustar whose members are
#   +PKG    the manifest, key: value
#   +FILES  /PATH SIZE SHA256, one line a file
#   +LINKS  /NEWPATH /PATH, one line a hard link
# and beside it NAME_VERSION_ARCH.files (plan-pkggui P2): its +FILES, a line
# "+LINKS", then its +LINKS, so that what a package holds can be read before
# it is fetched (pkg files NAME); INDEX gives its size and SHA-256
# (files-kb:, files-sha256:), so the signed INDEX covers it too.
#   +APPS   its /etc/desktop.apps lines
# then the files at their paths in C4IX's tree, without the leading /. Then
# INDEX: each package's +PKG, its file, its SHA-256 and installed KB. The
# same tree gives the same bytes: fixed owners, modes and times, gzip's time 0.
#
# --public: the same for the packages that say publish: yes, and only those.
# --cd: the same again less those that say cd: no (postgres: the user's,
# installed from a repository when asked for), the set the CD carries.
# A file whose name deny-names.txt lists, or whose SHA-256 a --deny-hashes
# file lists, stops the build: private game data is never packaged
# (plan-packages.md, section 7). --list: NAME.list, each package's paths, for
# the installer. --boot32, --boot64: what an installed disk's /boot holds for
# GRUB to load, c4pc, the kernel and the display's faces (c4fonts.tar), which
# make kernel-32 and kernel-64; base
# depends on them, so pkg upgrade brings a new kernel (pkg.c, "the kernel").
# --disk-repo DIR: the same again for the packages --disk-repo-names names
# (each name's 32-bit package, and an arch all one of that name), the
# repository the libjs disk carries as /usr/share/pkgs (build-images.sh,
# make disk-pkgs, plan-minroot): what a boot of that disk leaves out.
#
# Every INDEX begins "serial: STAMP" (UTC, 20261224T013000Z), inside the
# signed bytes: pkg refuses an HTTP repository's INDEX whose serial is lower
# than one it has accepted from there (a replay; pkg.c, "serials";
# plan-pkghistory.md section 3). STAMP is the time of the tree's last commit,
# so that the same tree still gives the same bytes, and a set made from a
# later commit of c4pc is always later; --serial gives another.
import argparse, fnmatch, gzip, hashlib, io, os, re, shutil, subprocess, sys, tarfile, time, zlib

ap = argparse.ArgumentParser()
ap.add_argument('--disk32', required=True)
ap.add_argument('--disk64')
ap.add_argument('--out', required=True)
ap.add_argument('--public')
ap.add_argument('--cd', help='the public packages less those that say cd: no: the CD\'s set')
ap.add_argument('--deny-hashes', action='append', default=[])
ap.add_argument('--deny-names')
ap.add_argument('--list')
ap.add_argument('--sign', help='an Ed25519 private key (PEM): INDEX.sig beside each INDEX')
ap.add_argument('--root', default='.', help='the c4 tree (for games/NAME, ports/NAME and their commits)')
ap.add_argument('--boot32', action='append', default=[], metavar='FILE[=NAME]', help='a file of /boot, for kernel-32')
ap.add_argument('--boot64', action='append', default=[], metavar='FILE[=NAME]', help='... and for kernel-64')
ap.add_argument('--no-system', action='store_true', help='no system packages (base, busybox, desktop ...)')
ap.add_argument('--disk-repo', help='a repository of the packages --disk-repo-names names, for the libjs disk')
ap.add_argument('--disk-repo-names', default='build src devel libc-tests')
ap.add_argument('--published', metavar='DIR', help='a published repository (its INDEX): a kernel whose image differs'
                ' from the one published under the same version is refused (c4ix.h C4IX_VERSION: bump it)')
ap.add_argument('--serial', metavar='STAMP', help='the INDEX\'s serial (YYYYMMDDTHHMMSSZ, UTC): the time of'
                ' the tree\'s last commit otherwise')
ap.add_argument('--old-name-max', type=int, default=56, help=argparse.SUPPRESS)   # test-mkpkg plants a lower one
ap.add_argument('descs', nargs='+')
args = ap.parse_args()

def die(msg):
    sys.exit('mkpkg: ' + msg)

DISKS = {'ix32': os.path.realpath(args.disk32)}
if args.disk64:
    DISKS['ix64'] = os.path.realpath(args.disk64)

# ---- the descriptions ----
def read_desc(path):
    stanzas, cur, last = [], {}, None
    for n, line in enumerate(open(path).read().split('\n'), 1):
        if line.startswith('#'):
            continue
        if not line.strip():
            if cur:
                stanzas.append(cur)
            cur, last = {}, None
            continue
        if line[0] == ' ':
            if not last:
                die(f'{path}:{n}: a continuation with no key before it')
            cur[last] += '\n' + line
            continue
        k, sep, v = line.partition(':')
        if not sep:
            die(f'{path}:{n}: not key: value')
        last = k.strip()
        cur[last] = v.strip()
    if cur:
        stanzas.append(cur)
    return stanzas

# ---- a c4ix.vfs.txt block: (path inside the block, kind, what) ----
# kinds: 'file' (a file on the disk, by its flat name), 'ilink' (an absolute
# path in C4IX's tree), 'hostdir' (a folder of the disk, all of it). A port's
# lines after "#@in DIR" (vfs-games.py) are at DIR: their paths are whole,
# /DIR/..., where the others are inside the block's own place.
def read_block(path):
    entries, apps, stack, where = [], [], [], ''
    for n, raw in enumerate(open(path).read().split('\n'), 1):
        s = raw.strip()
        if s.startswith('#@in '):
            where = s[len('#@in '):].strip().rstrip('/')
            del stack[:]
            continue
        if s.startswith('#@app '):
            apps.append((None, s[len('#@app '):]))
            continue
        if s.startswith('#@app-if '):
            p, _, line = s[len('#@app-if '):].partition(' ')
            apps.append((p, line))
            continue
        if not s or s.startswith('#'):
            continue
        depth = len(raw) - len(raw.lstrip('\t'))
        del stack[depth:]
        if len(stack) != depth:
            die(f'{path}:{n}: indented past its directory')
        m = re.match(r'([^:\s]+?)(/)?(?::\s*(.*))?$', s)
        if not m:
            die(f'{path}:{n}: cannot read "{s}"')
        name, isdir, val = m.group(1), m.group(2), (m.group(3) or '').strip()
        rel = '/'.join(([where] if where else []) + stack + [name])
        if isdir:
            hd = re.match(r'hostdir\((.*)\)$', val)
            if hd:
                entries.append((rel + '/', 'hostdir', hd.group(1).rstrip('/')))
            elif val:
                die(f'{path}:{n}: a directory that is "{val}"')
            stack.append(name)
            continue
        il = re.match(r'ilink\((.*)\)$', val)
        if il:
            entries.append((rel, 'ilink', il.group(1)))
        elif '(' in val or '$' in val:
            die(f'{path}:{n}: "{val}" is not something a block may hold')
        else:
            entries.append((rel, 'file', val or name))
    return entries, apps

def block_names(path):
    # a block's "#@name NAME PROG" lines (vfs-games.py): another name in
    # /usr/games/bin for the game's PROG.c4r (games/doom's tdoom)
    names = []
    for n, raw in enumerate(open(path).read().split('\n'), 1):
        if raw.startswith('#@name '):
            w = raw[len('#@name '):].split()
            if len(w) != 2:
                die(f'{path}:{n}: #@name NAME PROG')
            names.append((w[0], w[1]))
    return names

def at(base, rel):
    # where an entry is in C4IX's tree: a whole path (#@in), or in base
    return rel if rel.startswith('/') else base + '/' + rel

def git_count(repo):
    try:
        return int(subprocess.run(['git', '-C', repo, 'rev-list', '--count', 'HEAD'], capture_output=True,
                                  check=True, text=True).stdout.strip())
    except Exception:
        die(f'{repo}: not a git checkout (its commits give the version)')

def git_time(repo):
    return int(subprocess.run(['git', '-C', repo, 'log', '-1', '--format=%ct'], capture_output=True,
                              check=True, text=True).stdout.strip())

def sha256_file(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()

deny_names = []
if args.deny_names:
    deny_names = [l.strip().lower() for l in open(args.deny_names) if l.strip() and not l.startswith('#')]
deny_hashes = set()
for f in args.deny_hashes:
    for l in open(f):
        w = l.split()
        if w and re.fullmatch(r'[0-9a-f]{64}', w[0]):
            deny_hashes.add(w[0])

# a package's file is a disk's (a path) or a member of its root archive
# (c4ix-root.tgz: ('tar', ARCHIVE, MEMBER), the system's packages)
_tars = {}
def src_bytes(src):
    if isinstance(src, tuple):
        if src[1] not in _tars:
            with tarfile.open(src[1]) as tf:
                _tars[src[1]] = {m.name: tf.extractfile(m).read() for m in tf.getmembers() if m.isfile()}
        return _tars[src[1]][src[2]]
    return open(src, 'rb').read()

def src_sha(src):
    return hashlib.sha256(src_bytes(src)).hexdigest() if isinstance(src, tuple) else sha256_file(src)

def src_size(src):
    return len(src_bytes(src)) if isinstance(src, tuple) else os.path.getsize(src)

def check_private(src, inpath):
    base = os.path.basename(inpath).lower()
    for pat in deny_names:
        if fnmatch.fnmatchcase(base, pat):
            die(f'{inpath} ({src}) is a name deny-names.txt lists ({pat}): private data is never packaged')
    if deny_hashes and src_sha(src) in deny_hashes:
        die(f'{inpath} ({src}) is a private file (its SHA-256 is in --deny-hashes): never packaged')

# ---- a package: its files (inpath -> disk file), links, apps, manifest ----
class Pkg:
    def __init__(self, st, arch, version, mtime):
        self.st, self.arch, self.version, self.mtime = dict(st), arch, version, mtime
        # a program's package is named for its word size, NAME-32 or NAME-64
        # (the user's choice, 2026-12-13), and provides NAME, which data,
        # groups and the command line may name instead; data (arch all) is NAME
        self.name = st['package']
        if arch != 'all':
            self.name = st['package'] + '-' + arch[2:]
            self.st['provides'] = (st.get('provides', '') + ' ' + st['package']).strip()
        self.files = {}     # /path -> source file
        self.links = {}     # /newpath -> /path
        self.modes = {}     # /path -> a mode of its own (a setuid program's)
        self.apps = []

def resolve(disk, kind, what, inpath, out):
    """the files one entry brings, as (inpath, source file) into out"""
    if kind == 'file':
        src = os.path.join(disk, what)
        if not os.path.isfile(src):
            return f'{what} is not on the disk ({disk})'
        out.append((inpath, src))
    elif kind == 'hostdir':
        top = os.path.join(disk, what)
        if not os.path.isdir(top):
            return f'{what}/ is not on the disk ({disk})'
        for d, dirs, fs in os.walk(top):
            dirs.sort()
            for f in sorted(fs):
                if f == '.c4ix-dir':      # the lazy listing vfsload reads; a disk has the files
                    continue
                src = os.path.join(d, f)
                out.append((inpath.rstrip('/') + '/' + os.path.relpath(src, top), src))
    for _, src in out:
        r = os.path.realpath(src)
        if not r.startswith(disk + os.sep):
            die(f'{src} is outside the disk {disk}: a package holds only what the build made')
    return None

# what no package may take, the system's neither: an omitted block's (sbk),
# a skipped entry's (Tyrian 2.1's data), the person's own (/home, /root),
# and what pkg itself keeps (/etc/desktop.apps: its lines are each
# package's; /var/lib/pkg); a path or a directory (ending in /)
# (/etc/shadow: the passwords are the machine's, never a package's. Until
# 2026-12-16 base had it by accident, root locked)
never = {'/home/', '/root/', '/tmp/', '/proc/', '/mnt/', '/var/lib/pkg/', '/usr/lib/pkg/records/', '/etc/desktop.apps', '/etc/shadow',
         # the disk's own repository (hostdir(pkgs/), plan-minroot): packages, never in one
         '/usr/share/pkgs/'}
def is_never(path):
    return any(path == n or (n.endswith('/') and path.startswith(n)) for n in never)
# what the disk holds there is made from these packages (make disk-pkgs), so
# its file names change with each build of them: NOT-PACKAGED names the
# directory, not its files, and two runs on either side of an images build
# still give the same bytes (check-full on c4pc 0dd3c979, 2026-12-24)
DERIVED = '/usr/share/pkgs/'

c4count = git_count(args.root)
c4time = git_time(args.root)
serial = args.serial or time.strftime('%Y%m%dT%H%M%SZ', time.gmtime(c4time))
if not re.fullmatch(r'\d{8}T\d{6}Z', serial):
    die(f'--serial {serial}: not a time YYYYMMDDTHHMMSSZ')
pkgs = []           # every Pkg, each arch its own
owner = {}          # (arch, /path) -> package name, across everything
apps_paths = set()  # disk-relative paths some package holds, for #@app-if

# ---- packages from a staged tree (tree:, plan-buildtools.md B4) ----
# A port built inside C4IX by its own configure and make, `make install
# DESTDIR=...` there, and the staged tree brought out to the host as
# TREE/ARCH (TREE the first stanza's tree:, from the c4 tree's root; ARCH
# ix32 or ix64). Its paths are C4IX's, from the root: files: patterns name
# them without the leading / (usr/bin/m4, usr/share/man/*). A symbolic link
# in the tree, or a second name of a file in it, is a +LINKS line. An arch
# whose tree isn't there is left out, saying so: the tree is made by hand
# (make NAME-built), not by c4ix-pkgs. No NAME-source package: the port's
# fork is its source (the user's choice, plan-buildtools.md question 3)
def tree_entries(top):
    """(path in the tree, kind, what): kind 'file' (its file on the host) or
    'ilink' (the path, in C4IX's tree, it is another name of)"""
    out, seen = [], {}
    for d, dirs, fs in os.walk(top):
        dirs.sort()
        names = sorted(fs + [x for x in dirs if os.path.islink(os.path.join(d, x))])
        for f in names:
            p = os.path.join(d, f)
            rel = os.path.relpath(p, top).replace(os.sep, '/')
            if os.path.islink(p):
                t = os.readlink(p)
                t = t if t.startswith('/') else os.path.normpath('/' + os.path.dirname(rel) + '/' + t).replace(os.sep, '/')
                out.append((rel, 'ilink', t))
                continue
            st = os.lstat(p)
            if not os.path.isfile(p):
                die(f'{p}: neither a file nor a link: a staged tree holds files')
            k = (st.st_dev, st.st_ino)
            if k in seen:
                out.append((rel, 'ilink', '/' + seen[k]))
            else:
                seen[k] = rel
                out.append((rel, 'file', p))
    return out

def tree_pkgs(desc, sts, frm, tree):
    repo = os.path.join(args.root, frm)
    # the version from the port's commits, asked only when a staged tree is
    # there: a tree made by hand needs its port checked out, and where neither
    # is (perl's port is no submodule of c4pc; gate g55 stopped "ports/perl:
    # not a git checkout") the packages are left out like any missing tree
    count = mtime = None
    for st in sts:
        if 'package' not in st:
            die(f'{desc}: a stanza with no package:')
        if not st.get('files', '').split():
            die(f'{desc}: {st["package"]} takes no files:')
    for arch in ('ix32', 'ix64'):
        mine = [st for st in sts if arch in st.get('arch', 'ix32').split() or
                (arch == 'ix32' and st.get('arch') == 'all')]
        if not mine or (arch == 'ix64' and 'ix64' not in DISKS):
            continue
        top = os.path.join(args.root, tree, arch)
        if not os.path.isdir(top):
            print(f'mkpkg: {desc}: no staged tree {tree}/{arch} (make it by hand, make NAME-built): '
                  + ' '.join(st['package'] for st in mine) + f' left out at {arch}')
            continue
        if count is None:
            count, mtime = git_count(repo), git_time(repo)
        inner = tree_entries(top)
        taken = set()
        for p in sts[0].get('skip', '').split():
            hits = [e for e in inner if fnmatch.fnmatchcase(e[0], p)]
            if not hits:
                die(f'{desc}: skip: {p} names nothing in {tree}/{arch}')
            taken.update(e[0] for e in hits)
        for st in sts:
            hits_st = []
            for p in st['files'].split():
                hits = [e for e in inner if e[0] not in taken and (fnmatch.fnmatchcase(e[0], p) or p == '*')]
                if not hits:
                    die(f'{desc}: {st["package"]}: files: {p} names nothing in {tree}/{arch} not already taken')
                taken.update(e[0] for e in hits)
                hits_st += hits
            if st not in mine:
                continue
            parch = 'all' if st.get('arch') == 'all' else arch
            up = st.get('version', sts[0].get('version', '0'))
            pk = Pkg(st, parch, f'{up}-c4.{count}' + (f'.{c4count}' if parch != 'all' else ''), mtime)
            for rel, kind, what in hits_st:
                if kind == 'ilink':
                    pk.links['/' + rel] = what
                else:
                    pk.files['/' + rel] = what
            for ipath in pk.files:
                if is_never(ipath):
                    die(f'{desc}: {pk.name}: {ipath} is a path no package may hold')
            if parch == 'all':
                # a C4R program or a script (is_program, below, isn't defined yet)
                bad = [p for p in pk.files if open(pk.files[p], 'rb').read(3)[:3] == b'C4R' or open(pk.files[p], 'rb').read(2) == b'#!']
                if bad:
                    die(f'{desc}: {pk.name} is arch all but holds programs {bad}: give it an arch')
            for ipath, src in pk.files.items():
                check_private(src, ipath)
            for ipath in list(pk.files) + list(pk.links):
                for a in ((parch,) if parch != 'all' else ('ix32', 'ix64')):
                    k2 = (a, ipath)
                    if k2 in owner and owner[k2] != pk.name:
                        die(f'{ipath} is in both {owner[k2]} and {pk.name}')
                    owner[k2] = pk.name
            pkgs.append(pk)
        left = [e[0] for e in inner if e[0] not in taken]
        if left:
            die(f'{desc}: no package takes {left[:8]} ({tree}/{arch}): name them in files: or skip:')

for desc in args.descs:
    if os.path.basename(desc) in ('groups.txt',):
        continue
    if not desc.endswith('.txt') or os.path.basename(desc) == 'deny-names.txt':
        continue
    sts = read_desc(desc)
    if not sts or 'from' not in sts[0]:
        die(f'{desc}: its first stanza must say from: games/NAME or ports/NAME')
    frm = sts[0]['from'].rstrip('/')
    if sts[0].get('tree'):
        tree_pkgs(desc, sts, frm, sts[0]['tree'].rstrip('/'))
        continue
    # omit: yes -- a block with no packages at all (sbk, the user's choice):
    # its directory and its programs' names in /usr/games/bin nobody's
    if sts[0].get('omit') == 'yes':
        ob, _ = read_block(os.path.join(args.root, frm, 'c4ix.vfs.txt'))
        if frm.startswith('games/'):
            never.update('/usr/games/' + e[0].split('/')[0] + '/' for e in ob)
            never.update('/usr/games/bin/' + os.path.basename(e[0])[:-4] for e in ob if e[0].endswith('.c4r'))
        never.add('/usr/' + frm + '/')
        continue
    repo = os.path.join(args.root, frm)
    kind_top = frm.split('/')[0]
    dname = os.path.basename(frm)
    entries, apps = read_block(os.path.join(repo, 'c4ix.vfs.txt'))
    if kind_top == 'games':
        # a game's block is its directory under /usr/games
        tops = {e[0].split('/')[0] for e in entries}
        if len(tops) != 1:
            die(f'{frm}/c4ix.vfs.txt: a game block is one directory, not {sorted(tops)}')
        gdir = tops.pop()
        base = '/usr/games/' + gdir
        inner = [(e[0][len(gdir) + 1:], e[1], e[2]) for e in entries]
    elif kind_top == 'ports':
        gdir = None
        base = '/bin'
        inner = entries
    else:
        die(f'{desc}: from: {frm} is neither games/ nor ports/')
    count, mtime = git_count(repo), git_time(repo)
    skip = sts[0].get('skip', '').split()
    taken = set()
    for p in skip:
        hits = [e for e in inner if fnmatch.fnmatchcase(e[0], p)]
        if not hits:
            die(f'{desc}: skip: {p} names no entry of {frm}/c4ix.vfs.txt')
        taken.update(e[0] for e in hits)
        never.update(at(base, e[0]) for e in hits)
    any_apps = any(st.get('apps') == 'yes' for st in sts)
    stanza_entries = []
    for i, st in enumerate(sts):
        if 'package' not in st:
            die(f'{desc}: a stanza with no package:')
        pats = st.get('files', '').split()
        if not pats:
            die(f'{desc}: {st["package"]} takes no files:')
        mine = []
        for p in pats:
            hits = [e for e in inner if e[0] not in taken and (fnmatch.fnmatchcase(e[0], p) or p == '*')]
            if not hits:
                die(f'{desc}: {st["package"]}: files: {p} names no entry of {frm}/c4ix.vfs.txt not already taken')
            for e in hits:
                taken.add(e[0])
                mine.append(e)
        gets_apps = st.get('apps') == 'yes' if any_apps else i == 0
        stanza_entries.append((st, mine, gets_apps))
    left = [e[0] for e in inner if e[0] not in taken]
    if left:
        die(f'{desc}: no package takes {left} ({frm}/c4ix.vfs.txt): name them in files: or skip:')
    # the repository's own files, in /usr/games/NAME or /usr/ports/NAME
    # (the disk's games/NAME and ports/NAME: hostdir in the manifest)
    if sts[0].get('source', 'yes') != 'no':
        src_st = {'package': sts[0]['package'] + '-source', 'arch': 'all',
                  'summary': f'The sources of {sts[0]["package"]} ({frm}), as the IDE shows them',
                  'description': f' {frm} as it was built, at /usr/{frm}.',
                  'licence': sts[0].get('licence', ''), 'publish': sts[0].get('publish', 'yes'),
                  'group': 'sources'}
        stanza_entries.append((src_st, [('', 'hostdir', frm)], False))
    # what the block puts in the directory: the block's entry is what C4IX
    # shows there, not the repository's file of the same name (games/blood's
    # BUILDLIC.TXT), so the sources leave those out
    block_paths = set()
    for rel, kind, what in inner:
        ip = at(base, rel)
        if kind == 'hostdir':
            got = []
            if not resolve(DISKS['ix32'], kind, what, ip, got):
                block_paths.update(g[0] for g in got)
        else:
            block_paths.add(ip)
    for st, mine, gets_apps in stanza_entries:
        archs = st.get('arch', 'ix32').split()
        for arch in archs:
            if arch not in ('ix32', 'ix64', 'all'):
                die(f'{desc}: {st["package"]}: arch {arch}')
            if arch == 'ix64' and 'ix64' not in DISKS:
                continue
            disk = DISKS['ix32' if arch == 'all' else arch]
            up = st.get('version', sts[0].get('version', '0'))
            # a program is compiled by this tree's compiler against its
            # libraries, so its version rises with this tree's commits too;
            # pkg upgrade passes over one whose content: has not changed
            pk = Pkg(st, arch, f'{up}-c4.{count}' + (f'.{c4count}' if arch != 'all' else ''), mtime)
            is_src = st['package'].endswith('-source') and mine and mine[0][0] == ''
            for rel, kind, what in mine:
                if is_src:
                    ip = '/usr/' + frm
                else:
                    ip = at(base, rel)
                if kind == 'ilink':
                    pk.links[ip] = what
                    continue
                got = []
                err = resolve(disk, kind, what, ip, got)
                if err:
                    die(f'{desc}: {st["package"]} ({arch}): {err}')
                for inpath, src in got:
                    if is_src and inpath in block_paths:
                        continue
                    pk.files[inpath] = src
            # one disk file twice in a block (zork1.c4r: c4ix-frotz.c4r) is a
            # link to the first: in this package, or one it depends on
            seen = {}
            for q in pkgs:
                if q.arch in (arch, 'all') or arch == 'all':
                    for ipath, src in q.files.items():
                        seen.setdefault(os.path.realpath(src), (q.name, ipath))
            for ipath in sorted(pk.files):
                r = os.path.realpath(pk.files[ipath])
                if r in seen and seen[r][1] != ipath and r.endswith('.c4r'):
                    pk.links[ipath] = seen[r][1]
                    del pk.files[ipath]
                else:
                    seen.setdefault(r, (pk.name, ipath))
            if arch == 'all':
                bad = [p for p in pk.files if p.endswith('.c4r')]
                if bad:
                    die(f'{desc}: {pk.name} is arch all but holds programs {bad}: give it an arch')
            # its programs' names in /usr/games/bin (vfs-games.py's #@game-names),
            # and the block's #@name names for them
            if gdir and not is_src:
                for ipath in list(pk.files) + list(pk.links):
                    d, f = os.path.split(ipath)
                    if d == base and f.endswith('.c4r'):
                        pk.links['/usr/games/bin/' + f[:-4]] = ipath
                for nm, prog in block_names(os.path.join(repo, 'c4ix.vfs.txt')):
                    t = base + '/' + prog + '.c4r'
                    if t in pk.files or t in pk.links:
                        pk.links['/usr/games/bin/' + nm] = t
            # a link to another of the package's links is to the file that
            # one names: /usr/games/bin/zork1 to frotz.c4r, not to zork1.c4r,
            # which is itself a link made in the same install
            for ipath in list(pk.links):
                t, seen_t = pk.links[ipath], set()
                while t in pk.links and t not in seen_t:
                    seen_t.add(t)
                    t = pk.links[t]
                pk.links[ipath] = t
            if gets_apps:
                pk.apps = apps
            for ipath, src in pk.files.items():
                check_private(src, ipath)
                key = (arch, ipath)
                for a in ((arch,) if arch != 'all' else ('ix32', 'ix64')):
                    k2 = (a, ipath)
                    if k2 in owner and owner[k2] != pk.name:
                        die(f'{ipath} is in both {owner[k2]} and {pk.name}')
                    owner[k2] = pk.name
                if os.path.realpath(src).startswith(DISKS['ix32'] + os.sep):
                    apps_paths.add(os.path.relpath(os.path.realpath(src), DISKS['ix32']))
            for ipath in pk.links:
                for a in ((arch,) if arch != 'all' else ('ix32', 'ix64')):
                    k2 = (a, ipath)
                    if k2 in owner and owner[k2] != pk.name:
                        die(f'{ipath} is in both {owner[k2]} and {pk.name}')
                    owner[k2] = pk.name
            pkgs.append(pk)

# ---- the system's own packages (P1b): base, busybox, desktop, hypervisor,
# ssh, ftpd, httpd, c4exporter, devel, src -- the installer's components
# (src/c4bb/fs/c4ix.components.txt; a disk's own copy, c4ix-components.txt,
# where it has one) that name paths, not a game or a port. Each takes, from
# the tree the disk gives C4IX (tools/c4ixtree.py: its manifest, and its
# root archive over it), what its paths say that no game's, port's or
# source package has; base takes the rest. NAME-32 and NAME-64.
def _load(path, name):
    import importlib.util
    sys.dont_write_bytecode = True   # no __pycache__ beside c4ixtree.py
    spec = importlib.util.spec_from_file_location(name, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m

def comp_match(pat, path):
    if pat.endswith('/'):
        return path.startswith(pat)
    d, _, b = pat.rpartition('/')
    pd, _, pb = path.rpartition('/')
    if '*' in b:
        return pd == d and fnmatch.fnmatchcase(pb, b)
    return path == pat

# What each of them depends on, GUARD, is a name no package has: pkg has it
# built in since 2026-12-16 (src/c4ix/user/pkg.c), and the pkg before that,
# which would put the first /etc/passwd back and delete /etc/shadow when it
# upgraded base, refuses them. pkg-new-32 and -64 are how such a system gets
# the new pkg: /usr/lib/pkg/pkg, a path of its own, so that the old one puts
# it there with nothing of base's touched.
# (pkg-new-second since the pkg of 2026-12-16 that had the first built in
# and left every program 0644, so that a system whose base it upgraded found
# no /bin/sh to run at its next boot)
GUARD = 'pkg-new-second'
# what lib32-32 depends on, which only lib32-guard-32 provides (below, "lib32")
LIB32_GUARD = 'lib32-needs-new-pkg'
# calls: one past the last system call the system's libraries know (c4ix.h's
# SYS_TOP), which pkg holds against the running kernel's (pkg.c, hold_back)
m = re.search(r'^\s*SYS_TOP\s*=\s*(\d+)', open(os.path.join(args.root, 'src', 'c4ix', 'c4ix.h')).read(), re.M)
if not m:
    die('src/c4ix/c4ix.h: no SYS_TOP')
CALLS = m.group(1)
# the kernel's version (c4ix.h's C4IX_VERSION, bumped by hand): the kernel
# packages say it (kernel-version), and the SHA-256 of their kernel image
# (kernel-image), which --published checks against a published repository's
m = re.search(r'^#define C4IX_VERSION "([0-9]+\.[0-9]+\.[0-9]+)"', open(os.path.join(args.root, 'src', 'c4ix', 'c4ix.h')).read(), re.M)
if not m:
    die('src/c4ix/c4ix.h: no C4IX_VERSION')
KVERSION = m.group(1)
# ... and c4pc's, the machine in /boot beside it (src/c4pc/version.h, bumped
# by hand too): the kernel packages say it as machine-version
# (nothing compares it)
mv = {k: re.search(r'^#define C4PC_VERSION_' + k + r' ([0-9]+)$', open(os.path.join(args.root, 'src', 'c4pc', 'version.h')).read(), re.M)
      for k in ('MAJOR', 'MINOR', 'PATCH')}
if not all(mv.values()):
    die('src/c4pc/version.h: no C4PC_VERSION_MAJOR, _MINOR and _PATCH')
MVERSION = '.'.join(mv[k].group(1) for k in ('MAJOR', 'MINOR', 'PATCH'))
# a published repository's kernels, by name: their INDEX stanzas' fields
_published = {}
def published_kernels(d):
    if d not in _published:
        try:
            text = open(os.path.join(d, 'INDEX')).read()
        except OSError:
            die(f'--published {d}: no INDEX there')
        out = {}
        for stz in text.split('\n\n'):
            f = dict(l.split(': ', 1) for l in stz.splitlines() if ': ' in l and not l.startswith(' '))
            if f.get('name', '').startswith('kernel-'):
                out[f['name']] = f
        _published[d] = out
    return _published[d]
not_packaged = {}
base_ex = {}        # arch -> what base's libraries (/lib/*.c4s) export, this build's
pkgabi = _load(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'pkgabi.py'), 'pkgabi')
boot = {'ix32': args.boot32, 'ix64': args.boot64}
if not args.no_system:
    c4ixtree = _load(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'c4ixtree.py'), 'c4ixtree')
    for arch, disk in DISKS.items():
        cfile = os.path.join(disk, 'c4ix-components.txt')
        if not os.path.isfile(cfile):
            cfile = os.path.join(args.root, 'src', 'c4bb', 'fs', 'c4ix.components.txt')
        if not os.path.isfile(cfile):
            print(f'mkpkg: no components list for {arch}: no system packages')
            continue
        comps = [st for st in read_desc(cfile) if 'name' in st and 'game' not in st and 'port' not in st]
        if not any(st['name'] == 'base' for st in comps):
            die(f'{cfile}: no base component')
        bypkg = {}
        for st in comps:
            ps = {'package': st['name'], 'group': st.get('group', 'system'), 'summary': st.get('summary', st['name']),
                  'description': st.get('description', ''), 'depends': st.get('depends', ''),
                  'service': st.get('service', ''), 'calls': CALLS, 'licence': 'GPL-2.0 (C4: see /usr/LICENSE)', 'publish': 'yes'}
            if st['name'] == 'base':
                # what base's pkg can do that an older one cannot: pkg revert
                # to a set whose base says none warns that it will not stay
                # there (pkg.c, "reverting")
                ps['pkg-has'] = 'revert'
            if st['name'] != 'base':
                ps['depends'] = (ps['depends'] + ' base').strip()
            elif boot[arch]:
                ps['depends'] = ('kernel-' + arch[2:] + ' ' + ps['depends']).strip()
            ps['depends'] = (GUARD + ' ' + ps['depends']).strip()
            bypkg[st['name']] = Pkg(ps, arch, f'1-c4.{c4count}', c4time)
        held = {pth for (a, pth) in owner if a == arch}
        tree = c4ixtree.tree(disk)
        tmodes = c4ixtree.modes(disk)
        left = []
        for path in sorted(tree):
            kind, src = tree[path]
            if path in held:
                continue
            if is_never(path):
                p = DERIVED if path.startswith(DERIVED) else path
                if p not in left:
                    left.append(p)
                continue
            who = 'base'
            for st in comps:
                if st['name'] != 'base' and any(comp_match(pat, path) for pat in st.get('paths', '').split()):
                    who = st['name']
                    break
            pk = bypkg[who]
            if kind == 'link':
                pk.links[path] = src
            elif kind == 'tar':
                pk.files[path] = ('tar',) + tuple(src)
            else:
                if not os.path.isfile(src):
                    die(f'{path}: {src} is not on the disk')
                pk.files[path] = src
                # a setuid program's mode goes with it (busybox-suid, U4); any
                # other's is the two there always were
                if tmodes.get(path, 0) & 0o6000:
                    pk.modes[path] = tmodes[path]
        not_packaged[arch] = left
        base_ex[arch] = set()
        for ipath, src in bypkg['base'].files.items():
            if pkgabi.is_lib(ipath):
                c = pkgabi.read(src_bytes(src))
                if c:
                    base_ex[arch] |= c.exports
        # a link to a file of base's goes with it, in base (busybox's su and
        # passwd name base's busybox-suid, U4). Both are upgraded, and a pkg
        # from before 2026-12-17 takes them in any order: busybox first, it
        # found no file to link to, and stopped with the system half new
        for pk in bypkg.values():
            if pk is not bypkg['base']:
                for ipath in [l for l, t in pk.links.items() if t in bypkg['base'].files or t in bypkg['base'].links]:
                    bypkg['base'].links[ipath] = pk.links.pop(ipath)
        if tree.get('/bin/pkg', ('', ''))[0] not in ('', 'link', 'tar'):
            pn = Pkg({'package': 'pkg-new', 'group': 'system', 'summary': 'A newer pkg, to upgrade the system with',
                      'description': 'pkg as /usr/lib/pkg/pkg, for a system whose own is from before 2026-12-16: that one'
                                     ' puts the accounts back and deletes /etc/shadow when it upgrades base, so it is'
                                     ' refused the system\'s packages (pkg-new-second). Install this, then run'
                                     ' /usr/lib/pkg/pkg upgrade; base brings the new /bin/pkg, and this can be removed.',
                      'licence': 'GPL-2.0 (C4: see /usr/LICENSE)', 'publish': 'yes'}, arch, f'1-c4.{c4count}', c4time)
            pn.files['/usr/lib/pkg/pkg'] = tree['/bin/pkg'][1]
            pkgs.append(pn)
        if boot[arch]:
            bypkg['kernel'] = kn = Pkg({'package': 'kernel', 'group': 'system', 'summary': 'The kernel, and the machine it runs on (c4pc)',
                      'description': 'What GRUB loads from /boot on an installed disk. pkg keeps the kernel before it, in the boot menu'
                                     ' too, and asks for a restart: the old one runs until then.',
                      'depends': GUARD, 'restart': 'kernel', 'licence': 'GPL-2.0 (C4: see /usr/LICENSE)', 'publish': 'yes'},
                      arch, f'1-c4.{c4count}', c4time)
            for b in boot[arch]:
                src, _, name = b.partition('=')
                if not os.path.isfile(src):
                    die(f'{src} is not there, for kernel-{arch[2:]}')
                kn.files['/boot/' + (name or os.path.basename(src))] = src
            kn.st['kernel-version'] = KVERSION
            kn.st['machine-version'] = MVERSION
            for ipath, src in kn.files.items():
                if re.search(r'/c4ix(32|64)\.c4r$', ipath):
                    kn.st['kernel-image'] = hashlib.sha256(open(src, 'rb').read()).hexdigest()
            # a kernel changed under a version already published: refused
            if args.published:
                pub = published_kernels(args.published).get(f'kernel-{arch[2:]}', {})
                if pub.get('kernel-version') == KVERSION and pub.get('kernel-image') \
                        and pub['kernel-image'] != kn.st.get('kernel-image'):
                    die(f'kernel-{arch[2:]}: its image is not the one {args.published} has as {KVERSION}:'
                        f' bump C4IX_VERSION in src/c4ix/c4ix.h')
        for pk in bypkg.values():
            for ipath in list(pk.links):
                t, seen_t = pk.links[ipath], set()
                while t in pk.links and t not in seen_t:
                    seen_t.add(t)
                    t = pk.links[t]
                pk.links[ipath] = t
            for ipath, src in pk.files.items():
                check_private(src, ipath)
            for ipath in list(pk.files) + list(pk.links):
                owner[(arch, ipath)] = pk.name
            if pk.files or pk.links or pk.st['package'] == 'base':
                pkgs.append(pk)
        # lib32 (plan-compat32 C6): base-32's shared libraries, for 32-bit
        # programs on the 64-bit system, where pkg puts them at /lib32 and
        # takes this with every 32-bit package. Not in owner: base-32 has
        # the same paths, at ix32, and the 32-bit system needs no lib32
        if arch == 'ix32' and 'base' in bypkg:
            l32 = Pkg({'package': 'lib32', 'group': 'system',
                       'summary': "The 32-bit system's shared libraries, for 32-bit programs on 64-bit C4IX",
                       'description': "base-32's libraries (/lib/*.c4s), which pkg puts at /lib32 on a 64-bit system"
                                      ' that runs 32-bit programs (its /proc/cpuinfo says compat32); every 32-bit'
                                      ' package installed there takes it with it. Not for the 32-bit system, whose'
                                      ' base has them.',
                       'licence': 'GPL-2.0 (C4: see /usr/LICENSE)', 'publish': 'yes'}, arch, f'1-c4.{c4count}', c4time)
            for ipath, src in bypkg['base'].files.items():
                if pkgabi.is_lib(ipath):
                    l32.files[ipath] = src
            for ipath, t in bypkg['base'].links.items():
                if pkgabi.is_lib(ipath):
                    l32.links[ipath] = t
            if l32.files:
                # a pkg from before compat32 C6 (2026-12-27) finds lib32-32 by its
                # name at any arch and puts its files where they say, /lib: over
                # the 64-bit system's own libraries. So lib32-32 depends on a name
                # only an ix32 package provides. pkg looks a package's depends up
                # at its arch since C6 (ix32 here), and before it at the running
                # system's (ix64), where no package has the name: such a pkg
                # refuses, saying "lib32-needs-new-pkg: no repository has it".
                # lib32-guard-32, which provides it, holds no file, the one
                # package made with none; its own depends (lib32) keep the old pkg
                # from it too (docs/c4ix-packages.md, "Old pkgs and lib32-32").
                # And GUARD, as every package of the system's (test-pkg-keep.sh)
                l32.st['depends'] = GUARD + ' ' + LIB32_GUARD
                pkgs.append(l32)
                pkgs.append(Pkg({'package': 'lib32-guard', 'group': 'system', 'provides': LIB32_GUARD, 'depends': 'lib32',
                                 'summary': 'Keeps lib32-32 from a pkg too old to put it at /lib32',
                                 'description': 'No files: what lib32-32 depends on. A pkg from before 2026-12-27 would'
                                                ' put lib32-32\'s libraries at /lib, over the 64-bit system\'s own; it'
                                                ' cannot find this package, and refuses both. Upgrade base first.',
                                 'licence': 'none', 'publish': 'yes'}, arch, f'1-c4.{c4count}', c4time))

# ---- the groups: packages that only depend ----
groups_txt = [d for d in args.descs if os.path.basename(d) == 'groups.txt']
for g in groups_txt:
    for st in read_desc(g):
        st.setdefault('licence', 'none (a group)')
        st.setdefault('publish', 'yes')
        st.setdefault('group', 'groups')
        pk = Pkg(st, 'all', f'1-c4.{c4count}', c4time)
        pkgs.append(pk)

# ---- needs-base: the oldest base whose libraries have every name a package's
# programs import from them (tools/pkgabi.py; docs/c4ix-packages.md, "The base a
# package needs"): the newest version pkgs/base-symbols.list gives those names,
# this build's base for a name it has not. pkg upgrades base first where the
# installed one is older; a pkg from before it reads no such key, and installs
# as it always did (depends: is left alone: an old pkg would take "base>=V"
# for a package no repository has, and refuse every upgrade)
ABI_TABLE = pkgabi.read_table(os.path.join(args.root, 'pkgs', 'base-symbols.list'))
for p in pkgs:
    if p.arch not in base_ex or p.st['package'] in ('base', 'kernel'):
        continue
    imps = set()
    for src in p.files.values():
        b = src_bytes(src)
        if b[:3] == b'C4R':
            c = pkgabi.read(b)
            if c and c.needed:
                imps |= c.imports
    v = pkgabi.needs_base(imps, base_ex[p.arch], ABI_TABLE.get(p.arch), f'1-c4.{c4count}')
    if v:
        p.st['needs-base'] = v

# ---- names an old C4IX can take (2026-12-28): a kernel from before the long
# names (c4pc 2026-12-27) holds a name of at most 63 bytes and a path of 255,
# and a pkg from before 2026-12-26 puts each file in place as PATH.pkgnew
# first. Such a pkg installs any package (it reads no needs-base:), so the
# last name of a path may be 56 bytes (63 - 7), a directory's 63, a path
# 248: else that pkg stops half way through the package, on the Pi's
# upgrade from base 1674 (src-32, Busybox's ash tests: rehearsed 12-28)
OLD_PATH = 255 - len('.pkgnew')
def too_long_for_old(path):
    parts = path.strip('/').split('/')
    return (len(path.encode()) > OLD_PATH or len(parts[-1].encode()) > args.old_name_max
            or any(len(x.encode()) > 63 for x in parts[:-1]))
for p in pkgs:
    bad = sorted(f for f in list(p.files) + list(p.links) if too_long_for_old(f))
    if bad:
        die(f'{p.name}: {len(bad)} path(s) an old C4IX cannot take (names over {args.old_name_max} bytes, '
            f'directories over 63, paths over {OLD_PATH}): {bad[0]}' + (f' and {len(bad) - 1} more' if len(bad) > 1 else ''))

names = {GUARD} | {p.name for p in pkgs} | {w for p in pkgs for w in p.st.get('provides', '').split()}
for p in pkgs:
    for k in ('depends', 'recommends'):
        for d in p.st.get(k, '').split():
            if d not in names:
                die(f'{p.name}: {k}: {d} is no package, nor provided by one')

# #@app-if PATH LINE: a menu line only where some package holds PATH
def apps_of(p):
    return [line for cond, line in p.apps if cond is None or cond in apps_paths]

# ---- writing them ----
KEYS = ['name', 'version', 'arch', 'group', 'summary', 'description', 'depends', 'needs-base', 'recommends', 'provides',
        'restart', 'kernel-version', 'kernel-image', 'machine-version', 'calls', 'pkg-has', 'size', 'licence', 'publish']

def manifest(p, size):
    st = dict(p.st)
    st['name'] = p.name
    st['version'] = p.version
    st['arch'] = p.arch
    st['size'] = str(size)
    lines = []
    for k in KEYS:
        v = st.get(k, '')
        if v == '' and k not in ('name', 'version', 'arch', 'size', 'publish'):
            continue
        if k == 'description':
            v = '\n'.join(' ' + l.strip() if i else l.strip() for i, l in enumerate(v.split('\n')) if l.strip())
        lines.append(f'{k}: {v}')
    return '\n'.join(lines) + '\n'

# a path in +FILES, +LINKS and NAME.list: fields are split at spaces, so a
# backslash, space, tab or newline in one is written as /etc/fstab does: \\,
# \040, \011, \012 (games/sw's Xcode files have spaces)
def esc(path):
    return path.replace('\\', '\\\\').replace(' ', '\\040').replace('\t', '\\011').replace('\n', '\\012')

def tarinfo(name, size, mtime, mode):
    ti = tarfile.TarInfo(name)
    ti.size, ti.mtime, ti.mode = size, mtime, mode
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = 'root'
    return ti

def is_program(src):
    """a C4R program or a script, by its first bytes, whatever its name"""
    head = src_bytes(src)[:3] if isinstance(src, tuple) else open(src, 'rb').read(3)
    return head == b'C4R' or head[:2] == b'#!'

# Compressing was most of mkpkg's time (168 s of 200, 2026-12-24), and most of
# it was done before: the public repository's packages are --out's again, and
# a package nothing went into since the last run is the same tar as then. A
# package whose tar is byte for byte one made already -- earlier in this run,
# or by the last, whose repository write_repo keeps aside as ARCH.was until it
# is done -- takes that one's gzip. The same tar gives the same gzip (time 0,
# level 9, this zlib), so the bytes are what compressing it anew would give.
gz_made = {}    # the SHA-256 of a package's tar -> its .pkg, made this run

def gz_of(raw, sub, fn):
    h = hashlib.sha256(raw).digest()
    if h in gz_made and os.path.isfile(gz_made[h]):
        with open(gz_made[h], 'rb') as f:
            return f.read()
    was = os.path.join(sub + '.was', fn)
    if os.path.isfile(was):
        with open(was, 'rb') as f:
            data = f.read()
        try:
            if gzip.decompress(data) == raw:
                return data
        except (OSError, EOFError, zlib.error):
            pass
    gz = io.BytesIO()
    with gzip.GzipFile(filename='', fileobj=gz, mode='wb', compresslevel=9, mtime=0) as z:
        z.write(raw)
    return gz.getvalue()

def write_pkg(p, outdir):
    files = sorted(p.files)
    sums = {f: src_sha(p.files[f]) for f in files}
    sizes = {f: src_size(p.files[f]) for f in files}
    total = sum(sizes.values())
    man = manifest(p, total).encode()
    flist = ''.join(f'{esc(f)} {sizes[f]} {sums[f]}\n' for f in files).encode()
    links = ''.join(f'{esc(n)} {esc(t)}\n' for n, t in sorted(p.links.items())).encode()
    appl = ''.join(a + '\n' for a in apps_of(p)).encode()
    fn = f'{p.name}_{p.version}_{p.arch}.pkg'
    sub = os.path.join(outdir, p.arch)
    os.makedirs(sub, exist_ok=True)
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.USTAR_FORMAT) as t:
        for nm, data in (('+PKG', man), ('+FILES', flist), ('+LINKS', links), ('+APPS', appl)):
            t.addfile(tarinfo(nm, len(data), p.mtime, 0o644), io.BytesIO(data))
        for f in files:
            mode = p.modes.get(f) or (0o755 if is_program(p.files[f]) else 0o644)
            if isinstance(p.files[f], tuple):
                t.addfile(tarinfo(f.lstrip('/'), sizes[f], p.mtime, mode), io.BytesIO(src_bytes(p.files[f])))
            else:
                with open(p.files[f], 'rb') as fh:
                    t.addfile(tarinfo(f.lstrip('/'), sizes[f], p.mtime, mode), fh)
    data = gz_of(raw.getvalue(), sub, fn)
    tmp = os.path.join(sub, fn + '.tmp')
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, os.path.join(sub, fn))
    gz_made[hashlib.sha256(raw.getvalue()).digest()] = os.path.join(sub, fn)
    # its file list, beside it (the top): +FILES, "+LINKS", +LINKS
    side = flist + b'+LINKS\n' + links
    sfn = fn[:-len('.pkg')] + '.files'
    with open(os.path.join(sub, sfn + '.tmp'), 'wb') as f:
        f.write(side)
    os.replace(os.path.join(sub, sfn + '.tmp'), os.path.join(sub, sfn))
    same = b''.join(l for l in man.splitlines(True) if not l.startswith(b'version: ')) + flist + links + appl
    stanza = man.decode() + f'kb: {(total + 1023) // 1024}\ncontent: {hashlib.sha256(same).hexdigest()}\nfile: {p.arch}/{fn}\n' \
             f'sha256: {hashlib.sha256(data).hexdigest()}\n' \
             f'files-kb: {(len(side) + 1023) // 1024}\nfiles-sha256: {hashlib.sha256(side).hexdigest()}\n'
    return stanza, files, p.links

# INDEX.sig: "ed25519 KEYID SIG", SIG the 64-byte signature of INDEX in hex
# (R then S), KEYID the first 16 hex digits of the SHA-256 of the public
# key's 32 bytes; pkg checks it against /etc/pkg/keys (src/c4ix/user/pkg.c)
def pubkey(key):
    der = subprocess.run(['openssl', 'pkey', '-in', key, '-pubout', '-outform', 'DER'], capture_output=True, check=True).stdout
    return der[-32:]

def keyid(pub):
    return hashlib.sha256(pub).hexdigest()[:16]

def sign(path):
    raw = subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', args.sign, '-in', path],
                         capture_output=True, check=True).stdout
    if len(raw) != 64:
        die(f'openssl gave a {len(raw)}-byte signature for {path}, not Ed25519\'s 64')
    return f'ed25519 {keyid(pubkey(args.sign))} {raw.hex()}\n'

def write_repo(outdir, sel):
    # the last run's packages, aside until this one's are made (gz_of). A run
    # that stopped half way left ARCH.was, or ARCH half made, and either is as
    # good: each package in them was written whole
    arches = ('ix32', 'ix64', 'all')
    for a in arches:
        d = os.path.join(outdir, a)
        if os.path.isdir(d):
            shutil.rmtree(d + '.was', ignore_errors=True)
            os.replace(d, d + '.was')
    os.makedirs(outdir, exist_ok=True)
    stanzas = []
    for p in sorted(sel, key=lambda p: (p.name, p.arch)):
        st, files, links = write_pkg(p, outdir)
        stanzas.append(st)
        if args.list and outdir == args.out:
            os.makedirs(args.list, exist_ok=True)
            with open(os.path.join(args.list, f'{p.name}.list'), 'w') as f:
                f.write(''.join(esc(x) + '\n' for x in sorted(list(files) + list(links))))
    with open(os.path.join(outdir, 'INDEX.tmp'), 'w') as f:
        # the serial first, in the first package's stanza: a pkg from before
        # serials asks for no such key, and reads that stanza as before
        f.write(f'serial: {serial}\n' + '\n'.join(stanzas))
    os.replace(os.path.join(outdir, 'INDEX.tmp'), os.path.join(outdir, 'INDEX'))
    sig = os.path.join(outdir, 'INDEX.sig')
    if args.sign:
        line = sign(os.path.join(outdir, 'INDEX'))
        with open(sig + '.tmp', 'w') as f:
            f.write(line)
        os.replace(sig + '.tmp', sig)
    elif os.path.exists(sig):
        os.remove(sig)
    for a in arches:
        shutil.rmtree(os.path.join(outdir, a + '.was'), ignore_errors=True)
    print(f'mkpkg: {len(stanzas)} packages in {outdir}, serial {serial}' + (' (INDEX signed)' if args.sign else ''))

write_repo(args.out, pkgs)
for arch, left in not_packaged.items():
    with open(os.path.join(args.out, f'NOT-PACKAGED.{arch}'), 'w') as f:
        f.write(''.join(esc(x) + '\n' for x in left))
if args.public:
    write_repo(args.public, [p for p in pkgs if p.st.get('publish', 'yes') == 'yes'])
if args.cd:
    write_repo(args.cd, [p for p in pkgs if p.st.get('publish', 'yes') == 'yes' and p.st.get('cd', 'yes') == 'yes'])
if args.disk_repo:
    want = args.disk_repo_names.split()
    sel = [p for p in pkgs if p.arch in ('ix32', 'all') and (p.name in want or p.name.rsplit('-', 1)[0] in want and p.arch == 'ix32')]
    missing = [w for w in want if not any(p.name == w or p.name == w + '-32' for p in sel)]
    if missing:
        die(f'--disk-repo: no 32-bit package for {" ".join(missing)}')
    write_repo(args.disk_repo, sel)
