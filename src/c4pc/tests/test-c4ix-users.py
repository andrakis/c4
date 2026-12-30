#!/usr/bin/env python3
# test-c4ix-users.py -- users and their tools (plan-users.md U4;
# docs/c4ix-users.md): make test-c4ix-users, which test-c4pc runs too.
#
#   test-c4ix-users.py 32|64|nommu
#
# C4IX on c4pc-host -i (c4pc-host64w at 64 bits), typed at as a person
# would: each line once the prompt, or the password asked for, is there.
# Root makes alice and bob, gives them passwords and a group, and looks at
# what is theirs; su becomes alice by root's word and by her password, and
# not by a wrong one; as alice, what is root's or bob's is refused, and her
# password changed by passwd, /etc/shadow still 0600 root's; she may not add
# users nor set another's password; ps and the prompt name her; su - is a
# login's environment; then she is taken off again. Without the MMU su and
# login refuse any user but root.
import os, re, subprocess, sys, threading, time

what = sys.argv[1]
IMAGES = os.environ.get('USERS_IMAGES', 'src/c4bb/images')
if what == '64':
    D = '.c4pc/disk64'
    cmd = ['./c4pc-host64w', '-i', '--mmu', '-hz', '200', '-m', '128', '-d', D, D + '/c4ix.c4r']
else:
    cmd = ['./c4pc-host', '-i', '--no-mmu' if what == 'nommu' else '--mmu', '-hz', '200', '-m', '128',
           '-d', IMAGES + '/disk', IMAGES + '/c4ix32.c4r']
B = '(%s)' % {'32': '32-bit', '64': '64-bit', 'nommu': 'no MMU'}[what]
fail = 0
def check(ok, name, got=''):
    global fail
    print(f'  ok    {B} {name}' if ok else f'  FAIL  {B} {name}: {got!r}')
    if not ok:
        fail = 1

os.makedirs('.c4pc/users', exist_ok=True)
log = open(f'.c4pc/users/{what}.txt', 'w')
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
# a line typed, ANS each a question to wait for and what to type at it; what
# came back, to the next prompt
def run(line, *ans):
    n = len(out)
    send(line)
    for q, a in ans:
        if not wait(q, n):
            return out[n:]
        n2 = len(out)
        send(a)
        # (the next question may read as this one did)
        wait(r'.', n2, 2)
        n = n if len(ans) == 1 else n2
    start = n
    t = time.time()
    while time.time() - t < 90 and not gone:
        if PROMPT.search(out[start:]) and len(out) > start + 1:
            break
        time.sleep(0.02)
    got = out[start:]
    got = re.sub(r'\n?[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $', '', got)
    return got.split('\n', 1)[1].strip('\n') if '\n' in got else ''

def doas_pw(line, pw, secs=60):
    # doas writes its password prompt to /dev/tty, never echoed to stdout,
    # so there is nothing to wait for: send the line, pause, then type the
    # password at the terminal (plan-users.md U5)
    n = len(out)
    send(line)
    time.sleep(3)
    send(pw)
    t = time.time()
    while time.time() - t < secs and not gone:
        if PROMPT.search(out[n:]) and len(out) > n + 1:
            break
        time.sleep(0.02)
    got = re.sub(r'\n?[a-z0-9]+@[a-z0-9]+:[^\n]*\$ $', '', out[n:])
    return got.split('\n', 1)[1].strip('\n') if '\n' in got else got

if not wait(PROMPT.pattern, 0, 180):
    check(False, 'C4IX at its prompt', out[-300:])
    p.kill()
    sys.exit(1)
run('wait 4')

if what == 'nommu':
    r = run('id')
    check(r == 'uid=0(root) gid=0(root) groups=0(root) (no memory protection)', 'id says there is no memory protection', r)
    run('adduser -D alice')
    r = run('su alice -c id')
    check('only root logs in here' in r and 'uid=' not in r, 'su to a user: refused, and why', r)
    r = run('login -f alice')
    check('only root logs in here' in r, 'login too', r)
    r = run('su root -c whoami')
    check(r == 'root', 'su to root: as it was', r)
