#!/usr/bin/env python3
# c4pc-sftp-test.py -- SSH's S7 (docs/c4ix-ssh.md): sftp to the
# hypervisor's machines, in QEMU c4pc. test-c4pc-sftp.sh runs it for
# c4pc.elf (the 32-bit PC) and c4pc64.elf (the x86-64 one); both run the
# CD's 32-bit C4IX.
#
#   c4pc-sftp-test.py ELF OUT PORT
#
# The PC is S4's and S6's (c4pc-ssh6-test.py): ELF --hv --mmu in QEMU with
# KVM, its e1000 on QEMU's user network, VM 0 at its text console on COM1,
# which this program types at. The host's ports: PORT to the router's
# outside address port 22 (vm forward tcp 22 control:22), PORT+1 to its
# 2201 (vm forward tcp 2201 b:22). b is a guest inside (NAT, 10.4.0.2).
# The client is OpenSSH's sftp (its SFTP protocol: Dropbear runs
# /bin/sftp-server for the sftp subsystem), with OUT/../client, put on VM 0
# with sshd add and given to b by vm ssh b on -s (keys only). VM 0's sshd
# takes passwords and keys. Root's password, on both, is set for the test
# (a $5$ line in /etc/shadow, typed at VM 0's console and sent to b over
# ssh).
#
# The checks, on VM 0 (sshd on) and on b (vm ssh b on -s), with sftp -b:
#   - pwd is root's home; ls -l / names the owner and group root
#   - mkdir, put a 64 KB file, ls it, its CRC (crc32 over ssh) the host's,
#     rename (posix-rename@openssh.com), get it back: the same bytes
#   - a file of a few MB put and got back: CRCs both ways, the times
#   - chmod 600 shows in ls -l; chown 0 is taken and chown 1000 refused;
#     df (statvfs@openssh.com) gives a size;
#     ln (hardlink@openssh.com) makes a second name with the same bytes;
#     ln -s (symlink) makes a symbolic link: ls -l over ssh shows it,
#     and crc32 reads moved.bin's bytes through it
#   - rm, rmdir; the directory is gone; rmdir of one not empty is refused
#   - a password over sftp: refused on b (keys only), taken on VM 0
#   - the server's extensions as sftp -vvv reports them (written to OUT)
#   - dates: small.bin, put now, lists as today's (the host's UTC day); put -p
#     of a host file dated 2001-02-03 12:34:56 lists as Feb  3  2001 (SETSTAT,
#     utimes); /bin/sh, a lazy file of the system's, lists as the image's
#     date (SFTP_IMGDATE, its disk's c4ix-root.tgz.date), not 1970
import os, re, socket, subprocess, sys, threading, time, zlib

ELF, OUT, PORT = sys.argv[1], sys.argv[2], int(sys.argv[3])
NAME = os.path.basename(ELF)
P_VM0, P_B = PORT, PORT + 1
D = os.path.dirname(os.path.abspath(OUT))
CKEY = os.path.join(D, 'client')
PW = open(os.path.join(D, 'password')).read().strip()
PWLINE = open(os.path.join(D, 'shadow')).read().strip()
def publine(f, comment):
    w = open(f + '.pub').read().split()
    return w[0] + ' ' + w[1] + ' ' + comment
PUB = publine(CKEY, 'c4ix-test-sftp')
Q = os.environ.get('QEMU') or 'qemu-system-x86_64'
BIG = int(os.environ.get('SFTP_BIG_MB', '4')) << 20
IMGDATE = int(os.environ.get('SFTP_IMGDATE') or 0)
OLD = 981203696        # 2001-02-03 12:34:56 UTC
fail = 0
times = {}

def ok(m): print(f'  ok    {NAME}: {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {NAME}: {m}', flush=True)
def check(cond, good, wrong=None):
    (ok if cond else bad)(good if cond else (wrong or good))
    return cond

