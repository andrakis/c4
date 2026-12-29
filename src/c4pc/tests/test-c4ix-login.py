#!/usr/bin/env python3
# test-c4ix-login.py 32|64|nommu -- console logins (plan-users.md U7).
# With `login on` in /etc/c4ix.conf, init runs Busybox login on the console
# at boot in a respawn loop instead of root's shell. Phase 1 boots normally
# to make alice and capture her passwd/group/shadow; phase 2 boots a login-on
# overlay (those creds baked in, with c4ix.sizes updated too, since
# /etc/passwd is a lazy file read to its recorded size, and the web page's
# index.json where the disk has one) and logs in at
# the console prompt; phase 3 checks `login off` boots straight to root. No
# MMU: login refuses any user but root. A --desktop phase (the kernel's
# argument, after its image) checks init writes the /tmp/c4ix-desktop marker
# and that a non-root login (alice) does not start the desktop (sh.c starts
# it only after a root login on the console). plan-nonroot NR2: `console
# autologin` refuses what it should; an `autologin alice` boot is alice's at
# once and login: after she leaves; without the MMU it is root's, as said.
import json, os, re, subprocess, sys, threading, time

what = sys.argv[1]
IMAGES = os.environ.get('USERS_IMAGES', 'src/c4bb/images')
if what == '64':
    D, HOST, KERN, MMU = '.c4pc/disk64', './c4pc-host64w', '.c4pc/disk64/c4ix.c4r', '--mmu'
else:
    D, HOST, KERN = IMAGES + '/disk', './c4pc-host', IMAGES + '/c4ix32.c4r'
    MMU = '--no-mmu' if what == 'nommu' else '--mmu'
B = '(%s)' % {'32': '32-bit', '64': '64-bit', 'nommu': 'no MMU'}[what]
W = '.c4pc/ulogin-' + what
subprocess.run(['rm', '-rf', W]); os.makedirs(W, exist_ok=True)
fail = 0
def check(ok, name, got=''):
    global fail
    print(('  ok    %s %s' % (B, name)) if ok else ('  FAIL  %s %s: %r' % (B, name, got)))
    if not ok: fail = 1

def boot(extra, kargs=()):
    # extra: the host's options, then the disk folder (-d's); kargs: the
    # kernel's own arguments (init.c: --desktop), after its image
    cmd = [HOST, '-i', MMU, '-hz', '200', '-m', '128', '-d'] + extra + [KERN] + list(kargs)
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
        pass   # the VM has already exited

# ---- phase 1: make alice, capture her creds ----
p, st = boot([D])
if not waitfor(st, PROMPT.pattern, 180):
    check(False, 'phase 1 reaches its prompt', st['s'][-300:]); p.kill(); sys.exit(1)
def run1(line, secs=60):
    n = len(st['s']); typ(p, line + '\n')
    t = time.time()
    while time.time() - t < secs and not st['gone']:
        if PROMPT.search(st['s'][n:]) and len(st['s']) > n + 1: break
        time.sleep(0.03)
    g = re.sub(r'\n?[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $', '', st['s'][n:])
    return g.split('\n', 1)[1].strip('\n') if '\n' in g else ''
run1('wait 4'); run1('adduser -D alice'); run1('echo alice:Wonder1 | chpasswd'); run1('echo root:Root123 | chpasswd')
passwd = run1('cat /etc/passwd'); group = run1('cat /etc/group'); shadow = run1('cat /etc/shadow')
# console autologin (NR2): who may be, and the line it writes
r = run1('console autologin status')
check(r == 'console autologin is off', 'console autologin status: off at first', r)
r = run1('console autologin root')
check("root's console is console login off" in r, 'console autologin root: refused', r)
r = run1('console autologin nobody')
check('that user has no shell' in r, 'console autologin nobody: refused (no shell)', r)
r = run1('console autologin bob')
check('no such user' in r, 'console autologin bob: refused (no such user)', r)
r = run1('console autologin alice')
r2 = run1('busybox grep -c "^autologin alice$" /etc/c4ix.conf'.replace('"', "'"))
r3 = run1('console autologin status')
check('now alice' in r and r2 == '1' and r3 == 'console autologin is alice', 'console autologin alice: its line', (r, r2, r3))
run1('console autologin off')
r = run1('console autologin status')
check(r == 'console autologin is off', 'console autologin off: gone again', r)
if what != 'nommu':   # (without the MMU su to alice refuses: only root logs in)
    r = run1('su alice -c "console autologin alice"'.replace('"', "'"))
    check('only root may' in r, "console autologin: root's to change", r)
typ(p, 'shutdown\n'); time.sleep(3); p.kill()
if 'alice' not in passwd or 'alice' not in shadow:
    check(False, 'phase 1 makes alice', passwd); sys.exit(fail)
