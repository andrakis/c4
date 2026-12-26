#!/usr/bin/env python3
# longnames-fix.py -- test-c4ix-longnames.sh's archives (plan-longnames M5),
# made here as GNU tar and Python's tarfile make them for anyone: into DIR,
#   g.tgz    GNU format ('L' and 'K' entries before the long ones)
#   p.tgz    POSIX format (pax 'x' headers: path=, linkpath=)
#   lnt-gnu_1_all.pkg, lnt-pax_1_all.pkg   packages of the two formats,
#            each a file 351 bytes deep and one of a 240-byte name (pkg
#            writes NAME.pkgnew first: 255 bytes would not fit it)
# Each archive: D/F (D 150 bytes, F 200), N (255 bytes), and a link L whose
# target is 200 bytes. Their bytes say which: "deep", "n255".
import gzip, hashlib, io, os, sys, tarfile
out = sys.argv[1]
D, F, N, L, T, B = 'w' * 150, 'z' * 200, 'A' * 255, 'K' * 20, 'T' * 200, 'B' * 240

def member(t, name, data=None, link=None, mode=0o644):
    ti = tarfile.TarInfo(name)
    ti.mtime = 1798000000
    ti.uname = ti.gname = 'root'
    if link is not None:
        ti.type = tarfile.SYMTYPE; ti.linkname = link; ti.mode = 0o777
        t.addfile(ti)
    elif data is None:
        ti.type = tarfile.DIRTYPE; ti.mode = 0o755
        t.addfile(ti)
    else:
        ti.size = len(data); ti.mode = mode
        t.addfile(ti, io.BytesIO(data))

def tgz(path, fmt, members):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w', format=fmt) as t:
        for m in members: member(t, *m[0:1], **m[1])
    with open(path, 'wb') as f:
        f.write(gzip.compress(raw.getvalue(), mtime=0))

tree = [(D, {}), (D + '/' + F, {'data': b'deep\n'}), (N, {'data': b'n255\n'}), (L, {'link': T})]
tgz(os.path.join(out, 'g.tgz'), tarfile.GNU_FORMAT, tree)
tgz(os.path.join(out, 'p.tgz'), tarfile.PAX_FORMAT, tree)

# a package: +PKG, +FILES (/PATH SIZE SHA256), +LINKS, +APPS, then its files
for name, fmt, top in (('lnt-gnu', tarfile.GNU_FORMAT, 'opt/lng'), ('lnt-pax', tarfile.PAX_FORMAT, 'opt/lnp')):
    files = [(top + '/' + D + '/' + F, b'pkgdeep\n'), (top + '/' + B, b'pkg240\n')]
    pkg = ('name: %s\nversion: 1\narch: all\nsummary: long names (test-c4ix-longnames)\nsize: 1\nlicence: none\n' % name).encode()
    fl = ''.join('/%s %d %s\n' % (p, len(b), hashlib.sha256(b).hexdigest()) for p, b in files).encode()
    ms = [('+PKG', {'data': pkg}), ('+FILES', {'data': fl}), ('+LINKS', {'data': b''}), ('+APPS', {'data': b''})]
    ms += [(p, {'data': b}) for p, b in files]
    tgz(os.path.join(out, name + '_1_all.pkg'), fmt, ms)
print('longnames-fix: 4 archives in', out)
