#!/usr/bin/env python3
# pkgsets.py -- a package repository that keeps every set it was given
# (docs/c4ix-packages.md, "Old sets"; plan-pkghistory.md, H1). The layout,
# the same for the LAN (~/c4pkgs/repo) and the public one (~/c4pkgs/public,
# sent to pkgs.jaithe.dev by tools/pkg-publish.sh):
#
#   INDEX, INDEX.sig            the newest set, as pkg has always read it
#   ix32/ ix64/ all/            every package file of every set kept, and
#                               each one's file list (NAME_VERSION_ARCH.files)
#   sets/LIST                   a line a set, newest first:
#                               STAMP COMMIT BASE-VERSION PACKAGES
#   sets/STAMP-COMMIT/INDEX     that set's INDEX as it was made, and its
#   sets/STAMP-COMMIT/INDEX.sig signature
#
# A package file's name holds its version, so the sets share the pool. Two
# sets naming one file with different bytes are refused: the pool would
# hold one of them only, and the other set's INDEX would lie.
#
#   pkgsets.py add REPO SRC --commit C [--stamp S] [--keep N]
#       SRC (a built repository: .c4pc/pkgs or .c4pc/pkgs-public) as the set
#       STAMP-COMMIT, STAMP its INDEX's serial (or --stamp, for an INDEX made
#       before serials). In this order, so that a reader never sees an INDEX
#       whose files are not there: the package files, then sets/STAMP-COMMIT,
#       then INDEX.sig and INDEX (the newest set's, by STAMP), then LIST, then
#       the prune. The same set again changes nothing.
#   pkgsets.py import REPO DIR...
#       DIR (a copy of a set from before this layout, ~/c4pkgs/STAMP-COMMIT)
#       added as the set its name says
#   pkgsets.py retire REPO DIR...
#       DIR removed, once REPO has its set whole: its INDEX, every file
#   pkgsets.py prune REPO --keep N
#       the N newest sets kept (0: all), then every package file no kept
#       INDEX names removed
#   pkgsets.py check REPO [--key PUB]
#       every set's files there with their SHA-256s, its signature good (PUB:
#       a key as /etc/pkg/keys has it), INDEX the newest set's, LIST right,
#       no file that no set names
#   pkgsets.py list REPO
import argparse, hashlib, os, re, shutil, subprocess, sys, tempfile

STAMP = re.compile(r'\d{8}T\d{6}Z')
SET = re.compile(r'(\d{8}T\d{6}Z)-([0-9a-zA-Z._]+)')
POOLS = ('ix32', 'ix64', 'all')

def die(msg):
    print(f'pkgsets: {msg}', file=sys.stderr)
    sys.exit(1)

def sha256(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()

def stanzas(text):
    out = []
    for block in text.split('\n\n'):
        d = {}
        for l in block.split('\n'):
            if l and l[0] != ' ' and ': ' in l:
                k, _, v = l.partition(': ')
                d.setdefault(k, v)
        if 'name' in d:
            out.append(d)
    return out

def serial_of(text):
    m = re.match(r'serial: (\S+)\n', text)
    return m.group(1) if m else None

def put(path, data):
    tmp = path + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)

def read(path):
    with open(path, 'rb') as f:
        return f.read()

def sets_of(repo):
    d = os.path.join(repo, 'sets')
    got = [n for n in os.listdir(d) if SET.fullmatch(n) and os.path.isfile(os.path.join(d, n, 'INDEX'))] \
        if os.path.isdir(d) else []
    return sorted(got, reverse=True)           # newest first: STAMP sorts as time

def files_of(index_text):
    """every file a set's INDEX names, with its SHA-256: each package, and
    its file list beside it (NAME_VERSION_ARCH.files: files-sha256:, plan-pkggui P2)"""
    got = {}
    for s in stanzas(index_text):
        if 'file' in s and 'sha256' in s:
            got[s['file']] = s['sha256']
            if 'files-sha256' in s and s['file'].endswith('.pkg'):
                got[s['file'][:-len('.pkg')] + '.files'] = s['files-sha256']
    return got