# c4ix.sizes is what vfsload reads (a lazy file's size); index.json is only
# the web page's table (lazy.js), which build-images.sh writes for the
# 32-bit disk and disk64.sh, whose disk the page never serves, does not
if not os.path.exists(D + '/c4ix.sizes'):
    check(False, 'the disk has its c4ix.sizes', D); sys.exit(fail)

# ---- build a login on/off overlay (lazy files need the size lists updated) ----
def overlay(tag, conf):
    ld = W + '/ld-' + tag
    subprocess.run(['rm', '-rf', ld]); subprocess.run(['cp', '-al', D, ld], check=True)
    for f in ('c4ix.vfs.txt', 'c4ix-passwd', 'c4ix-group', 'c4ix-shadow', 'c4ix.sizes', 'index.json'):
        try: os.unlink(ld + '/' + f)
        except OSError: pass
    man = open(D + '/c4ix.vfs.txt').read()
    if '\t\tdoas.conf: c4ix-doas.conf mode(0600)\n' not in man:
        check(False, 'the manifest has /etc/doas.conf to put c4ix.conf after', D + '/c4ix.vfs.txt'); sys.exit(fail)
    man = man.replace(
        '\t\tdoas.conf: c4ix-doas.conf mode(0600)\n',
        '\t\tdoas.conf: c4ix-doas.conf mode(0600)\n\t\tc4ix.conf: c4ix-c4ix.conf\n', 1)
    open(ld + '/c4ix.vfs.txt', 'w').write(man)
    open(ld + '/c4ix-c4ix.conf', 'w').write(conf)
    open(ld + '/c4ix-passwd', 'w').write(passwd + '\n')
    open(ld + '/c4ix-group', 'w').write(group + '\n')
    open(ld + '/c4ix-shadow', 'w').write(shadow + '\n')
    nz = {f: os.path.getsize(ld + '/' + f) for f in ('c4ix-passwd', 'c4ix-group', 'c4ix-shadow', 'c4ix-c4ix.conf')}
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
    return ld

def pw_login(p, st, user, pw):
    # type a name at `login:`, then the password at the raw noecho prompt
    # (not echoed, so pause then send -- the doas_pw pattern)
    typ(p, user + '\n'); waitfor(st, r'[Pp]assword', 25); time.sleep(3); typ(p, pw + '\n')

# ---- phase 2: login on ----
ld_on = overlay('on', 'login on\n')
p2, o2 = boot([ld_on])
check(waitfor(o2, r'login: $', 150), 'login on: the console asks for a login', o2['s'][-200:])
sym_at = None
if what == 'nommu':
    pw_login(p2, o2, 'alice', 'Wonder1')
    ref = waitfor(o2, r'only root logs in here|Login incorrect', 30)
    check(ref and not waitfor(o2, r'alice@', 6), 'no MMU: a user cannot log in, root only', o2['s'][-300:])
else:
    n = len(o2['s']); pw_login(p2, o2, 'alice', 'Wonder1')
    got = waitfor(o2, r'alice@', 45)
    check(got, 'alice logs in at the console prompt', o2['s'][n:][-300:])
    if got:
        m = len(o2['s']); typ(p2, 'id\n'); time.sleep(3)
        check('uid=1000(alice)' in o2['s'][m:], 'she is uid 1000', o2['s'][m:][:200])
        m = len(o2['s']); typ(p2, 'console seat\n'); time.sleep(3)
        check('seat uid 1000' in o2['s'][m:], 'the seat is hers (console seat)', o2['s'][m:][:200])
        m = len(o2['s']); typ(p2, 'exit\n')
        check(waitfor(o2, r'login: $', 40), 'logout brings the login prompt back', o2['s'][m:][-200:])
        n = len(o2['s']); pw_login(p2, o2, 'alice', 'wrongpw')
        check(waitfor(o2, r'Login incorrect', 30), 'a wrong password is refused', o2['s'][n:][-300:])
        back = waitfor(o2, r'login: $', 30); time.sleep(2)
        check(back and 'alice@' not in o2['s'][n:], '... and the prompt returns, no shell', o2['s'][n:][-200:])
        # U7 follow-up: the desktop-marker check must not follow a symlink.
        # alice leaves /tmp/c4ix-desktop a link to a root-owned file and logs
        # out; root's console login must refuse it (sh.c: ulstat2 + ST_TYPE 4)
        # and reach a plain shell. If it followed the link it would start top,
        # which blocks the console, and the echo below would not come back.
        sym_at = len(o2['s'])
        pw_login(p2, o2, 'alice', 'Wonder1')
        if waitfor(o2, r'alice@', 45):
            mm = len(o2['s']); typ(p2, "ln -s /etc/passwd /tmp/c4ix-desktop ; busybox ls -l /tmp/c4ix-desktop ; echo @@'LN'\n")
            waitfor(o2, r'(?m)^@@LN\b', 20)
            linked = ' -> /etc/passwd' in o2['s'][mm:]
            typ(p2, 'exit\n'); waitfor(o2, r'login: $', 30)
            k = len(o2['s']); pw_login(p2, o2, 'root', 'Root123')
            time.sleep(2); typ(p2, "id ; echo @@'RK'\n")
            resp = waitfor(o2, r'(?m)^@@RK\b', 40)
            sl = o2['s'][k:]
            check(linked and resp and ('uid=0' in sl or 'euid=0' in sl),
                  'a symlink desktop marker is refused (root reaches a plain shell)', sl[-400:])
        else:
            check(False, 'alice re-login for the symlink-marker test', o2['s'][-200:])
    seg = o2['s'][:sym_at] if sym_at is not None else o2['s']
    check('/tmp/c4ix-desktop' not in seg and 'desktop &' not in seg, 'a plain login boot starts no desktop', '')