else:
    r = run('id')
    check(r == 'uid=0(root) gid=0(root) groups=0(root)', 'root: id', r)
    r = run('ls -l /bin/su /bin/passwd /bin/busybox /etc/shadow')
    check(len(re.findall(r'^-rwsr-xr-x +1 root  root .* /bin/(su|passwd)$', r, re.M)) == 2 and
          re.search(r'^-rwxr-xr-x .* /bin/busybox$', r, re.M) and re.search(r'^-rw------- +1 root  root .* /etc/shadow$', r, re.M),
          "su and passwd are setuid root's, busybox is not, shadow is 0600", r)
    r = run('adduser -D alice') + run('adduser -D bob')
    check(not r.strip(), 'adduser -D: alice and bob, and nothing to complain of', r)
    r = run('id alice')
    check(r == 'uid=1000(alice) gid=1000(alice) groups=1000(alice)', 'adduser: alice is 1000, a group of her own', r)
    r = run('id -u bob')
    check(r == '1001', '... bob 1001', r)
    r = run('ls -l /home')
    check(re.search(r'^drwx------ .* alice alice .* alice$', r, re.M), 'her home: 0700 and hers, by name', r)
    r = run('adduser -D alice')
    check("in use" in r, 'the same name twice: refused', r)
    r = run('echo alice:Wonder1 | chpasswd')
    r2 = run('echo bob:Builder1 | chpasswd')
    check('changed' in r + r2 or not (r + r2).strip(), 'chpasswd gives them passwords', r + r2)
    run('adduser alice users')
    r = run('su alice -c id')
    check(re.match(r'uid=1000\(alice\) gid=1000\(alice\) groups=.*100\(users\)', r) and '0(root)' not in r, "root's su alice: her ids, and users'", r)
    r = run('su - alice -c "echo $HOME $USER; pwd"'.replace('"', "'"))
    check(r == '/home/alice alice\n/home/alice', "su -: a login's HOME, USER and directory", r)
    # doas (plan-users.md U5): the wheel group may act as root, each by
    # their own password; /etc/doas.conf (permit :wheel) says who
    run('adduser alice wheel')
    run('su alice')
    r = doas_pw('doas id', 'Wonder1')
    check('uid=0(root)' in r and 'alice ran command id as root' in r,
          'doas: a wheel user acts as root by her own password', r)
    # persist (plan-nonroot NR5; /etc/doas.conf: permit persist :wheel): not
    # asked again in this session for 5 minutes; asked in another; -L forgets
    r = run('doas -n id')
    check('uid=0(root)' in r, 'doas persist: not asked again in the same session', r)
    r = run('busybox ls -ld /tmp/.doas')
    check(re.match(r'drwx------ +\d+ root +root ', r), "doas persist: its timestamps in /tmp/.doas, root's, 0700", r)
    r = run('su alice -c "doas -n id"'.replace('"', "'"), ('Password:', 'Wonder1'))
    check('uid=0' not in r and 'Authentication required' in r, 'doas persist: ... another session is asked', r)
    run('doas -L')
    r = run('doas -n id')
    check('uid=0' not in r and 'Authentication required' in r, 'doas -L: forgotten', r)
    # /dev/tty with no terminal: a task not on the console (its fds a pipe
    # and a file) has none (ENXIO), so a pipe cannot be doas's password
    r = run("sh -c 'busybox cat /dev/tty' < /dev/null > /tmp/dt 2>&1; cat /tmp/dt")
    check('No such device or address' in r, '/dev/tty: none for a task with no terminal (ENXIO)', r)
    r = run("sh -c 'echo Wonder1 | doas id' > /tmp/dt 2>&1; cat /tmp/dt")
    check('uid=0' not in r and 'a tty is required' in r, "doas: a password piped in, with no terminal, is not taken", r)
    run('rm /tmp/dt')
    # sudo (NR5): the forms of sudo, run by doas
    r = doas_pw('sudo id', 'Wonder1')
    check('uid=0(root)' in r and 'alice ran command id as root' in r, 'sudo: doas by another name, her password asked', r)
    r = run('sudo -u bob id -un')
    check(r.split('\n')[-1] == 'bob', 'sudo -u bob: as bob (and not asked again: persist)', r)
    r = run('sudo -E id')
    check('-E is not supported here' in r and 'uid=0' not in r, 'sudo -E: refused by name', r)
    r = run('sudo FOO=1 id')
    check('VAR=VALUE before the command is not supported' in r and 'uid=0' not in r, 'sudo VAR=VALUE: refused', r)
    r = run('sudo -l')
    check('-l is not supported here' in r, 'sudo -l: refused by name', r)
    run('sudo -k')
    r = run('sudo -n id')
    check('uid=0' not in r and 'Authentication required' in r, 'sudo -k, then sudo -n: refused, not asked', r)
    r = doas_pw('doas id', 'wrongpw')
    check('Authentication failed' in r and 'uid=0' not in r,
          'doas: a wrong password is refused', r)
    run('exit')
    r = run('su bob -c "doas id"'.replace('"', "'"))
    check('not permitted' in r and 'uid=0' not in r,
          'doas: a user not in wheel is refused', r)
    run("echo 'permit nopass bob cmd /bin/id' >> /etc/doas.conf")
    r = run('su bob -c "doas /bin/id"'.replace('"', "'"))
    check('uid=0(root)' in r and 'bob ran command /bin/id as root' in r,
          'doas: a cmd rule (nopass) lets bob run one command', r)
    r = run('su bob -c "doas /bin/whoami"'.replace('"', "'"))
    check('not permitted' in r and 'uid=0' not in r,
          'doas: ... and no command but that one', r)
    run('chmod 0666 /etc/doas.conf')
    r = run('su bob -c "doas /bin/id"'.replace('"', "'"))
    check('writable by group or other' in r and 'uid=0' not in r,
          'doas: a group-writable doas.conf is refused', r)
    run('chmod 0600 /etc/doas.conf')
    run("echo 'permit :wheel' > /etc/doas.conf")
    run('delgroup alice wheel')
    # as alice
    r = run('su alice')
    n = len(out)
    check(re.search(r'(^|\n)alice@[a-z0-9]+:[^\n]*\$ $', out[-80:]), 'the prompt names her', out[-80:])
    r = run('whoami')
    check(r == 'alice', 'whoami', r)
    r = run('cat /etc/shadow')
    check('Wonder' not in r and '$5$' not in r and 'root:' not in r, '/etc/shadow: not hers to read', r)
    r = run('busybox cat /etc/shadow')
    check('ermission denied' in r, "... Busybox's cat says why", r)
    r = run('busybox touch /bin/mine')
    check('ermission denied' in r, '/bin: not hers to write', r)
    r = run('busybox ls /home/bob')
    check('ermission denied' in r, "bob's home: not hers to list", r)
    r = run('echo hers > /home/alice/f')
    r = run('ls -l /home/alice')
    check(re.search(r'^-rw-r--r-- .* alice alice .* f$', r, re.M), 'her own: hers to write', r)
    r = run('ps')
    check(re.search(r' USER ', r) and re.search(r' alice +.*ps$', r, re.M) and re.search(r' root +.*init$', r, re.M), 'ps: whose each is', r)
    r = run('top -b -n 1')
    check(re.search(r' alice ', r) and re.search(r' kernel ', r), 'top: whose each is', r[:600])
    r = run('adduser -D eve')
    check('ermission denied' in r, 'adduser: not a user\'s', r)
    r = run('passwd bob')
    check("can't change password for bob" in r, "passwd bob: not hers", r)
    r = run('su bob -c whoami', ('Password:', 'Wonder1'))
    check('incorrect password' in r, 'su bob with a wrong password: refused', r)
    r = run('su bob -c whoami', ('Password:', 'Builder1'))
    check(r.split('\n')[-1] == 'bob', '... with his: bob', r)
    r = run('su -c id', ('Password:', 'x'))
    check('incorrect password' in r and 'uid=0' not in r, "root's, locked: refused", r)
    r = run('passwd', ('Old password:', 'Wonder1'), ('New password:', 'Rabbit22'), ('Retype password:', 'Rabbit22'))
    check('changed' in r, 'passwd: her own, by the old one', r)
    r = run('su alice -c whoami', ('Password:', 'Wonder1'))
    check('incorrect password' in r, '... the old one is no more', r)
    r = run('su alice -c whoami', ('Password:', 'Rabbit22'))
    check(r.split('\n')[-1] == 'alice', '... the new one is', r)
    run('exit')
    # root again
    r = run('whoami')
    check(r == 'root', 'exit: root again', r)
    r = run('ls -l /etc/shadow')
    check(re.search(r'^-rw------- +1 root  root ', r), '/etc/shadow: still 0600 root\'s', r)
    r = run('busybox grep -c Wonder1 /etc/shadow /etc/passwd')
    check('1' not in re.sub(r'.*:', '', r), 'no password in the clear', r)
    r = run('delgroup alice users')
    r = run('id -G alice')
    check(r == '1000', 'delgroup alice users: out of it', r)
    r = run('login -f bob')
    r = run('id -un')
    check(r == 'bob', 'login -f bob', r)
    run('exit')
    r = run('deluser alice')
    r = run('id alice')
    check('unknown user' in r, 'deluser: alice is gone', r)
    r = run('busybox grep -c alice /etc/passwd /etc/group /etc/shadow')
    check(re.findall(r':(\d+)', r) == ['0', '0', '0'], '... from passwd, group and shadow', r)
    r = run('su nobody -c id')
    check('uid=' not in r, 'nobody has no shell', r)
check(not re.search(r'page fault|illegal|panic', out), 'nothing faulted', re.findall(r'.*(?:page fault|illegal|panic).*', out)[:3])
n = len(out)
send('exit')
t = time.time()
while p.poll() is None and time.time() - t < 30:
    time.sleep(0.1)
check(p.returncode == 0, 'the machine ended cleanly', p.returncode)
if p.poll() is None:
    p.kill()
if fail:
    print(f'  (the session: .c4pc/users/{what}.txt)')
sys.exit(fail)
