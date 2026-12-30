#!/usr/bin/env python3
# test-c4ix-session.py 32|64 -- the desktop as a user (plan-nonroot.md NR3):
# make test-c4ix-session, which test-c4pc runs too.
#
# Phase 1 boots as root to make alice and bob and give them passwords. Phase
# 2 boots a desktop (the kernel's --desktop --no-top, c4pc-host --gui) with
# `autologin alice` in /etc/c4ix.conf, a store for persist (-w) and /home on
# an ext2 disk (init's --home hd0) holding alice's home, hers and 0700. The
# display is then alice's desktop, started by /bin/session as init's own;
# the console asks for a login (login -S). Root logs in there and finds:
# the desktop alice's, persist root's, the seat still alice's, her desktop's
# settings folder made in her home; her `persist save` done by the daemon,
# bob's shutdown refused, alice's own taking the machine down. Her desktop's
# Install C4IX asks for the administrator: a wrong password refused, hers
# taken, and the installer's c4si run through doas on a pty with it typed
# there (plan-pkggui P6), /etc/doas.conf without persist for this boot, so
# doas asks each time (until 2026-12-31 the desktop sent her to a Terminal).
import os, re, subprocess, sys, threading, time

what = sys.argv[1]
IMAGES = os.environ.get('SESSION_IMAGES', 'src/c4bb/images')
if what == '64':
    D, HOST, KERN = '.c4pc/disk64', './c4pc-host64w', '.c4pc/disk64/c4ix.c4r'
else:
    D, HOST, KERN = IMAGES + '/disk', './c4pc-host', IMAGES + '/c4ix32.c4r'
B = '(%s)' % {'32': '32-bit', '64': '64-bit'}[what]
W = '.c4pc/session-' + what
subprocess.run(['rm', '-rf', W]); os.makedirs(W, exist_ok=True)
fail = 0
def check(ok, name, got=''):
    global fail
    print(('  ok    %s %s' % (B, name)) if ok else ('  FAIL  %s %s: %r' % (B, name, got)))
    if not ok: fail = 1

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
def ps_row(r, name):
    m = re.search(r'^ *(\d+) +-?\d+ +\S+ +\S+ +(\S+) .* ' + name + r'(\.c4r)?$', r, re.M)
    return (m.group(1), m.group(2)) if m else None

# ---- phase 1: alice and bob ----
p, st = boot(['-d', D])
if not waitfor(st, PROMPT.pattern, 180):
    check(False, 'phase 1 reaches its prompt', st['s'][-300:]); p.kill(); sys.exit(1)
run(p, st, 'wait 4'); run(p, st, 'adduser -D alice'); run(p, st, 'adduser -D bob')
run(p, st, 'echo alice:Wonder1 | chpasswd'); run(p, st, 'echo bob:Builder1 | chpasswd'); run(p, st, 'echo root:Root123 | chpasswd')
run(p, st, 'adduser alice wheel')      # (NR5b: she may act as the administrator)
passwd = run(p, st, 'cat /etc/passwd'); group = run(p, st, 'cat /etc/group'); shadow = run(p, st, 'cat /etc/shadow')
typ(p, 'shutdown\n'); time.sleep(3); p.kill()
if 'alice' not in passwd:
    check(False, 'phase 1 makes alice', passwd); sys.exit(1)

# ---- the overlay: those users, and `autologin alice` (as test-c4ix-login.py's) ----
import json
ld = W + '/ld'
subprocess.run(['cp', '-al', D, ld], check=True)
for f in ('c4ix.vfs.txt', 'c4ix-passwd', 'c4ix-group', 'c4ix-shadow', 'c4ix.sizes', 'index.json', 'c4ix-doas.conf'):
    try: os.unlink(ld + '/' + f)
    except OSError: pass
man = open(D + '/c4ix.vfs.txt').read()
anchor = '\t\tdoas.conf: c4ix-doas.conf mode(0600)\n'
if anchor not in man:
    check(False, 'the manifest has /etc/doas.conf to put c4ix.conf after', D); sys.exit(1)
