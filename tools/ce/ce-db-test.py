#!/usr/bin/env python3
# ce-db-test.py -- cedb (docs/codeengine.md) in C4IX on c4pc-host64w, asked
# from this host. test-ce-db.sh runs it:
#
#   ce-db-test.py RUN KERNEL DISK OUT UDP TCP STORE [CEDB]
#
# RUN is c4pc-host64w, KERNEL and DISK the system to boot, OUT where the
# machine's console and drives go, STORE a CES1 store the host importer
# wrote. The store goes onto an ext2 disk (mke2fs -d) that the machine
# mounts at /var/ce/db, as one installed with the ce component would. The
# machine runs at 200 MHz with the MMU, its console this program's pipes,
# its card on a UDP cable to a QEMU with no machine whose user network
# forwards 127.0.0.1:TCP to the machine's 10.4.0.2:7070 (exporter-test.py's
# way in). tools/ce/ce-dbtest.mjs then asks cedb through it and compares
# every answer with tools/ce/ce-oracle.mjs's.
#
# First boot: cedb off and not running; cedb -1 answering at the console;
# cedb -d serving; /bin/c4sp running test-ce-lisp's probe (tools/ce/
# probe-ce.lisp) against it, to probe-ce.txt byte for byte; the whole
# comparison. Then ceapi (src/c4ix/ce/api.lisp, M1.4): the native c4sp on
# this host runs it against cedb through the forwarded port, every answer
# the oracle's (tools/ce/ce-apitest.mjs run); /bin/c4sp runs it in the
# machine on the same requests, its output the same bytes (crc32); and it
# is timed there in the machine's cycles, a list of functions and the
# largest function, over a run that asks nothing. Booted again, the same disk:
# cedb on (its line in /etc/rc), the quick comparison, cedb off and
# nothing on the port.
#
# CEDB, for working on cedb itself: an image of it to run from the store's
# disk in place of /bin/cedb (copied there); the first boot alone, cedb -f.
import os, re, socket, subprocess, sys, threading, time, shutil, zlib

RUN, KERNEL, DISK, OUT = sys.argv[1:5]
UDP, TCP = int(sys.argv[5]), int(sys.argv[6])
STORE = sys.argv[7]
DEV = sys.argv[8] if len(sys.argv) > 8 else None
HERE = os.path.dirname(os.path.abspath(__file__))
API = os.path.join(HERE, '..', '..', 'src', 'c4ix', 'ce', 'api.lisp')
C4SP = os.path.join(HERE, '..', '..', 'c4sp')
fail = 0

