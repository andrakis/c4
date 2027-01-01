#!/usr/bin/env python3
# test-mkpkg.py MKPKG-ARGS... -- make test-pkgs-build (docs/c4ix-packages.md):
# runs tools/mkpkg.py with the arguments make gives it, twice, and checks
#  - the two runs gave the same bytes (INDEX and every package);
#  - INDEX: each package's file is there, with its SHA-256, and its kb
#    is what its +FILES add up to;
#  - each package: +PKG, +FILES, +LINKS, +APPS first, then exactly the
#    files +FILES names, with its sizes and SHA-256s, owned by root;
#  - the public set is every publish: yes package and no other;
#  - tyrian holds none of Tyrian 2.1's data, and no menu line for it;
#  - the packages' /usr/games/bin names are the disk manifest's, and
#    their menu lines the disk's desktop.apps (less Tyrian 2.1's);
#  - a planted private file stops the build: by name, and by SHA-256;
#  - so does a name an old C4IX cannot take (a lower --old-name-max);
#  - needs-base: (tools/pkgabi.py check): what each package imports from
#    base is in the base it names, where that base is at hand;
#  - each INDEX begins with its serial, the time of the tree's last commit,
#    the same in both, and the signature (where make signs) covers it;
#  - each package's file list beside it (NAME_VERSION_ARCH.files, plan-pkggui
#    P2) is its +FILES, "+LINKS", its +LINKS, byte for byte, with INDEX's
#    files-sha256: and files-kb:;
#  - every published package has a group, a summary and a description (the
#    desktop's Packages window shows them).
import gzip, hashlib, io, os, re, subprocess, sys, tarfile, tempfile

argv = sys.argv[1:]
def opt(name):
    return argv[argv.index(name) + 1] if name in argv else None
OUT, PUB, DISK32 = opt('--out'), opt('--public'), opt('--disk32')
fails = []
def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        fails.append(what)

def run(extra_out, extra_pub, more=()):
    a = list(argv)
    a[a.index('--out') + 1] = extra_out
    if '--public' in a:
        a[a.index('--public') + 1] = extra_pub
    if '--list' in a:
        i = a.index('--list'); del a[i:i + 2]
    if '--disk-repo' in a:
        i = a.index('--disk-repo'); del a[i:i + 2]
    # options after the descriptions: a later --deny-names wins over make's
    return subprocess.run([sys.executable, '-I', os.path.join(os.path.dirname(__file__), 'mkpkg.py')] + a + list(more),
                          capture_output=True, text=True)

def tree_bytes(top):
    got = {}
    for d, _, fs in os.walk(top):
        for f in fs:
            p = os.path.join(d, f)
            got[os.path.relpath(p, top)] = hashlib.sha256(open(p, 'rb').read()).hexdigest()
    return got

def unesc(w):
    return re.sub(r'\\(\\|[0-7]{3})', lambda m: '\\' if m.group(1) == '\\' else chr(int(m.group(1), 8)), w)

def index(top):
    st = []
    for block in open(os.path.join(top, 'INDEX')).read().split('\n\n'):
        d, last = {}, None
        for l in block.split('\n'):
            if not l:
                continue
            if l[0] == ' ':
                d[last] += '\n' + l
                continue
            k, _, v = l.partition(': ')
            if k == 'serial' and not st and not d:
                continue        # INDEX's first line, not the package's
            d[k], last = v, k
        if d:
            st.append(d)
    return st

