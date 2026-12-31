#!/usr/bin/env python3
# test-c4ix-packages.py 32|64 -- the desktop's Packages window (plan-pkggui
# P3-P6): make test-c4ix-packages, which runs both at once.
#
# Two repositories, in /etc/pkg.conf in this order:
#   /usr/share/pkgs        a folder (the disk's own repository, its hostdir):
#                          make, nano, ftpd, fonts-dejavu, and at 32 bits
#                          frotz-32, copied from this tree's .c4pc/pkgs with
#                          their file lists; no signature (a folder's needs none)
#   http://127.0.0.1:9/pkgs  one that cannot be reached (nothing listens on
#                          the port, so each try is refused at once): alice has a copy of its INDEX kept
#                          in ~/.cache/pkg from three days ago (httpd and vi),
#                          signed by a test key the disk trusts (/etc/pkg/keys)
# Phase 1 boots as root to make alice. Phase 2 boots alice's desktop
# (autologin alice, /home on an ext2 disk holding her home and her kept copy)
# and opens Go > Packages, the strings the display draws (--texts) checked:
#   the banner: the list three days old, the repository not reached;
#   the categories and their counts, the kept copy's packages among them;
#   Tools chosen narrows the list (3 of N shown), a search narrows it to nano;
#   About: its summary; Files: its file list (the folder's .files), a file
#   and its size; Dependencies: Needs and Required by;
#   a kept package's Files: pkg's own reason, the repository not reached;
#   (P4) nano and make marked (Space) and applied: the plan, her password
#   asked (alice is in wheel; doas.conf's persist), a wrong one refused and
#   said, hers installing both; make marked for removal and applied with no
#   password asked (persist's five minutes), Installed going 0, 2, 1;
#   (P5) httpd, of the repository not reached, marked: About says it needs
#   the network, and the plan refuses it, saying so.
# Phase 3 boots bob's desktop (not in wheel): the window says only an
# administrator may change packages, and a mark is refused, saying so.
# Phase 4 boots root's desktop (no autologin), at 640x480 (P6), driven partly
# by keys (Ctrl+G, Enter, Tab, Esc, Shift+F10): no kept copy is root's, so
# the second repository is "no package list", and the folder's packages
# alone. (P5) Its records, planted: nano at its version, make held (as pkg
# revert leaves /usr/lib/pkg/held), and the folder has nano a version on
# (pkgcheck.py bump): Updates (1); make's Files from the records; Upgrade
# all plans and makes nano's upgrade, Updates (0); Lift the hold on make
# (pkg revert --undo), make held no more. Then ftpd installed with no
# password box.
import json, os, re, shutil, subprocess, sys, threading, time, hashlib, datetime

what = sys.argv[1]
IMAGES = os.environ.get('PACKAGES_IMAGES', 'src/c4bb/images')
if what == '64':
    D, HOST, KERN, A = '.c4pc/disk64', './c4pc-host64w', '.c4pc/disk64/c4ix.c4r', 'ix64'
else:
    D, HOST, KERN, A = IMAGES + '/disk', './c4pc-host', IMAGES + '/c4ix32.c4r', 'ix32'
B = '(%s)' % {'32': '32-bit', '64': '64-bit'}[what]
REPO = '.c4pc/pkgs'
W = '.c4pc/packages-' + what
NET = 'http://127.0.0.1:9/pkgs'      # nothing listens there: refused at once
subprocess.run(['rm', '-rf', W]); os.makedirs(W, exist_ok=True)
fail = 0
def check(ok, name, got=''):
    global fail
    print(('  ok    %s %s' % (B, name)) if ok else ('  FAIL  %s %s: %r' % (B, name, str(got)[-400:])))
    if not ok: fail = 1

for f in (REPO + '/INDEX', D + '/c4ix.vfs.txt', KERN, HOST):
    if not os.path.exists(f):
        print('  FAIL  %s no %s (make c4ix-pkgs, c4bb-images, .c4pc/disk64.tar)' % (B, f)); sys.exit(1)

