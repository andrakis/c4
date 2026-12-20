#!/usr/bin/env python3
# ce-hostnet-test.py -- the code engine on two machines (docs/codeengine.md,
# "ce", roles; plan-codeengine M2.3), 64-bit C4IX on two c4pc-host64w,
# asked from this host. test-ce-hostnet.sh runs it:
#
#   ce-hostnet-test.py RUN KERNEL DISK OUT UDP TCP STORE
#
# RUN is c4pc-host64w, KERNEL and DISK the system both boot (from its root
# archive), OUT where their consoles and drives go, STORE a CES1 store the
# host importer wrote, which goes onto an ext2 disk, db's hd0.
#
# The network: a learning switch here (a thread: a frame goes to the port
# its destination MAC was last seen on, a broadcast or an unknown one to
# all), its three ports UDP cables to web (--net-id 1, 10.4.0.2), db
# (--net-id 2, 10.4.0.3, vm2 on the cable) and a QEMU with no machine
# (-M none) whose user network forwards 127.0.0.1:TCP to web's port 80.
# (Not QEMU's hub alone: slirp takes every frame a hub gives it, and
# answered web's connections to db with a reset.)
#
# db: ce on --disk hd0 --roles db (cedb alone). web: ce on --roles api,web
# --cedb vm2:7070 (ceapi asking db's cedb, and the page). From this host,
# through web: the page, and a third of ce-requests.mjs's quick list, each
# answer ce-oracle.mjs's. db's cedb stopped: /api/ answers 502, the page
# still 200. db's cedb started again: answers again, a sample compared.
# ce off on both.
import os, re, select, socket, subprocess, sys, threading, time, urllib.request

RUN, KERNEL, DISK, OUT = sys.argv[1:5]
UDP, TCP = int(sys.argv[5]), int(sys.argv[6])
STORE = sys.argv[7]
HERE = os.path.dirname(os.path.abspath(__file__))
WWW = os.path.join(HERE, '..', '..', 'src', 'c4ix', 'ce', 'www')
fail = 0