open(ld + '/c4ix.vfs.txt', 'w').write(man.replace(anchor, anchor + '\t\tc4ix.conf: c4ix-c4ix.conf\n', 1))
open(ld + '/c4ix-c4ix.conf', 'w').write('autologin alice\n')
open(ld + '/c4ix-passwd', 'w').write(passwd + '\n')
open(ld + '/c4ix-group', 'w').write(group + '\n')
open(ld + '/c4ix-shadow', 'w').write(shadow + '\n')
# phase 2's doas.conf: wheel, no persist (doas asks each time); phase 3 on, the image's again
doas_conf = open(D + '/c4ix-doas.conf').read()
open(ld + '/c4ix-doas.conf', 'w').write('permit :wheel\n')
nz = {f: os.path.getsize(ld + '/' + f) for f in ('c4ix-passwd', 'c4ix-group', 'c4ix-shadow', 'c4ix-c4ix.conf', 'c4ix-doas.conf')}
outl, seen = [], set()
for line in open(D + '/c4ix.sizes').read().splitlines():
    pp = line.split(None, 1)
    if len(pp) == 2 and pp[1] in nz: outl.append('%d %s' % (nz[pp[1]], pp[1])); seen.add(pp[1])
    else: outl.append(line)
for f in nz:
    if f not in seen: outl.append('%d %s' % (nz[f], f))
open(ld + '/c4ix.sizes', 'w').write('\n'.join(outl) + '\n')
if os.path.exists(D + '/index.json'):
    idx, seen = json.load(open(D + '/index.json')), set()
    for e in idx:
        if e[0] in nz: e[1] = nz[e[0]]; seen.add(e[0])
    for f in nz:
        if f not in seen: idx.append([f, nz[f]])
    json.dump(idx, open(ld + '/index.json', 'w'), separators=(',', ':'))

# ---- /home: an ext2 disk whose /home holds alice's home, hers (1000) and
# 0700 (init's --home mounts the disk's /home at /home) ----
src = W + '/homedisk'
os.makedirs(src + '/home/alice')
open(src + '/home/alice/hello.txt', 'w').write('hers\n')
img = W + '/home.img'
subprocess.run(['mke2fs', '-q', '-t', 'ext2', '-b', '1024', '-d', src, img, '8M'], check=True)
for path, mode in (('/home/alice', '040700'), ('/home/alice/hello.txt', '0100644')):
    for fld, val in (('uid', '1000'), ('gid', '1000'), ('mode', mode)):
        subprocess.run(['debugfs', '-w', '-R', 'set_inode_field %s %s %s' % (path, fld, val), img], capture_output=True)
os.makedirs(W + '/store')
# a drive that says it is c4pc's disc: the desktop then offers Install C4IX
os.makedirs(W + '/cd')
open(W + '/cd/.c4pc-drive', 'w').write('label C4PC\n')
# NR5b: Go > Install C4IX... on alice's desktop asks for the administrator:
# a wrong password, then hers
ev2 = W + '/admin-events.txt'
open(ev2, 'w').write('\n'.join([
    '100 mouse', '150 wait Go', '200 clicktext Go', '250 wait Install C4IX...', '300 clicktext Install C4IX...', "400 wait Installing C4IX is the administrator's",
    '500 type wrongpw', '600 key 13 13 0', '700 wait Wrong password, or you may not', '800 key 13 13 0',
    '1000 wait Go', '1050 clicktext Go', '1080 wait Install C4IX...', '1100 clicktext Install C4IX...', "1200 wait Installing C4IX is the administrator's",
    '1300 type Wonder1', '1400 key 13 13 0', '1500 wait This PC:']) + '\n')

# ---- phase 2: a desktop boot, alice's ----
p, st = boot(['--gui', '1024x768', '--events', ev2, '--texts', W + '/admin-texts.txt', '-d', ld, '-w', W + '/store', '-d', W + '/cd', '--disk', img],
             ['--desktop', '--no-top', '--home', 'hd0'])