with tempfile.TemporaryDirectory(dir=os.path.dirname(os.path.abspath(OUT))) as tmp:
    # 1. the same bytes twice
    r = run(os.path.join(tmp, 'a'), os.path.join(tmp, 'ap'))
    check(r.returncode == 0, 'a second mkpkg run works' + ('' if r.returncode == 0 else ': ' + r.stderr.strip()[-300:]))
    if r.returncode == 0:
        ta, to = tree_bytes(os.path.join(tmp, 'a')), tree_bytes(OUT)
        diff = sorted(f for f in set(ta) | set(to) if ta.get(f) != to.get(f))
        check(not diff, 'two runs give the same bytes (INDEX and every package)' + (f': not {diff[:5]}' if diff else ''))
    # 2. planted private files stop it
    wad = os.path.join(DISK32, 'doom1.wad')
    names = os.path.join(tmp, 'deny-names.txt')
    open(names, 'w').write('doom1.wad\n')
    r = run(os.path.join(tmp, 'b'), os.path.join(tmp, 'bp'), ['--deny-names', names])
    check(r.returncode != 0 and 'never packaged' in r.stderr, 'a name in deny-names stops the build')
    hashes = os.path.join(tmp, 'private.sha256')
    open(hashes, 'w').write(hashlib.sha256(open(wad, 'rb').read()).hexdigest() + '  doom1.wad\n')
    r = run(os.path.join(tmp, 'c'), os.path.join(tmp, 'cp'), ['--deny-hashes', hashes])
    check(r.returncode != 0 and 'private file' in r.stderr, 'a private SHA-256 stops the build')
    # names an old C4IX cannot take: with the bound at 20 bytes, some package has one
    r = run(os.path.join(tmp, 'd'), os.path.join(tmp, 'dp'), ['--old-name-max', '20'])
    check(r.returncode != 0 and 'an old C4IX cannot take' in r.stderr, 'a name too long for an old C4IX stops the build')

