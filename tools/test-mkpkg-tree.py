#!/usr/bin/env python3
# test-mkpkg-tree.py -- make test-mkpkg-tree: mkpkg's packages from a staged
# tree (pkgs/README.md's tree:, plan-buildtools.md B4), on a made-up port in
# a scratch c4 tree, with no disk and no build:
#  - a program, its second name (a hard link) and a symbolic link to it:
#    one file, two +LINKS lines, the program 0755 and the rest 0644;
#  - an arch all stanza takes the data; skip: drops a file;
#  - the version is UPSTREAM-c4.N.M (N the port's commits, M the tree's);
#  - an arch with no tree is left out, saying so; two runs, the same bytes;
#  - refused: a file no stanza takes, a program in an arch all package,
#    a pattern that names nothing, a path no package may hold.
import gzip, io, os, shutil, subprocess, sys, tarfile, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
fails = []
def check(ok, what):
    print(('  ok    ' if ok else '  FAIL  ') + what)
    if not ok:
        fails.append(what)

def git(d, *a):
    subprocess.run(['git', '-C', d, '-c', 'user.name=t', '-c', 'user.email=t@t', '-c', 'commit.gpgsign=false'] + list(a),
                   check=True, capture_output=True,
                   env=dict(os.environ, GIT_AUTHOR_DATE='2026-12-28T00:00:00Z', GIT_COMMITTER_DATE='2026-12-28T00:00:00Z'))

def put(p, data, mode=0o644):
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'wb') as f:
        f.write(data)
    os.chmod(p, mode)

DESC = '''from: ports/fake
tree: .c4pc/built/fake
skip: usr/share/info/dir
package: fake
arch: ix32 ix64
files: usr/bin/*
version: 1.2
group: tools
summary: a made-up port
description: A program, its second names, and its data.
licence: GPL-3.0-or-later
publish: no

package: fake-data
arch: all
files: usr/share/*
summary: the made-up port's data
'''

def mkroot(t):
    r = os.path.join(t, 'root')
    for f in ('src/c4ix/c4ix.h', 'src/c4pc/version.h', 'pkgs/base-symbols.list'):
        put(os.path.join(r, f), open(os.path.join(ROOT, f), 'rb').read())
    git(t, 'init', '-q', r)
    git(r, 'add', '.')
    git(r, 'commit', '-q', '-m', 'one')
    fk = os.path.join(r, 'ports', 'fake')
    put(os.path.join(fk, 'README'), b'fake\n')
    git(t, 'init', '-q', fk)
    git(fk, 'add', '.')
    git(fk, 'commit', '-q', '-m', 'one')
    put(os.path.join(fk, 'NEWS'), b'two\n')
    git(fk, 'add', '.')
    git(fk, 'commit', '-q', '-m', 'two')
    st = os.path.join(r, '.c4pc', 'built', 'fake', 'ix32')
    put(os.path.join(st, 'usr/bin/fake'), b'C4R\x01' + bytes(60), 0o755)
    os.link(os.path.join(st, 'usr/bin/fake'), os.path.join(st, 'usr/bin/fake2'))
    os.symlink('fake', os.path.join(st, 'usr/bin/fakelink'))
    put(os.path.join(st, 'usr/share/fake/data.txt'), b'some data\n')
    put(os.path.join(st, 'usr/share/man/man1/fake.1'), b'.TH FAKE 1\n')
    put(os.path.join(st, 'usr/share/info/dir'), b'the info index\n')
    os.makedirs(os.path.join(t, 'disk32'))
    os.makedirs(os.path.join(t, 'disk64'))
    return r, st

def mkpkg(t, r, out, desc_text):
    d = os.path.join(r, 'pkgs', 'fake.txt')
    put(d, desc_text.encode())
    return subprocess.run([sys.executable, '-I', os.path.join(HERE, 'mkpkg.py'), '--root', r,
                           '--disk32', os.path.join(t, 'disk32'), '--disk64', os.path.join(t, 'disk64'),
                           '--out', out, '--no-system', d], capture_output=True, text=True)

def members(path):
    with tarfile.open(fileobj=io.BytesIO(gzip.decompress(open(path, 'rb').read()))) as tf:
        return {m.name: (m.mode, tf.extractfile(m).read() if m.isfile() else None) for m in tf.getmembers()}

