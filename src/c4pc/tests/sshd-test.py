#!/usr/bin/env python3
# sshd-test.py -- SSH's S3 (docs/c4ix-ssh.md): `sshd on`, `off` and `key`
# in C4IX on c4pc-host, checked from this host with OpenSSH. test-sshd.sh
# runs it once for each word size:
#
#   sshd-test.py BITS RUN KERNEL DISK OUT UDP TCP
#
# RUN is c4pc-host or c4pc-host64w, KERNEL and DISK the system to boot, OUT
# where the machines' consoles and drives go (OUT/../client, its .pub
# beside it: the client's ed25519 key, which test-sshd.sh makes). Each
# machine runs at 200 MHz with the MMU, its console this program's pipes
# (c4pc-host -i), its network card on a UDP cable whose far end is a QEMU
# with no machine (test-ssh.sh's way in), which puts 127.0.0.1:TCP on the
# machine's 10.4.0.2:22. Its drive 1 is a folder (-w), which persist keeps
# the machine's changes on: the same folder again is the same machine
# booted again.
#
# The machines:
#   weak  random numbers from the clocks (--weak-random): sshd on refuses,
#         and makes no key
#   a     fresh: nothing on 22. sshd on asks for root's password (root is
#         locked and has no key), makes the key, starts the server; ssh
#         gets in with the password, and the key it is shown is sshd key's.
#         A key put in /root/.ssh/authorized_keys: ssh -o BatchMode=yes -i
#         gets in, by mlkem768x25519-sha256 (ssh -v's kex) with no
#         post-quantum warning (S8).
#   a'    booted again: the server is up from /etc/rc, with the same key
#         (sshd key, and ssh's known_hosts from the first boot). sshd off:
#         nothing on 22, the key still there
#   a''   booted again: still off, nothing on 22, the key still there
#   b     another machine, root's key put there first: sshd on -s (keys
#         only) asks for no password, makes a key that is not a's; the key
#         gets in, a password is refused
import os, re, shlex, socket, subprocess, sys, threading, time

BITS, RUN, KERNEL, DISK, OUT = sys.argv[1:6]
UDP, TCP = int(sys.argv[6]), int(sys.argv[7])
CKEY = os.path.join(os.path.dirname(os.path.abspath(OUT)), 'client')
PUB = open(CKEY + '.pub').read().split()
PUB = PUB[0] + ' ' + PUB[1] + ' c4ix-test-sshd'
PW = os.urandom(9).hex()
fail = 0
times = {}