# ---- the packages: stanzas of this tree's INDEX ----
stanzas = {}
for st in open(REPO + '/INDEX').read().split('\n\n'):
    m = re.search(r'^name: (\S+)$', st, re.M)
    if m: stanzas[m.group(1)] = st.strip('\n') + '\n'
def key(st, k):
    m = re.search(r'^' + k + r': (.*)$', st, re.M)
    return m.group(1) if m else ''
S = '-' + what
local = ['make' + S, 'nano' + S, 'ftpd' + S, 'fonts-dejavu'] + (['frotz-32'] if what == '32' else [])
kept = ['httpd' + S, 'vi' + S]
for n in local + kept:
    if n not in stanzas:
        print('  FAIL  %s %s is not in %s/INDEX' % (B, n, REPO)); sys.exit(1)

# ---- phase 1: alice ----
def boot(extra, kargs=()):
    cmd = [HOST, '-i', '--mmu', '-hz', '200', '-m', '160'] + extra + [KERN] + list(kargs)
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    st = {'s': '', 'gone': False}
    def rd():
        while True:
            try: b = os.read(p.stdout.fileno(), 65536)
            except OSError: break
            if not b: break
            st['s'] += re.sub(r'\x1b[\[_][0-9;?]*[ -/]*[@-~]', '', b.decode('latin1')).replace('\r', '')
        st['gone'] = True
    threading.Thread(target=rd, daemon=True).start()
    return p, st
PROMPT = re.compile(r'(?:^|\n)[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $')
def waitfor(st, pat, secs):
    t = time.time()
    while time.time() - t < secs and not st['gone']:
        if re.search(pat, st['s']): return True
        time.sleep(0.03)
    return False
def typ(p, s):
    try:
        p.stdin.write(s.encode()); p.stdin.flush()
    except (BrokenPipeError, OSError):
        pass
def run(p, st, line, secs=60):
    n = len(st['s']); typ(p, line + '\n')
    t = time.time()
    while time.time() - t < secs and not st['gone']:
        if PROMPT.search(st['s'][n:]) and len(st['s']) > n + 1: break
        time.sleep(0.03)
    g = re.sub(r'\n?[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $', '', st['s'][n:])
    return g.split('\n', 1)[1].strip('\n') if '\n' in g else ''

p, st = boot(['-d', D])
if not waitfor(st, PROMPT.pattern, 180):
    check(False, 'phase 1 reaches its prompt', st['s'][-300:]); p.kill(); sys.exit(1)
run(p, st, 'wait 4'); run(p, st, 'adduser -D alice'); run(p, st, 'echo alice:Wonder1 | chpasswd')
run(p, st, 'adduser alice wheel')      # (doas.conf: permit persist :wheel)
run(p, st, 'adduser -D bob')
passwd = run(p, st, 'cat /etc/passwd'); group = run(p, st, 'cat /etc/group'); shadow = run(p, st, 'cat /etc/shadow')
typ(p, 'shutdown\n'); time.sleep(3); p.kill()
if 'alice' not in passwd:
    check(False, 'phase 1 makes alice', passwd); sys.exit(1)

# ---- the overlay: alice, autologin, pkg.conf, the test key, the folder ----
ld = W + '/ld'
subprocess.run(['cp', '-al', D, ld], check=True)
nz = {}
def put(name, text):
    # a hard link to the images' file goes first: the file written is the overlay's own
    try: os.unlink(ld + '/' + name)
    except OSError: pass
    open(ld + '/' + name, 'w').write(text)
    nz[name] = os.path.getsize(ld + '/' + name)
def gone(name):
    # the disk's own folder repository, replaced: its files are not the overlay's
    return name.startswith('pkgs/') and name not in nz