def ok(m): print(f'  ok    {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

class Machine:
    # ID on the cable; LPORT/PPORT its card's UDP ports (QEMU's end at PPORT)
    def __init__(s, name, nid, lport, pport, disk=None):
        s.name = name
        s.dir = os.path.join(OUT, name)
        os.makedirs(s.dir, exist_ok=True)
        s.log = open(os.path.join(s.dir, 'console.out'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '128', '-i',
               '--net', f'udp:{lport}:{pport}', '--net-id', str(nid), '-d', DISK, '-w', os.path.join(s.dir, 'keep')]
        if disk: cmd += ['--disk', disk]
        s.p = subprocess.Popen(cmd + [KERNEL], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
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

    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        s.p.stdin.write(f'{line} ; echo @@{s.n}\n'.encode())
        s.p.stdin.flush()
        m = s.expect(rf'^@@{s.n}\r?$', timeout)
        if not m: return None
        out = s.buf[start:m.start()].decode('latin-1').replace('\r', '')
        echo = f'{line} ; echo @@{s.n}\n'
        i = out.find(echo)
        return out[i + len(echo):] if i >= 0 else out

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
        s.log.close()

def get(path, timeout=60):
    try:
        with urllib.request.urlopen(f'http://127.0.0.1:{TCP}{path}', timeout=timeout) as r:
            return r.status, r.headers.get('Content-Type', ''), r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get('Content-Type', ''), e.read()
    except OSError as e:
        return 0, '', str(e).encode()

def apitest(*extra):
    r = subprocess.run(['node', os.path.join(HERE, 'ce-apitest.mjs'), 'http', f'127.0.0.1:{TCP}', STORE, '--label', 'web: ', *extra])
    if r.returncode: bad('the answers through web (above)')
    return r.returncode == 0

def the_page():
    st, ty, body = get('/ce/')
    want = open(os.path.join(WWW, 'index.html'), 'rb').read()
    return st == 200 and body == want

def store_disk():
    disk = os.path.join(OUT, 'store.img')
    size = 0
    for d, _, fs in os.walk(STORE):
        for f in fs: size += os.path.getsize(os.path.join(d, f))
    mb = size * 13 // 10 // 1048576 + 32
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-d', STORE, disk, f'{mb}M'], check=True)
    return disk

# the switch: port k's socket at 127.0.0.1:LOCAL[k], its machine's card at PEER[k]
def switch(local, peer, stop):
    socks = []
    for l in local:
        so = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        so.bind(('127.0.0.1', l))
        socks.append(so)
    where = {}
    while not stop.is_set():
        r, _, _ = select.select(socks, [], [], 0.5)
        for so in r:
            f, _ = so.recvfrom(65536)
            k = socks.index(so)
            if len(f) < 14: continue
            where[f[6:12]] = k
            to = where.get(f[0:6])
            for j in ([to] if to is not None and not (f[0] & 1) else range(len(socks))):
                if j != k: socks[j].sendto(f, ('127.0.0.1', peer[j]))
    for so in socks: so.close()

def main():
    os.makedirs(OUT, exist_ok=True)
    disk = store_disk()
    stop = threading.Event()
    threading.Thread(target=switch, args=([UDP + 1, UDP + 3, UDP + 5], [UDP, UDP + 2, UDP + 4], stop), daemon=True).start()
    qemu = subprocess.Popen(['qemu-system-x86_64', '-M', 'none', '-nodefaults', '-display', 'none',
        # (dns away from .3, db's address)
        '-netdev', f'user,id=u,net=10.4.0.0/24,host=10.4.0.254,dns=10.4.0.253,dhcpstart=10.4.0.100,restrict=on,'
                   f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:80',
        '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 4},'
                   f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP + 5}',
        '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
        stdout=open(os.path.join(OUT, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
    web = Machine('web', 1, UDP, UDP + 1)
    db = Machine('db', 2, UDP + 2, UDP + 3, disk)
    try:
        r = [None, None]
        ts = [threading.Thread(target=lambda i=i, mm=mm: r.__setitem__(i, mm.ready())) for i, mm in enumerate((web, db))]
        for t in ts: t.start()
        for t in ts: t.join()
        if not check(all(r), 'web and db booted, their systems unpacked', f'booted: web {r[0]}, db {r[1]}'): return
        out = db.cmd('ce on --disk hd0 --roles db', 300)
        check(out is not None and 'cedb on port 7070 (roles db)' in out and 'the page at' not in out,
              'db: ce on --disk hd0 --roles db: cedb alone', f'db: ce on: {out!r}')
        out = db.cmd('ce')
        check(out is not None and 'roles db;' in out and re.search(r'cedb running, task \d+', out) and 'httpd not running' in out and 'holds 1 build' in out,
              'db: ce: cedb running, no httpd, the store\'s one build', f'db: ce: {out!r}')
        out = web.cmd('ce on --roles api,web --cedb vm2:7070', 300)
        check(out is not None and 'the page at http://THIS:80/ce/, its API at /api/' in out and 'asks the cedb at vm2:7070' in out,
              'web: ce on --roles api,web --cedb vm2:7070: httpd, ceapi asking db', f'web: ce on: {out!r}')
        out = web.cmd('ce')
        check(out is not None and 'cedb not running' in out and re.search(r'httpd running, task \d+', out) and 'vm2:7070' in out,
              'web: ce: httpd running, no cedb of its own', f'web: ce: {out!r}')
        out = web.cmd('cat /etc/rc ; cat /var/ce/ce.conf')
        check(out is not None and re.search(r'^ce start$', out, re.M) and re.search(r'^roles = api,web$', out, re.M) and re.search(r'^cedb = vm2:7070$', out, re.M),
              'web: /etc/rc "ce start"; ce.conf roles api,web, cedb vm2:7070', f'web: {out!r}')
        time.sleep(2)
        check(the_page(), 'the page at /ce/ through web', f'/ce/: {get("/ce/")[:2]}')
        if not apitest('--every', '3'):
            out = web.cmd('ping -c 1 vm2 ; echo PING | nc -w 5 vm2 7070 ; echo PING | nc -w 5 10.4.0.3 7070', 120)
            print(f'        web to db: {out!r}', flush=True)
            out = db.cmd('echo PING | nc -w 5 127.0.0.1 7070 ; echo PING | nc -w 5 10.4.0.3 7070 ; netstat', 120)
            print(f'        db itself: {out!r}', flush=True)
        # db's cedb stopped: the API fails, the page does not
        out = db.cmd('ce stop', 120)
        check(out is not None and 'stopped cedb' in out, 'db: ce stop: cedb stopped', f'db: ce stop: {out!r}')
        codes = [get(p, 120)[0] for p in ('/api/ping', '/api/builds', '/api/images')]
        check(codes == [502, 502, 502], f'with db\'s cedb stopped, /api/ answers 502 ({codes})', f'with db\'s cedb stopped: {codes}')
        check(the_page(), 'and the page still 200', f'/ce/ with db down: {get("/ce/")[:2]}')
        out = db.cmd('ce start', 300)
        check(out is not None and 'cedb on port 7070' in out, 'db: ce start: cedb again', f'db: ce start: {out!r}')
        end = time.time() + 60
        st = 0
        while time.time() < end:
            st = get('/api/ping', 30)[0]
            if st == 200: break
            time.sleep(2)
        check(st == 200, f'db back: /api/ping answers again ({60 - max(0, int(end - time.time()))} s)', f'db back: /api/ping {st} after 60 s')
        apitest('--every', '10')
        out = web.cmd('ce off', 300)
        check(out is not None and 'stopped httpd' in out and 'not started at boot' in out, 'web: ce off', f'web: ce off: {out!r}')
        out = db.cmd('ce off', 300)
        check(out is not None and 'stopped cedb' in out and 'not started at boot' in out, 'db: ce off', f'db: ce off: {out!r}')
    finally:
        web.off(); db.off()
        qemu.terminate(); qemu.wait()
        stop.set()

main()
sys.exit(fail)