got = waitfor(st, r'login: $', 180)
check(got, "the console asks for a login (the display is alice's)", st['s'][-400:])
if got:
    typ(p, 'root\n'); waitfor(st, r'[Pp]assword', 25); time.sleep(3); typ(p, 'Root123\n')
    if waitfor(st, PROMPT.pattern, 60):
        run(p, st, 'wait 4')
        time.sleep(8)
        r = run(p, st, 'ps')
        desk, sess, pers = ps_row(r, 'desktop'), ps_row(r, 'session'), ps_row(r, 'persist')
        check(desk is not None and desk[1] == 'alice', 'the desktop is alice\'s', r)
        check(sess is not None and sess[1] == 'root', '... started by /bin/session, root\'s', r)
        check(pers is not None and pers[1] == 'root', "persist's daemon is root's", r)
        r = run(p, st, 'console seat')
        check(r == 'seat uid 1000', "the seat is alice's: root's console login (-S) did not take it", r)
        r = run(p, st, 'busybox ls -ld /home/alice/.config/c4ix')
        check(re.match(r'd[-rwx]{9} +\d+ alice +alice ', r) is not None, "her desktop's settings folder, in her home and hers", r)
        r = run(p, st, 'busybox ls -l /var/run/persist')
        check(re.match(r'prw--w--w- +\d+ root +root ', r) is not None, "persist's request FIFO: root's, anyone's to write", r)
        r = run(p, st, 'su alice -c "echo mine > /home/alice/saved.txt; persist save; echo rc=$?"'.replace('"', "'"))
        check('persist: saved' in r and 'rc=0' in r, "alice's persist save: done by the daemon", r)
        # NR5b: her desktop asked for the administrator, and doas let her in;
        # with no persist there is no timestamp for her (uid 1000, /tmp/.doas),
        # and the installer's c4si ran with her password typed on its pty (P6)
        t = time.time()
        while time.time() - t < 150 and not st['gone']:
            tx = open(W + '/admin-texts.txt').read() if os.path.exists(W + '/admin-texts.txt') else ''
            if 'This PC:' in tx: break
            time.sleep(4)
        r = run(p, st, 'busybox ls /tmp/.doas')
        check(re.search(r'-1000\b', r) is None, "doas.conf without persist: no timestamp of hers", r)
        r = run(p, st, 'su bob -c "shutdown; echo rc=$?"'.replace('"', "'"))
        check('may stop it' in r and 'rc=1' in r, "bob's shutdown: refused (not the seat's)", r)
        check(not re.search(r'page fault|illegal|panic', st['s']), 'nothing faulted', re.findall(r'.*(?:page fault|illegal|panic).*', st['s'])[:3])
        n = len(st['s'])
        typ(p, "su alice -c shutdown\n")
        t = time.time()
        while p.poll() is None and time.time() - t < 60: time.sleep(0.2)
        check(p.returncode == 0 and 'shutdown complete' in st['s'][n:], "alice's shutdown: the machine goes down", st['s'][n:][-300:])
        texts = open(W + '/admin-texts.txt').read() if os.path.exists(W + '/admin-texts.txt') else ''
        check("Installing C4IX is the administrator's" in texts, "... the desktop's box asked for her password", '')
        check('Wrong password, or you may not' in texts, '... a wrong one: refused, and said', '')
        check('Welcome' in texts and 'only root may install' not in texts and 'doas asks for it each time' not in texts,
              '... hers: the installer, though doas asks each time', '')
        bad = [s for s in ('c4si --probe failed', 'could not be started', 'doas says you may not', 'password was not given', 'asks for your password again')
               if s in texts]
        check(not bad and re.search(r'^\d+ \d+ [1-9]\d* found$', texts, re.M) is not None,
              "... its c4si --probe run through doas on a pty, her password typed there, asked for once: the disks found", bad)
    else:
        check(False, 'root logs in at the console', st['s'][-300:])
if p.poll() is None:
    p.kill()
open(W + '/console.txt', 'w').write(st['s'])

# ---- phase 3 (NR4): login on, no autologin: the graphical login ----
# keys typed at the greeter (c4pc-host --events): a wrong password, then hers
open(ld + '/c4ix-c4ix.conf', 'w').write('login on\n')
nz['c4ix-c4ix.conf'] = os.path.getsize(ld + '/c4ix-c4ix.conf')
open(ld + '/c4ix-doas.conf', 'w').write(doas_conf)
nz['c4ix-doas.conf'] = os.path.getsize(ld + '/c4ix-doas.conf')
outl = [('%d %s' % (nz[l.split(None, 1)[1]], l.split(None, 1)[1]) if len(l.split(None, 1)) == 2 and l.split(None, 1)[1] in nz else l)
        for l in open(ld + '/c4ix.sizes').read().splitlines()]
