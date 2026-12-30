#!/usr/bin/env python3
# test-pkgsets.py -- make test-pkgsets: tools/pkgsets.py and
# tools/pkg-publish.sh on sets made up here (docs/c4ix-packages.md, "Old
# sets"; plan-pkghistory.md H1). A publish goes to a directory, as it goes
# to Lodestar's rrsync account:
#  - the first publish is refused without PKG_PUBLIC_NEW=1, then made;
#  - a second set: the first one's files stay, LIST has both newest first,
#    INDEX and INDEX.sig are the second's, the destination is the whole
#    repository (every file, nothing else), every signature good;
#  - the same set again changes nothing; an older one is kept, INDEX stays;
#  - a set naming a kept file with other bytes, and a set of a name kept with
#    another INDEX, are refused, and change nothing;
#  - KEEP=1: only the newest set and its files are left, there and here;
#  - copies of sets from before the layout taken in (import), then removed
#    (retire), which refuses one the repository has not whole;
#  - check finds a file changed, a signature wrong, a stray file;
#  - a package's file list beside it (NAME_VERSION_ARCH.files, its INDEX's
#    files-sha256:: plan-pkggui P2) goes and stays with it, is pruned with
#    it, and check finds it changed.
import hashlib, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
fails = []
def check(ok, what):
    print(('ok    ' if ok else 'FAIL  ') + what)
    if not ok:
        fails.append(what)

def run(*a, env=None):
    return subprocess.run(list(a), capture_output=True, text=True, env=dict(os.environ, **(env or {})))

def tree(top):
    got = {}
    for d, _, fs in os.walk(top):
        for f in fs:
            p = os.path.join(d, f)
            got[os.path.relpath(p, top)] = hashlib.sha256(open(p, 'rb').read()).hexdigest()
    return got

T = tempfile.mkdtemp(prefix='test-pkgsets.')
KEY, PUB = os.path.join(T, 'k.pem'), os.path.join(T, 'k.pub')
subprocess.run(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', KEY], check=True, capture_output=True)
der = subprocess.run(['openssl', 'pkey', '-in', KEY, '-pubout', '-outform', 'DER'], check=True, capture_output=True).stdout
KID = hashlib.sha256(der[-32:]).hexdigest()[:16]
open(PUB, 'w').write(f'# a test key\ned25519 {KID} {der[-32:].hex()}\n')

def sign(d):
    sig = subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', KEY, '-in', os.path.join(d, 'INDEX')],
                         check=True, capture_output=True).stdout
    open(os.path.join(d, 'INDEX.sig'), 'w').write(f'ed25519 {KID} {sig.hex()}\n')

def mkset(name, serial, pkgs, signed=True):
    """a built repository: PKGS (NAME, VERSION, ARCH, BYTES[, FILE LIST]), INDEX as mkpkg writes it"""
    d = os.path.join(T, 'build', name)
    shutil.rmtree(d, ignore_errors=True)
    st = []
    for n, v, a, data, *side in pkgs:
        f = f'{a}/{n}_{v}_{a}.pkg'
        os.makedirs(os.path.join(d, a), exist_ok=True)
        open(os.path.join(d, f), 'wb').write(data)
        st.append(f'name: {n}\nversion: {v}\narch: {a}\nsummary: {n}\nkb: 1\nfile: {f}\n'
                  f'sha256: {hashlib.sha256(data).hexdigest()}\n')
        if side:
            open(os.path.join(d, f[:-4] + '.files'), 'wb').write(side[0])
            st[-1] += f'files-kb: 1\nfiles-sha256: {hashlib.sha256(side[0]).hexdigest()}\n'
    open(os.path.join(d, 'INDEX'), 'w').write((f'serial: {serial}\n' if serial else '') + '\n'.join(st))
    if signed:
        sign(d)
    return d

PUBLIC, DEST = os.path.join(T, 'public'), os.path.join(T, 'lodestar') + '/'
os.makedirs(DEST)
def publish(src, commit, keep=0, new=False):
    env = {'PKG_KEY': PUB}
    if new:
        env['PKG_PUBLIC_NEW'] = '1'
    return run('bash', os.path.join(HERE, 'pkg-publish.sh'), PUBLIC, src, commit, DEST, str(keep), env=env)
def lines(p):
    return open(p).read().splitlines() if os.path.exists(p) else []
def pkgsets(*a):
    return run(sys.executable, '-I', os.path.join(HERE, 'pkgsets.py'), *a)

