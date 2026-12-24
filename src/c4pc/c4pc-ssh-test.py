#!/usr/bin/env python3
# c4pc-ssh-test.py -- SSH's S4 (docs/c4ix-ssh.md): SSH into the hypervisor's
# machines, in QEMU c4pc. test-c4pc-ssh.sh runs it for c4pc.elf (the 32-bit
# PC) and c4pc64.elf (the x86-64 one); both run the CD's 32-bit C4IX.
#
#   c4pc-ssh-test.py ELF OUT PORT
#
# The PC: ELF --hv --mmu in QEMU with KVM, its e1000 on QEMU's user network
# (slirp: a LAN whose DHCP leases each MAC its own address, 10.0.2.15 up,
# as test-c4pc-bridge.sh's PC C has it), VM 0 at its text console on COM1,
# which this program types at. The host's ports: PORT to the router's
# outside address 10.0.2.15 port 22, PORT+1 to its 2201, PORT+2 and PORT+3
# to 10.0.2.16 and .17 port 22 (a bridged machine's lease is one of them).
# The machines: VM 0, the control, inside (NAT, 10.4.0.1); b inside
# (10.4.0.2), reached from the host through `vm forward tcp 2201 b:22`; c
# bridged onto the LAN (vm create ... net=lan), reached at its own lease;
# d, C4IX's desktop, inside, whose console's shell vm ssh types at too.
# The client: OpenSSH's ssh with OUT/../client, an ed25519 key made by
# test-c4pc-ssh.sh, put on VM 0 with `sshd add` as a person's PuTTY key
# would be.
#
# The checks:
#   - a fresh boot: nothing on port 22 at VM 0, b or c (netstat, and from
#     the host through the forwards and at c's lease); sshd says off
#   - with no key on VM 0, `vm ssh b on` asks no password: b's sshd -n
#     refuses, and vm ssh says why; b still has nothing on 22
#   - VM 0: `sshd client` makes its dbclient key; `sshd add` the host's key
#   - `vm ssh b on -s` gives b both keys and turns it on, keys only; vm ssh
#     prints b's answer and where b is; `vm ssh b key` its fingerprint,
#     which is the one ssh is shown
#   - the host's ssh -> QEMU's forward -> the PC's 2201 -> b's 22 runs a
#     command, its status back
#   - `vm ssh c on -s`: the host's ssh reaches c at its own lease
#   - vm ssh d on -s and off: a desktop guest
#   - dbclient from VM 0 to b (10.4.0.2), with sshd client's key
#   - VM 0 turned on (sshd on -s, its forward tcp 22 control:22): a key
#     login; ssh -J through VM 0 to b (PuTTY's jump host, 0.77+)
#   - `vm ssh b off`: nothing on 22, the key kept (vm ssh b key); `vm ssh
#     b` says off; `vm ssh b on` (passwords and keys) asks nothing, since
#     root has a key there
import os, re, socket, subprocess, sys, threading, time

ELF, OUT, PORT = sys.argv[1], sys.argv[2], int(sys.argv[3])
NAME = os.path.basename(ELF)
P_VM0, P_B, P_L1, P_L2 = PORT, PORT + 1, PORT + 2, PORT + 3
CKEY = os.path.join(os.path.dirname(os.path.abspath(OUT)), 'client')
PUB = open(CKEY + '.pub').read().split()
PUB = PUB[0] + ' ' + PUB[1] + ' c4ix-test-ssh4'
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

# ---- the PC, and its COM1 ----
class PC:
    def __init__(s):
        s.sock = os.path.join(OUT, 'com1.sock')
        img = os.path.join(OUT, 'hd.img')
        for f in (s.sock, img):
            if os.path.exists(f): os.unlink(f)
        with open(img, 'wb') as f: f.truncate(512 << 20)
        fwd = (f'hostfwd=tcp:127.0.0.1:{P_VM0}-:22,hostfwd=tcp:127.0.0.1:{P_B}-:2201,'
               f'hostfwd=tcp:127.0.0.1:{P_L1}-10.0.2.16:22,hostfwd=tcp:127.0.0.1:{P_L2}-10.0.2.17:22')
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

    # typed, a byte at a time as a person would (the serial line takes
    # them as the PC reads them)
    def send(s, text):
        for ch in text.encode():
            s.c.sendall(bytes([ch]))
            time.sleep(0.004)

    # LINE typed at VM 0's shell, and its output up to the marker echo
    # prints after it; None if it never ended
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