os.unlink(ld + '/c4ix.sizes')
open(ld + '/c4ix.sizes', 'w').write('\n'.join(outl) + '\n')
if os.path.exists(ld + '/index.json'):
    idx = json.load(open(ld + '/index.json'))
    for e in idx:
        if e[0] in nz: e[1] = nz[e[0]]
    os.unlink(ld + '/index.json')
    json.dump(idx, open(ld + '/index.json', 'w'), separators=(',', ':'))
ev = W + '/greet-events.txt'
open(ev, 'w').write('\n'.join([
    '100 wait Log in to', '200 type alice', '300 key 9 9 0', '400 type wrongpw', '500 key 13 13 0',
    '600 wait Wrong name or password', '60000 type Wonder1', '60100 key 13 13 0']) + '\n')
subprocess.run(['rm', '-rf', W + '/store']); os.makedirs(W + '/store')
p, st = boot(['--gui', '1024x768', '--events', ev, '--texts', W + '/greet-texts.txt', '-d', ld, '-w', W + '/store', '--disk', img],
             ['--desktop', '--no-top', '--home', 'hd0'])
got = waitfor(st, r'login: $', 180)
check(got, 'login on: the console asks for a login, the display has the graphical login', st['s'][-400:])
if got:
    typ(p, 'root\n'); waitfor(st, r'[Pp]assword', 25); time.sleep(3); typ(p, 'Root123\n')
    if waitfor(st, PROMPT.pattern, 60):
        run(p, st, 'wait 4')
        desk = None
        first = None
        t = time.time()
        while time.time() - t < 180 and not st['gone']:
            r = run(p, st, 'ps')
            desk = ps_row(r, 'desktop')
            if desk and first is None: first = (desk[1], r)
            if desk and desk[1] == 'alice': break
            time.sleep(3)
        # (her password is typed a minute in: the box is up when root looks)
        check(first is not None and first[0] == 'greeter', "the login box runs as greeter, not root (ps)", first[1] if first else r)
        check(desk is not None and desk[1] == 'alice', "... hers: alice's desktop, the greeter's session", r)
        # (her desktop says so on the console as it starts: past that first)
        waitfor(st, r"desktop: running on the display, alice's[^\n]*\n", 60)
        run(p, st, 'true')
        r = run(p, st, 'console seat')
        check(r == 'seat uid 1000', "... the seat hers", r)
        r = run(p, st, 'cat /var/log/auth.log')
        check('greeter: refused: alice' in r and 'greeter: logged in: alice' in r, "auth.log: the refusal and the login", r)
        r = run(p, st, 'busybox ls -l /var/log/auth.log')
        check(re.match(r'-rw------- +\d+ root +root ', r) is not None, "... root's alone", r)
        r = run(p, st, 'ps')
        check('cryptpw' not in r and 'Wonder1' not in r, 'no password on any command line', '')
        r = run(p, st, 'busybox grep greeter /etc/passwd')
        check(r == 'greeter:x:83:83:the graphical login:/nonexistent:/bin/false', "the greeter: uid 83, no shell", r)
        r = run(p, st, 'busybox grep greeter /etc/shadow')
        check(r == 'greeter:*:::::::', "... its password locked", r)
        n = len(st['s'])
        typ(p, "su alice -c shutdown\n")
        t = time.time()
        while p.poll() is None and time.time() - t < 60: time.sleep(0.2)
        check(p.returncode == 0, "... and her shutdown takes the machine down", st['s'][n:][-200:])
        # what the display drew (c4pc-host --texts, written as the machine ends)
        texts = open(W + '/greet-texts.txt').read() if os.path.exists(W + '/greet-texts.txt') else ''
        check('Log in to' in texts, 'the greeter drew its box', texts[-200:])
        check('Wrong name or password.' in texts, '... a wrong password: refused, and said', '')
    else:
        check(False, 'root logs in at the console (greeter boot)', st['s'][-300:])
if p.poll() is None:
    p.kill()
open(W + '/greet-console.txt', 'w').write(st['s'])

