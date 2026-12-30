#!/usr/bin/env python3
# test-c4ix-nonroot.py -- what a user who is not root may do (plan-nonroot.md
# NR0): make test-c4ix-nonroot, which test-c4pc runs too.
#
#   test-c4ix-nonroot.py 32|64 REPORT
#
# C4IX on c4pc-host -i (c4pc-host64w at 64 bits), typed at as in
# test-c4ix-users.py. Root makes alice; as alice, each thing on plan-nonroot's
# list of what breaks is tried once, and one line of REPORT says what came of
# it: "works", or the first line it said and its exit status. Then alice
# takes the seat (login -f, as a console login does) and starts the desktop.
#
# REPORT is compared with test-c4ix-nonroot.txt by test-c4ix-nonroot.sh: the
# file says what a user is refused TODAY. Each later step of plan-nonroot
# changes its own lines there (NR1 the service users, NR2 autologin, ...),
# so a change in what a user may do is always a change someone made on
# purpose.
import os, re, subprocess, sys, threading, time

what, report = sys.argv[1], sys.argv[2]
IMAGES = os.environ.get('NONROOT_IMAGES', 'src/c4bb/images')
if what == '64':
    D = '.c4pc/disk64'
    cmd = ['./c4pc-host64w', '-i', '--mmu', '--gui', '1024x768', '-hz', '200', '-m', '128', '-d', D, D + '/c4ix.c4r']
else:
    cmd = ['./c4pc-host', '-i', '--mmu', '--gui', '1024x768', '-hz', '200', '-m', '128', '-d', IMAGES + '/disk', IMAGES + '/c4ix32.c4r']
B = '(%s)' % {'32': '32-bit', '64': '64-bit'}[what]
fail = 0
def check(ok, name, got=''):
    global fail
    print(f'  ok    {B} {name}' if ok else f'  FAIL  {B} {name}: {got!r}')
    if not ok:
        fail = 1

os.makedirs('.c4pc/nonroot', exist_ok=True)
log = open(f'.c4pc/nonroot/{what}.txt', 'w')
p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
out = ''
gone = False
def reader():
    global out, gone
    while True:
        b = os.read(p.stdout.fileno(), 65536)
        if not b:
            break
        s = re.sub(r'\x1b[\[_][0-9;?]*[ -/]*[@-~]', '', b.decode('latin1')).replace('\r', '')
        out += s
        log.write(s)
        log.flush()
    gone = True
threading.Thread(target=reader, daemon=True).start()

PROMPT = re.compile(r'(?:^|\n)[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $')
def wait(pat, n, secs=90):
    t = time.time()
    while time.time() - t < secs and not gone:
        if re.search(pat, out[n:]):
            return True
        time.sleep(0.02)
    return False
def send(s):
    p.stdin.write((s + '\n').encode())
    p.stdin.flush()
def run(line, secs=90):
    n = len(out)
    send(line)
    t = time.time()
    while time.time() - t < secs and not gone:
        if PROMPT.search(out[n:]) and len(out) > n + 1:
            break
        time.sleep(0.02)
    got = re.sub(r'\n?[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $', '', out[n:])
    return got.split('\n', 1)[1].strip('\n') if '\n' in got else ''

lines = []
# ps's row of the task called NAME: its ID and USER, or None
def ps_row(r, name):
    m = re.search(r'^ *(\d+) +\d+ +\S+ +\S+ +(\S+) .* ' + name + r'(\.c4r)?$', r, re.M)
    return (m.group(1), m.group(2)) if m else None
def note(name, said):
    # numbers that change from run to run (task ids, sizes, times) as N
    said = re.sub(r'\b\d{3,}\b', 'N', said.strip())
    lines.append(f'{name}: {said}')
# CMD as the user now at the prompt: "works" when it ends 0 and says nothing
# that is a refusal, else its first line and status
def probe(name, line, secs=90):
    r = run(line + '; echo "<rc $?>"', secs)
    m = re.search(r'<rc (\d+)>\s*$', r)
    rc = m.group(1) if m else '?'
    body = r[:m.start()].strip('\n') if m else r
    first = body.split('\n')[0] if body else ''
    if rc == '0' and not re.search(r'only root|ermission denied|not permitted|refused|cannot|not found', body):
        note(name, 'works')
    else:
        note(name, f'rc {rc}: {first}')

if not wait(PROMPT.pattern, 0, 180):
    check(False, 'C4IX at its prompt', out[-300:])
    p.kill()
    sys.exit(1)
run('wait 4')

# ---- as root: the users there are, and whom the servers run as ----
for u in ('www', 'cedb', 'ftp', 'live'):
    r = run(f'id {u}')
    note(f'user {u}', 'there' if r.startswith('uid=') else 'none')