def sizes():
    outl, seen = [], set()
    for line in open(D + '/c4ix.sizes').read().splitlines():
        pp = line.split(None, 1)
        if len(pp) == 2 and pp[1] in nz: outl.append('%d %s' % (nz[pp[1]], pp[1])); seen.add(pp[1])
        elif len(pp) == 2 and gone(pp[1]): continue
        else: outl.append(line)
    for f in nz:
        if f not in seen: outl.append('%d %s' % (nz[f], f))
    os.unlink(ld + '/c4ix.sizes')
    open(ld + '/c4ix.sizes', 'w').write('\n'.join(outl) + '\n')
    if os.path.exists(D + '/index.json'):
        idx, seen = json.load(open(D + '/index.json')), set()
        idx = [e for e in idx if not gone(e[0])]
        for e in idx:
            if e[0] in nz: e[1] = nz[e[0]]; del e[2:]; seen.add(e[0])
        for f in nz:
            if f not in seen: idx.append([f, nz[f]])
        os.unlink(ld + '/index.json')
        json.dump(idx, open(ld + '/index.json', 'w'), separators=(',', ':'))

man = open(D + '/c4ix.vfs.txt').read()
a1 = '\t\tdoas.conf: c4ix-doas.conf mode(0600)\n'
a2 = '\t\t\t\tc4pkg.pub: c4ix-c4pkg.pub\n'
for a in (a1, a2):
    if a not in man:
        check(False, 'the manifest has %r' % a.strip(), D); sys.exit(1)
man = man.replace(a1, a1 + '\t\tc4ix.conf: c4ix-c4ix.conf\n\t\tdesktop.cfg: c4ix-desktop.cfg\n', 1).replace(a2, a2 + '\t\t\t\ttest.pub: c4ix-testkey.pub\n', 1)
put('c4ix.vfs.txt', man)
put('c4ix-passwd', passwd + '\n'); put('c4ix-group', group + '\n'); put('c4ix-shadow', shadow + '\n')
put('c4ix-c4ix.conf', 'autologin alice\n')
# root's desktop settings (/etc/desktop.cfg): none, the defaults, until phase 4's 640x480
put('c4ix-desktop.cfg', '')
put('c4ix-pkg.conf', '# plan-pkggui P3\'s test: a folder, then a repository this machine cannot reach\nrepo /usr/share/pkgs\nrepo %s\n' % NET)

# the test key (as test-pkg-user's), and the kept INDEX signed by it
pem = W + '/test.pem'
subprocess.run(['openssl', 'genpkey', '-algorithm', 'ed25519', '-out', pem], check=True, capture_output=True)
pub = subprocess.run(['openssl', 'pkey', '-in', pem, '-pubout', '-outform', 'DER'], check=True, capture_output=True).stdout[-32:]
kid = hashlib.sha256(pub).hexdigest()[:16]
put('c4ix-testkey.pub', 'ed25519 %s %s\n' % (kid, pub.hex()))

# the folder: /usr/share/pkgs is the disk's pkgs/ (hostdir)
shutil.rmtree(ld + '/pkgs', ignore_errors=True)
os.makedirs(ld + '/pkgs')
idx = ''
for n in local:
    stz = stanzas[n]
    rel = key(stz, 'file')
    os.makedirs(os.path.dirname(ld + '/pkgs/' + rel), exist_ok=True)
    shutil.copyfile(REPO + '/' + rel, ld + '/pkgs/' + rel)
    lst = rel[:-4] + '.files'
    if os.path.exists(REPO + '/' + lst): shutil.copyfile(REPO + '/' + lst, ld + '/pkgs/' + lst)
    idx += stz + '\n'