def list_line(repo, name):
    stamp, commit = SET.fullmatch(name).groups()
    sts = stanzas(read(os.path.join(repo, 'sets', name, 'INDEX')).decode())
    base = next((s.get('version', '-') for w in ('base-32', 'base-64') for s in sts if s['name'] == w), '-')
    return f'{stamp} {commit} {base} {len(sts)}\n'

def write_top(repo):
    """INDEX and INDEX.sig: the newest set's (the signature first: a reader
    between the two sees a signature that fails, never a wrong INDEX passing);
    then LIST"""
    names = sets_of(repo)
    if not names:
        return None
    new = os.path.join(repo, 'sets', names[0])
    top_i, top_s = os.path.join(repo, 'INDEX'), os.path.join(repo, 'INDEX.sig')
    idx = read(os.path.join(new, 'INDEX'))
    sig = read(os.path.join(new, 'INDEX.sig')) if os.path.exists(os.path.join(new, 'INDEX.sig')) else None
    if not (os.path.exists(top_i) and read(top_i) == idx and
            (read(top_s) if os.path.exists(top_s) else None) == sig):
        if sig is None:
            if os.path.exists(top_s):
                os.remove(top_s)
        else:
            put(top_s, sig)
        put(top_i, idx)
    put(os.path.join(repo, 'sets', 'LIST'), ''.join(list_line(repo, n) for n in names).encode())
    return names[0]

def add(repo, src, commit, stamp=None, quiet=False, link=False):
    try:
        text = read(os.path.join(src, 'INDEX')).decode()
    except OSError:
        die(f'{src}: no INDEX')
    ser = serial_of(text)
    if ser and stamp and ser != stamp:
        die(f'{src}: its INDEX says serial {ser}, not {stamp}')
    stamp = ser or stamp
    if not stamp or not STAMP.fullmatch(stamp):
        die(f'{src}: its INDEX has no serial: give --stamp YYYYMMDDTHHMMSSZ')
    if not re.fullmatch(r'[0-9a-zA-Z._]+', commit or ''):
        die(f'--commit {commit!r}: a commit (git rev-parse --short=8 HEAD)')
    name = f'{stamp}-{commit}'
    files = files_of(text)
    sigsrc = os.path.join(src, 'INDEX.sig')
    sig = read(sigsrc) if os.path.exists(sigsrc) else None
    sdir = os.path.join(repo, 'sets', name)
    if os.path.isdir(sdir):
        old_sig = os.path.join(sdir, 'INDEX.sig')
        if read(os.path.join(sdir, 'INDEX')) != text.encode() or (read(old_sig) if os.path.exists(old_sig) else None) != sig:
            die(f'{repo} has a set {name} already, with another INDEX: a set is never changed once kept '
                f'(a build of the same commit that gives other bytes: commit what changed)')
    # 1. every file the INDEX names, checked, and refused where the pool has
    # that name with other bytes
    new = []
    for f, want in sorted(files.items()):
        if not re.fullmatch(r'(ix32|ix64|all)/[^/]+\.(pkg|files)', f):
            die(f'{src}: INDEX names {f}, outside ix32/, ix64/ and all/')
        s, d = os.path.join(src, f), os.path.join(repo, f)
        if not os.path.exists(s):
            die(f'{src}: INDEX names {f}, which is not there')
        got = sha256(s)
        if got != want:
            die(f'{src}: {f} is not the file its INDEX names (SHA-256 {got[:16]}..., INDEX says {want[:16]}...)')
        if os.path.exists(d):
            if sha256(d) != want:
                die(f'{repo} has {f} already, with other bytes: two sets may not name one file differently '
                    f'(the package needs another version)')
        else:
            new.append(f)
    for f in new:
        d = os.path.join(repo, f)
        os.makedirs(os.path.dirname(d), exist_ok=True)
        if os.path.exists(d + '.tmp'):
            os.remove(d + '.tmp')
        if link:
            os.link(os.path.join(src, f), d + '.tmp')
        else:
            shutil.copyfile(os.path.join(src, f), d + '.tmp')
        os.replace(d + '.tmp', d)
    # 2. the set's own INDEX and signature
    if not os.path.isdir(sdir):
        part = sdir + '.part'
        shutil.rmtree(part, ignore_errors=True)
        os.makedirs(part)
        put(os.path.join(part, 'INDEX'), text.encode())
        if sig is not None:
            put(os.path.join(part, 'INDEX.sig'), sig)
        os.replace(part, sdir)
    # 3. INDEX.sig and INDEX, then LIST
    top = write_top(repo)
    if not quiet:
        print(f'pkgsets: {repo}: set {name}, {sum(f.endswith(".pkg") for f in files)} packages ({len(new)} files new)'
              + ('' if top == name else f'; INDEX stays {top}, the newest'))
    return name