def ok(m): print(f'  ok    {BITS}: {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {BITS}: {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

class Machine:
    def __init__(s, name, keep=None, weak=False, net=True):
        s.name = name
        s.dir = os.path.join(OUT, name)
        os.makedirs(s.dir, exist_ok=True)
        s.log = open(os.path.join(s.dir, 'console.out'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        s.qemu = None
        if net:
            s.qemu = subprocess.Popen(['qemu-system-x86_64', '-M', 'none', '-nodefaults', '-display', 'none',
                '-netdev', f'user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,'
                           f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:22',
                '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 1},'
                           f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP}',
                '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
                stdout=open(os.path.join(s.dir, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '64', '-i']
        if weak: cmd.append('--weak-random')
        if net: cmd += ['--net', f'udp:{UDP}:{UDP + 1}', '--net-id', '1']
        cmd += ['-d', DISK]
        if keep: cmd += ['-w', keep]
        cmd.append(KERNEL)
        s.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=open(os.path.join(s.dir, 'console.err'), 'wb'))
        threading.Thread(target=s._read, daemon=True).start()

    def _read(s):
        fd = s.p.stdout.fileno()
        while True:
            b = os.read(fd, 4096)
            if not b: break
            s.log.write(b)
            s.log.flush()
            with s.lock: s.buf += b

    def expect(s, pat, timeout):
        rx = re.compile(pat.encode(), re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: m = rx.search(s.buf, s.pos)
            if m:
                s.pos = m.end()
                return m
            if s.p.poll() is not None:
                time.sleep(0.5)
                with s.lock: m = rx.search(s.buf, s.pos)
                if m: s.pos = m.end(); return m
                return None
            time.sleep(0.2)
        return None

    def send(s, line):
        s.p.stdin.write(line.encode() + b'\n')
        s.p.stdin.flush()

    # LINE typed at the shell, and its output up to the next prompt; None if
    # it never ended
    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        s.send(f'{line} ; echo @@{s.n}')
        m = s.expect(rf'^@@{s.n}\r?$', timeout)
        if not m: return None
        out = s.buf[start:m.start()].decode('latin-1').replace('\r', '')
        # the prompt and the typed line's echo are not its output
        echo = f'{line} ; echo @@{s.n}\n'
        i = out.find(echo)
        return out[i + len(echo):] if i >= 0 else out

    # booted, and the root archive and the saved changes there (persist)
    def ready(s):
        m = s.expect(r'unpacking \S+ in the background as task (\d+)', 600)
        if not m: return False
        if not s.expect(r'c4ix@\S*:\S*\$', 300): return False
        return s.cmd(f'wait {m.group(1).decode()}', 1800) is not None

    def off(s):
        s.p.terminate()
        try: s.p.wait(30)
        except subprocess.TimeoutExpired:
            s.p.kill(); s.p.wait()
        if s.qemu:
            s.qemu.terminate(); s.qemu.wait()
        s.log.close()

def fingerprint(text):
    m = re.search(r'SHA256:[A-Za-z0-9+/]+', text or '')
    return m.group(0) if m else None

# nothing answers on the machine's port 22: QEMU takes the host's side of
# the connection and closes it when the machine refuses (no greeting)
def port_closed():
    try:
        c = socket.create_connection(('127.0.0.1', TCP), 30)
        c.settimeout(30)
        g = c.recv(64)
        c.close()
        return not g.startswith(b'SSH-')
    except (OSError, socket.timeout):
        return True

def listens_22(out):
    return any(re.search(r':22\b', l) and 'LISTEN' in l for l in (out or '').split('\n'))

os.makedirs(OUT, exist_ok=True)
ASKPASS = os.path.join(OUT, 'askpass.sh')
with open(ASKPASS, 'w') as f:
    f.write('#!/bin/sh\necho x >> "$C4_TRIES"\nprintf \'%s\\n\' "$C4_PW"\n')
os.chmod(ASKPASS, 0o755)

# ssh to the machine: by password (askpass) or the client's key (BatchMode);
# its status, output, error and seconds. verbose: ssh -v, without
# LogLevel=ERROR, which would hide OpenSSH's post-quantum warning, on a
# terminal (script(1)), where alone OpenSSH warns; its output and error
# are then one, the terminal's
def ssh(how, known, command, pw=PW, strict='yes', tries=None, verbose=False):
    opts = ['-F', '/dev/null', '-p', str(TCP), '-o', 'GlobalKnownHostsFile=/dev/null',
            '-o', f'UserKnownHostsFile={known}', '-o', f'StrictHostKeyChecking={strict}',
            '-o', 'ConnectTimeout=120'] + (['-v'] if verbose else ['-o', 'LogLevel=ERROR'])
    env = dict(os.environ)
    env.pop('SSH_AUTH_SOCK', None)
    env.pop('DISPLAY', None)
    if how == 'key':
        opts += ['-o', 'BatchMode=yes', '-o', 'IdentitiesOnly=yes', '-i', CKEY,
                 '-o', 'PreferredAuthentications=publickey']
    else:
        opts += ['-o', 'PreferredAuthentications=password,keyboard-interactive', '-o', 'PubkeyAuthentication=no',
                 '-o', 'NumberOfPasswordPrompts=1']
        env.update(SSH_ASKPASS=ASKPASS, SSH_ASKPASS_REQUIRE='force', C4_PW=pw,
                   C4_TRIES=tries or os.path.join(OUT, 'tries'))
    t = time.time()
    if verbose:
        tty = os.path.join(OUT, 'ssh-tty.txt')
        cmd = shlex.join(['ssh'] + opts + ['root@127.0.0.1', command])
        r = subprocess.run(['script', '-q', '-e', '-c', cmd, tty], stdin=subprocess.DEVNULL,
                           capture_output=True, env=env, timeout=600)
        out = open(tty, 'rb').read().decode('latin-1').replace('\r', '')
        return r.returncode, out, out, time.time() - t
    r = subprocess.run(['ssh'] + opts + ['root@127.0.0.1', command], stdin=subprocess.DEVNULL,
                       capture_output=True, env=env, timeout=600)
    return r.returncode, r.stdout.decode('latin-1').replace('\r', ''), r.stderr.decode('latin-1'), time.time() - t

def known_fp(known):
    r = subprocess.run(['ssh-keygen', '-lf', known], capture_output=True, text=True)
    return fingerprint(r.stdout)

# `sshd on` typed, its password asked for (if PW), until its prompt: the
# output, the seconds to "sshd: on" and to the prompt after it (its sync)
def sshd_on(m, args, pw=None):
    start = m.pos
    t = time.time()
    m.send('sshd on' + args)
    if pw:
        if not m.expect(r'New password:', 300): return None, 0, 0
        m.send(pw)
        if not m.expect(r'Retype', 120): return None, 0, 0
        m.send(pw)
    on = m.expect(r'^sshd: on: .*$', 600)
    t_on = time.time() - t
    end = m.cmd('echo done', 300)
    t_all = time.time() - t
    out = m.buf[start:m.pos].decode('latin-1').replace('\r', '')
    return (out if on else None), t_on, t_all

# ---- weak: no cryptographic source, no server
def weak():
    print(f'  ---   {BITS}: a machine with weak random numbers', flush=True)
    m = Machine('weak', weak=True, net=False)
    try:
        if not check(m.ready(), 'booted', 'never booted'): return
        out = m.cmd('cat /proc/random')
        check(out is not None and out.strip() == 'weak', '/proc/random says weak', f'/proc/random: {out!r}')
        out = m.cmd('sshd on')
        check(out is not None and 'random numbers are weak' in out and 'stays off' in out,
              'sshd on refuses: "random numbers are weak ... the server stays off"', f'sshd on said: {out!r}')
        out = m.cmd('sshd')
        check(out is not None and 'no host key yet' in out and 'off at boot' in out,
              '... and made no key, and put nothing in /etc/rc', f'sshd then: {out!r}')
        out = m.cmd('sshd off')
        check(out is not None and 'it was off' in out and 'kept' not in out, 'sshd off: "it was off"', f'sshd off: {out!r}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and 'cannot open' in out, '... and it made no /etc/rc', f'/etc/rc: {out!r}')
    finally:
        m.off()

def main():
    keep_a = os.path.join(OUT, 'keep-a')
    keep_b = os.path.join(OUT, 'keep-b')
    known_a = os.path.join(OUT, 'known-a')
    known_b = os.path.join(OUT, 'known-b')
    for p in (known_a, known_b): open(p, 'w').close()
    weak()

    # ---- a, first boot
    print(f'  ---   {BITS}: machine a, first boot (a fresh image)', flush=True)
    m = Machine('a1', keep=keep_a)
    fp_a = None
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        out = m.cmd('cat /proc/random')
        check(out is not None and out.strip() == 'strong', '/proc/random says strong', f'/proc/random: {out!r}')
        out = m.cmd('netstat')
        check(out is not None and not listens_22(out), 'a fresh image: nothing listens on 22 (netstat)', f'netstat: {out!r}')
        check(port_closed(), '... nor answers there from outside', 'something answered on 22')
        out = m.cmd('sshd')
        check(out is not None and 'off at boot; not running' in out and 'no host key yet' in out,
              'sshd: off, no host key', f'sshd: {out!r}')
        out = m.cmd('sshd on')
        check(out is not None and 'no one could log in' in out and "root's password logins are off" in out,
              'sshd on (default): root is keys-only, so it refuses when root has no key (decision 3)', f'sshd on: {out!r}')
        out, t_on, t_all = sshd_on(m, ' --root-password', pw=PW)
        if not check(out is not None, f'sshd on --root-password: asked for root\'s password (locked, no key), then on '
                     f'({t_on:.1f} s to "sshd: on", {t_all:.1f} s with its sync)', f'sshd on: {m.buf[-600:]!r}'):
            return
        times['on (password asked)'] = (t_on, t_all)
        fp_a = fingerprint(out)
        check(fp_a and 'Generating 256 bit ed25519 key' in out, f'... it made an ed25519 host key, {fp_a}',
              f'no key made: {out[-400:]!r}')
        check('keeps nothing' not in out and 'persist:' in out, '... and saved it (sync: persist save)', f'not kept: {out[-300:]!r}')
        out = m.cmd('sshd key')
        check(fingerprint(out) == fp_a, 'sshd key prints the same fingerprint', f'sshd key: {out!r}')
        out = m.cmd('netstat')
        check(listens_22(out), 'netstat: listening on 22', f'netstat: {out!r}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and re.search(r'^dropbear -p 22$', out, re.M), '/etc/rc has "dropbear -p 22"', f'/etc/rc: {out!r}')
        st, o, e, secs = ssh('pw', known_a, 'echo hi', strict='accept-new')
        check(st == 0 and o.strip() == 'hi', f'ssh with root\'s password gets in ({secs:.1f} s)', f'ssh: status {st}, {o!r} {e!r}')
        check(known_fp(known_a) == fp_a, '... and the host key ssh was shown is sshd key\'s',
              f'ssh was shown {known_fp(known_a)}, sshd key says {fp_a}')
        out = m.cmd(f'echo {PUB} > /root/.ssh/authorized_keys')
        out = m.cmd('cat /root/.ssh/authorized_keys')
        check(out is not None and PUB.split()[1] in out, 'a key in /root/.ssh/authorized_keys', f'authorized_keys: {out!r}')
        st, o, e, secs = ssh('key', known_a, 'echo key-in; exit 4')
        check(st == 4 and o.strip() == 'key-in', f'ssh -o BatchMode=yes -i key gets in ({secs:.1f} s)', f'ssh: status {st}, {o!r} {e!r}')
        # the key exchange (S8): OpenSSH's own choice, a post-quantum hybrid
        st, o, e, secs = ssh('key', known_a, 'echo kex', verbose=True)
        kx = re.search(r'kex: algorithm: (\S+)', e)
        kx = kx.group(1) if kx else None
        check(st == 0 and kx == 'mlkem768x25519-sha256' and 'post-quantum' not in e,
              f'... by mlkem768x25519-sha256, with no post-quantum warning ({secs:.1f} s)',
              f'ssh -v: status {st}, kex {kx}, {[l for l in e.splitlines() if "quantum" in l or "kex:" in l][:4]!r}')
        out = m.cmd('sync')
        check(out is not None, 'sync', 'sync never ended')
        out = m.cmd('cat /var/log/dropbear')
        check(out is not None and "Pubkey auth succeeded for 'root'" in out and "Password auth succeeded for 'root'" in out,
              '/var/log/dropbear has the password login and the key login', f'the log: {out!r}')
        # sshd add -u USER (plan-users.md U6): a key goes to that user's
        # own authorized_keys, owned by them, 0600; and a user may not add
        # another user's key
        m.cmd('adduser -D alice')
        out = m.cmd(f'sshd add -u alice {PUB}')
        check(out is not None and 'added to /home/alice/.ssh/authorized_keys' in out,
              'sshd add -u alice: the key is added to her authorized_keys', f'add -u: {out!r}')
        out = m.cmd('busybox ls -l /home/alice/.ssh/authorized_keys')
        check(out is not None and re.search(r'^-rw-------\s+\d+\s+alice\s+alice\b', out, re.M),
              '... owned by alice, 0600', f'ls -l: {out!r}')
        out = m.cmd(f'su alice -c "sshd add -u root {PUB}"')
        check(out is not None and 'only root' in out,
              'sshd add -u root as alice: refused', f'add -u root: {out!r}')
        # add -u must do the file work AS the target user: a symlink alice
        # owns must not let root rewrite or hand her a file root can reach
        # but she cannot (plan-users.md U6).
        m.cmd('su alice -c "rm -f /home/alice/.ssh/authorized_keys; busybox ln -s /etc/shadow /home/alice/.ssh/authorized_keys"')
        before = m.cmd('busybox ls -l /etc/shadow')
        out = m.cmd(f'sshd add -u alice {PUB}')
        check(out is not None and 'added' not in out,
              'add -u alice, authorized_keys -> /etc/shadow: refused', f'symlink add: {out!r}')
        after = m.cmd('busybox ls -l /etc/shadow; busybox grep -c ssh-ed25519 /etc/shadow')
        check(before is not None and after is not None
              and re.search(r'\broot\s+root\b', after) and '-rw-------' in after
              and re.search(r'^0$', after, re.M),
              '... /etc/shadow unchanged: root root 0600, no key written', f'before={before!r} after={after!r}')
        m.cmd('su alice -c "rm -f /home/alice/.ssh/authorized_keys"')
        # and ~/.ssh itself a symlink to /etc: add -u must not chmod it or
        # plant a file there (plan-users.md U6, ~/.ssh -> /etc).
        before2 = m.cmd('busybox ls -ld /etc')
        m.cmd('su alice -c "rm -rf /home/alice/.ssh; busybox ln -s /etc /home/alice/.ssh"')
        out = m.cmd(f'sshd add -u alice {PUB}')
        after2 = m.cmd('busybox ls -ld /etc')
        check(before2 is not None and after2 is not None and before2.strip() == after2.strip()
              and 'added' not in (out or ''),
              'add -u alice, ~/.ssh -> /etc: refused, /etc owner and mode unchanged', f'before={before2!r} after={after2!r} out={out!r}')
        m.cmd('su alice -c "rm -f /home/alice/.ssh"')
    finally:
        m.off()

    # ---- a, booted again: up from /etc/rc with the same key; then off
    print(f'  ---   {BITS}: machine a booted again', flush=True)
    m = Machine('a2', keep=keep_a)
    try:
        if not check(m.ready(), 'booted, from the copy kept on drive 1', 'never booted'): return
        up = None
        for i in range(60):
            out = m.cmd('sshd')
            if out and 'running, task' in out: up = out; break
            time.sleep(2)
        check(up and 'on at boot' in up, 'the server is up at boot, from /etc/rc', f'sshd: {out!r}')
        out = m.cmd('sshd key')
        check(fingerprint(out) == fp_a, f'sshd key: the same fingerprint as the first boot\'s', f'sshd key: {out!r}')
        st, o, e, secs = ssh('key', known_a, 'echo again')
        check(st == 0 and o.strip() == 'again', f'ssh -o BatchMode=yes -i key gets in, the host key the one known_hosts has ({secs:.1f} s)',
              f'ssh: status {st}, {o!r} {e!r}')
        # Dropbear's check of the modes, as on Linux: ~/.ssh and ~ written
        # by no one but their owner (this Dropbear does not look at the
        # file's own)
        m.cmd('chmod 777 /root/.ssh')
        st, o, e, secs = ssh('key', known_a, 'echo in')
        check(st == 255 and 'in' not in o, '/root/.ssh writable by others (chmod 777): the key is refused',
              f'chmod 777: status {st}, {o!r} {e!r}')
        m.cmd('chmod 700 /root/.ssh')
        out = m.cmd('cat /var/log/dropbear')
        check(out is not None and 'not writable by group or others' in out,
              '... and the log says why ("... not writable by group or others")', f'the log: {(out or "")[-400:]!r}')
        # its pid file: /var/run's (Dropbear made the folder at boot),
        # root's 0644; none in /tmp
        out = m.cmd('busybox ls -l /var/run/dropbear.pid; busybox ls -ld /var/run; busybox ls /tmp')
        check(out is not None and re.search(r'^-rw-r--r--\s+\d+\s+root\s+root\b.*dropbear\.pid', out, re.M)
              and re.search(r'^drwxr-xr-x\s+\d+\s+root\s+root\b', out, re.M) and 'dropbear.pid' not in out.split('/var/run')[-1],
              'the pid file is /var/run/dropbear.pid, root\'s 0644, in root\'s 0755 /var/run; none in /tmp', f'ls: {out!r}')
        # a server an older Dropbear started: its pid file in /tmp, root's
        m.cmd('busybox mv /var/run/dropbear.pid /tmp/dropbear.pid')
        out = m.cmd('sshd')
        check(out is not None and 'running, task' in out, 'the old pid file (/tmp, root\'s): still running', f'sshd: {out!r}')
        out = m.cmd('sshd off', 300)
        check(out is not None and 'stopped the server' in out and 'the host key is kept' in out, 'sshd off: stopped, the key kept',
              f'sshd off: {out!r}')
        out = m.cmd('netstat')
        check(out is not None and not listens_22(out), 'netstat: nothing listens on 22', f'netstat: {out!r}')
        check(port_closed(), '... and nothing answers there from outside', 'something answered on 22')
        out = m.cmd('busybox ls /tmp')
        check(out is not None and 'dropbear.pid' not in out, '... the old pid file gone', f'ls /tmp: {out!r}')
        # a pid file someone else wrote is not believed: sshd off neither
        # kills the task it names nor fails
        m.cmd('adduser -D mallory')
        m.cmd('su mallory -c "echo 1 > /tmp/dropbear.pid"')
        out = m.cmd('su mallory -c "echo 1 > /var/run/dropbear.pid"')
        ls = m.cmd('busybox ls /var/run')
        check(out is not None and "can't create" in out and 'Permission denied' in out and ls is not None and 'dropbear.pid' not in ls,
              'a user cannot write in /var/run', f'write: {out!r}, ls /var/run: {ls!r}')
        out = m.cmd('sshd')
        check(out is not None and 'not running' in out, 'a user\'s /tmp/dropbear.pid saying 1: not running', f'sshd: {out!r}')
        out = m.cmd('sshd off && echo off-ok', 300)
        check(out is not None and 'stopped the server' not in out and 'it was off' in out and re.search(r'^off-ok$', out, re.M),
              '... sshd off: "it was off", nothing stopped, no failure', f'sshd off: {out!r}')
        out = m.cmd('busybox ls -d /proc/1; busybox ls -l /tmp/dropbear.pid')
        check(out is not None and re.search(r'^/proc/1$', out, re.M) and re.search(r'\bmallory\b', out),
              '... task 1 still there, and mallory\'s file left be', f'ls: {out!r}')
        out = m.cmd('sshd key')
        check(fingerprint(out) == fp_a, 'the host key is still there (sshd key)', f'sshd key: {out!r}')
        out = m.cmd('sshd')
        check(out is not None and 'off at boot; not running' in out, 'sshd: off at boot, not running', f'sshd: {out!r}')
    finally:
        m.off()

    # ---- a, a third boot: off stayed off
    print(f'  ---   {BITS}: machine a booted a third time', flush=True)
    m = Machine('a3', keep=keep_a)
    try:
        if not check(m.ready(), 'booted', 'never booted'): return
        time.sleep(5)
        out = m.cmd('sshd')
        check(out is not None and 'off at boot; not running' in out and 'host key /etc/dropbear' in out,
              'still off, with its key', f'sshd: {out!r}')
        out = m.cmd('netstat')
        check(out is not None and not listens_22(out), 'nothing listens on 22', f'netstat: {out!r}')
    finally:
        m.off()

    # ---- b: keys only
    print(f'  ---   {BITS}: machine b, keys only', flush=True)
    m = Machine('b', keep=keep_b)
    try:
        if not check(m.ready(), 'booted', 'never booted'): return
        m.cmd('mkdir /root/.ssh')
        m.cmd(f'echo {PUB} > /root/.ssh/authorized_keys')
        out, t_on, t_all = sshd_on(m, ' -s')
        if not check(out is not None and 'New password' not in out and 'keys only' in out,
                     f'sshd on -s: on, keys only, no password asked ({t_on:.1f} s to "sshd: on", {t_all:.1f} s with its sync)',
                     f'sshd on -s: {m.buf[-600:]!r}'):
            return
        times['on -s (a key there)'] = (t_on, t_all)
        fp_b = fingerprint(out)
        check(fp_b and fp_b != fp_a, f'its host key is its own, {fp_b}, not a\'s', f'b {fp_b}, a {fp_a}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and re.search(r'^dropbear -p 22 -s$', out, re.M), '/etc/rc has "dropbear -p 22 -s"', f'/etc/rc: {out!r}')
        st, o, e, secs = ssh('key', known_b, 'echo b-in', strict='accept-new')
        check(st == 0 and o.strip() == 'b-in', f'ssh -o BatchMode=yes -i key gets in ({secs:.1f} s)', f'ssh: status {st}, {o!r} {e!r}')
        check(known_fp(known_b) == fp_b, '... shown b\'s key', f'shown {known_fp(known_b)}')
        tries = os.path.join(OUT, 'tries-b')
        st, o, e, secs = ssh('pw', known_b, 'echo in', pw='anything', tries=tries)
        asked = os.path.exists(tries)
        check(st == 255 and 'in' not in o and not asked and 'Permission denied (publickey)' in e,
              'a password is refused: the server offers keys only (Permission denied (publickey))',
              f'password: status {st}, asked {asked}, {o!r} {e!r}')
    finally:
        m.off()

main()
for k, (a, b) in times.items():
    print(f'  {BITS}: sshd {k}: {a:.1f} s to "sshd: on", {b:.1f} s with its sync', flush=True)
with open(os.path.join(OUT, 'times.txt'), 'a') as f:
    for k, (a, b) in times.items(): f.write(f'{BITS} {k}: {a:.1f} {b:.1f}\n')
sys.exit(fail)