open(ld + '/pkgs/INDEX', 'w').write(idx)
# a hostdir's folders list themselves (.c4ix-dir: "d NAME", "SIZE NAME"),
# and its files are in c4ix.sizes, as the disk's own were
def listed_dir(top):
    for dp, dn, fn in os.walk(ld + '/' + top):
        fn = [f for f in fn if f != '.c4ix-dir']
        try: os.unlink(dp + '/.c4ix-dir')      # (a hard link to the images' own)
        except OSError: pass
        open(dp + '/.c4ix-dir', 'w').write(''.join('d %s\n' % d for d in sorted(dn)) +
                                           ''.join('%d %s\n' % (os.path.getsize(dp + '/' + f), f) for f in sorted(fn)))
        for f in fn + ['.c4ix-dir']:
            rel = os.path.relpath(dp + '/' + f, ld)
            nz[rel] = os.path.getsize(dp + '/' + f)
listed_dir('pkgs')
sizes()
nano = stanzas['nano' + S]
nano_list = REPO + '/' + key(nano, 'file')[:-4] + '.files'
first_file = open(nano_list).read().split('\n')[0].split() if os.path.exists(nano_list) else []

# /home: an ext2 disk, alice's home (1000, 0700) with her kept copy of the
# unreachable repository's INDEX (repository 1 in pkg.conf), three days old
src = W + '/homedisk'
cache = src + '/home/alice/.cache/pkg'
os.makedirs(cache)
kix = 'serial: 20261227T000000Z\n' + ''.join(stanzas[n] + '\n' for n in kept)
open(cache + '/INDEX.1', 'w').write(kix)
sig = subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', pem, '-in', cache + '/INDEX.1'], check=True, capture_output=True).stdout
open(cache + '/INDEX.1.sig', 'w').write('ed25519 %s %s\n' % (kid, sig.hex()))
open(cache + '/INDEX.1.url', 'w').write(NET + '\n')
old = time.time() - 3 * 86400
for f in ('INDEX.1', 'INDEX.1.sig', 'INDEX.1.url'): os.utime(cache + '/' + f, (old, old))
img = W + '/home.img'
subprocess.run(['mke2fs', '-q', '-t', 'ext2', '-b', '1024', '-d', src, img, '8M'], check=True)
for path, mode in (('/home/alice', '040700'), ('/home/alice/.cache', '040755'), ('/home/alice/.cache/pkg', '040755'),
                   ('/home/alice/.cache/pkg/INDEX.1', '0100644'), ('/home/alice/.cache/pkg/INDEX.1.sig', '0100644'),
                   ('/home/alice/.cache/pkg/INDEX.1.url', '0100644')):
    for fld, val in (('uid', '1000'), ('gid', '1000'), ('mode', mode)):
        subprocess.run(['debugfs', '-w', '-R', 'set_inode_field %s %s %s' % (path, fld, val), img], capture_output=True)

# ---- the display's events: Go > Packages, then each look ----
def events(path, lines):
    open(path, 'w').write('\n'.join('%d %s' % (100 * (k + 1), l) for k, l in enumerate(lines)) + '\n')