def ok(m): print(f'  ok    64: {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  64: {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

class Machine:
    def __init__(s, name, keep, disk):
        s.dir = os.path.join(OUT, name)
        os.makedirs(s.dir, exist_ok=True)
        s.log = open(os.path.join(s.dir, 'console.out'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        s.qemu = subprocess.Popen(['qemu-system-x86_64', '-M', 'none', '-nodefaults', '-display', 'none',
            '-netdev', f'user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,'
                       f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:7070',
            '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 1},'
                       f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP}',
            '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
            stdout=open(os.path.join(s.dir, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '128', '-i',
               '--net', f'udp:{UDP}:{UDP + 1}', '--net-id', '1', '-d', DISK, '-w', keep, '--disk', disk, KERNEL]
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

    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        s.send(f'{line} ; echo @@{s.n}')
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
        s.qemu.terminate(); s.qemu.wait()
        s.log.close()

def nothing_there():
    try:
        c = socket.create_connection(('127.0.0.1', TCP), timeout=10)
        c.settimeout(10)
        c.sendall(b'PING\n')
        got = c.recv(100)
        c.close()
        return not got
    except OSError:
        return True

def compare(*extra):
    r = subprocess.run(['node', os.path.join(HERE, 'ce-dbtest.mjs'), '127.0.0.1', str(TCP), STORE, '--label', '64: ', *extra])
    if r.returncode: bad('cedb\'s answers (above)')

def ceapi(m):
    # the native c4sp, here, to cedb there: every answer the oracle's
    host = os.path.join(OUT, 'api-host.out')
    r = subprocess.run(['node', os.path.join(HERE, 'ce-apitest.mjs'), 'run', f'127.0.0.1:{TCP}', STORE, host,
                        '--c4sp', C4SP, '--api', API, '--label', '64: '])
    if r.returncode: bad('ceapi\'s answers (above)'); return
    want = open(host, 'rb').read()
    # /bin/c4sp, there, on the same requests: the same bytes
    n = len(open(os.path.join(OUT, 'api-req', 'api-req.txt'), 'rb').read().splitlines())
    out = m.cmd('c4sp /var/ce/db/api.lisp < /var/ce/db/api-req.txt > /tmp/api.out ; crc32 /tmp/api.out', 1800)
    g = re.search(r'^([0-9a-f]{8}) (\d+) ', out or '', re.M)
    check(g is not None and int(g.group(1), 16) == zlib.crc32(want) and int(g.group(2)) == len(want),
          f'/bin/c4sp: ceapi to cedb in the machine, {n} requests, the same {len(want)} bytes as the native run',
          f'/bin/c4sp: ceapi printed {out!r}; the native run {zlib.crc32(want):08x} {len(want)}')
    m.cmd('rm /tmp/api.out')
    # what a request costs in the machine: ceapi and cedb together
    run = 'cycles ; c4sp /var/ce/db/api.lisp < /var/ce/db/{} > /tmp/t.out'
    out = m.cmd(' ; '.join([run.format('api-none.req'), run.format('api-funcs.req'), run.format('api-func.req'), 'cycles']), 900)
    c = [int(x) for x in re.findall(r'userland reached at (\d+) cycles', out or '')]
    if not check(len(c) == 4, 'timed in the machine', f'cycles: {out!r}'): return
    start = c[1] - c[0]
    funcs = (c[2] - c[1] - start) / 20
    func = (c[3] - c[2] - start) / 10
    ok(f'per request, ceapi and cedb: /api/funcs (50 functions) {funcs / 1e6:.1f} M cycles, '
       f'/api/func (the largest function) {func / 1e6:.1f} M cycles; c4sp starting {start / 1e6:.1f} M cycles')
    m.cmd('rm /tmp/t.out')

def store_disk():
    # the store at the disk's root, and room to spare
    os.makedirs(OUT, exist_ok=True)
    disk = os.path.join(OUT, 'store.img')
    size = 0
    for d, _, fs in os.walk(STORE):
        for f in fs: size += os.path.getsize(os.path.join(d, f))
    # beside the store: c4sp's probe and its input (test-ce-lisp's), ceapi
    # and its requests (ce-apitest.mjs write), and the cedb being worked on
    req = os.path.join(OUT, 'api-req')
    subprocess.run(['node', os.path.join(HERE, 'ce-apitest.mjs'), 'write', req, STORE], check=True)
    extra = [os.path.join(HERE, 'probe-ce.lisp'), os.path.join(HERE, 'probe-ce.in'), API] + \
            [os.path.join(req, f) for f in ('api-req.txt', 'api-funcs.req', 'api-func.req', 'api-none.req')] + ([DEV] if DEV else [])
    for f in extra: shutil.copy(f, os.path.join(STORE, 'cedb.c4r' if f == DEV else os.path.basename(f)))
    mb = size * 13 // 10 // 1048576 + 32
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-d', STORE, disk, f'{mb}M'], check=True)
    for f in extra: os.remove(os.path.join(STORE, 'cedb.c4r' if f == DEV else os.path.basename(f)))
    print(f'  ---   64: the store on an ext2 disk of {mb} MB ({size / 1048576:.0f} MB in it)', flush=True)
    return disk

def mount(m):
    m.cmd('mkdir /var/ce')
    m.cmd('mkdir /var/ce/db')
    m.cmd('mount hd0 /var/ce/db')
    out = m.cmd('cat /var/ce/db/MANIFEST')
    return check(out is not None and out.startswith('CES1\nbuild '), 'the store mounted at /var/ce/db (hd0, ext2)', f'/var/ce/db/MANIFEST: {out!r}')

def main():
    keep = os.path.join(OUT, 'keep')
    disk = store_disk()
    cedb = '/var/ce/db/cedb.c4r' if DEV else 'cedb'

    print('  ---   64: first boot', flush=True)
    m = Machine('b1', keep, disk)
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        if not mount(m): return
        if not DEV:
            out = m.cmd('cedb')
            check(out is not None and 'off at boot' in out and 'not running' in out, 'cedb: off at boot, not running', f'cedb: {out!r}')
            check(nothing_there(), 'nothing answers on 7070 from outside', 'something answered on 7070')
        out = m.cmd(f'{cedb} -1 PING "FUNCS image=0 count=1"')
        check(out is not None and re.search(r'^200 \d+\n\{"cedb":1,"backend":"ces1","build":\d+\}$', out, re.M) and
              re.search(r'^200 \d+\n\{"build":\d+,"image":0,"total":\d+,"start":0,"items":\[\{"id":0,', out, re.M),
              'cedb -1: answers at the console', f'cedb -1: {out!r}')
        if DEV: out = m.cmd(f'{cedb} -f > /tmp/cedb.out & true')
        else:
            out = m.cmd('cedb -d')
            check(out is not None and re.search(r'cedb: serving /var/ce/db on TCP port 7070, task \d+', out), 'cedb -d: serving', f'cedb -d: {out!r}')
        time.sleep(3)
        out = m.cmd('netstat')
        check(out is not None and re.search(r':7070\s.*LISTEN', out), 'netstat: listening on 7070', f'netstat: {out!r}')
        # c4sp in C4IX (M1.3): test-ce-lisp's probe, to cedb on this machine
        if not DEV or os.environ.get('CE_C4SP'):
            want = open(os.path.join(HERE, 'probe-ce.txt'), encoding='latin-1').read()
            # its PING names the store's newest build (fake-cedb's is 1; test-ce-db's store has three)
            newest = max(int(l.split()[1]) for l in open(os.path.join(STORE, 'MANIFEST'), encoding='latin-1').read().split('\n')[1:] if l)
            want = want.replace('"build":1}', f'"build":{newest}}}')
            out = m.cmd('C4SP_PROBE=yes c4sp /var/ce/db/probe-ce.lisp 7070 < /var/ce/db/probe-ce.in', 120)
            check(out == want, f'/bin/c4sp: the probe to cedb, probe-ce.txt ({len(want.splitlines())} lines: escapes, io:, net:, json:)',
                  f'/bin/c4sp: the probe printed {out!r}')
        compare()
        if not DEV or os.environ.get('CE_C4SP'):
            ceapi(m)
        if not DEV:
            out = m.cmd('cedb off')
            check(out is not None and 'stopped' in out, 'cedb off: stopped', f'cedb off: {out!r}')
        m.cmd('umount /var/ce/db')
    finally:
        m.off()
    if DEV: return

    print('  ---   64: booted again', flush=True)
    m = Machine('b2', keep, disk)
    try:
        if not check(m.ready(), 'booted, from the copy kept on drive 1', 'never booted'): return
        if not mount(m): return
        out = m.cmd('cedb on', 300)
        check(out is not None and re.search(r'cedb: on: /var/ce/db on TCP port 7070', out), 'cedb on: serving', f'cedb on: {out!r}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and re.search(r'^cedb -d$', out, re.M), '/etc/rc has "cedb -d"', f'/etc/rc: {out!r}')
        compare('--quick')
        out = m.cmd('cedb off', 300)
        check(out is not None and 'stopped' in out and 'not started at boot' in out, 'cedb off: stopped, out of /etc/rc', f'cedb off: {out!r}')
        check(nothing_there(), 'nothing answers on 7070', 'something answered on 7070')
        out = m.cmd('cat /etc/rc')
        check(out is not None and 'cedb' not in out, '/etc/rc has no cedb line', f'/etc/rc: {out!r}')
    finally:
        m.off()

main()
sys.exit(fail)