def prune(repo, keep):
    names = sets_of(repo)
    gone = names[keep:] if keep > 0 else []
    for n in gone:
        shutil.rmtree(os.path.join(repo, 'sets', n))
    write_top(repo)
    named = set()
    for n in sets_of(repo):
        named |= set(files_of(read(os.path.join(repo, 'sets', n, 'INDEX')).decode()))
    removed = 0
    for pool in POOLS:
        d = os.path.join(repo, pool)
        for f in sorted(os.listdir(d)) if os.path.isdir(d) else []:
            if f'{pool}/{f}' not in named:
                os.remove(os.path.join(d, f))
                removed += 1
    print(f'pkgsets: {repo}: {len(gone)} sets pruned, {removed} files no set names removed, {len(sets_of(repo))} sets kept')

def ed25519_ok(key_line, index_path, sig_line):
    """the signature line SIG_LINE ("ed25519 KEYID HEX") of INDEX_PATH by the
    key KEY_LINE ("ed25519 KEYID HEX", /etc/pkg/keys'), checked with openssl"""
    kw, sw = key_line.split(), sig_line.split()
    if len(kw) < 3 or len(sw) < 3 or kw[0] != 'ed25519' or sw[0] != 'ed25519' or kw[1] != sw[1]:
        return False
    der = bytes.fromhex('302a300506032b6570032100') + bytes.fromhex(kw[2])
    with tempfile.TemporaryDirectory() as t:
        open(os.path.join(t, 'k.der'), 'wb').write(der)
        open(os.path.join(t, 'sig'), 'wb').write(bytes.fromhex(sw[2]))
        r = subprocess.run(['openssl', 'pkeyutl', '-verify', '-rawin', '-pubin', '-keyform', 'DER', '-inkey',
                            os.path.join(t, 'k.der'), '-in', index_path, '-sigfile', os.path.join(t, 'sig')],
                           capture_output=True)
    return r.returncode == 0