summary = key(nano, 'summary')
ev = ['mouse', 'wait Go', 'clicktext Go', 'wait Packages', 'clicktext Packages',
      'wait This list is from 3 days ago',          # (wait sees a string's first 63 characters)
      'wait Tools (3)', 'clicktext Tools (3)', 'wait 3 shown of',
      'key 70 102 2', 'type nan', 'wait 1 shown of',
      'clicktext nano' + S, 'wait ' + summary[:40],
      'clicktext Files', 'wait ' + (first_file[0].replace('\\040', ' ') if first_file else '/'),
      'clicktext Dependencies', 'wait Required by',
      'key 70 102 2', 'key 27 27 0', 'wait packages, 0 installed',
      'clicktext Services (2)', 'wait 2 shown of', 'clicktext httpd' + S, 'clicktext Files', 'wait .files: ',
      # P4: two marked, applied; a wrong password, then hers
      'clicktext Tools (3)', 'wait 3 shown of', 'clicktext nano' + S, 'key 32 32 0', 'clicktext make' + S, 'key 32 32 0',
      'wait Apply (2)', 'clicktext Apply (2)', 'wait These changes will be made', 'shot %s/alice-plan.png' % W, 'clicktext Apply',
      'wait Changing packages is the administrator', 'type wrongpw', 'key 13 13 0', 'wait Wrong password', 'key 13 13 0',
      'wait Apply', 'clicktext Apply', 'wait Changing packages is the administrator', 'type Wonder1', 'key 13 13 0',
      'wait Done: ', 'shot %s/alice-done.png' % W, 'clicktext Close', 'wait Installed (2)',
      # ... one removed: persist's timestamp, no password asked
      'clicktext make' + S, 'key 32 32 0', 'wait Apply (1)', 'clicktext Apply (1)', 'wait To remove', 'clicktext Apply',
      'wait Done: ', 'clicktext Close', 'wait Installed (1)',
      # P5: the unreachable repository's httpd needs the network: the plan refuses it
      'clicktext Services (2)', 'wait 2 shown of', 'clicktext httpd' + S, 'clicktext About', 'wait Needs the network',
      'key 32 32 0', 'wait Apply (1)', 'clicktext Apply (1)', 'wait These changes cannot be made', 'shot %s/alice-offline.png' % W,
      'clicktext Back', 'clicktext Undo marks',
      'shot %s/alice.png' % W, 'quit']
events(W + '/alice-events.txt', ev)

def desktop(evf, texts, extra, console=(), size='1024x768'):
    p, st = boot(['--gui', size, '--events', evf, '--texts', texts, '-d', ld] + extra, ['--desktop', '--no-top', '--home', 'hd0'])
    # commands at the console's shell (root's desktop's), as soon as it has a prompt
    if console and waitfor(st, PROMPT.pattern, 120):
        for c in console: run(p, st, c)
    t = time.time()
    while p.poll() is None and time.time() - t < 400: time.sleep(0.5)
    if p.poll() is None: p.kill()
    return st['s']

# ---- phase 2: alice's desktop ----
con = desktop(W + '/alice-events.txt', W + '/alice-texts.txt', ['--disk', img])
open(W + '/alice-console.txt', 'w').write(con)
tx = open(W + '/alice-texts.txt').read() if os.path.exists(W + '/alice-texts.txt') else ''
lines = [l.split(' ', 2)[2] if l.count(' ') >= 2 else '' for l in tx.split('\n')]
def drew(s): return any(s in l for l in lines)
def drew_re(r): return any(re.search(r, l) for l in lines)
nall = len(local) + len(kept)
check(drew('Packages') and drew('Refresh') and drew('Search:'), "alice's desktop: Go > Packages opens the window", tx[-300:])
check(drew_re(r'^This list is from 3 days ago: ' + re.escape(NET) + ' cannot be reached'),
      "the banner: her kept copy of the unreachable repository's list, 3 days old", [l for l in lines if 'list' in l][-3:])
check(drew('All packages (%d)' % nall), 'All packages (%d): the folder\'s and the kept copy\'s' % nall, [l for l in lines if 'packages (' in l][-2:])
check(drew('Tools (3)') and drew('Services (2)') and drew('Desktop (1)'), 'the categories: Tools (3), Services (2), Desktop (1)',
      [l for l in lines if re.search(r'\(\d+\)$', l)][-12:])
if what == '32': check(drew('Games (1)') and drew('Text (1)'), 'Games (1) and its Text (1)', '')
check(drew('httpd' + S) and drew('vi' + S), "the kept copy's packages listed (httpd, vi)", '')
check(drew('3 shown of %d packages, 0 installed, 0 updates' % nall), 'Tools chosen: 3 shown', [l for l in lines if 'shown' in l][-3:])
check(drew('1 shown of %d packages' % nall), 'a search for "nan": nano alone', [l for l in lines if 'shown' in l][-3:])
check(drew(summary[:40]) and drew_re(r'^nano%s \S+ \(%s\)$' % (re.escape(S), A)), "About: nano's name, version, arch and summary", summary)
if first_file:
    sz = int(first_file[1])
    check(drew(first_file[0].replace('\\040', ' ')), "Files: nano's list (the folder's .files): %s" % first_file[0], '')
    check(drew_re(r'^\d+ files?, '), '... the count and the total', [l for l in lines if 'files' in l][-3:])
    check(drew('From the repository\'s file list for the package'), '... from the repository\'s list', '')