typ(p2, '\x04'); time.sleep(1); p2.kill()
open(W + '/on.txt', 'w').write(o2['s'])

# ---- phase 2b (NR2): autologin alice ----
ld_auto = overlay('auto', 'autologin alice\n')
pa, oa = boot([ld_auto])
if what == 'nommu':
    got = waitfor(oa, PROMPT.pattern, 150)
    check(got and 'init: autologin alice: this machine has no MMU' in oa['s'] and not re.search(r'login: $', oa['s'], re.M),
          'no MMU: autologin alice is said, and the console is root\'s', oa['s'][-300:])
else:
    got = waitfor(oa, r'(^|\n)alice@[a-z0-9]+:[^\n]*\$ $', 150)
    # (login: as a prompt, at a line's end: login's own messages start "login: " too)
    check(got and not re.search(r'login: $', oa['s'], re.M), 'autologin alice: her shell, nothing typed', oa['s'][-300:])
    if got:
        m = len(oa['s']); typ(pa, 'id -un; console seat\n'); time.sleep(3)
        check(re.search(r'alice\nseat uid 1000', oa['s'][m:]) is not None, "... she is alice, and the seat is hers", oa['s'][m:][:200])
        m = len(oa['s']); typ(pa, 'exit\n')
        check(waitfor(oa, r'login: $', 40), '... and once she leaves, login: (once a boot)', oa['s'][m:][-200:])
typ(pa, '\x04'); time.sleep(1); pa.kill()
open(W + '/auto.txt', 'w').write(oa['s'])

# ---- phase 3: login off boots straight to root's shell ----
if what != 'nommu':
    ld_off = overlay('off', 'login off\n')
    p3, o3 = boot([ld_off])
    got = waitfor(o3, PROMPT.pattern, 150)
    check(got and 'login: ' not in o3['s'], "login off: boots straight to a shell, no login prompt", o3['s'][-200:])
    if got:
        m = len(o3['s']); typ(p3, 'whoami\n'); time.sleep(2)
        check('root' in o3['s'][m:m + 80], '... and it is root', o3['s'][m:][:80])
    typ(p3, 'shutdown\n'); time.sleep(2); p3.kill()
    open(W + '/off.txt', 'w').write(o3['s'])

    # ---- a --desktop login boot writes the marker; a non-root login does
    # not start the desktop (only root's on the console does, sh.c).
    # --desktop is the kernel's (init.c), not the host's: after the image.
    # (--no-top: on a desktop boot that logs in, the console runs top first, NR4)
    pd, od = boot([ld_on], ['--desktop', '--no-top'])
    if waitfor(od, r'login: $', 150):
        n = len(od['s']); pw_login(pd, od, 'alice', 'Wonder1')
        if waitfor(od, r'alice@', 45):
            m = len(od['s']); typ(pd, 'ls -l /tmp/c4ix-desktop\n'); time.sleep(3)
            r = od['s'][m:]
            check('o such file' in r,
                  '--desktop login on: no /tmp/c4ix-desktop marker (NR4: the display has the graphical login)', r[:200])
            check('desktop &' not in od['s'][n:] and 'Starting desktop' not in od['s'][n:],
                  "alice's login does not start the desktop (root only)", od['s'][n:][:300])
        else:
            check(False, '--desktop login on: alice reaches a shell', od['s'][n:][-300:])
    else:
        check(False, '--desktop login on: the console asks for a login', od['s'][-300:])
    typ(pd, '\x04'); time.sleep(1); pd.kill()
    open(W + '/desktop.txt', 'w').write(od['s'])

sys.exit(fail)
