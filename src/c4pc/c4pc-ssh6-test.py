#!/usr/bin/env python3
# c4pc-ssh6-test.py -- SSH's S6 (docs/c4ix-ssh.md): scp and port forwarding
# to the hypervisor's machines, in QEMU c4pc. test-c4pc-ssh6.sh runs it for
# c4pc.elf (the 32-bit PC) and c4pc64.elf (the x86-64 one); both run the
# CD's 32-bit C4IX.
#
#   c4pc-ssh6-test.py ELF OUT PORT
#
# The PC is S4's (c4pc-ssh-test.py): ELF --hv --mmu in QEMU with KVM, its
# e1000 on QEMU's user network (slirp, 10.0.2.15 up, a lease per MAC), VM
# 0 at its text console on COM1, which this program types at. The host's
# ports: PORT to the router's outside address port 22 (vm forward tcp 22
# control:22), PORT+1 to its 2201 (vm forward tcp 2201 b:22), PORT+2 and
# PORT+3 to 10.0.2.16 and .17 port 22, PORT+4 and PORT+5 to 10.0.2.16 and
# .17 port 8080 (the bridged machine c's lease is one of them). b is inside
# (NAT, 10.4.0.2), with httpd serving /tmp/www; c is bridged (net=lan).
# The client: OpenSSH's ssh and scp with OUT/../client, put on VM 0 with
# sshd add and given to b and c by vm ssh; OUT/../limited, a second key
# put on VM 0 as `no-port-forwarding ssh-ed25519 ...` and given to b by
# vm ssh b add, its option with it.
#
# The checks:
#   - scp (OpenSSH's, -O: the scp protocol, as pscp -scp; there is no sftp
#     server, S7) a 1 MB file host -> b and b -> host: the CRC crc32 prints
#     at b, and the bytes back, are the host's
#   - C4IX's own scp (Dropbear's, running /bin/dbclient): VM 0 -> b and
#     b -> VM 0, crc32 the same at both ends
#   - ssh -L to b's own 127.0.0.1:80: b's httpd answers through it, the
#     same 1 MB file; ssh -L through VM 0 to 10.4.0.2:80 (b, which has no
#     forward of its own): the page
#   - ssh -R 0.0.0.0:8080 to c, the host's listener behind it: inside c,
#     127.0.0.1:8080 reaches the host; c's LAN address port 8080 does not,
#     from inside c or from the host (its lease's 8080); netstat says
#     127.0.0.1:8080
#   - the limited key: its line at b has the option; a command runs with
#     it, and scp; its -R is refused (ExitOnForwardFailure), and its -L's
#     connection is closed with nothing ("prohibited")
#   - sshd add: an option the server does not know is refused; the same
#     key with other options takes their place
import os, re, socket, subprocess, sys, threading, time, zlib

ELF, OUT, PORT = sys.argv[1], sys.argv[2], int(sys.argv[3])
NAME = os.path.basename(ELF)
P_VM0, P_B, P_L1, P_L2, P_R1, P_R2 = PORT, PORT + 1, PORT + 2, PORT + 3, PORT + 4, PORT + 5
P_LB, P_L0, P_LX, P_H = PORT + 6, PORT + 7, PORT + 8, PORT + 9   # the host's own: -L's, and -R's listener
D = os.path.dirname(os.path.abspath(OUT))
CKEY = os.path.join(D, 'client')
LKEY = os.path.join(D, 'limited')
def publine(f, comment):
    w = open(f + '.pub').read().split()
    return w[0] + ' ' + w[1] + ' ' + comment
PUB = publine(CKEY, 'c4ix-test-ssh6')
LPUB = publine(LKEY, 'c4ix-test-ssh6-limited')
LBLOB = LPUB.split()[1]
Q = os.environ.get('QEMU') or 'qemu-system-x86_64'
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