os.makedirs(OUT, exist_ok=True)

# ---- the PC, and its COM1 (as c4pc-ssh6-test.py) ----
class PC:
    def __init__(s):
        s.sock = os.path.join(OUT, 'com1.sock')
        img = os.path.join(OUT, 'hd.img')
        for f in (s.sock, img):
            if os.path.exists(f): os.unlink(f)
        with open(img, 'wb') as f: f.truncate(512 << 20)
        fwd = f'hostfwd=tcp:127.0.0.1:{P_VM0}-:22,hostfwd=tcp:127.0.0.1:{P_B}-:2201'
        s.q = subprocess.Popen(['timeout', '-k', '30', '3000', Q, '-accel', 'kvm', '-cpu', 'host', '-smp', '4', '-m', '1536',
            '-machine', 'pc,vmport=off', '-display', 'none', '-no-reboot',
            '-nic', f'user,model=e1000,{fwd}',
            '-serial', f'unix:{s.sock},server=on,wait=off',
            '-drive', f'file={img},format=raw,if=ide,index=0',
            '-drive', 'file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on',
            '-kernel', ELF, '-append', '--hv --mmu --no-store --gui 1024x768 -- --no-top',
            '-initrd', '.c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive'],
            stdout=open(os.path.join(OUT, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        for _ in range(200):
            try:
                s.c = socket.socket(socket.AF_UNIX); s.c.connect(s.sock); break
            except OSError:
                time.sleep(0.1)
        s.log = open(os.path.join(OUT, 'com1.txt'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        threading.Thread(target=s._read, daemon=True).start()

    def _read(s):
        while True:
            try: b = s.c.recv(65536)
            except OSError: break
            if not b: break
            s.log.write(b)
            s.log.flush()
            with s.lock: s.buf += b.replace(b'\r', b'')

    def expect(s, pat, timeout):
        rx = re.compile(pat.encode(), re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: m = rx.search(s.buf, s.pos)
            if m:
                s.pos = m.end()
                return m
            if s.q.poll() is not None: return None
            time.sleep(0.2)
        return None

    def send(s, text):
        for ch in text.encode():
            s.c.sendall(bytes([ch]))
            time.sleep(0.004)

    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        # the marker typed quoted: its echo (@@'N') is never the answer
        # (@@N), even when a guest's line ends just before the echo's tail
        # and that tail begins a line of its own
        echo = f"{line} ; echo @@'{s.n}'\n"
        s.send(echo)
        done = re.compile(rf'^@@{s.n}$', re.M)
        end = time.time() + timeout
        while time.time() < end:
            # the guests' consoles, which the hypervisor puts on COM1 a
            # whole line at a time ("vmN NAME: ..."), between any two of
            # VM 0's bytes: taken out, what is left is VM 0's own, as it
            # wrote it; the answer is what follows the typed line
            with s.lock: raw = bytes(s.buf[start:])
            out = MIRROR.sub('', raw.decode('latin-1'))
            i = out.find(echo)
            m = done.search(out, i + len(echo) if i >= 0 else 0)
            if m:
                k = [x for x in re.finditer(rb'@@%d(?!\d)' % s.n, raw)][-1]
                s.pos = start + k.end()
                return out[i + len(echo):m.start()] if i >= 0 else out[:m.start()]
            if s.q.poll() is not None: return None
            time.sleep(0.2)
        return None

    def off(s):
        try: s.send('shutdown\n')
        except OSError: pass
        try: s.q.wait(60)
        except subprocess.TimeoutExpired:
            s.q.kill(); s.q.wait()
        s.log.close()

MIRROR = re.compile(r'vm\d+ [^\s:]+: [^\n]*\n')
def says(out, name):
    return '\n'.join(l[len(name) + 2:] for l in (out or '').split('\n') if l.startswith(name + ': '))

def greets(port, timeout=120):
    end = time.time() + timeout
    while time.time() < end:
        try:
            c = socket.create_connection(('127.0.0.1', port), 30)
            c.settimeout(30)
            g = c.recv(64)
            c.close()
            if g.startswith(b'SSH-'): return True
        except (OSError, socket.timeout):
            pass
        time.sleep(2)
    return False

def common(known):
    return ['-F', '/dev/null', '-o', 'GlobalKnownHostsFile=/dev/null',
            '-o', f'UserKnownHostsFile={known}', '-o', 'StrictHostKeyChecking=accept-new',
            '-o', 'ConnectTimeout=300', '-o', 'LogLevel=ERROR']
def keyopts(known):
    return common(known) + ['-o', 'BatchMode=yes', '-o', 'IdentitiesOnly=yes', '-i', CKEY,
                            '-o', 'PreferredAuthentications=publickey']

def env():
    e = dict(os.environ)
    e.pop('SSH_AUTH_SOCK', None)
    e.pop('DISPLAY', None)
    return e

def ssh(port, known, command):
    try:
        r = subprocess.run(['ssh'] + keyopts(known) + ['-p', str(port), 'root@127.0.0.1', command],
                           stdin=subprocess.DEVNULL, capture_output=True, env=env(), timeout=900)
    except subprocess.TimeoutExpired:
        return -1, '', 'timed out'
    return r.returncode, r.stdout.decode('latin-1').replace('\r', ''), r.stderr.decode('latin-1')

# sftp -b with LINES (each run in turn; a failed one ends the batch unless
# it starts with -): status, output, error, seconds
def sftp(port, known, lines, extra=(), tag='b'):
    bf = os.path.join(OUT, f'batch-{tag}.txt')
    open(bf, 'w').write('\n'.join(lines) + '\n')
    t = time.time()
    try:
        r = subprocess.run(['sftp', '-b', bf] + keyopts(known) + list(extra) + ['-P', str(port), 'root@127.0.0.1'],
                           stdin=subprocess.DEVNULL, capture_output=True, env=env(), timeout=1200)
    except subprocess.TimeoutExpired:
        return -1, '', 'timed out', time.time() - t
    out, err = r.stdout.decode('latin-1'), r.stderr.decode('latin-1')
    open(os.path.join(OUT, f'batch-{tag}.out'), 'w').write(out + '\n---- stderr\n' + err)
    return r.returncode, out, err, time.time() - t

# sftp with a password only (SSH_ASKPASS), commands on standard input
def sftp_pw(port, known, lines, tag='pw'):
    ap = os.path.join(OUT, 'askpass.sh')
    tries = os.path.join(OUT, f'tries-{tag}')
    if os.path.exists(tries): os.unlink(tries)
    open(ap, 'w').write(f'#!/bin/sh\necho x >> "{tries}"\nprintf "%s\\n" "$C4_PW"\n')
    os.chmod(ap, 0o755)
    e = env()
    e.update({'SSH_ASKPASS': ap, 'SSH_ASKPASS_REQUIRE': 'force', 'C4_PW': PW})
    try:
        r = subprocess.run(['sftp'] + common(known) + ['-o', 'PreferredAuthentications=password',
                           '-o', 'PubkeyAuthentication=no', '-o', 'NumberOfPasswordPrompts=1',
                           '-P', str(port), 'root@127.0.0.1'],
                           input=('\n'.join(lines) + '\n').encode(), capture_output=True, env=e, timeout=900)
    except subprocess.TimeoutExpired:
        return -1, '', 'timed out', 0
    n = len(open(tries).read().split()) if os.path.exists(tries) else 0
    return r.returncode, r.stdout.decode('latin-1'), r.stderr.decode('latin-1'), n

def crc_of(data): return '%08x' % (zlib.crc32(data) & 0xffffffff)
# ls -l's date as sftp-server writes it (OpenSSH's ls_file: %b %e, then the
# time, or the year past six months), C4IX's zone being UTC: its month and
# day, the part that is the same either way
def day_of(secs): return time.strftime('%b %e', time.gmtime(secs))
def line_of(out, name):
    for l in out.split('\n'):
        if re.match(r'^[-dl][rwxsStT-]{9}', l) and l.rstrip().endswith(name): return l.rstrip()
    return ''
def crc_line(out, path):
    m = re.search(rf'^([0-9a-f]{{8}}) (\d+) {re.escape(path)}$', out or '', re.M)
    return (m.group(1), int(m.group(2))) if m else None
def rd(p): return open(p, 'rb').read() if os.path.exists(p) else b''
def rm(p):
    if os.path.exists(p): os.unlink(p)

# ---- the checks on one machine, through PORT ----
def machine(who, port, known, home):
    small = os.urandom(65536)
    big = os.urandom(BIG)
    w = who.replace(' ', '')
    sf, bf = os.path.join(OUT, f'{w}-small.bin'), os.path.join(OUT, f'{w}-big.bin')
    sb, bb = os.path.join(OUT, f'{w}-small.back'), os.path.join(OUT, f'{w}-big.back')
    open(sf, 'wb').write(small)
    open(bf, 'wb').write(big)
    for p in (sb, bb): rm(p)
    d = '/tmp/s7'

    # where it starts, and who owns things
    rc, out, err, t = sftp(port, known, ['pwd', 'ls -l /'], tag=f'{w}-look')
    times[f'{who}: login + pwd, ls'] = t
    check(rc == 0 and f'Remote working directory: {home}' in out, f'{who}: sftp logs in, pwd is {home} ({t:.1f} s)',
          f'{who}: pwd: {rc} {out[:300]!r} {err[:300]!r}')
    longs = [l for l in out.split('\n') if re.match(r'^[d-][rwx-]{9}', l)]
    # (OpenSSH's client prints ? for the link count, which SFTP 3 has not)
    check(len(longs) > 3 and all(re.match(r'^\S+\s+(\?|\d+)\s+root\s+root\s', l) for l in longs),
          f'{who}: ls -l / names the owner and group root ({len(longs)} lines; users-groups-by-id)', f'{who}: ls -l /: {longs[:6]!r}')

    # a small file: mkdir, put, rename, get
    t0 = time.time()
    rc, out, err, t = sftp(port, known, [f'-rm {d}/*', f'-rmdir {d}', f'mkdir {d}', f'cd {d}', f'put {sf} small.bin',
                                         'ls -l', 'rename small.bin moved.bin', 'ls', f'get moved.bin {sb}'], tag=f'{w}-small')
    l = line_of(out, 'small.bin')
    days = {day_of(t0), day_of(time.time())}
    check(any(f' {x} ' in l for x in days) and ' 1970 ' not in l, f'{who}: ls -l dates small.bin today ({" ".join(l.split()[5:8])})',
          f'{who}: small.bin\'s date: {l!r}, not {days}')
    check(rc == 0, f'{who}: mkdir, put 64 KB, rename, get ({t:.1f} s)', f'{who}: small file: {rc} {out[-400:]!r} {err[-400:]!r}')
    check(re.search(r'^-\S+\s+(\?|\d+)\s+root\s+root\s+65536\s.*small\.bin$', out, re.M) is not None,
          f'{who}: ls -l shows small.bin, 65536 bytes, root\'s', f'{who}: ls -l: {out[-400:]!r}')
    check(re.search(r'^moved\.bin\s*$', out, re.M) is not None and 'small.bin\n' not in out.split('rename', 1)[-1],
          f'{who}: rename: moved.bin, and small.bin gone', f'{who}: after rename: {out[-300:]!r}')
    rc2, so, se = ssh(port, known, f'crc32 {d}/moved.bin')
    check(crc_line(so, f'{d}/moved.bin') == (crc_of(small), len(small)),
          f'{who}: crc32 there is the host\'s ({crc_of(small)})', f'{who}: crc32: {rc2} {so!r} {se!r}')
    got = rd(sb)
    check(got == small, f'{who}: get: the same bytes back ({crc_of(got)})', f'{who}: get: {len(got)} bytes, CRC {crc_of(got)}')

    # a bigger one
    rc, out, err, t = sftp(port, known, [f'cd {d}', f'put {bf} big.bin'], tag=f'{w}-bigput')
    times[f'{who}: put {BIG >> 20} MB'] = t
    check(rc == 0, f'{who}: put {BIG >> 20} MB ({t:.1f} s, {BIG / t / 1024:.0f} KB/s)', f'{who}: big put: {rc} {err[-400:]!r}')
    rc2, so, se = ssh(port, known, f'crc32 {d}/big.bin')
    check(crc_line(so, f'{d}/big.bin') == (crc_of(big), len(big)),
          f'{who}: the {BIG >> 20} MB file\'s CRC there is the host\'s ({crc_of(big)})', f'{who}: big crc32: {rc2} {so!r} {se!r}')
    rc, out, err, t = sftp(port, known, [f'get {d}/big.bin {bb}'], tag=f'{w}-bigget')
    times[f'{who}: get {BIG >> 20} MB'] = t
    got = rd(bb)
    check(rc == 0 and got == big, f'{who}: get {BIG >> 20} MB: the same bytes ({t:.1f} s, {BIG / t / 1024:.0f} KB/s)',
          f'{who}: big get: {rc} {len(got)} bytes, CRC {crc_of(got)}; {err[-300:]!r}')

    # dates: put -p keeps the host file's (SETSTAT, utimes); the system's
    # files have the image's
    of = os.path.join(OUT, f'{w}-old.bin')
    open(of, 'wb').write(b'old\n')
    os.utime(of, (OLD, OLD))
    rc, out, err, t = sftp(port, known, [f'cd {d}', f'put -p {of} old.bin', 'ls -l old.bin', 'ls -l /bin/sh'], tag=f'{w}-dates')
    l = line_of(out, 'old.bin')
    check(rc == 0 and re.search(r'\sFeb  3  2001\s', l) is not None, f'{who}: put -p keeps a 2001 date (ls -l: {" ".join(l.split()[5:8])})',
          f'{who}: put -p: {rc} {l!r} {err[-300:]!r}')
    l = line_of(out, '/bin/sh')
    if not IMGDATE:
        print(f'  skip  {NAME}: {who}: /bin/sh\'s date (the disk has no c4ix-root.tgz.date)', flush=True)
    else:
        check(f' {day_of(IMGDATE)} ' in l and ' 1970 ' not in l,
              f'{who}: ls -l /bin/sh has the image\'s date ({" ".join(l.split()[5:8])})',
              f'{who}: /bin/sh: {l!r}, not the image\'s {day_of(IMGDATE)} ({IMGDATE})')

    # modes, df, links
    rc, out, err, t = sftp(port, known, [f'cd {d}', 'chmod 600 moved.bin', 'ls -l moved.bin', 'df -h .', 'df .',
                                         'ln moved.bin hard.bin', 'ls -l'], tag=f'{w}-meta')
    check(rc == 0, f'{who}: chmod, df, ln', f'{who}: chmod/df/ln: {rc} {out[-500:]!r} {err[-400:]!r}')
    check(re.search(r'^-rw-------\s.*moved\.bin$', out, re.M) is not None, f'{who}: chmod 600: ls -l says -rw-------',
          f'{who}: chmod 600: {out[-500:]!r}')
    m = re.search(r'^\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)%\s*$', out, re.M)
    check(m is not None and int(m.group(1)) > 0, f'{who}: df (statvfs@openssh.com): {m.group(1) if m else "?"} KB, {m.group(3) if m else "?"} free',
          f'{who}: df: {out[-500:]!r} {err[-300:]!r}')
    rc2, so, se = ssh(port, known, f'crc32 {d}/hard.bin')
    check(crc_line(so, f'{d}/hard.bin') == (crc_of(small), len(small)),
          f'{who}: ln (hardlink@openssh.com): hard.bin has moved.bin\'s bytes', f'{who}: hard link: {rc2} {so!r} {se!r}')
    rc, out, err, t = sftp(port, known, [f'cd {d}', 'ln -s moved.bin soft.bin'], tag=f'{w}-symlink')
    rc2, so, se = ssh(port, known, f'ls -l {d}/soft.bin')
    check(rc == 0 and re.search(r'^l.*soft\.bin -> moved\.bin\s*$', so, re.M) is not None,
          f'{who}: ln -s (symlink): soft.bin -> moved.bin', f'{who}: ln -s: {rc} {out!r} {err!r} {so!r} {se!r}')
    rc2, so, se = ssh(port, known, f'crc32 {d}/soft.bin')
    check(crc_line(so, f'{d}/soft.bin') == (crc_of(small), len(small)),
          f'{who}: ... and moved.bin\'s bytes read through it', f'{who}: through the link: {rc2} {so!r} {se!r}')

    # owners: root's is kept, any other refused (C4IX has no users before U)
    rc, out, err, t = sftp(port, known, [f'cd {d}', 'chown 0 moved.bin', 'chgrp 0 moved.bin', 'chown 1000 moved.bin'], tag=f'{w}-chown')
    check(rc != 0 and 'Permission denied' in err and err.count('Permission denied') == 1 and 'chown 1000' in out,
          f'{who}: chown 0 and chgrp 0 are taken, chown 1000 refused (Permission denied)',
          f'{who}: chown: {rc} {out[-300:]!r} {err[-300:]!r}')

    # rm, rmdir
    rc, out, err, t = sftp(port, known, [f'cd {d}', f'-rmdir {d}', 'rm soft.bin', 'rm moved.bin', 'rm hard.bin', 'rm old.bin', 'rm big.bin', 'cd /tmp',
                                         f'rmdir {d}', 'ls /tmp'], tag=f'{w}-rm')
    check(rc == 0 and re.search(r'rmdir "?/tmp/s7"?: Failure', err) is not None, f'{who}: rmdir of a directory not empty is refused (Failure)',
          f'{who}: rmdir not empty: {rc} {err[-300:]!r}')
    check(rc == 0 and not re.search(r'(^|\s)s7(\s|$)', out.split('ls /tmp', 1)[-1]),
          f'{who}: rm, rmdir: {d} is gone', f'{who}: rm/rmdir: {rc} {out[-300:]!r} {err[-300:]!r}')

pc = PC()
try:
    # ---- the boot, and b ----
    m = pc.expect(r'unpacking \S+ in the background as task (\d+)', 600)
    check(m is not None and pc.expect(r'c4ix@\S*:\S*\$', 300) is not None, 'VM 0 booted', 'VM 0 never booted (com1.txt)')
    if not m: raise SystemExit
    pc.cmd(f'wait {m.group(1).decode()}', 600)
    for line in ['mount cdrom', 'mkfs hd0', 'mkdir /vm', 'mount hd0 /vm']:
        pc.cmd(line, 120)
    out = pc.cmd('ls -l /bin/sftp-server', 60)
    check(out is not None and 'sftp-server' in out and 'No such' not in out, 'VM 0: /bin/sftp-server is there', f'ls: {out!r}')
    out = pc.cmd('vm create b 0 0 c4ix-text', 600)
    check('vm up b starts it' in (out or ''), 'vm create b (inside, NAT)', f'vm create b: {out!r}')
    pc.cmd('vm up b', 300)
    m = pc.expect(r'^vm1 b: .*unpacking \S+ (in the background )?as task (\d+)', 600)
    check(m is not None, 'b up', 'b never booted')
    if m and m.group(1): pc.cmd(f'vm send b wait {m.group(2).decode()}', 60)
    out = pc.cmd('vm forward tcp 2201 b:22', 60)
    check('forwarded to b port 22' in (out or ''), 'vm forward tcp 2201 b:22', f'vm forward: {out!r}')
    out = pc.cmd('vm forward tcp 22 control:22', 60)
    check('forwarded to control port 22' in (out or ''), 'vm forward tcp 22 control:22', f'vm forward: {out!r}')

    # ---- VM 0: the host's key, root's password, sshd on (passwords and keys) ----
    out = pc.cmd(f"sshd add '{PUB}'", 120)
    check('the key is added to /root/.ssh/authorized_keys' in (out or ''), 'VM 0: sshd add the host\'s key', f'sshd add: {out!r}')
    out = pc.cmd(f"echo '{PWLINE}' > /etc/shadow", 60)
    out = pc.cmd('sshd on', 600)
    check(out is not None and re.search(r'sshd: on: listening on port 22 \(task \d+\)', out) is not None and 'keys only' not in out,
          'VM 0: sshd on (passwords and keys)', f'sshd on: {out!r}')
    check(greets(P_VM0), 'VM 0 greets on 22', 'VM 0 does not greet')

    # ---- b: keys only, its password set all the same ----
    out = pc.cmd('vm ssh b on -s', 600)
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', says(out, 'b')) is not None,
          'vm ssh b on -s', f'vm ssh b on -s: {out!r}')
    check(greets(P_B), 'b greets on 22 through the forward', 'b does not greet')
    k0, kb = os.path.join(OUT, 'known_0'), os.path.join(OUT, 'known_b')
    rc, so, se = ssh(P_B, kb, f"echo '{PWLINE}' > /etc/shadow; echo set")
    check(rc == 0 and 'set' in so, 'b: root\'s password set (over ssh, with the key)', f'b: shadow: {rc} {so!r} {se!r}')

    # ---- the extensions the server offers ----
    r = subprocess.run(['sftp', '-vvv', '-b', '-'] + keyopts(k0) + ['-P', str(P_VM0), 'root@127.0.0.1'],
                       input=b'pwd\n', capture_output=True, env=env(), timeout=600)
    ext = re.findall(r'Server supports extension "([^"]+)" revision (\d+)', r.stderr.decode('latin-1'))
    open(os.path.join(OUT, 'extensions.txt'), 'w').write('\n'.join(f'{a} {b}' for a, b in ext) + '\n')
    names = [a for a, b in ext]
    check('posix-rename@openssh.com' in names and 'statvfs@openssh.com' in names and 'hardlink@openssh.com' in names,
          f'VM 0: sftp-server offers {len(names)} extensions: {", ".join(names)}', f'extensions: {ext!r}')

    # ---- sftp on VM 0, then on b through vm forward ----
    machine('VM 0', P_VM0, k0, '/root')
    machine('b', P_B, kb, '/root')

    # ---- a password over sftp: taken on VM 0, refused on b (keys only) ----
    rc, out, err, n = sftp_pw(P_VM0, k0, ['pwd'], tag='vm0')
    check(rc == 0 and 'Remote working directory: /root' in out and n == 1, 'VM 0: sftp with root\'s password logs in',
          f'VM 0 password: {rc} asked {n} {out!r} {err[-300:]!r}')
    rc, out, err, n = sftp_pw(P_B, kb, ['pwd'], tag='b')
    check(rc != 0 and 'Remote working directory' not in out and n == 0 and 'Permission denied' in err,
          'b (keys only): sftp with the same password is refused, never asked for',
          f'b password: {rc} asked {n} {out!r} {err[-300:]!r}')
finally:
    pc.off()
print(f'  time  {NAME}: ' + ', '.join(f'{k} {v:.1f} s' for k, v in times.items()), flush=True)
sys.exit(fail)