def tree_bytes(top):
    got = {}
    for d, _, fs in os.walk(top):
        for f in fs:
            got[os.path.relpath(os.path.join(d, f), top)] = open(os.path.join(d, f), 'rb').read()
    return got

t = tempfile.mkdtemp(prefix='mkpkg-tree-')
try:
    r, st = mkroot(t)
    out1, out2 = os.path.join(t, 'out1'), os.path.join(t, 'out2')
    p = mkpkg(t, r, out1, DESC)
    check(p.returncode == 0, 'mkpkg makes packages from a staged tree' + ('' if p.returncode == 0 else ': ' + p.stderr.strip()[-300:]))
    check('no staged tree .c4pc/built/fake/ix64' in p.stdout and 'left out at ix64' in p.stdout,
          'an arch with no staged tree is left out, saying so')
    ix32 = sorted(os.listdir(os.path.join(out1, 'ix32'))) if os.path.isdir(os.path.join(out1, 'ix32')) else []
    alls = sorted(os.listdir(os.path.join(out1, 'all'))) if os.path.isdir(os.path.join(out1, 'all')) else []
    check(ix32 == ['fake-32_1.2-c4.2.1_ix32.pkg'], f'the program package, its version upstream-c4.N.M: {ix32}')
    check(alls == ['fake-data_1.2-c4.2_all.pkg'], f'the arch all package: {alls}')
    check(not os.path.isdir(os.path.join(out1, 'ix64')), 'nothing at ix64')
    if ix32 and alls:
        m = members(os.path.join(out1, 'ix32', ix32[0]))
        files = m['+FILES'][1].decode().split('\n')
        check([l.split()[0] for l in files if l] == ['/usr/bin/fake'], f'+FILES: the program once ({len([l for l in files if l])} lines)')
        check(m['+LINKS'][1].decode() == '/usr/bin/fake2 /usr/bin/fake\n/usr/bin/fakelink /usr/bin/fake\n',
              'a hard link and a symbolic link are +LINKS lines to the program')
        check(m.get('usr/bin/fake', (0,))[0] == 0o755, 'the program is 0755')
        pk = m['+PKG'][1].decode()
        check('name: fake-32\n' in pk and 'provides: fake\n' in pk and 'publish' not in pk.split('\n')[0],
              '+PKG: fake-32, providing fake')
        d = members(os.path.join(out1, 'all', alls[0]))
        names = sorted(n for n in d if not n.startswith('+'))
        check(names == ['usr/share/fake/data.txt', 'usr/share/man/man1/fake.1'], f'the data, without the skipped info/dir: {names}')
        check(all(d[n][0] == 0o644 for n in names), 'the data is 0644')
    p2 = mkpkg(t, r, out2, DESC)
    check(p2.returncode == 0 and tree_bytes(out1) == tree_bytes(out2), 'two runs, the same bytes')
    # what is refused
    def refused(text, what, why):
        q = mkpkg(t, r, os.path.join(t, 'outx'), text)
        check(q.returncode != 0 and why in q.stderr, f'refused: {what}' + ('' if q.returncode != 0 else ' (it was not)'))
    put(os.path.join(st, 'usr/lib/fake/extra'), b'nobody takes this\n')
    refused(DESC, 'a file no stanza takes', 'no package takes')
    os.remove(os.path.join(st, 'usr/lib/fake/extra'))
    refused(DESC.replace('files: usr/share/*', 'files: usr/share/* usr/bin/fake'), 'a pattern that names nothing left',
            'names nothing')
    refused(DESC.replace('files: usr/bin/*\n', 'files: usr/bin/fakelink\n').replace('files: usr/share/*', 'files: *'),
            'a program in an arch all package', 'holds programs')
    put(os.path.join(st, 'etc/shadow'), b'root:x\n')
    refused(DESC.replace('files: usr/share/*', 'files: usr/share/* etc/*'), 'a path no package may hold', 'no package may hold')
finally:
    shutil.rmtree(t)
print(f'test-mkpkg-tree: {"all passed" if not fails else str(len(fails)) + " failed"}')
sys.exit(1 if fails else 0)