else:
    check(False, 'nano has a file list in ' + REPO, nano_list)
check(drew('Needs') and drew('Required by'), 'Dependencies: Needs and Required by', '')
check(drew('2 shown of'), 'Services: 2 shown', '')
check(drew_re(r'^' + re.escape(NET) + r'/\S*httpd' + re.escape(S) + r'\S*\.files: '), "a kept package's Files: pkg's reason, its list not fetched",
      [l for l in lines if 'files' in l][-3:])
# P4
check(drew('These changes will be made:') and drew('To install') and drew_re(r'^nano%s \S+ \(%s\)$' % (re.escape(S), A)),
      'Apply (2): the plan, nano and make to install', [l for l in lines if 'change' in l or 'install' in l][-4:])
check(drew_re(r'^Changing packages is the administrator'), '... OK asks for her password (doas would)', '')
check(drew_re(r'^Wrong password'), '... a wrong one: refused, and said', '')
check(drew('Done: 2 packages changed.'), "... hers: both installed through doas", [l for l in lines if l.startswith('Done')][-3:])
check(drew('Installed (2)'), '... and pkg\'s list says so: Installed (2)', [l for l in lines if l.startswith('Installed (')][-3:])
check(drew('To remove') and drew('Done: 1 package changed.') and drew('Installed (1)'),
      'make removed, no password asked again (persist), Installed (1)', [l for l in lines if l.startswith('Done') or l.startswith('Installed (')][-4:])
check(drew_re(r'^Needs the network: ' + re.escape(NET)), "P5: httpd's About: it needs the network", [l for l in lines if 'network' in l][-3:])
check(drew('These changes cannot be made as they are:') and drew_re(r'^httpd' + re.escape(S) + ': needs the network: '),
      '... marked and applied: the plan refuses it, saying why', [l for l in lines if 'network' in l or 'cannot make' in l][-3:])
check(not re.search(r'page fault|illegal|panic', con), 'nothing faulted (alice)', re.findall(r'.*(?:page fault|illegal|panic).*', con)[:3])

# ---- phase 3: bob's desktop: bob is not in wheel ----
put('c4ix-c4ix.conf', 'autologin bob\n')
sizes()
ev = ['mouse', 'wait Go', 'clicktext Go', 'wait Packages', 'clicktext Packages',
      'wait Only an administrator can change', 'wait All packages', 'clicktext nano' + S, 'key 32 32 0',
      'wait Only an administrator can change packages:', 'key 13 13 0', 'shot %s/bob.png' % W, 'quit']
events(W + '/bob-events.txt', ev)
con = desktop(W + '/bob-events.txt', W + '/bob-texts.txt', ['--disk', img])
open(W + '/bob-console.txt', 'w').write(con)
tx = open(W + '/bob-texts.txt').read() if os.path.exists(W + '/bob-texts.txt') else ''
lines = [l.split(' ', 2)[2] if l.count(' ') >= 2 else '' for l in tx.split('\n')]
check("running on the display, bob's" in con, "phase 3: bob's desktop", re.findall(r'desktop: running.*', con)[:2])
check(drew('Only an administrator can change packages (/etc/doas.conf)'), "bob: the window says only an administrator may change packages", '')
check(drew_re(r'has no rule for you') and not drew('Apply (1)'), '... a mark refused, saying why', '')