# a vm ssh's lines from NAME (vm ssh prints "NAME: ..."; the guest's own
# console, "vmN NAME: ...", is apart)
MIRROR = re.compile(r'vm\d+ [^\s:]+: [^\n]*\n')
def says(out, name):
    return '\n'.join(l[len(name) + 2:] for l in (out or '').split('\n') if l.startswith(name + ': '))

def fingerprint(text):
    m = re.search(r'SHA256:[A-Za-z0-9+/]+', text or '')
    return m.group(0) if m else None

def listens_22(out):
    return any(re.search(r':22\b', l) and 'LISTEN' in l for l in (out or '').split('\n'))

# nothing greets at the host's PORT: QEMU takes the host's side of the
# connection and closes it when the PC refuses it (no SSH greeting)
def port_closed(port):
    try:
        c = socket.create_connection(('127.0.0.1', port), 30)
        c.settimeout(20)
        g = c.recv(64)
        c.close()
        return not g.startswith(b'SSH-')
    except (OSError, socket.timeout):
        return True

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

# ssh with the client's key, BatchMode: status, output, error, seconds
def ssh(port, known, command, host='127.0.0.1', jump=None):
    opts = ['-F', '/dev/null', '-o', 'GlobalKnownHostsFile=/dev/null',
            '-o', f'UserKnownHostsFile={known}', '-o', 'StrictHostKeyChecking=accept-new',
            '-o', 'ConnectTimeout=300', '-o', 'LogLevel=ERROR', '-o', 'BatchMode=yes', '-o', 'IdentitiesOnly=yes',
            '-i', CKEY, '-o', 'PreferredAuthentications=publickey']
    if jump:
        # the jump host's own options: the same key and known_hosts
        opts += ['-o', f'ProxyCommand=ssh -F /dev/null -o GlobalKnownHostsFile=/dev/null -o UserKnownHostsFile={known} '
                       f'-o StrictHostKeyChecking=accept-new -o BatchMode=yes -o IdentitiesOnly=yes -i {CKEY} '
                       f'-o LogLevel=ERROR -p {jump} -W %h:%p root@127.0.0.1']
    else:
        opts += ['-p', str(port)]
    env = dict(os.environ)
    env.pop('SSH_AUTH_SOCK', None)
    t = time.time()
    try:
        r = subprocess.run(['ssh'] + opts + [f'root@{host}', command], stdin=subprocess.DEVNULL,
                           capture_output=True, env=env, timeout=900)
    except subprocess.TimeoutExpired:
        return -1, '', 'timed out', time.time() - t
    return r.returncode, r.stdout.decode('latin-1').replace('\r', ''), r.stderr.decode('latin-1'), time.time() - t

def known_fps(known):
    r = subprocess.run(['ssh-keygen', '-lf', known], capture_output=True, text=True)
    return re.findall(r'SHA256:[A-Za-z0-9+/]+', r.stdout)

def timed(label, f):
    t = time.time()
    r = f()
    times[label] = time.time() - t
    return r