r = run('httpd -p 8081 -d -q /tmp')
time.sleep(1)
r = run('ps')
httpd = ps_row(r, 'httpd')
note('httpd runs as', httpd[1] if httpd else ('?' if ' USER ' not in r else 'not seen'))
# cedb (on an empty store it would not open: a made one), c4exporter, and
# ftpserver -a: whom each runs as; then all three stopped
run('mkdir /tmp/cedb')
run('echo CES1 > /tmp/cedb/MANIFEST')
run('cedb -d -p 7071 -D /tmp/cedb')
run('c4exporter -d -p 9101')
run('ftpserver -a -p 2121 /tmp')
time.sleep(2)
r = run('ps')
cedb = ps_row(r, 'cedb')
note('cedb runs as', cedb[1] if cedb else 'not seen')
exp = ps_row(r, 'c4exporter')
note('c4exporter runs as', exp[1] if exp else 'not seen')
svd = ps_row(r, 'tcpsvd')
if svd:
    n = len(out)
    run('cat /proc/' + svd[0] + '/cmdline')
    m = re.search(r'-a\x00(\w+)\x00', out[n:])
    note("ftpd's anonymous logins as", m.group(1) if m else 'none')
else:
    note("ftpd's anonymous logins as", 'tcpsvd not seen')
for t in (cedb, exp, svd):
    if t:
        run('kill ' + t[0])
time.sleep(1)
# a game's saves (NR9): c4_gamedir, as root then as a user (gamedirtest)
if what == '32':
    r = run('gamedirtest')
    bad = [l for l in r.split('\n') if l.startswith('FAIL')]
    note("games' saves (c4_gamedir)", 'works' if 'gamedir: 0 failed' in r else (bad[0] if bad else r.split('\n')[-1:][0]))
else:
    note("games' saves (c4_gamedir)", "libc's tests are not on this disk")
run('adduser -D alice')
run('echo alice:Wonder1 | chpasswd')
r = run('console autologin status')
note('console autologin (root)', 'works' if 'autologin' in r and 'usage' not in r else r.split('\n')[0])

# ---- as alice, at a terminal (su: root keeps the seat) ----
run('su alice')
r = run('whoami')
check(r == 'alice', 'su alice', r)
probe('persist save', 'persist save')
probe('shutdown (not the seat)', 'shutdown')
probe('vm list', 'vm list')
probe('ifconfig (show)', 'ifconfig')
probe('ifconfig (set)', 'ifconfig gw 10.0.2.2')
probe('hostname (set)', 'hostname other')
probe('date -s', 'date -s 2027-01-01')
probe('mount (list)', 'mount')
probe('pkg update', 'pkg update')
probe('c4si --probe', 'c4si --probe')
probe('sshd on', 'sshd on')
probe('console login on', 'console login on')
probe('console autologin', 'console autologin alice')
probe('ce status', 'ce status')
probe('doas -n id', 'doas -n id')
probe('sudo id', 'sudo id')
probe("desktop's settings (/etc/desktop.cfg)", 'echo x >> /etc/desktop.cfg')
probe('~/.config/c4ix', 'mkdir ~/.config && mkdir ~/.config/c4ix && echo x > ~/.config/c4ix/t')
probe('a game saves in /usr/games/doom', 'echo x > /usr/games/doom/.nonroot')
probe('a new home in /home', 'mkdir /home/other')
probe('/var/run', 'echo x > /var/run/nonroot')
probe('/tmp', 'echo x > /tmp/nonroot && rm /tmp/nonroot')
probe('her own home', 'echo x > ~/f && rm ~/f')
r = run('exit')

# ---- alice at the seat: a console login's (login -f) ----
run('login -f alice')
r = run('console seat')
note('the seat after login -f alice', r.split('\n')[0] if r else '?')
n = len(out)
run('desktop > /tmp/desk.txt 2>&1 &')
time.sleep(15)
r = run('ps')
desk = ps_row(r, 'desktop')
note('desktop runs as', desk[1] if desk else 'not running')
r = run('cat /tmp/desk.txt')
note('desktop said', r.split('\n')[0] if r.strip() else 'nothing')
probe('persist save (the seat)', 'persist save')
if desk:
    run('kill ' + desk[0])
    time.sleep(2)
run('exit')
r = run('whoami')
check(r == 'root', 'exit: root again', r)
# the servers this started, stopped: the machine ends when its shell does
if httpd:
    run('kill ' + httpd[0])
    time.sleep(1)

check(not re.search(r'page fault|illegal|panic', out), 'nothing faulted', re.findall(r'.*(?:page fault|illegal|panic).*', out)[:3])
send('exit')
t = time.time()
while p.poll() is None and time.time() - t < 30:
    time.sleep(0.1)
check(p.returncode == 0, 'the machine ended cleanly', p.returncode)
if p.poll() is None:
    p.kill()
open(report, 'w').write('\n'.join(lines) + '\n')
if fail:
    print(f'  (the session: .c4pc/nonroot/{what}.txt)')
sys.exit(fail)