# ---- phase 4: root's desktop (no autologin): no kept copy of root's ----
put('c4ix-c4ix.conf', '\n')
# P6: root's desktop at 640x480 (Settings' size, which the desktop takes; the host's display fits it)
put('c4ix-desktop.cfg', 'res 640 480\n')
# P5: nano a version on in the folder, in place of its own
bdir = W + '/bump'
r = subprocess.run(['python3', '-I', 'src/c4pc/tests/pkgcheck.py', 'bump', REPO, bdir, 'nano' + S, '/usr/share/nano/BUMP.txt', 'a version on'],
                   capture_output=True, text=True)
nver = r.stdout.strip()
bst = open(bdir + '/INDEX').read().strip('\n') + '\n'
brel = key(bst, 'file')
os.makedirs(os.path.dirname(ld + '/pkgs/' + brel), exist_ok=True)
shutil.copyfile(bdir + '/' + brel, ld + '/pkgs/' + brel)
idx = ''.join((bst if n == 'nano' + S else stanzas[n]) + '\n' for n in local)
os.unlink(ld + '/pkgs/INDEX'); open(ld + '/pkgs/INDEX', 'w').write(idx)
# ... and the records of nano at its version and of make, make held (/usr/lib/pkg/held:
# "SET REPO", then a name a line, as pkg revert leaves it)
import gzip, io, tarfile
rec = ld + '/usr/lib/pkg/records'
os.makedirs(rec, exist_ok=True)
for n in ('nano' + S, 'make' + S):
    t = tarfile.open(fileobj=io.BytesIO(gzip.decompress(open(REPO + '/' + key(stanzas[n], 'file'), 'rb').read())))
    ms = {m.name: m for m in t.getmembers()}
    for mem, ext in (('+PKG', 'pkg'), ('+FILES', 'files'), ('+LINKS', 'links'), ('+APPS', 'apps')):
        open('%s/%s.%s' % (rec, n, ext), 'wb').write(t.extractfile(ms[mem]).read() if mem in ms else b'')
# (the hold itself is written at the console once the machine is up: a
# file under a hostdir cannot be taken away inside C4IX, which pkg revert
# --undo must do, as it can on a real disk)
HOLD = "echo '20261227T000000Z /usr/share/pkgs' > /usr/lib/pkg/held; echo make%s >> /usr/lib/pkg/held" % S
listed_dir('pkgs')
listed_dir('usr/lib')
# /usr's own listing, lib in it
# (the 64-bit disk's /usr has nothing in it: its listing is made)
ul = open(ld + '/usr/.c4ix-dir').read() if os.path.exists(ld + '/usr/.c4ix-dir') else ''
if 'd lib\n' not in ul:
    if os.path.exists(ld + '/usr/.c4ix-dir'): os.unlink(ld + '/usr/.c4ix-dir')
    open(ld + '/usr/.c4ix-dir', 'w').write('d lib\n' + ul)