pc = PC()
try:
    # ---- the boot ----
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
    # d: C4IX's desktop (vm create's default system), whose console the
    # desktop leaves to its shell (--no-top): vm ssh types there too
    out = pc.cmd('vm create d 0 0', 600)
    check('vm up d starts it' in (out or ''), 'vm create d (a desktop guest)', f'vm create d: {out!r}')
    gtask = {}
    for g, n in (('b', 1), ('c', 2), ('d', 3)):
        pc.cmd(f'vm up {g}', 300)
        # a text console's boot unpacks its system in the background; a
        # desktop's waits for it (vfsload: "... as task N, and waiting")
        m = pc.expect(rf'^vm{n} {g}: .*unpacking \S+ (in the background )?as task (\d+)', 600)
        check(m is not None, f'{g} up', f'{g} never booted')
        if m and m.group(1): gtask[g] = m.group(2).decode()
    # the guests' system files unpacked before sshd runs there: their
    # consoles take the lines in order, so vm ssh's come after the wait
    for g in gtask: pc.cmd(f'vm send {g} wait {gtask[g]}', 60)
    out = pc.cmd('vm forward tcp 2201 b:22', 60)
    check('forwarded to b port 22' in (out or ''), 'vm forward tcp 2201 b:22', f'vm forward: {out!r}')
    out = pc.cmd('vm forward tcp 22 control:22', 60)
    check('forwarded to control port 22' in (out or ''), 'vm forward tcp 22 control:22', f'vm forward: {out!r}')
    # c's lease
    lease = None
    for _ in range(60):
        out = pc.cmd('vm net', 60)
        m = re.search(r'^2 c: bridge (10\.0\.2\.\d+)/24 .*lease', out or '', re.M)
        if m: lease = m.group(1); break
        time.sleep(2)
    check(lease in ('10.0.2.16', '10.0.2.17'), f'c bridged, its own lease ({lease})', f'c\'s lease: {lease} ({out!r})')
    P_C = P_L1 if lease == '10.0.2.16' else P_L2

    # ---- a fresh boot: nothing on 22 anywhere ----
    out = pc.cmd('netstat', 60)
    check(out is not None and not listens_22(out), 'a fresh boot: nothing listens on 22 at VM 0 (netstat)', f'netstat: {out!r}')
    for g, n in (('b', 1), ('c', 2)):
        pc.cmd(f'vm send {g} netstat', 60)
        time.sleep(5)
        gl = '\n'.join(l for l in pc.buf.decode('latin-1').split('\n') if l.startswith(f'vm{n} {g}: '))
        check(not listens_22(gl), f'a fresh boot: nothing listens on 22 at {g} (netstat)', f'{g} listens on 22')
    check(port_closed(P_VM0), 'a fresh boot: nothing answers at VM 0\'s 22 from the host (its forward)', 'VM 0 greets on 22')
    check(port_closed(P_B), 'a fresh boot: nothing answers at b\'s 22 from the host (the forward)', 'b greets on 22')
    check(port_closed(P_C), f'a fresh boot: nothing answers at c\'s lease {lease} port 22', 'c greets on 22')
    out = pc.cmd('sshd', 60)
    check('off at boot; not running' in (out or ''), 'VM 0: sshd says off', f'sshd: {out!r}')
    out = pc.cmd('vm ssh b', 300)
    check('off at boot; not running' in says(out, 'b'), 'vm ssh b: b says off', f'vm ssh b: {out!r}')

    # ---- no key on VM 0: vm ssh b on asks for no password ----
    out = pc.cmd('vm ssh b on', 300)
    check('no one could log in' in says(out, 'b') and 'stays off' in (out or ''),
          'vm ssh b on, with no key to give: b refuses, asks nothing, and vm ssh says why', f'vm ssh b on: {out!r}')
    out = pc.cmd('sshd on -n', 120)
    check('no one could log in' in (out or ''), 'VM 0: sshd on -n refuses where it would ask', f'sshd on -n: {out!r}')
    check(port_closed(P_B), 'b: still nothing on 22', 'b greets on 22')

    # ---- VM 0's keys: its dbclient key, and the host's ----
    out = timed('sshd client', lambda: pc.cmd('sshd client', 300))
    check(out is not None and re.search(r'^ssh-ed25519 AAAAC3NzaC1lZDI1NTE5\S+ root@\S+$', out, re.M),
          f'VM 0: sshd client makes its key for dbclient ({times["sshd client"]:.1f} s)', f'sshd client: {out!r}')
    out = pc.cmd('sshd add ' + PUB, 120)
    check('the key is added to /root/.ssh/authorized_keys' in (out or ''), 'VM 0: sshd add the host\'s key', f'sshd add: {out!r}')
    out = pc.cmd('sshd add ' + PUB, 120)
    check('that key is already in /root/.ssh/authorized_keys' in (out or ''), 'VM 0: sshd add the same key again: there already', f'sshd add: {out!r}')
    out = pc.cmd('sshd add ssh-rsa AAAAB3NzaC1yc2E x', 120)
    check('not an ed25519 public key' in (out or ''), 'VM 0: sshd add refuses an RSA key', f'sshd add rsa: {out!r}')

    # ---- vm ssh b on -s ----
    out = timed('vm ssh b on -s', lambda: pc.cmd('vm ssh b on -s', 600))
    bs = says(out, 'b')
    check(bs.count('the key is added to /root/.ssh/authorized_keys') == 2, 'vm ssh b on -s: both keys given (the host\'s, VM 0\'s dbclient\'s)', f'vm ssh b on -s: {out!r}')
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', bs) is not None,
          f'vm ssh b on -s: b\'s answer printed, on, keys only ({times["vm ssh b on -s"]:.1f} s)', f'vm ssh b on -s: {out!r}')
    check('vm: b is inside (nat 10.4.0.2): dbclient root@10.4.0.2 from here' in (out or ''), 'vm ssh b on -s: says where b is', f'{out!r}')
    out = pc.cmd('vm ssh b key', 300)
    fp_b = fingerprint(says(out, 'b'))
    check(fp_b is not None, f'vm ssh b key: {fp_b}', f'vm ssh b key: {out!r}')
    check(greets(P_B), 'b greets on 22 through the forward', 'b does not greet')
    kn = os.path.join(OUT, 'known_b')
    rc, so, se, t = ssh(P_B, kn, 'echo hi-b; exit 3')
    times['ssh b'] = t
    check(rc == 3 and 'hi-b' in so, f'host ssh -> QEMU -> the PC\'s 2201 -> b\'s 22: a command and its status ({t:.1f} s)',
          f'ssh b: {rc} {so!r} {se!r}')
    check(fp_b in known_fps(kn), 'the key ssh was shown is vm ssh b key\'s', f'known_b: {known_fps(kn)}')

    # ---- c, bridged, at its lease ----
    out = timed('vm ssh c on -s', lambda: pc.cmd('vm ssh c on -s', 600))
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', says(out, 'c')) is not None,
          f'vm ssh c on -s ({times["vm ssh c on -s"]:.1f} s)', f'vm ssh c on -s: {out!r}')
    check(f'vm: c\'s network: bridge {lease}/24' in (out or ''), 'vm ssh c on -s: says c\'s address', f'{out!r}')
    out = pc.cmd('vm ssh c key', 300)
    fp_c = fingerprint(says(out, 'c'))
    check(fp_c is not None and fp_c != fp_b, f'c\'s key is its own ({fp_c})', f'c\'s key: {fp_c}')
    kn = os.path.join(OUT, 'known_c')
    rc, so, se, t = ssh(P_C, kn, 'echo hi-c')
    times['ssh c'] = t
    check(rc == 0 and 'hi-c' in so, f'host ssh -> c at its own lease {lease} ({t:.1f} s)', f'ssh c: {rc} {so!r} {se!r}')
    check(fp_c in known_fps(kn), 'the key ssh was shown is vm ssh c key\'s', f'known_c: {known_fps(kn)}')

    # ---- d, a desktop guest: its console's shell takes vm ssh's line ----
    out = timed('vm ssh d on -s', lambda: pc.cmd('vm ssh d on -s', 600))
    check(re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', says(out, 'd')) is not None,
          f'vm ssh d on -s, a desktop guest ({times["vm ssh d on -s"]:.1f} s)', f'vm ssh d on -s: {out!r}')
    out = pc.cmd('vm ssh d off', 300)
    check('sshd: stopped the server' in says(out, 'd'), 'vm ssh d off', f'vm ssh d off: {out!r}')

    # ---- dbclient from VM 0 to b ----
    t = time.time()
    out = pc.cmd('dbclient -y root@10.4.0.2 echo hi-dbclient', 900)
    times['dbclient b'] = time.time() - t
    check(out is not None and re.search(r'^hi-dbclient$', out, re.M) is not None,
          f'dbclient from VM 0 to b (10.4.0.2), sshd client\'s key ({times["dbclient b"]:.1f} s)', f'dbclient: {out!r}')
    check(fp_b is not None and fp_b[7:] in (out or ''), 'dbclient was shown b\'s key (-y: accepted, its fingerprint printed)', f'dbclient: {out!r}')

    # ---- VM 0 on ----
    out = timed('sshd on -s (VM 0)', lambda: pc.cmd('sshd on -s', 600))
    check(out is not None and re.search(r'sshd: on: listening on port 22 \(task \d+\), keys only', out) is not None,
          f'VM 0: sshd on -s ({times["sshd on -s (VM 0)"]:.1f} s)', f'sshd on -s: {out!r}')
    out = pc.cmd('sshd key', 120)
    fp_0 = fingerprint(out)
    check(fp_0 is not None and fp_0 not in (fp_b, fp_c), f'VM 0\'s key is its own ({fp_0})', f'sshd key: {out!r}')
    check(greets(P_VM0), 'VM 0 greets on 22 (vm forward tcp 22 control:22)', 'VM 0 does not greet')
    kn = os.path.join(OUT, 'known_0')
    rc, so, se, t = ssh(P_VM0, kn, 'echo hi-0; vm')
    times['ssh VM 0'] = t
    check(rc == 0 and 'hi-0' in so and re.search(r'\bb\b', so), f'host ssh -> VM 0, a key login, its vm commands ({t:.1f} s)',
          f'ssh VM 0: {rc} {so!r} {se!r}')
    check(fp_0 in known_fps(kn), 'the key ssh was shown is VM 0\'s sshd key\'s', f'known_0: {known_fps(kn)}')
    rc, so, se, t = ssh(None, kn, 'echo hi-jump', host='10.4.0.2', jump=P_VM0)
    times['ssh -J VM 0 b'] = t
    check(rc == 0 and 'hi-jump' in so, f'ssh through VM 0 as a jump host to b at 10.4.0.2 ({t:.1f} s)',
          f'ssh -J: {rc} {so!r} {se!r}')

    # ---- vm ssh b off, then on with passwords too ----
    out = pc.cmd('vm ssh b off', 300)
    check('sshd: off; the host key is kept' in says(out, 'b'), 'vm ssh b off', f'vm ssh b off: {out!r}')
    time.sleep(2)
    check(port_closed(P_B), 'b: nothing on 22 after vm ssh b off', 'b still greets on 22')
    out = pc.cmd('vm ssh b', 300)
    check('off at boot; not running' in says(out, 'b'), 'vm ssh b: off', f'vm ssh b: {out!r}')
    out = pc.cmd('vm ssh b key', 300)
    check(fingerprint(says(out, 'b')) == fp_b, 'vm ssh b key: the key kept', f'vm ssh b key: {out!r}')
    out = pc.cmd('vm ssh b on', 600)
    bs = says(out, 'b')
    check('that key is already in /root/.ssh/authorized_keys' in bs and re.search(r'sshd: on: listening on port 22 \(task \d+\), passwords and keys', bs)
          and 'New password' not in (out or ''),
          'vm ssh b on: passwords and keys, nothing asked (root has a key there)', f'vm ssh b on: {out!r}')
    out = pc.cmd('vm ssh b off', 300)
    check('sshd: off' in says(out, 'b'), 'vm ssh b off again', f'vm ssh b off: {out!r}')
    out = pc.cmd('vm ssh nosuch on', 60)
    check('vm: no machine nosuch' in (out or ''), 'vm ssh: no such machine', f'{out!r}')
    out = pc.cmd('vm ssh control on', 60)
    check('is this machine' in (out or ''), 'vm ssh control: sshd here instead', f'{out!r}')
finally:
    pc.off()
print(f'  time  {NAME}: ' + ', '.join(f'{k} {v:.1f} s' for k, v in times.items()), flush=True)
sys.exit(fail)