QLIST = b'/usr/games/quake/quake.c4r 5 ' + hashlib.sha256(b'quake').hexdigest().encode() + b'\n+LINKS\n'
S1, S2, S0 = '20261224T010000Z', '20261225T010000Z', '20261220T010000Z'
A = mkset('a', S1, [('base-32', '1-c4.10', 'ix32', b'base 10'), ('doom-32', '1-c4.5', 'ix32', b'doom 5'),
                    ('doom-shareware', '1-c4.5', 'all', b'wad')])
B = mkset('b', S2, [('base-32', '1-c4.12', 'ix32', b'base 12'), ('doom-32', '1-c4.5', 'ix32', b'doom 5'),
                    ('doom-shareware', '1-c4.5', 'all', b'wad'), ('quake-32', '1-c4.12', 'ix32', b'quake', QLIST)])

# 1. the first publish
r = publish(A, 'aaaa1111')
check(r.returncode != 0 and 'PKG_PUBLIC_NEW=1' in r.stdout and not os.listdir(DEST),
      'the first publish into an empty PUBLIC is refused without PKG_PUBLIC_NEW=1, nothing sent')
r = publish(A, 'aaaa1111', new=True)
check(r.returncode == 0, 'the first publish, PKG_PUBLIC_NEW=1' + ('' if r.returncode == 0 else ': ' + r.stdout + r.stderr))
check(open(DEST + 'INDEX').read() == open(os.path.join(A, 'INDEX')).read() and
      open(DEST + 'INDEX.sig').read() == open(os.path.join(A, 'INDEX.sig')).read(), 'its INDEX and INDEX.sig are served')
check(lines(DEST + 'sets/LIST') == [f'{S1} aaaa1111 1-c4.10 3'], f'sets/LIST: {lines(DEST + "sets/LIST")}')
check(os.path.exists(DEST + f'sets/{S1}-aaaa1111/INDEX.sig'), f'sets/{S1}-aaaa1111/ has its INDEX and signature')

# 2. a second set
r = publish(B, 'bbbb2222')
check(r.returncode == 0, 'the second publish' + ('' if r.returncode == 0 else ': ' + r.stdout + r.stderr))
check(lines(DEST + 'sets/LIST') == [f'{S2} bbbb2222 1-c4.12 4', f'{S1} aaaa1111 1-c4.10 3'],
      'sets/LIST has both, newest first')
check(open(DEST + 'INDEX').read() == open(os.path.join(B, 'INDEX')).read(), 'INDEX is the second set\'s')
check(os.path.exists(DEST + 'ix32/base-32_1-c4.10_ix32.pkg') and os.path.exists(DEST + 'ix32/base-32_1-c4.12_ix32.pkg'),
      'the first set\'s base stays beside the second\'s')
check(tree(DEST) == tree(PUBLIC), 'the destination is PUBLIC, file for file')
check(os.path.exists(DEST + 'ix32/quake-32_1-c4.12_ix32.files'), 'quake-32\'s file list beside its package')
r = pkgsets('check', DEST, '--key', PUB)
check(r.returncode == 0, 'check: every set whole, signatures good' + ('' if r.returncode == 0 else ': ' + r.stdout))

# 3. the same set again; an older one
before = tree(DEST)
r = publish(B, 'bbbb2222')
check(r.returncode == 0 and tree(DEST) == before, 'the same set again changes nothing')
C = mkset('c', S0, [('base-32', '1-c4.8', 'ix32', b'base 8')])
r = publish(C, 'cccc0000')
check(r.returncode == 0 and 'INDEX stays' in r.stdout and open(DEST + 'INDEX').read() == open(os.path.join(B, 'INDEX')).read(),
      'an older set is kept, INDEX stays the newest\'s')
check([l.split()[0] for l in lines(DEST + 'sets/LIST')] == [S2, S1, S0], 'LIST in time order, the older set last')

# 4. refused
before = tree(PUBLIC)
D = mkset('d', '20261226T010000Z', [('doom-32', '1-c4.5', 'ix32', b'doom 5, other bytes')])
r = publish(D, 'dddd3333')
check(r.returncode != 0 and 'other bytes' in r.stderr and tree(PUBLIC) == before,
      'a set naming a kept file with other bytes is refused, PUBLIC unchanged')
B2 = mkset('b2', S2, [('base-32', '1-c4.12', 'ix32', b'base 12')])
r = publish(B2, 'bbbb2222')
check(r.returncode != 0 and 'another INDEX' in r.stderr and tree(PUBLIC) == before,
      'a set of a name kept, with another INDEX, is refused')
U = mkset('u', None, [('vi-32', '1-c4.1', 'ix32', b'vi')])
r = pkgsets('add', PUBLIC, U, '--commit', 'eeee')
check(r.returncode != 0 and 'no serial' in r.stderr, 'an INDEX with no serial needs --stamp')