nz['usr/.c4ix-dir'] = os.path.getsize(ld + '/usr/.c4ix-dir')
sizes()
ev = ['mouse', 'wait Go', 'clicktext Go', 'wait Packages', 'clicktext Packages',
      'wait No package list from ' + NET, 'wait All packages (%d)' % len(local), 'wait Updates (1)',
      # (Refresh: the list read again, with the hold the console wrote)
      'clicktext Refresh', 'wait Looking for a newer package list', 'wait No package list from',
      'clicktext make' + S, 'clicktext Files', 'wait As installed on this machine',
      # (at 640x480 its Held line is below the pane: Tab to the details, End, Esc back)
      'clicktext About', 'key 9 9 0', 'key 35 35 0', 'wait Held at its version', 'shot %s/root-640.png' % W, 'key 27 27 0',
      # P5: Upgrade all: nano a version on (P6: by keys, Ctrl+G, then Enter for OK
      # and to close)
      'clicktext Updates (1)', 'wait 1 shown of', 'key 71 103 2', 'wait These changes will be made', 'shot %s/root-upgrade.png' % W,
      'key 13 13 0', 'wait Done: ', 'key 13 13 0', 'wait Updates (0)',
      # ... and make's hold lifted: Tab to the details, Enter on its About
      'clicktext Installed (2)', 'wait 2 shown of', 'clicktext make' + S, 'clicktext About', 'wait Lift the hold', 'key 9 9 0', 'key 13 13 0',
      'wait The hold pkg revert put', 'key 13 13 0', 'wait Done: ', 'key 27 27 0', 'clicktext make' + S, 'wait Installed: ',
      # P4: ftpd installed, no box (P6: marked from Shift+F10's menu)
      'clicktext All packages (%d)' % len(local), 'clicktext ftpd' + S, 'key 121 0 1', 'wait Reinstall', 'clicktext Install',
      'wait Apply (1)', 'clicktext Apply (1)',
      'wait These changes will be made', 'clicktext Apply',
      'wait Done: ', 'clicktext Close', 'wait Installed (3)', 'shot %s/root.png' % W, 'quit']
events(W + '/root-events.txt', ev)
# (at 640x480, the smallest display the desktop has, P6)
con = desktop(W + '/root-events.txt', W + '/root-texts.txt', ['--disk', img], [HOLD], '640x480')
open(W + '/root-console.txt', 'w').write(con)
tx = open(W + '/root-texts.txt').read() if os.path.exists(W + '/root-texts.txt') else ''
lines = [l.split(' ', 2)[2] if l.count(' ') >= 2 else '' for l in tx.split('\n')]
# (a user's says whose: "running on the display, alice's"; root's, Exit Desktop)
check('desktop: running on the display. Go > Exit Desktop' in con, "phase 4: root's desktop, at 640x480", re.findall(r'desktop: running.*', con)[:2])
check(drew('No package list from ' + NET), "root: the unreachable repository has no list (no kept copy of root's)", [l for l in lines if 'list' in l][-3:])
check(drew('All packages (%d)' % len(local)) and not drew('httpd' + S), "... the folder's %d packages alone" % len(local), [l for l in lines if 'packages (' in l][-2:])
check(nver != '' and drew('Updates (1)'), 'P5: nano a version on (%s) in the folder: Updates (1)' % nver, r.stderr[-200:])
check(drew('As installed on this machine'), "... make's Files from its record", '')
check(drew_re(r'^Held at its version by pkg revert'), "... make held, as /usr/lib/pkg/held says", '')
check(drew('To upgrade') and drew_re(r'^nano%s %s \(%s\)$' % (re.escape(S), re.escape(nver), A)), 'Upgrade all (Ctrl+G): the plan, nano to %s' % nver,
      [l for l in lines if l.startswith('nano')][-3:])
check(drew('Updates (0)'), '... OK by Enter, done: Updates (0)', [l for l in lines if l.startswith('Updates (')][-3:])
lift = max([k for k, l in enumerate(lines) if 'The hold is lifted' in l] or [-1])
check(lift >= 0 and drew('The hold pkg revert put on the packages is lifted (pkg revert --undo)'), 'Lift the hold (Tab to About, Enter): planned and done (pkg revert --undo)',
      [l for l in lines if 'hold' in l][-3:])
check(lift >= 0 and not any(l.startswith('Held at its version') for l in lines[lift:]), '... make held no more', '')
check(drew('Installed (3)') and not drew_re(r'^Changing packages is the administrator'), 'P4: ftpd (marked from Shift+F10\'s menu) installed, no password box, Installed (3)',
      [l for l in lines if l.startswith('Installed (')][-3:])
check(not re.search(r'page fault|illegal|panic', con), 'nothing faulted (root)', re.findall(r'.*(?:page fault|illegal|panic).*', con)[:3])
if fail:
    print('  (the runs: %s)' % W)
sys.exit(fail)