# ---- the PC, and its COM1 (as c4pc-ssh-test.py) ----
class PC:
    def __init__(s):
        s.sock = os.path.join(OUT, 'com1.sock')
        img = os.path.join(OUT, 'hd.img')
        for f in (s.sock, img):
            if os.path.exists(f): os.unlink(f)
        with open(img, 'wb') as f: f.truncate(512 << 20)
        fwd = (f'hostfwd=tcp:127.0.0.1:{P_VM0}-:22,hostfwd=tcp:127.0.0.1:{P_B}-:2201,'
               f'hostfwd=tcp:127.0.0.1:{P_L1}-10.0.2.16:22,hostfwd=tcp:127.0.0.1:{P_L2}-10.0.2.17:22,'
               f'hostfwd=tcp:127.0.0.1:{P_R1}-10.0.2.16:8080,hostfwd=tcp:127.0.0.1:{P_R2}-10.0.2.17:8080')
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

def sshopts(known, key=CKEY):
    return ['-F', '/dev/null', '-o', 'GlobalKnownHostsFile=/dev/null',
            '-o', f'UserKnownHostsFile={known}', '-o', 'StrictHostKeyChecking=accept-new',
            '-o', 'ConnectTimeout=300', '-o', 'LogLevel=ERROR', '-o', 'BatchMode=yes', '-o', 'IdentitiesOnly=yes',
            '-i', key, '-o', 'PreferredAuthentications=publickey']

def env():
    e = dict(os.environ)
    e.pop('SSH_AUTH_SOCK', None)
    return e

# ssh: status, output, error, seconds
def ssh(port, known, command, key=CKEY, extra=()):
    t = time.time()
    try:
        r = subprocess.run(['ssh'] + sshopts(known, key) + list(extra) + ['-p', str(port), 'root@127.0.0.1', command],
                           stdin=subprocess.DEVNULL, capture_output=True, env=env(), timeout=900)
    except subprocess.TimeoutExpired:
        return -1, '', 'timed out', time.time() - t
    return r.returncode, r.stdout.decode('latin-1').replace('\r', ''), r.stderr.decode('latin-1'), time.time() - t

# scp -O (the scp protocol): status, error, seconds
def scp(port, known, src, dst, key=CKEY):
    t = time.time()
    try:
        r = subprocess.run(['scp', '-O', '-q'] + sshopts(known, key) + ['-P', str(port), src, dst],
                           stdin=subprocess.DEVNULL, capture_output=True, env=env(), timeout=900)
    except subprocess.TimeoutExpired:
        return -1, 'timed out', time.time() - t
    return r.returncode, r.stderr.decode('latin-1'), time.time() - t

# ssh -N with forwards, left running: the process, its stderr's file
def tunnel(port, known, fwd, key=CKEY, tag='t'):
    errf = os.path.join(OUT, f'tunnel-{tag}.err')
    # LogLevel INFO (ssh takes an option's first value): "open failed" is
    # an INFO line
    p = subprocess.Popen(['ssh', '-N', '-o', 'LogLevel=INFO', '-o', 'ExitOnForwardFailure=yes', '-o', 'ServerAliveInterval=0'] +
                         sshopts(known, key) + fwd + ['-p', str(port), 'root@127.0.0.1'],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=open(errf, 'wb'), env=env())
    return p, errf

def stop(p):
    if p.poll() is None:
        p.terminate()
        try: p.wait(10)
        except subprocess.TimeoutExpired: p.kill(); p.wait()

# an HTTP/1.0 GET through the host's PORT: the body, or None (nothing came)
def http_get(port, path, timeout=120):
    end = time.time() + timeout
    while time.time() < end:
        try:
            c = socket.create_connection(('127.0.0.1', port), 30)
            c.settimeout(120)
            c.sendall(f'GET {path} HTTP/1.0\r\nHost: b\r\n\r\n'.encode())
            data = b''
            while True:
                b = c.recv(65536)
                if not b: break
                data += b
            c.close()
            i = data.find(b'\r\n\r\n')
            if data.startswith(b'HTTP/1.') and i >= 0: return data[i + 4:]
        except (OSError, socket.timeout):
            pass
        time.sleep(2)
    return None

# what a connection to the host's PORT gets: its bytes until it closes
# (b'' when the far end refuses it: QEMU closes the host's side)
def connect_read(port):
    try:
        c = socket.create_connection(('127.0.0.1', port), 30)
        c.settimeout(20)
        data = b''
        while True:
            b = c.recv(4096)
            if not b: break
            data += b
        c.close()
        return data
    except (OSError, socket.timeout):
        return b''