# ---- phases 4 and 5 (NR7): --live, the CD's and the page's ----
# the overlay's /etc/c4ix.conf empty: --live adds `autologin live` itself
os.unlink(ld + '/c4ix-c4ix.conf')
open(ld + '/c4ix-c4ix.conf', 'w').write('\n')
nz['c4ix-c4ix.conf'] = 1
# ... and no alice nor bob: uid 1000 is the live system's (root keeps its password)
for f, text in (('c4ix-passwd', passwd), ('c4ix-shadow', shadow), ('c4ix-group', group)):
    keep = [l for l in text.split('\n') if l and not re.match(r'^(alice|bob):', l)]
    keep = [re.sub(r'([:,])(alice|bob)(?=,|$)', lambda m: m.group(1), l).replace(':,', ':').rstrip(',') for l in keep]
    os.unlink(ld + '/' + f)
    open(ld + '/' + f, 'w').write('\n'.join(keep) + '\n')
    nz[f] = os.path.getsize(ld + '/' + f)
outl = [('%d %s' % (nz[l.split(None, 1)[1]], l.split(None, 1)[1]) if len(l.split(None, 1)) == 2 and l.split(None, 1)[1] in nz else l)
        for l in open(ld + '/c4ix.sizes').read().splitlines()]
os.unlink(ld + '/c4ix.sizes')
open(ld + '/c4ix.sizes', 'w').write('\n'.join(outl) + '\n')
if os.path.exists(ld + '/index.json'):
    idx = json.load(open(ld + '/index.json'))
    for e in idx:
        if e[0] in nz: e[1] = nz[e[0]]
    os.unlink(ld + '/index.json')
    json.dump(idx, open(ld + '/index.json', 'w'), separators=(',', ':'))
LPROMPT = r'(^|\n)live@[a-z0-9]+:[^\n]*\$ $'
p, st = boot(['-d', ld], ['--live'])
got = waitfor(st, LPROMPT, 180)
check(got and not re.search(r'login: $', st['s'], re.M), '--live: the console is live\'s, nothing typed', st['s'][-300:])
if got:
    r = run(p, st, 'id')
    check(r.startswith('uid=1000(live) gid=1000(live)'), '... uid 1000, live', r)
    r = run(p, st, 'doas -n id')
    check('uid=0(root)' in r, "... root's by doas, no password asked", r)
    r = run(p, st, 'busybox ls -ld /var/live')
    check(re.match(r'drwx------ +\d+ live +live ', r) is not None, '... her home /var/live, hers, 0700', r)
    r = run(p, st, 'grep -c "^autologin live" /etc/c4ix.conf; grep -c "^live:" /etc/passwd'.replace('"', "'"))
    check(r.split() == ['1', '1'], '... /etc: autologin live and live, once each', r)
    n = len(st['s']); typ(p, 'exit\n')
    check(waitfor(st, r'login: $', 40), '... and once she leaves, login: (once a boot)', st['s'][n:][-200:])
typ(p, '\x04'); time.sleep(1)
if p.poll() is None: p.kill()
open(W + '/live-console.txt', 'w').write(st['s'])
p, st = boot(['--gui', '1024x768', '-d', ld, '-w', W + '/store'], ['--desktop', '--no-top', '--live'])
got = waitfor(st, r'login: $', 180)
check(got, '--live --desktop: the console asks (the display is live\'s)', st['s'][-300:])
if got:
    typ(p, 'root\n'); waitfor(st, r'[Pp]assword', 25); time.sleep(3); typ(p, 'Root123\n')
    if waitfor(st, PROMPT.pattern, 60):
        run(p, st, 'wait 4')
        desk = None
        t = time.time()
        while time.time() - t < 90 and not st['gone']:
            r = run(p, st, 'ps')
            desk = ps_row(r, 'desktop')
            if desk and desk[1] == 'live': break
            time.sleep(3)
        check(desk is not None and desk[1] == 'live', "... live's desktop", r)
        n = len(st['s'])
        typ(p, "su live -c shutdown\n")
        t = time.time()
        while p.poll() is None and time.time() - t < 60: time.sleep(0.2)
        check(p.returncode == 0, "... her shutdown takes the machine down", st['s'][n:][-200:])
if p.poll() is None: p.kill()
open(W + '/livedesk-console.txt', 'w').write(st['s'])
if fail:
    print('  (the session: %s/console.txt)' % W)
sys.exit(fail)