def check(repo, key=None):
    bad = []
    names = sets_of(repo)
    if not names:
        die(f'{repo}: no sets')
    key_line = next((l for l in open(key) if l.startswith('ed25519 ')), None) if key else None
    named, nfiles = {}, 0
    for n in names:
        sdir = os.path.join(repo, 'sets', n)
        text = read(os.path.join(sdir, 'INDEX')).decode()
        ser = serial_of(text)
        if ser and ser != SET.fullmatch(n).group(1):
            bad.append(f'{n}: its INDEX says serial {ser}')
        if key_line:
            sp = os.path.join(sdir, 'INDEX.sig')
            if not os.path.exists(sp) or not ed25519_ok(key_line, os.path.join(sdir, 'INDEX'), read(sp).decode()):
                bad.append(f'{n}: INDEX.sig is not a good signature by {key}')
        for f, want in files_of(text).items():
            nfiles += 1
            p = os.path.join(repo, f)
            if f in named:
                if named[f] != want:
                    bad.append(f'{n}: {f} has another SHA-256 in another set')
            elif not os.path.exists(p):
                bad.append(f'{n}: {f} is not there')
            elif sha256(p) != want:
                bad.append(f'{n}: {f} is not the file its INDEX names')
            named[f] = want
    new = os.path.join(repo, 'sets', names[0])
    if read(os.path.join(repo, 'INDEX')) != read(os.path.join(new, 'INDEX')):
        bad.append(f'INDEX is not the newest set\'s ({names[0]})')
    ts, ns = os.path.join(repo, 'INDEX.sig'), os.path.join(new, 'INDEX.sig')
    if (read(ts) if os.path.exists(ts) else None) != (read(ns) if os.path.exists(ns) else None):
        bad.append(f'INDEX.sig is not the newest set\'s ({names[0]})')
    want_list = ''.join(list_line(repo, n) for n in names)
    lp = os.path.join(repo, 'sets', 'LIST')
    if not os.path.exists(lp) or read(lp).decode() != want_list:
        bad.append('sets/LIST is not the sets kept, newest first')
    stray = [f'{pool}/{f}' for pool in POOLS if os.path.isdir(os.path.join(repo, pool))
             for f in os.listdir(os.path.join(repo, pool)) if f'{pool}/{f}' not in named]
    if stray:
        bad.append(f'{len(stray)} files no set names: {" ".join(sorted(stray)[:5])}')
    for b in bad:
        print(f'pkgsets: {repo}: {b}')
    print(f'pkgsets: {repo}: {len(names)} sets, {len(named)} files ({nfiles} named), '
          + ('signatures good, ' if key_line else '') + ('OK' if not bad else f'{len(bad)} wrong'))
    return not bad

def retire(repo, d):
    name = os.path.basename(os.path.normpath(d))
    sdir = os.path.join(repo, 'sets', name)
    try:
        text = read(os.path.join(d, 'INDEX'))
    except OSError:
        die(f'{d}: no INDEX')
    if not os.path.isdir(sdir) or read(os.path.join(sdir, 'INDEX')) != text:
        die(f'{d}: {repo} has not its set {name}: kept')
    for f, want in files_of(text.decode()).items():
        p = os.path.join(repo, f)
        if not os.path.exists(p) or sha256(p) != want:
            die(f'{d}: {repo} has not its {f}: kept')
    shutil.rmtree(d)
    print(f'pkgsets: {d}: removed, {repo} has its set')

ap = argparse.ArgumentParser()
ap.add_argument('cmd', choices=('add', 'import', 'retire', 'prune', 'check', 'list'))
ap.add_argument('repo')
ap.add_argument('dirs', nargs='*')
ap.add_argument('--commit')
ap.add_argument('--stamp')
ap.add_argument('--keep', type=int, default=0, help='the newest N sets kept (0: all)')
ap.add_argument('--key', help='a public key as /etc/pkg/keys has it (check)')
ap.add_argument('--link', action='store_true', help='add: the package files hard-linked, not copied (a test\'s scratch)')
a = ap.parse_args()
if a.cmd == 'add':
    if len(a.dirs) != 1:
        die('add REPO SRC --commit C')
    os.makedirs(a.repo, exist_ok=True)
    add(a.repo, a.dirs[0], a.commit, a.stamp, link=a.link)
    if a.keep:
        prune(a.repo, a.keep)
elif a.cmd == 'import':
    os.makedirs(a.repo, exist_ok=True)
    for d in a.dirs:
        m = SET.fullmatch(os.path.basename(os.path.normpath(d)))
        if not m:
            die(f'{d}: not named STAMP-COMMIT')
        add(a.repo, d, m.group(2), m.group(1))
elif a.cmd == 'retire':
    for d in a.dirs:
        retire(a.repo, d)
elif a.cmd == 'prune':
    prune(a.repo, a.keep)
elif a.cmd == 'check':
    sys.exit(0 if check(a.repo, a.key) else 1)
else:
    lp = os.path.join(a.repo, 'sets', 'LIST')
    sys.stdout.write(open(lp).read() if os.path.exists(lp) else '')