# 3. INDEX and each package
idx = index(OUT)
check(len(idx) > 30, f'INDEX lists {len(idx)} packages')
apps32, bin32 = [], {}
for s in idx:
    p = os.path.join(OUT, s['file'])
    data = open(p, 'rb').read()
    if hashlib.sha256(data).hexdigest() != s['sha256']:
        check(False, f'{s["file"]}: SHA-256 is INDEX\'s')
        continue
    t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(data)))
    mem = t.getmembers()
    heads = [m.name for m in mem[:4]]
    if heads != ['+PKG', '+FILES', '+LINKS', '+APPS']:
        check(False, f'{s["file"]}: starts +PKG +FILES +LINKS +APPS, not {heads}')
        continue
    rd = lambda n: t.extractfile(n).read().decode()
    files = [[unesc(w) for w in l.split()] for l in rd('+FILES').split('\n') if l]
    pay = {m.name: m for m in mem[4:]}
    ok = sorted('/' + n for n in pay) == sorted(f[0] for f in files)
    for path, size, sha in files:
        m = pay.get(path.lstrip('/'))
        if not m or m.size != int(size) or m.uid or m.gid or \
           hashlib.sha256(t.extractfile(m).read()).hexdigest() != sha:
            ok = False
    # setuid: busybox-suid and the OpenDoas doas, both 4755, and nothing
    # else in any package (U4; doas is base's since U5). su and passwd
    # are ilinks of busybox-suid, so they are in +LINKS, not the payload.
    suid = {n: m.mode for n, m in pay.items() if m.mode & 0o6000}
    want = {'bin/busybox-suid': 0o4755, 'bin/doas': 0o4755} if s['name'].startswith('base-') else {}
    if suid != want:
        check(False, f'{s["file"]}: setuid in it: {suid}, not {want}')
    if not ok:
        check(False, f'{s["file"]}: its payload is what +FILES says')
    kb = (sum(int(f[1]) for f in files) + 1023) // 1024
    if int(s['kb']) != kb:
        check(False, f'{s["file"]}: kb {s["kb"]} is its files\' {kb}')
    # its file list beside it: +FILES, "+LINKS", +LINKS
    side = t.extractfile('+FILES').read() + b'+LINKS\n' + t.extractfile('+LINKS').read()
    sf = p[:-len('.pkg')] + '.files'
    if not os.path.isfile(sf) or open(sf, 'rb').read() != side:
        check(False, f'{s["file"]}: the file list beside it is its +FILES and +LINKS')
    elif s.get('files-sha256') != hashlib.sha256(side).hexdigest() or s.get('files-kb') != str((len(side) + 1023) // 1024):
        check(False, f'{s["file"]}: INDEX\'s files-sha256: and files-kb: are its file list\'s')
    man = rd('+PKG')
    if not man.startswith(f'name: {s["name"]}\nversion: {s["version"]}\narch: {s["arch"]}\n'):
        check(False, f'{s["file"]}: +PKG names it as INDEX does')
    if s['name'] in ('tyrian-32', 'tyrian-64'):
        check(not any('/data/' in f[0] for f in files), 'tyrian holds no Tyrian 2.1 data')
        check('Tyrian 2.1' not in rd('+APPS'), 'tyrian has no menu line for Tyrian 2.1')
    if s['arch'] in ('ix32', 'all'):
        apps32 += [l for l in rd('+APPS').split('\n') if l]
        for l in rd('+LINKS').split('\n'):
            if l.startswith('/usr/games/bin/'):
                n, tg = l.split()
                bin32[n[len('/usr/games/bin/'):]] = tg
check(any(s['name'] == 'tyrian-32' for s in idx), 'tyrian-32 is there to check')
check(not fails, 'every package\'s SHA-256, layout, payload and kb, and its file list beside it')
bare = [s['name'] for s in idx if s.get('publish') == 'yes' and not all(s.get(k) for k in ('group', 'summary', 'description'))]
check(not bare, 'every published package has a group, a summary and a description' + (f': not {bare[:8]}' if bare else ''))

# 3b. the serial: INDEX's first line, signed with the rest
want = subprocess.run(['git', 'log', '-1', '--format=%cd', '--date=format-local:%Y%m%dT%H%M%SZ'], capture_output=True,
                      text=True, env=dict(os.environ, TZ='UTC')).stdout.strip()
if '--serial' in argv:
    want = opt('--serial')
for top in [OUT] + ([PUB] if PUB else []):
    first = open(os.path.join(top, 'INDEX')).readline()
    check(re.fullmatch(r'serial: \d{8}T\d{6}Z\n', first) and first == f'serial: {want}\n',
          f'{top}/INDEX begins with its serial, the last commit\'s time ({first.strip()}, want {want})')
    sigf, key = os.path.join(top, 'INDEX.sig'), opt('--sign')
    if key:
        sig = bytes.fromhex(open(sigf).read().split()[2])
        with tempfile.TemporaryDirectory() as t:
            open(os.path.join(t, 'sig'), 'wb').write(sig)
            subprocess.run(['openssl', 'pkey', '-in', key, '-pubout', '-out', os.path.join(t, 'pub.pem')], check=True)
            r = subprocess.run(['openssl', 'pkeyutl', '-verify', '-rawin', '-pubin', '-inkey', os.path.join(t, 'pub.pem'),
                                '-in', os.path.join(top, 'INDEX'), '-sigfile', os.path.join(t, 'sig')], capture_output=True)
        check(r.returncode == 0, f'{top}/INDEX.sig is the signature of that INDEX, serial and all')

# 4. the public set
pub = {(s['name'], s['arch']) for s in index(PUB)}
want = {(s['name'], s['arch']) for s in idx if s.get('publish') == 'yes'}
check(pub == want, f'the public set is the {len(want)} publish: yes packages')
check(not any(s['name'].startswith('sbk') for s in idx), 'there is no sbk package (omit: yes)')
bad = [s['name'] for s in idx if s['arch'] != 'all' and not s['name'].endswith('-' + s['arch'][2:])]
check(not bad, 'every program package is named NAME-32 or NAME-64' + (f': not {bad}' if bad else ''))
# what pkgs/ omits (omit: yes) is on the disk but in no package
omitted = []
for d in argv:
    if d.endswith('.txt') and os.path.isfile(d):
        t = open(d).read()
        if re.search(r'^omit: yes$', t, re.M):
            omitted.append(re.search(r'^from: \S+/(\S+)$', t, re.M).group(1))

# 5. against what the disk's own manifest and menu say
man = open(os.path.join(DISK32, 'c4ix.vfs.txt')).read()
disk_bin = {m.group(1): m.group(2) for m in re.finditer(r'^\s*(\S+): (?:ilink|symlink)\((/usr/games/[^)]+\.c4r)\)\s*$', man, re.M)
            if m.group(2).split('/')[3] not in omitted}
# (the names; a package's link goes to the file itself, the manifest's may
# go to another name of it: zork1 to frotz.c4r, not zork1.c4r)
check(set(bin32) == set(disk_bin), f'/usr/games/bin: the packages\' {len(bin32)} names are the manifest\'s {len(disk_bin)}'
      + ('' if set(bin32) == set(disk_bin) else f' (only packages: {sorted(set(bin32) - set(disk_bin))[:5]}, only disk: '
                                               f'{sorted(set(disk_bin) - set(bin32))[:5]})'))
omit_apps = set()
for g in omitted:
    for d in ('games', 'ports'):
        f = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', d, g, 'c4ix.vfs.txt')
        if os.path.isfile(f):
            omit_apps |= {l[len('#@app '):] for l in open(f).read().split('\n') if l.startswith('#@app ')}
disk_apps = [l for l in open(os.path.join(DISK32, 'c4ix-desktop.apps')).read().split('\n')
             if l and not l.startswith('Games/Tyrian|Tyrian 2.1|') and l not in omit_apps]
check(sorted(apps32) == sorted(disk_apps), f'the packages\' {len(apps32)} menu lines are the disk\'s desktop.apps'
      ' (less Tyrian 2.1)' + ('' if sorted(apps32) == sorted(disk_apps) else
      f': only packages {sorted(set(apps32) - set(disk_apps))[:3]}, only disk {sorted(set(disk_apps) - set(apps32))[:3]}'))

# 6. the system's packages (P1b) against the tree each disk gives C4IX
import importlib.util
sys.dont_write_bytecode = True   # no __pycache__ beside c4ixtree.py
spec = importlib.util.spec_from_file_location('c4ixtree', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'c4ixtree.py'))
c4ixtree = importlib.util.module_from_spec(spec)
spec.loader.exec_module(c4ixtree)
NEVER = re.compile(r'^(/home/|/root/|/tmp/|/proc/|/mnt/|/var/lib/pkg/|/etc/desktop\.apps$|/etc/shadow$|/usr/games/sbk/|/usr/games/bin/sbk$|/usr/games/tyrian/data/|/usr/games/sbk$|/usr/share/pkgs/)')
DISK64 = opt('--disk64')
for arch, disk in (('ix32', DISK32), ('ix64', DISK64)):
    if not disk or '--no-system' in argv:
        continue
    held = set()
    pfiles, plinks, pdeps, prov = {}, {}, {}, {}
    for st in idx:
        if st['arch'] not in (arch, 'all'):
            continue
        t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(open(os.path.join(OUT, st['file']), 'rb').read())))
        rd = lambda n: t.extractfile(n).read().decode()
        held |= {unesc(l.split()[0]) for l in rd('+FILES').split('\n') if l}
        held |= {unesc(l.split()[0]) for l in rd('+LINKS').split('\n') if l}
        pfiles[st['name']] = {unesc(l.split()[0]) for l in rd('+FILES').split('\n') if l}
        plinks[st['name']] = [tuple(unesc(x) for x in l.split()[:2]) for l in rd('+LINKS').split('\n') if l]
        pdeps[st['name']] = [d.split(':')[0] for d in st.get('depends', '').split()]
        for p in st.get('provides', '').split():
            prov.setdefault(p.split(':')[0], []).append(st['name'])
    # what a link names is in its package, or in one that package needs: pkg
    # cannot make it otherwise, and stops (/bin/adduser was base's, 2026-12-16,
    # and /bin/busybox not)
    # An arch: all package that needs one this arch has not got (zork at 64
    # bits: there is no frotz-64) is passed over: pkg refuses it before any link.
    badlink = []
    for n in plinks:
        has, todo, seen, unmet = set(), [n], set(), []
        while todo:
            d = todo.pop()
            if d in seen:
                continue
            seen.add(d); has |= pfiles[d]
            for x in pdeps[d]:
                if x == 'pkg-new-second':   # pkg.c's is_guard: for an older pkg to stop at
                    continue
                # by its name (at this arch), or what provides it
                # (lib32-needs-new-pkg: lib32-guard-32, mkpkg.py LIB32_GUARD)
                got = [y for y in (x, x + '-' + arch[2:]) if y in pfiles] or \
                      [y for y in prov.get(x, []) if y in pfiles]
                todo += got
                if not got:
                    unmet.append(x)
        if unmet and not n.endswith('-' + arch[2:]):
            continue
        badlink += [f'{n}: needs {x}, which no package is' for x in unmet]
        badlink += [f'{n}: {a} -> {b}' for a, b in plinks[n] if b not in has]
    check(not badlink, f'{arch}: what every link names is in its package or one it needs' + (f': not {badlink[:5]}' if badlink else ''))
    # ... and of the system's own packages, none in base: an older pkg can
    # upgrade them before it (mkpkg.py)
    sysn = [st['name'] for st in idx if st['arch'] == arch and st.get('group') == 'system' or st['name'] == 'base-' + arch[2:]]
    inb = [f'{n}: {a} -> {b}' for n in sysn if n != 'base-' + arch[2:] for a, b in plinks[n]
           if b in pfiles['base-' + arch[2:]] or b in {x for x, _ in plinks['base-' + arch[2:]]}]
    check(not inb, f'{arch}: no link of another system package is to a file of base\'s' + (f': not {inb[:5]}' if inb else ''))
    np_file = os.path.join(OUT, f'NOT-PACKAGED.{arch}')
    left = {unesc(l) for l in open(np_file).read().split('\n') if l} if os.path.exists(np_file) else set()
    tree = set(c4ixtree.tree(disk))
    # a directory in it (/usr/share/pkgs/, the disk's own repository) keeps
    # out everything under it
    dirs = tuple(x for x in left if x.endswith('/'))
    miss = sorted(p for p in tree - held - left if not p.startswith(dirs))
    check(not miss, f'{arch}: every one of the {len(tree)} paths the disk gives C4IX is in a package, or kept out'
          + (f': not {miss[:5]}' if miss else ''))
    badleft = sorted(x for x in left if not NEVER.match(x))
    check(not badleft, f'{arch}: what no package has ({len(left)}) is only the person\'s, sbk\'s, Tyrian 2.1\'s data, the disk\'s own repository, /etc/shadow and /etc/desktop.apps'
          + (f': not {badleft[:5]}' if badleft else ''))
    names = {st['name'] for st in idx}
    w = arch[2:]
    # the kernel: /boot's files, what asks for a restart, and base needing it
    kn = [st for st in idx if st['name'] == 'kernel-' + w]
    want_boot = {'/boot/' + (b.partition('=')[2] or os.path.basename(b)) for k, b in zip(argv, argv[1:]) if k == '--boot' + w}
    check(len(kn) == 1 and want_boot and pfiles['kernel-' + w] == want_boot and kn[0].get('restart') == 'kernel',
          f'{arch}: kernel-{w} holds {", ".join(sorted(want_boot))}' + ('' if kn else ': there is none'))
    check('kernel-' + w in pdeps.get('base-' + w, []), f'{arch}: base-{w} depends on it')
    calls = {st['name']: st.get('calls') for st in idx if st['arch'] == arch}
    check(calls.get('base-' + w, '').isdigit() and not calls.get('pkg-new-' + w) and not calls.get('kernel-' + w),
          f'{arch}: base-{w} says what system calls it knows ({calls.get("base-" + w)}); kernel-{w} and pkg-new-{w} go in on any kernel')
    want_sys = [f'{n}-{w}' for n in ('base', 'busybox', 'desktop', 'ssh', 'devel', 'src')]
    check(all(n in names for n in want_sys), f'{arch}: the system packages {", ".join(want_sys)}'
          + ('' if all(n in names for n in want_sys) else f': not {[n for n in want_sys if n not in names]}'))

    # needs-base: (tools/pkgabi.py): base and the kernel say none; mc's names
    # a version, which no pkg-new needs more than (an old pkg installs it)
    nb = {st['name']: st.get('needs-base') for st in idx if st['arch'] == arch}
    check(not nb.get('base-' + w) and not nb.get('kernel-' + w), f'{arch}: base-{w} and kernel-{w} need no base')
    if 'mc-' + w in nb:
        check(bool(nb['mc-' + w]), f'{arch}: mc-{w} says the base it needs ({nb["mc-" + w]})')

# the lint: each package's programs import from base only what the base its
# needs-base: names exports; that base is at hand where it is this build's,
# or one of the sets kept here (PKG_ABI_BASES, else ~/c4pkgs's: the
# repository's pool, and the copies of sets from before it)
import glob
bases = os.environ.get('PKG_ABI_BASES')
bases = bases.split() if bases is not None else sorted(glob.glob(os.path.expanduser('~/c4pkgs/repo/ix*/base-*.pkg'))
                                                      + glob.glob(os.path.expanduser('~/c4pkgs/2*Z-*/ix*/base-*.pkg')))
r = subprocess.run([sys.executable, '-I', os.path.join(os.path.dirname(__file__), 'pkgabi.py'), 'check', OUT] + bases,
                   capture_output=True, text=True)
print(r.stdout.strip())
check(r.returncode == 0, f'every package imports from base only what the base it names has ({len(bases)} older bases at hand)'
      + ('' if r.returncode == 0 else ': ' + r.stderr.strip()[-300:]))

print(f'test-pkgs-build: {"FAILED " + str(len(fails)) if fails else "OK"}')
sys.exit(1 if fails else 0)