# the host's listener behind -R: each connection gets TOKEN, then closed
TOKEN = b's6-remote-token-' + os.urandom(4).hex().encode()
def serve_token():
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', P_H))
    srv.listen(8)
    hits = [0]
    def run():
        while True:
            try: c, _ = srv.accept()
            except OSError: return
            hits[0] += 1
            try: c.sendall(TOKEN + b'\n'); c.close()
            except OSError: pass
    threading.Thread(target=run, daemon=True).start()
    return srv, hits

def crc_of(data): return '%08x' % (zlib.crc32(data) & 0xffffffff)
def crc_line(out, path):
    m = re.search(rf'^([0-9a-f]{{8}}) (\d+) {re.escape(path)}$', out or '', re.M)
    return (m.group(1), int(m.group(2))) if m else None

pc = PC()
srv = None
tunnels = []
try:
    # ---- the boot, b (NAT) and c (bridged) ----
    m = pc.expect(r'unpacking \S+ in the background as task (\d+)', 600)
    check(m is not None and pc.expect(r'c4ix@\S*:\S*\$', 300) is not None, 'VM 0 booted', 'VM 0 never booted (com1.txt)')
    if not m: raise SystemExit
    pc.cmd(f'wait {m.group(1).decode()}', 600)
    for line in ['mount cdrom', 'mkfs hd0', 'mkdir /vm', 'mount hd0 /vm']:
        pc.cmd(line, 120)
    out = pc.cmd('vm create b 0 0 c4ix-text', 600)
    check('vm up b starts it' in (out or ''), 'vm create b (inside, NAT)', f'vm create b: {out!r}')
    out = pc.cmd('vm create c 0 0 c4ix-text net=lan', 600)
    check('vm up c starts it' in (out or ''), 'vm create c (bridged, net=lan)', f'vm create c: {out!r}')
    gtask = {}
    for g, n in (('b', 1), ('c', 2)):
        pc.cmd(f'vm up {g}', 300)
        m = pc.expect(rf'^vm{n} {g}: .*unpacking \S+ (in the background )?as task (\d+)', 600)
        check(m is not None, f'{g} up', f'{g} never booted')
        if m and m.group(1): gtask[g] = m.group(2).decode()
    for g in gtask: pc.cmd(f'vm send {g} wait {gtask[g]}', 60)
    out = pc.cmd('vm forward tcp 2201 b:22', 60)
    check('forwarded to b port 22' in (out or ''), 'vm forward tcp 2201 b:22', f'vm forward: {out!r}')
    out = pc.cmd('vm forward tcp 22 control:22', 60)
    check('forwarded to control port 22' in (out or ''), 'vm forward tcp 22 control:22', f'vm forward: {out!r}')
    lease = None
    for _ in range(60):
        out = pc.cmd('vm net', 60)
        m = re.search(r'^2 c: bridge (10\.0\.2\.\d+)/24 .*lease', out or '', re.M)
        if m: lease = m.group(1); break
        time.sleep(2)
    check(lease in ('10.0.2.16', '10.0.2.17'), f'c bridged, its own lease ({lease})', f'c\'s lease: {lease} ({out!r})')
    P_C = P_L1 if lease == '10.0.2.16' else P_L2
    P_CR = P_R1 if lease == '10.0.2.16' else P_R2

    # ---- VM 0's keys: its dbclient key, the host's, the limited one ----
    out = pc.cmd('sshd client', 300)
    check(out is not None and 'ssh-ed25519 AAAAC3NzaC1lZDI1NTE5' in out, 'VM 0: sshd client', f'sshd client: {out!r}')
    out = pc.cmd(f"sshd add '{PUB}'", 120)
    check('root\'s key added' in (out or ''), 'VM 0: sshd add the host\'s key', f'sshd add: {out!r}')
    out = pc.cmd(f"sshd add 'from=\"10.0.2.2\" {LPUB}'", 120)
    check('"from" is not an option this server takes' in (out or ''), 'VM 0: sshd add refuses an option Dropbear does not take (from=)',
          f'sshd add from=: {out!r}')
    out = pc.cmd(f"sshd add 'restrict {LPUB}'", 120)
    check('root\'s key added' in (out or '') and 'with its options' in (out or ''), 'VM 0: sshd add a key with an option (restrict)',
          f'sshd add restrict: {out!r}')
    out = pc.cmd(f"sshd add 'no-port-forwarding {LPUB}'", 120)
    check('its line now has these options' in (out or ''), 'VM 0: the same key with other options takes their place',
          f'sshd add no-port-forwarding: {out!r}')
    out = pc.cmd(f"sshd add 'no-port-forwarding {LPUB}'", 120)
    check('root has that key already' in (out or ''), 'VM 0: the same key and options again: there already', f'{out!r}')
    out = pc.cmd('cat /root/.ssh/authorized_keys', 60)
    lines = [l for l in (out or '').split('\n') if LBLOB in l]
    check(len(lines) == 1 and lines[0].startswith('no-port-forwarding ssh-ed25519 '),
          'VM 0: the limited key\'s one line: no-port-forwarding ssh-ed25519 ...', f'authorized_keys: {out!r}')

    # ---- b and c on, keys only; b's httpd ----
    t = time.time()
    out = pc.cmd('vm ssh b on -s', 600)
    times['vm ssh b on -s'] = time.time() - t
    bs = says(out, 'b')
    check(bs.count('root\'s key added') == 3 and 'with its options, to b' in (out or ''),
          'vm ssh b on -s: three keys given, the limited one with its option', f'vm ssh b on -s: {out!r}')
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', bs) is not None,
          f'vm ssh b on -s: on ({times["vm ssh b on -s"]:.1f} s)', f'vm ssh b on -s: {out!r}')
    out = pc.cmd('vm ssh c on -s', 600)
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', says(out, 'c')) is not None,
          'vm ssh c on -s', f'vm ssh c on -s: {out!r}')
    check(greets(P_B), 'b greets on 22 through the forward', 'b does not greet')
    check(greets(P_C), f'c greets at its lease {lease}', 'c does not greet')
    kb = os.path.join(OUT, 'known_b')
    kc = os.path.join(OUT, 'known_c')
    k0 = os.path.join(OUT, 'known_0')
    rc, so, se, t = ssh(P_B, kb, 'cat /root/.ssh/authorized_keys')
    lines = [l for l in so.split('\n') if LBLOB in l]
    check(rc == 0 and len(lines) == 1 and lines[0].startswith('no-port-forwarding ssh-ed25519 '),
          'b: the limited key came with its option (vm ssh carries it)', f'b\'s authorized_keys: {rc} {so!r} {se!r}')
    rc, so, se, t = ssh(P_B, kb, 'mkdir /tmp/www')
    check(rc == 0, 'b: mkdir /tmp/www', f'mkdir: {rc} {so!r} {se!r}')

    # ---- scp, the host's (scp -O) ----
    data = os.urandom(1 << 20)
    src = os.path.join(OUT, 's6.bin')
    open(src, 'wb').write(data)
    rc, se, t = scp(P_B, kb, src, 'root@127.0.0.1:/tmp/www/s6.bin')
    times['scp 1 MB to b'] = t
    check(rc == 0, f'scp -O 1 MB host -> b ({t:.1f} s)', f'scp to b: {rc} {se!r}')
    rc, so, se, t = ssh(P_B, kb, 'crc32 /tmp/www/s6.bin')
    check(crc_line(so, '/tmp/www/s6.bin') == (crc_of(data), len(data)),
          f'b: crc32 of the copy is the host\'s ({crc_of(data)}, {len(data)} bytes)', f'crc32 at b: {rc} {so!r} {se!r}')
    back = os.path.join(OUT, 's6.back')
    if os.path.exists(back): os.unlink(back)
    rc, se, t = scp(P_B, kb, 'root@127.0.0.1:/tmp/www/s6.bin', back)
    times['scp 1 MB from b'] = t
    got = open(back, 'rb').read() if os.path.exists(back) else b''
    check(rc == 0 and got == data, f'scp -O 1 MB b -> host: the same bytes, CRC {crc_of(got)} ({t:.1f} s)',
          f'scp from b: {rc} {se!r} ({len(got)} bytes, CRC {crc_of(got)})')

    # ---- scp, C4IX's own (Dropbear's: VM 0 <-> b, through dbclient) ----
    out = pc.cmd('dbclient -y root@10.4.0.2 echo hi-b', 900)
    check(out is not None and re.search(r'^hi-b$', out, re.M) is not None, 'VM 0: dbclient -y to b (its key known)', f'dbclient: {out!r}')
    out = pc.cmd('crc32 /bin/dropbearmulti', 60)
    mine = crc_line(out, '/bin/dropbearmulti')
    t = time.time()
    out = pc.cmd('scp /bin/dropbearmulti root@10.4.0.2:/tmp/db.bin', 900)
    times['C4IX scp to b'] = time.time() - t
    rc, so, se, _ = ssh(P_B, kb, 'crc32 /tmp/db.bin')
    there = crc_line(so, '/tmp/db.bin')
    check(mine is not None and there == mine,
          f'C4IX\'s scp VM 0 -> b: /bin/dropbearmulti\'s CRC at b is VM 0\'s ({mine[0] if mine else None}, {mine[1] if mine else 0} bytes, {times["C4IX scp to b"]:.1f} s)',
          f'C4IX scp to b: {out!r}; VM 0 {mine}, b {there} ({so!r} {se!r})')
    t = time.time()
    out = pc.cmd('scp root@10.4.0.2:/tmp/www/s6.bin /tmp/s6.bin', 900)
    times['C4IX scp from b'] = time.time() - t
    out = pc.cmd('crc32 /tmp/s6.bin', 60)
    check(crc_line(out, '/tmp/s6.bin') == (crc_of(data), len(data)),
          f'C4IX\'s scp b -> VM 0: the host\'s file, its CRC ({times["C4IX scp from b"]:.1f} s)', f'crc32 at VM 0: {out!r}')

    # ---- b's httpd; ssh -L to it ----
    out = pc.cmd('vm send b httpd -d -q /tmp/www', 60)
    time.sleep(3)
    rc, so, se, _ = ssh(P_B, kb, 'netstat')
    check(rc == 0 and re.search(r':80\b.*LISTEN', so) is not None, 'b: httpd listening on 80', f'netstat at b: {rc} {so!r}')
    p, errf = tunnel(P_B, kb, ['-L', f'127.0.0.1:{P_LB}:127.0.0.1:80'], tag='lb')
    tunnels.append(p)
    t = time.time()
    body = http_get(P_LB, '/s6.bin')
    times['-L 1 MB'] = time.time() - t
    check(body == data, f'ssh -L to b\'s own 127.0.0.1:80: httpd\'s 1 MB through it, the same bytes ({times["-L 1 MB"]:.1f} s)',
          f'-L to b: {None if body is None else len(body)} bytes; {open(errf).read()!r}')
    stop(p)

    # ---- through VM 0 to b's httpd (a pivot: b has no forward for 80) ----
    out = pc.cmd('sshd on -s', 600)
    check(out is not None and re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', out) is not None,
          'VM 0: sshd on -s', f'sshd on -s: {out!r}')
    check(greets(P_VM0), 'VM 0 greets on 22', 'VM 0 does not greet')
    rc, so, se, _ = ssh(P_B, kb, 'echo s6-page > /tmp/www/index.html')
    p, errf = tunnel(P_VM0, k0, ['-L', f'127.0.0.1:{P_L0}:10.4.0.2:80'], tag='l0')
    tunnels.append(p)
    body = http_get(P_L0, '/')
    check(body is not None and body.strip() == b's6-page', 'ssh -L through VM 0 to 10.4.0.2:80: b\'s page',
          f'-L through VM 0: {body!r}; {open(errf).read()!r}')
    stop(p)

    # ---- ssh -R to c: loopback only ----
    srv, hits = serve_token()
    p, errf = tunnel(P_C, kc, ['-R', f'0.0.0.0:8080:127.0.0.1:{P_H}'], tag='rc')
    tunnels.append(p)
    up = False
    for _ in range(60):
        if p.poll() is not None: break
        rc, so, se, _ = ssh(P_C, kc, 'netstat')
        if re.search(r'8080\b.*LISTEN', so): up = True; break
        time.sleep(2)
    check(up and p.poll() is None, 'ssh -R 0.0.0.0:8080 to c: the forward is up', f'-R: {p.poll()} {open(errf).read()!r} {so!r}')
    lst = [l for l in so.split('\n') if re.search(r'8080\b.*LISTEN', l)]
    check(len(lst) == 1 and '127.0.0.1:8080' in lst[0], 'c: netstat says 127.0.0.1:8080 (asked for 0.0.0.0: dropbear has no -a)',
          f'netstat at c: {lst!r}')
    rc, so, se, _ = ssh(P_C, kc, 'nc -w 10 127.0.0.1 8080')
    check(TOKEN.decode() in so, 'inside c, 127.0.0.1:8080 reaches the host\'s listener through -R', f'nc 127.0.0.1 8080: {rc} {so!r} {se!r}')
    n0 = hits[0]
    rc, so, se, _ = ssh(P_C, kc, f'nc -w 10 {lease} 8080')
    check(TOKEN.decode() not in so, f'inside c, its LAN address {lease}:8080 is refused', f'nc {lease} 8080: {rc} {so!r} {se!r}')
    got = connect_read(P_CR)
    check(TOKEN not in got, f'from the host, c\'s lease {lease}:8080 gets nothing', f'the host to {lease}:8080: {got!r}')
    check(hits[0] == n0, 'the host\'s listener was reached only from loopback', f'hits {hits[0]} (was {n0})')
    stop(p)

    # ---- the limited key (no-port-forwarding) at b ----
    rc, so, se, _ = ssh(P_B, kb, 'echo hi-limited', key=LKEY)
    check(rc == 0 and 'hi-limited' in so, 'the limited key logs in and runs a command', f'limited: {rc} {so!r} {se!r}')
    small = os.urandom(4096)
    sf = os.path.join(OUT, 'small.bin')
    open(sf, 'wb').write(small)
    rc, se, _ = scp(P_B, kb, sf, 'root@127.0.0.1:/tmp/small.bin', key=LKEY)
    rc2, so, se2, _ = ssh(P_B, kb, 'crc32 /tmp/small.bin', key=LKEY)
    check(rc == 0 and crc_line(so, '/tmp/small.bin') == (crc_of(small), len(small)), 'the limited key: scp still works (not a forward)',
          f'limited scp: {rc} {se!r} {so!r}')
    rc, so, se, _ = ssh(P_B, kb, 'echo x', key=LKEY, extra=['-o', 'ExitOnForwardFailure=yes', '-R', f'9090:127.0.0.1:{P_H}'])
    check(rc != 0 and 'x' not in so.split(), 'the limited key: its -R is refused (ExitOnForwardFailure)', f'limited -R: {rc} {so!r} {se!r}')
    p, errf = tunnel(P_B, kb, ['-L', f'127.0.0.1:{P_LX}:127.0.0.1:80'], key=LKEY, tag='lx')
    tunnels.append(p)
    got = None
    for _ in range(30):
        try:
            c = socket.create_connection(('127.0.0.1', P_LX), 5)
            c.sendall(b'GET /s6.bin HTTP/1.0\r\n\r\n')
            c.settimeout(60)
            got = b''
            while True:
                b = c.recv(65536)
                if not b: break
                got += b
            c.close()
            break
        except OSError:
            time.sleep(2)
    time.sleep(1)
    err = open(errf).read()
    check(got == b'' and re.search(r'prohibited|open failed', err) is not None,
          'the limited key: its -L connection is closed with nothing ("administratively prohibited")',
          f'limited -L: {None if got is None else got[:80]!r}; {err!r}')
    stop(p)
    rc, so, se, _ = ssh(P_B, kb, 'echo x', extra=['-o', 'ExitOnForwardFailure=yes', '-R', f'9090:127.0.0.1:{P_H}'])
    check(rc == 0 and 'x' in so.split(), 'the other key at b: its -R is taken', f'-R with the other key: {rc} {so!r} {se!r}')
finally:
    for p in tunnels: stop(p)
    if srv: srv.close()
    pc.off()
print(f'  time  {NAME}: ' + ', '.join(f'{k} {v:.1f} s' for k, v in times.items()), flush=True)
sys.exit(fail)