# 5. the prune
r = publish(B, 'bbbb2222', keep=1)
check(r.returncode == 0 and lines(DEST + 'sets/LIST') == [f'{S2} bbbb2222 1-c4.12 4'], 'KEEP=1: only the newest set listed')
want = {'INDEX', 'INDEX.sig', 'sets/LIST', f'sets/{S2}-bbbb2222/INDEX', f'sets/{S2}-bbbb2222/INDEX.sig',
        'ix32/base-32_1-c4.12_ix32.pkg', 'ix32/doom-32_1-c4.5_ix32.pkg', 'all/doom-shareware_1-c4.5_all.pkg',
        'ix32/quake-32_1-c4.12_ix32.pkg', 'ix32/quake-32_1-c4.12_ix32.files'}
check(set(tree(DEST)) == want, 'only its files are left there' + ('' if set(tree(DEST)) == want else f': {sorted(set(tree(DEST)) ^ want)}'))
check(tree(PUBLIC) == tree(DEST), '... and here')

# 6. sets from before the layout: taken in, then removed
LAN = os.path.join(T, 'lan')
old1 = os.path.join(T, 'c4pkgs', '20261216T201346Z-03bbc0c9')
old2 = os.path.join(T, 'c4pkgs', '20261219T130828Z-6a51891b')
for o, (v, data) in ((old1, ('1-c4.1674', b'base 1674')), (old2, ('1-c4.1901', b'base 1901'))):
    shutil.copytree(mkset(os.path.basename(o), None, [('base-32', v, 'ix32', data), ('doom-32', '1-c4.5', 'ix32', b'doom 5')]), o)
r = pkgsets('import', LAN, old1, old2)
check(r.returncode == 0 and lines(os.path.join(LAN, 'sets/LIST')) ==
      ['20261219T130828Z 6a51891b 1-c4.1901 2', '20261216T201346Z 03bbc0c9 1-c4.1674 2'],
      'import: the old copies are sets, named as their folders')
check(open(os.path.join(LAN, 'INDEX')).read() == open(os.path.join(old2, 'INDEX')).read(), '... INDEX the newest of them')
r = pkgsets('add', LAN, B, '--commit', 'bbbb2222')
check(r.returncode == 0 and len(lines(os.path.join(LAN, 'sets/LIST'))) == 3, 'a new set beside them')
stray = os.path.join(T, 'c4pkgs', '20261201T000000Z-0000aaaa')
shutil.copytree(mkset('stray', None, [('vi-32', '1-c4.1', 'ix32', b'vi')]), stray)
r = pkgsets('retire', LAN, old1, old2)
check(r.returncode == 0 and not os.path.exists(old1) and not os.path.exists(old2), 'retire: the copies the repository has go')
r = pkgsets('retire', LAN, stray)
check(r.returncode != 0 and os.path.exists(stray), 'retire: a copy the repository has not is kept')

# 7. check finds what is wrong
r = pkgsets('check', LAN, '--key', PUB)
check(r.returncode == 0, 'check: the LAN repository is whole' + ('' if r.returncode == 0 else ': ' + r.stdout))
p = os.path.join(LAN, 'ix32/quake-32_1-c4.12_ix32.pkg')
open(p, 'ab').write(b'!')
r = pkgsets('check', LAN)
check(r.returncode != 0 and 'quake-32' in r.stdout, 'check: a file changed')
open(p, 'wb').write(b'quake')
sp = os.path.join(LAN, 'sets', '20261219T130828Z-6a51891b', 'INDEX.sig')
good = open(sp).read()
open(sp, 'w').write(good.replace(good.split()[2][:8], '00000000'))
r = pkgsets('check', LAN, '--key', PUB)
check(r.returncode != 0 and 'not a good signature' in r.stdout, 'check: a signature wrong')
open(sp, 'w').write(good)
open(os.path.join(LAN, 'all', 'x_1_all.pkg'), 'w').write('x')
r = pkgsets('check', LAN)
check(r.returncode != 0 and 'no set names' in r.stdout, 'check: a file no set names')
os.remove(os.path.join(LAN, 'all', 'x_1_all.pkg'))
q = os.path.join(LAN, 'ix32/quake-32_1-c4.12_ix32.files')
open(q, 'ab').write(b'/x 1 0\n')
r = pkgsets('check', LAN)
check(r.returncode != 0 and 'quake-32_1-c4.12_ix32.files is not the file' in r.stdout, 'check: a file list changed')

shutil.rmtree(T) if not fails else print(f'(kept {T})')
print(f'test-pkgsets: {"FAILED " + str(len(fails)) if fails else "OK"}')
sys.exit(1 if fails else 0)
