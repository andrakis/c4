#!/usr/bin/env python3
# pkgcheck.py -- test-pkg.sh's helper (docs/c4ix-packages.md):
#   pkgcheck.py extra REPO OUT     crafted packages for what pkg must refuse:
#                                  OUT/conflict.pkg (a file frotz-32 owns),
#                                  OUT/damaged.pkg (advent-32, a payload byte
#                                  changed), OUT/bad/ (a repository whose INDEX
#                                  gives doom-shareware the wrong SHA-256),
#                                  OUT/newer/ (advent-32 a version on, with
#                                  NEWS.txt more, for upgrade)
#   pkgcheck.py bump REPO OUT NAME PATH TEXT   a repository OUT with NAME's
#                                  package, a version on, added to it, PATH holding
#                                  TEXT added to it (test-pkg-boot.sh)
#   pkgcheck.py kernel REPO OUT BITS N FROM TO   kernel-BITS from REPO, N versions on, with
#                                  FROM's bytes in its C4IX kernel made TO's (as many), added to
#                                  the repository OUT (test-pkg-kernel.sh)
#   pkgcheck.py system OUT         two versions of a small base-32, for
#                                  test-pkg-keep.sh: OUT/v1/, OUT/v2/ and
#                                  OUT/v2x/ (v2 without the guard, as before it)
#   pkgcheck.py basereq OUT BITS   small repositories for needs-base: (test-pkg.sh
#                                  runbase): OUT/old/ (base 1-c4.1), new/ (base and
#                                  nb 1-c4.5, nb needing base 1-c4.5), app/ (nb
#                                  alone), newer/ (base 1-c4.5, nb 1-c4.6); nb has
#                                  a file and a link whose names are 63 bytes long,
#                                  the most C4IX allows (LONG, LONGLINK below)
#   pkgcheck.py lib32req OUT      small repositories for an ix32 package's needs-base:
#                                  on the 64-bit system (test-pkg.sh runlib32): OUT/old/
#                                  (lib32-32 1-c4.1), new/ (lib32-32 and n32-32 1-c4.5,
#                                  n32 needing base 1-c4.5), app/ (n32-32 alone)
#   pkgcheck.py lib32guard OUT    small repositories for lib32-32's guard (test-pkg.sh
#                                  runguard): OUT/plain/ (lib32-32 1-c4.5 as before the
#                                  guard), guarded/ (lib32-32 depending on
#                                  lib32-needs-new-pkg, the empty lib32-guard-32 that
#                                  provides it and depends on lib32, and n32-32), arch/
#                                  (those, app-32 depending on tool, and tool-32 and
#                                  tool-64 providing it: an ix32 package's depends at ix32)
#   pkgcheck.py has IMG PKG        every file PKG's +FILES names is in the ext2
#                                  image IMG with those bytes; its links too;
#                                  its records in /usr/lib/pkg/records are its members
#   pkgcheck.py cuts IMG WRITES BITS OLDDIR NEWDIR   the power gone after any of the writes
#                                  (diskrec.c's file) an upgrade made to the disk IMG: /boot's
#                                  files each time a whole old or new one, and the menu's
#   pkgcheck.py gone IMG PKG       none of them is there, nor its records
#   pkgcheck.py cat IMG PATH       PATH's bytes in IMG, on stdout
import gzip, hashlib, io, os, re, shutil, struct, subprocess, sys, tarfile, tempfile

def members(pkg):
    t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(open(pkg, 'rb').read())))
    return t, {m.name: m for m in t.getmembers()}

def unesc(w):
    return re.sub(r'\\(\\|[0-7]{3})', lambda m: '\\' if m.group(1) == '\\' else chr(int(m.group(1), 8)), w)

def dump(img, path):
    with tempfile.NamedTemporaryFile(delete=False) as f:
        tmp = f.name
    os.unlink(tmp)
    subprocess.run(['debugfs', '-R', f'dump "{path}" {tmp}', img], capture_output=True)
    if not os.path.exists(tmp):
        return None
    b = open(tmp, 'rb').read()
    os.unlink(tmp)
    return b

def exists(img, path):
    r = subprocess.run(['debugfs', '-R', f'stat "{path}"', img], capture_output=True, text=True)
    return 'Inode:' in r.stdout

def mode(img, path):
    r = subprocess.run(['debugfs', '-R', f'stat "{path}"', img], capture_output=True, text=True)
    m = re.search(r'Mode:\s+([0-7]+)', r.stdout)
    return int(m.group(1), 8) if m else 0

def pack(out, mems):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=tarfile.USTAR_FORMAT) as t:
        for name, data in mems:
            ti = tarfile.TarInfo(name)
            ti.size = len(data)
            t.addfile(ti, io.BytesIO(data))
    open(out, 'wb').write(gzip.compress(raw.getvalue(), mtime=0))

def find(repo, name):
    for a in ('ix32', 'ix64', 'all'):
        d = os.path.join(repo, a)
        for f in sorted(os.listdir(d)) if os.path.isdir(d) else []:
            if f.startswith(name + '_') and f.endswith('.pkg'):     # not its file list (NAME_VERSION_ARCH.files)
                return os.path.join(d, f)
    sys.exit(f'pkgcheck: no {name} in {repo}')

cmd = sys.argv[1]
if cmd == 'extra':
    repo, out = sys.argv[2], sys.argv[3]
    os.makedirs(out, exist_ok=True)
    data = b'not frotz\n'
    pack(os.path.join(out, 'conflict.pkg'), [
        ('+PKG', b'name: conflict\nversion: 1\narch: all\nsize: 10\nsummary: claims frotz-32\'s program\n'),
        ('+FILES', f'/usr/games/frotz/frotz.c4r {len(data)} {hashlib.sha256(data).hexdigest()}\n'.encode()),
        ('+LINKS', b''), ('+APPS', b''), ('usr/games/frotz/frotz.c4r', data)])
    # a package for a machine this one is not (K3b): pkg install must refuse it
    data = b'#!/bin/sh\necho or1k\n'
    pack(os.path.join(out, 'otherarch.pkg'), [
        ('+PKG', b'name: otherarch-or1k\nversion: 1\narch: or1k\nsize: 1\nsummary: an OpenRISC package, refused here\n'),
        ('+FILES', f'/usr/bin/otherarch {len(data)} {hashlib.sha256(data).hexdigest()}\n'.encode()),
        ('+LINKS', b''), ('+APPS', b''), ('usr/bin/otherarch', data)])
    t, ms = members(find(repo, 'advent-32'))
    mems = []
    for m in t.getmembers():
        b = t.extractfile(m).read()
        if not m.name.startswith('+'):
            b = bytearray(b); b[len(b) // 2] ^= 0x55; b = bytes(b)
        mems.append((m.name, b))
    pack(os.path.join(out, 'damaged.pkg'), mems)
    bad = os.path.join(out, 'bad')
    shutil.rmtree(bad, ignore_errors=True)
    os.makedirs(os.path.join(bad, 'all'))
    src = find(repo, 'doom-shareware')
    shutil.copy(src, os.path.join(bad, 'all'))
    for st in open(os.path.join(repo, 'INDEX')).read().split('\n\n'):
        if st.startswith('name: doom-shareware\n'):
            st = re.sub(r'^sha256: .*$', 'sha256: ' + '0' * 64, st, flags=re.M)
            open(os.path.join(bad, 'INDEX'), 'w').write(st.rstrip('\n') + '\n')
    # newer/: advent-32 one commit on, with a file more (NEWS.txt), for upgrade
    newer = os.path.join(out, 'newer')
    shutil.rmtree(newer, ignore_errors=True)
    os.makedirs(os.path.join(newer, 'ix32'))
    t, ms = members(find(repo, 'advent-32'))
    man = t.extractfile(ms['+PKG']).read().decode()
    ver = re.search(r'^version: (\S+)$', man, re.M).group(1)
    nver = re.sub(r'(\d+)$', lambda m: str(int(m.group(1)) + 1), ver)
    news = b'Open Adventure: a newer package, for pkg upgrade\n'
    files = t.extractfile(ms['+FILES']).read().decode() + \
        f'/usr/games/advent/NEWS.txt {len(news)} {hashlib.sha256(news).hexdigest()}\n'
    size = sum(int(l.split()[1]) for l in files.split('\n') if l)
    man = re.sub(r'^version: .*$', 'version: ' + nver, man, flags=re.M)
    man = re.sub(r'^size: .*$', f'size: {size}', man, flags=re.M)
    mems = [('+PKG', man.encode()), ('+FILES', files.encode())]
    for m in t.getmembers():
        if m.name not in ('+PKG', '+FILES'):
            mems.append((m.name, t.extractfile(m).read()))
    mems.append(('usr/games/advent/NEWS.txt', news))
    fn = f'advent-32_{nver}_ix32.pkg'
    pack(os.path.join(newer, 'ix32', fn), mems)
    data = open(os.path.join(newer, 'ix32', fn), 'rb').read()
    open(os.path.join(newer, 'INDEX'), 'w').write(man + f'kb: {(size + 1023) // 1024}\nfile: ix32/{fn}\n'
                                                   f'sha256: {hashlib.sha256(data).hexdigest()}\n')
    print('pkgcheck: conflict.pkg, damaged.pkg, otherarch.pkg, bad/ and newer/ in', out)
elif cmd == 'bump':
    repo, out, name, path, text = sys.argv[2:7]
    src = find(repo, name)
    arch = os.path.basename(os.path.dirname(src))
    os.makedirs(os.path.join(out, arch), exist_ok=True)
    t, ms = members(src)
    get = lambda m: t.extractfile(ms[m]).read()
    text = text.encode() + b'\n'
    man = get('+PKG').decode()
    ver = re.search(r'^version: (\S+)$', man, re.M).group(1)
    nver = re.sub(r'(\d+)$', lambda m: str(int(m.group(1)) + 1), ver)
    files = get('+FILES').decode() + f'{path} {len(text)} {hashlib.sha256(text).hexdigest()}\n'
    size = sum(int(l.split()[1]) for l in files.split('\n') if l)
    man = re.sub(r'^size: .*$', f'size: {size}', re.sub(r'^version: .*$', 'version: ' + nver, man, flags=re.M), flags=re.M)
    # (every file 0644, as packages were until 2026-12-16: pkg sets the modes)
    mems = [('+PKG', man.encode()), ('+FILES', files.encode())] + \
        [(m.name, t.extractfile(m).read()) for m in t.getmembers() if m.name not in ('+PKG', '+FILES')] + [(path.lstrip('/'), text)]
    fn = f'{name}_{nver}_{arch}.pkg'
    pack(os.path.join(out, arch, fn), mems)
    same = ''.join(l for l in man.splitlines(True) if not l.startswith('version: ')).encode() + files.encode() + get('+LINKS') + get('+APPS')
    idx = os.path.join(out, 'INDEX')
    was = open(idx).read().rstrip('\n') + '\n\n' if os.path.exists(idx) else ''
    open(idx, 'w').write(was + man + f'kb: {(size + 1023) // 1024}\ncontent: {hashlib.sha256(same).hexdigest()}\nfile: {arch}/{fn}\n'
        f'sha256: {hashlib.sha256(open(os.path.join(out, arch, fn), "rb").read()).hexdigest()}\n')
    print(nver)
elif cmd == 'kernel':
    repo, out, bits, on = sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5])
    frm, to = (a.encode().decode('unicode_escape').encode() for a in sys.argv[6:8])
    arch, src = 'ix' + bits, find(repo, 'kernel-' + bits)
    os.makedirs(os.path.join(out, arch), exist_ok=True)
    t, ms = members(src)
    man = t.extractfile(ms['+PKG']).read().decode()
    nver = re.sub(r'(\d+)$', lambda m: str(int(m.group(1)) + on), re.search(r'^version: (\S+)$', man, re.M).group(1))
    man = re.sub(r'^version: .*$', 'version: ' + nver, man, flags=re.M)
    pay = {m.name: t.extractfile(m).read() for m in t.getmembers() if not m.name.startswith('+')}
    k = f'boot/c4ix{bits}.c4r'
    if len(frm) != len(to) or pay[k].count(frm) != 1:
        sys.exit(f'pkgcheck: {k}: {frm} is there {pay[k].count(frm)} times')
    pay[k] = pay[k].replace(frm, to)
    # (and another c4pc: bytes past its end, which GRUB does not load)
    for n in pay:
        if n.endswith('.elf'):
            pay[n] += b'\0' * 16 * on
    files = ''.join(f'/{n} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for n, b in sorted(pay.items()))
    fn = f'kernel-{bits}_{nver}_{arch}.pkg'
    pack(os.path.join(out, arch, fn), [('+PKG', man.encode()), ('+FILES', files.encode()), ('+LINKS', b''), ('+APPS', b'')] + sorted(pay.items()))
    same = ''.join(l for l in man.splitlines(True) if not l.startswith('version: ')) + files
    idx = os.path.join(out, 'INDEX')
    old = open(idx).read().rstrip('\n') + '\n\n' if os.path.exists(idx) else ''
    open(idx, 'w').write(old + man + f'kb: {(sum(map(len, pay.values())) + 1023) // 1024}\ncontent: {hashlib.sha256(same.encode()).hexdigest()}\n'
        f'file: {arch}/{fn}\nsha256: {hashlib.sha256(open(os.path.join(out, arch, fn), "rb").read()).hexdigest()}\n')
    print(nver)
elif cmd == 'system':
    out = sys.argv[2]
    root = b'root:x:0:0:root:/root:/bin/sh\n'
    v1 = {'/etc/passwd': root, '/etc/shadow': b'root:*:::::::\n', '/etc/issue': b'one\n', '/etc/motd': b'one\n',
          '/bin/tool': b'tool one\n', '/usr/share/t/gone.txt': b'one\n', '/usr/share/t/mine.txt': b'one\n'}
    v2 = {'/etc/passwd': root, '/etc/group': b'root:x:0:\n', '/etc/issue': b'two\n', '/etc/motd': b'two\n', '/bin/tool': b'tool two\n'}
    for d, ver, files, dep in (('v1', '1', v1, ''), ('v2', '2', v2, 'depends: pkg-new-second\n'), ('v2x', '2', v2, '')):
        os.makedirs(os.path.join(out, d, 'ix32'), exist_ok=True)
        size = sum(len(b) for b in files.values())
        man = f'name: base-32\nversion: {ver}\narch: ix32\nsummary: a small base\n{dep}provides: base\nsize: {size}\n'
        lst = ''.join(f'{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for p, b in files.items())
        fn = os.path.join(out, d, 'ix32', f'base-32_{ver}_ix32.pkg')
        pack(fn, [('+PKG', man.encode()), ('+FILES', lst.encode()), ('+LINKS', b''), ('+APPS', b'')] +
                 [(p.lstrip('/'), b) for p, b in files.items()])
        open(os.path.join(out, d, 'INDEX'), 'w').write(man + f'kb: 1\nfile: ix32/base-32_{ver}_ix32.pkg\n'
            f'sha256: {hashlib.sha256(open(fn, "rb").read()).hexdigest()}\n')
    print('pkgcheck: v1/, v2/ and v2x/ in', out)
elif cmd == 'basereq':
    # repositories for needs-base: (pkg.c, base_first), at BITS: a small
    # base-BITS at 1-c4.1 (old/) and at 1-c4.5, with nb-BITS 1-c4.5 needing
    # base 1-c4.5 (new/); nb alone (app/); and base 1-c4.5 with nb 1-c4.6
    # (newer/), for upgrade
    out, bits = sys.argv[2], sys.argv[3]
    arch = 'ix' + bits
    def make(d, name, ver, files, extra='', links=''):
        os.makedirs(os.path.join(out, d, arch), exist_ok=True)
        size = sum(len(b) for b in files.values())
        man = f'name: {name}-{bits}\nversion: {ver}\narch: {arch}\nsummary: {name} for the needs-base test\n{extra}size: {size}\n'
        lst = ''.join(f'{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for p, b in sorted(files.items()))
        fn = os.path.join(out, d, arch, f'{name}-{bits}_{ver}_{arch}.pkg')
        pack(fn, [('+PKG', man.encode()), ('+FILES', lst.encode()), ('+LINKS', links.encode()), ('+APPS', b'')] +
             [(p.lstrip('/'), b) for p, b in sorted(files.items())])
        same = ''.join(l for l in man.splitlines(True) if not l.startswith('version: ')) + lst + links
        idx = os.path.join(out, d, 'INDEX')
        was = open(idx).read().rstrip('\n') + '\n\n' if os.path.exists(idx) else ''
        open(idx, 'w').write(was + man + f'kb: 1\ncontent: {hashlib.sha256(same.encode()).hexdigest()}\n'
                             f'file: {arch}/{os.path.basename(fn)}\nsha256: {hashlib.sha256(open(fn, "rb").read()).hexdigest()}\n')
    for d in ('old', 'new', 'app', 'newer'):
        shutil.rmtree(os.path.join(out, d), ignore_errors=True)
    make('old', 'base', '1-c4.1', {'/usr/share/nbtest/base.txt': b'base one\n'}, 'provides: base\n')
    for d in ('new', 'newer'):
        make(d, 'base', '1-c4.5', {'/usr/share/nbtest/base.txt': b'base five\n'}, 'provides: base\n')
    # (a name 63 bytes long: PATH.pkgnew had no room beside it, 2026-12-26)
    long = '/usr/share/nbtest/' + ('a-file-name-as-long-as-c4ix-allows-' + 'x' * 64)[:59] + '.txt'
    link = '/usr/share/nbtest/' + ('a-link-name-as-long-as-c4ix-allows-' + 'y' * 64)[:59] + '.txt'
    assert len(os.path.basename(long)) == 63 == len(os.path.basename(link))
    nbl = f'{link} {long}\n'
    for d in ('new', 'app'):
        make(d, 'nb', '1-c4.5', {'/usr/share/nbtest/nb.txt': b'nb five\n', long: b'long five\n'}, 'needs-base: 1-c4.5\nprovides: nb\n', nbl)
    make('newer', 'nb', '1-c4.6', {'/usr/share/nbtest/nb.txt': b'nb six\n', long: b'long six\n'}, 'needs-base: 1-c4.5\nprovides: nb\n', nbl)
    print('pkgcheck: old/, new/, app/ and newer/ in', out)
elif cmd == 'lib32req':
    # repositories for an ix32 package's needs-base: on the 64-bit system
    # (pkg.c, lib32_for): lib32-32 1-c4.1 (old/) and 1-c4.5 with n32-32
    # 1-c4.5 needing base 1-c4.5 (new/); n32-32 alone (app/)
    out = sys.argv[2]
    arch = 'ix32'
    def make(d, name, ver, files, extra=''):
        os.makedirs(os.path.join(out, d, arch), exist_ok=True)
        size = sum(len(b) for b in files.values())
        man = f'name: {name}-32\nversion: {ver}\narch: {arch}\nsummary: {name} for the lib32 test\n{extra}size: {size}\n'
        lst = ''.join(f'{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for p, b in sorted(files.items()))
        fn = os.path.join(out, d, arch, f'{name}-32_{ver}_{arch}.pkg')
        pack(fn, [('+PKG', man.encode()), ('+FILES', lst.encode()), ('+LINKS', b''), ('+APPS', b'')] +
             [(p.lstrip('/'), b) for p, b in sorted(files.items())])
        same = ''.join(l for l in man.splitlines(True) if not l.startswith('version: ')) + lst
        idx = os.path.join(out, d, 'INDEX')
        was = open(idx).read().rstrip('\n') + '\n\n' if os.path.exists(idx) else ''
        open(idx, 'w').write(was + man + f'kb: 1\ncontent: {hashlib.sha256(same.encode()).hexdigest()}\n'
                             f'file: {arch}/{os.path.basename(fn)}\nsha256: {hashlib.sha256(open(fn, "rb").read()).hexdigest()}\n')
    for d in ('old', 'new', 'app'):
        shutil.rmtree(os.path.join(out, d), ignore_errors=True)
    make('old', 'lib32', '1-c4.1', {'/lib/l32test.txt': b'lib32 one\n'}, 'provides: lib32\n')
    make('new', 'lib32', '1-c4.5', {'/lib/l32test.txt': b'lib32 five\n'}, 'provides: lib32\n')
    for d in ('new', 'app'):
        make(d, 'n32', '1-c4.5', {'/usr/share/l32test/n32.txt': b'n32 five\n'}, 'needs-base: 1-c4.5\nprovides: n32\n')
    print('pkgcheck: old/, new/ and app/ in', out)
elif cmd == 'lib32guard':
    # repositories for lib32-32's guard (mkpkg.py LIB32_GUARD): a pkg from
    # before compat32 C6 puts lib32-32's files at /lib; guarded, it finds
    # neither lib32-needs-new-pkg nor lib32 at ix64 and refuses
    out = sys.argv[2]
    def make(d, name, arch, ver, files, extra=''):
        os.makedirs(os.path.join(out, d, arch), exist_ok=True)
        size = sum(len(b) for b in files.values())
        man = f'name: {name}\nversion: {ver}\narch: {arch}\nsummary: {name} for the lib32 guard test\n{extra}size: {size}\n'
        lst = ''.join(f'{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for p, b in sorted(files.items()))
        fn = os.path.join(out, d, arch, f'{name}_{ver}_{arch}.pkg')
        pack(fn, [('+PKG', man.encode()), ('+FILES', lst.encode()), ('+LINKS', b''), ('+APPS', b'')] +
             [(p.lstrip('/'), b) for p, b in sorted(files.items())])
        same = ''.join(l for l in man.splitlines(True) if not l.startswith('version: ')) + lst
        idx = os.path.join(out, d, 'INDEX')
        was = open(idx).read().rstrip('\n') + '\n\n' if os.path.exists(idx) else ''
        open(idx, 'w').write(was + man + f'kb: {(size + 1023) // 1024}\ncontent: {hashlib.sha256(same.encode()).hexdigest()}\n'
                             f'file: {arch}/{os.path.basename(fn)}\nsha256: {hashlib.sha256(open(fn, "rb").read()).hexdigest()}\n')
    for d in ('plain', 'guarded', 'arch'):
        shutil.rmtree(os.path.join(out, d), ignore_errors=True)
    lib = {'/lib/l32test.txt': b'lib32 five\n'}
    make('plain', 'lib32-32', 'ix32', '1-c4.5', lib, 'provides: lib32\n')
    make('guarded', 'lib32-32', 'ix32', '1-c4.5', lib, 'depends: lib32-needs-new-pkg\nprovides: lib32\n')
    make('guarded', 'lib32-guard-32', 'ix32', '1-c4.5', {}, 'depends: lib32\nprovides: lib32-needs-new-pkg lib32-guard\n')
    make('guarded', 'n32-32', 'ix32', '1-c4.5', {'/usr/share/l32test/n32.txt': b'n32 five\n'}, 'provides: n32\n')
    # an ix32 package whose depends a 32-bit and a 64-bit package both provide:
    # lib32-32 comes in first (lib32_for), and tool must still be found at ix32
    make('arch', 'lib32-32', 'ix32', '1-c4.5', lib, 'depends: lib32-needs-new-pkg\nprovides: lib32\n')
    make('arch', 'lib32-guard-32', 'ix32', '1-c4.5', {}, 'depends: lib32\nprovides: lib32-needs-new-pkg lib32-guard\n')
    make('arch', 'tool-32', 'ix32', '1-c4.5', {'/usr/share/l32test/tool.txt': b'tool 32\n'}, 'provides: tool\n')
    make('arch', 'tool-64', 'ix64', '1-c4.5', {'/usr/share/l32test/tool.txt': b'tool 64\n'}, 'provides: tool\n')
    make('arch', 'app-32', 'ix32', '1-c4.5', {'/usr/share/l32test/app.txt': b'app 32\n'}, 'depends: tool\nprovides: app\n')
    print('pkgcheck: plain/, guarded/ and arch/ in', out)
elif cmd in ('has', 'gone'):
    img, pkg = sys.argv[2], sys.argv[3]
    t, ms = members(pkg)
    name = re.search(r'^name: (\S+)$', t.extractfile(ms['+PKG']).read().decode(), re.M).group(1)
    files = [l.split() for l in t.extractfile(ms['+FILES']).read().decode().split('\n') if l]
    links = [l.split() for l in t.extractfile(ms['+LINKS']).read().decode().split('\n') if l]
    bad = 0
    for path, size, sha in files:
        p = unesc(path)
        b = dump(img, p) if cmd == 'has' else None
        if b is not None and b[:3] == b'C4R' and mode(img, p) & 0o111 != 0o111:
            print(f'  {name}: {p} is a program and {mode(img, p):04o}'); bad += 1
        if cmd == 'has' and (b is None or hashlib.sha256(b).hexdigest() != sha):
            print(f'  {name}: {p} is not there with its bytes'); bad += 1
        if cmd == 'gone' and exists(img, p):
            print(f'  {name}: {p} is still there'); bad += 1
    for new, old in links:
        if (cmd == 'has') != exists(img, unesc(new)):
            print(f'  {name}: link {unesc(new)} {"missing" if cmd == "has" else "still there"}'); bad += 1
    for ext, mem in (('files', '+FILES'), ('links', '+LINKS'), ('apps', '+APPS'), ('pkg', '+PKG')):
        rec = dump(img, f'/usr/lib/pkg/records/{name}.{ext}')
        if cmd == 'has' and rec != t.extractfile(ms[mem]).read():
            print(f'  {name}: /usr/lib/pkg/records/{name}.{ext} is not its {mem}'); bad += 1
        if cmd == 'gone' and rec is not None:
            print(f'  {name}: /usr/lib/pkg/records/{name}.{ext} is still there'); bad += 1
    print(f'pkgcheck: {name}: {len(files)} files, {len(links)} links: {"OK" if not bad else str(bad) + " wrong"}')
    sys.exit(1 if bad else 0)
elif cmd == 'cuts':
    img, rec, bits, old, new = sys.argv[2:7]
    names = [f for f in os.listdir(new) if f != 'grub.cfg']
    # a file the new kernel package has as it was (the display's faces,
    # c4fonts.tar): still whole after every write, but no sign of old or new
    same = {f for f in names if os.path.exists(os.path.join(old, f)) and
            open(os.path.join(old, f), 'rb').read() == open(os.path.join(new, f), 'rb').read()}
    if len(same) == len(names):
        sys.exit(f'pkgcheck: cuts: every file is the same before and after: nothing to see')
    want = {f: {open(os.path.join(d, f), 'rb').read() for d in (old, new) if os.path.exists(os.path.join(d, f))} for f in names + ['grub.cfg']}
    off = struct.unpack('<I', open(img, 'rb').read(512)[454:458])[0] * 512
    work = img + '.cut'
    subprocess.run(['cp', '--sparse=always', img, work], check=True)
    n = looked = bad = 0
    states = set()
    with open(rec, 'rb') as r, open(work, 'r+b') as w:
        while True:
            h = r.read(12)
            if len(h) < 12:
                break
            at, ln = struct.unpack('<QI', h)
            b = r.read(ln)
            if not ln:              # a flush
                continue
            w.seek(at); w.write(b); w.flush()
            n += 1
            # (a write of a file's own blocks, 64 KB and more, names nothing:
            # what matters of it is there at the next one)
            if ln >= 65536:
                continue
            looked += 1
            st = []
            for f in names + ['grub.cfg']:
                p = '/boot/grub/grub.cfg' if f == 'grub.cfg' else '/boot/' + f
                r2 = subprocess.run(['debugfs', '-R', f'stat "{p}"', f'{work}?offset={off}'], capture_output=True, text=True).stdout
                # (read again each time: its blocks could be another's by now)
                got = dump(f'{work}?offset={off}', p)
                free = 'Links: 0' in r2 or 'dtime' in r2
                if got not in want[f] or free:
                    bad += 1
                    print(f'  after write {n} (at {at}, {ln} bytes): {p}: ' + ('not there' if got is None else 'a freed file' if free else f'{len(got)} bytes, neither the old nor the new'))
                elif f not in same:
                    st.append('new' if got == open(os.path.join(new, f), 'rb').read() else 'old')
            states.add(' '.join(st))
    os.unlink(work)
    if not any(s and 'new' not in s for s in states) or not any(s and 'old' not in s for s in states):
        bad += 1; print(f'  the writes do not go from the old /boot to the new: {sorted(states)}')
    print(f'pkgcheck: cuts: {n} writes, {looked} looked at, {len(states)} states of /boot: {"OK" if not bad else str(bad) + " wrong"}')
    sys.exit(1 if bad else 0)
elif cmd == 'cat':
    b = dump(sys.argv[2], sys.argv[3])
    sys.stdout.buffer.write(b if b is not None else b'')
    sys.exit(0 if b is not None else 1)
