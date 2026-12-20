#!/usr/bin/env python3
# codeengine-test.py -- the code engine whole (docs/codeengine.md, M1.6) in
# 64-bit C4IX on c4pc-host64w, asked from this host. test-codeengine.sh
# runs it:
#
#   codeengine-test.py RUN KERNEL DISK OUT UDP TCP STORE TREE REV MADE IMGG
#
# RUN is c4pc-host64w, KERNEL and DISK the system to boot (booted from its
# root archive, as the quick tests are), OUT where the machine's console
# and drives go. TREE goes onto an ext2 disk, hd0: a store of build 1 (the
# 64-bit disk's programs) the host importer wrote, and b2/, build 2's images
# (the 32-bit disk's programs) and sources, for ce import in the machine.
# STORE is the oracle's: build 1, and build 2 imported on the host from b2/
# with REV, MADE and IMGG. The machine runs at 200 MHz with the MMU in
# 256 MB (ceimport holds a build's tables), its card on
# a UDP cable to a QEMU with no machine whose user network forwards
# 127.0.0.1:TCP to the machine's port 80 (ce-db-test.py's way in).
#
# First boot: ce off; ce on --disk hd0, its line in /etc/rc in place of
# cedb's and httpd's; ce import of build 2, build 1's files unchanged; the
# page at /ce/ through /var/www/ce, its files the tree's; every endpoint
# through httpd, for build 2 and a third of them for build 1 (ce-apitest.mjs http: ce-requests.mjs's
# quick list, each answer ce-oracle.mjs's); the machine's memory after 500
# and after 3,000 requests (ceapi, a pipe child that lives as long as
# httpd, must not grow); hload in the machine, 8 at once from 4 threads,
# on a list and a function, and a sample compared again. Booted again: ce
# start from /etc/rc, a sample compared; ce off, and nothing on port 80.
import os, re, socket, subprocess, sys, threading, time, urllib.request

RUN, KERNEL, DISK, OUT = sys.argv[1:5]
UDP, TCP = int(sys.argv[5]), int(sys.argv[6])
STORE, TREE, REV, MADE, IMGG = sys.argv[7:12]
HERE = os.path.dirname(os.path.abspath(__file__))
WWW = os.path.join(HERE, '..', '..', 'src', 'c4ix', 'ce', 'www')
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
                       f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:80',
            '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 1},'
                       f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP}',
            '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
            stdout=open(os.path.join(s.dir, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '256', '-i',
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

def get(path, timeout=60):
    try:
        with urllib.request.urlopen(f'http://127.0.0.1:{TCP}{path}', timeout=timeout) as r:
            return r.status, r.headers.get('Content-Type', ''), r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get('Content-Type', ''), e.read()
    except OSError as e:
        return 0, '', str(e).encode()

def nothing_there():
    try:
        c = socket.create_connection(('127.0.0.1', TCP), timeout=10)
        c.settimeout(10)
        c.sendall(b'GET /ce/ HTTP/1.0\r\n\r\n')
        got = c.recv(100)
        c.close()
        return not got
    except OSError:
        return True

def apitest(*extra, build=None):
    b = ['--build', str(build), '--label', f'64, build {build}: '] if build else ['--label', '64: ']
    r = subprocess.run(['node', os.path.join(HERE, 'ce-apitest.mjs'), 'http', f'127.0.0.1:{TCP}', STORE, *b, *extra])
    if r.returncode: bad('the answers through httpd (above)')
    return r.returncode == 0

def store_disk():
    os.makedirs(OUT, exist_ok=True)
    disk = os.path.join(OUT, 'store.img')
    size = 0
    # TREE, and room for build 2's snapshot, which ce import writes there
    for top in (TREE, os.path.join(STORE, 'snap', '2')):
        for d, _, fs in os.walk(top):
            for f in fs: size += os.path.getsize(os.path.join(d, f))
    mb = size * 13 // 10 // 1048576 + 32
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-d', TREE, disk, f'{mb}M'], check=True)
    print(f'  ---   64: the store on an ext2 disk of {mb} MB ({size / 1048576:.0f} MB in it)', flush=True)
    return disk

def inuse(m):
    out = m.cmd('cat /proc/meminfo') or ''
    v = dict((k, int(n)) for k, n in re.findall(r'^(\w+) (\d+)$', out, re.M))
    return v['used'] - v.get('cached', 0) if 'used' in v else None

def the_page():
    good = True
    for name, path in (('index.html', '/ce/'), ('ce.js', '/ce/ce.js'), ('ce-lib.js', '/ce/ce-lib.js'), ('ce.css', '/ce/ce.css')):
        st, ty, body = get(path)
        want = open(os.path.join(WWW, name), 'rb').read()
        if st != 200 or body != want:
            good = False
            bad(f'{path}: {st} {ty}, {len(body)} bytes; src/c4ix/ce/www/{name} has {len(want)}')
    if good: ok('the page: /ce/ (index.html), ce.js, ce-lib.js and ce.css, as the tree has them, through /var/www/ce')
    st, ty, body = get('/api')
    check(st == 200 and ty.startswith('application/json') and b'"endpoints"' in body, '/api: the endpoints, as JSON', f'/api: {st} {ty} {body[:120]!r}')

def main():
    keep = os.path.join(OUT, 'keep')
    disk = store_disk()
    from_tree = subprocess.run(['node', '-e', f'''
        import("{os.path.join(HERE, 'ce-oracle.mjs')}").then(async ({{ Oracle }}) => {{
          const {{ biggest }} = await import("{os.path.join(HERE, 'ce-requests.mjs')}");
          const o = new Oracle("{STORE}"), T = o.snap(o.live.at(-1).id).tables, b = biggest(o);
          const mid = [...T.funcs].sort((x, y) => x.words - y.words)[T.funcs.length >> 1];
          console.log(b.image, mid.id, mid.words);
        }})'''], capture_output=True, text=True)
    image, mid, words = (from_tree.stdout.split() + ['0', '0', '0'])[:3]

    print('  ---   64: first boot', flush=True)
    m = Machine('b1', keep, disk)
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        out = m.cmd('ce')
        check(out is not None and 'off at boot' in out and 'cedb not running' in out, 'ce: off at boot, not running', f'ce: {out!r}')
        # an /etc/rc longer than any one buffer of ce's, its last line kept through ce on and ce off
        nums = ' '.join(str(i) for i in range(1, 61))
        m.cmd(f'for i in {nums}; do echo "# a long /etc/rc, line $i, to be longer than 4 KB: ce reads it whole and keeps all" >> /etc/rc; done')
        m.cmd('echo "echo rc-tail-kept" >> /etc/rc')
        out = m.cmd('wc < /etc/rc')
        rc_bytes = int((re.search(r'(\d+) bytes', out or '') or re.search('(0)', '0')).group(1))
        check(rc_bytes > 4096, f'/etc/rc made {rc_bytes} bytes long, its last line "echo rc-tail-kept"', f'wc < /etc/rc: {out!r}')
        out = m.cmd('ce on --disk hd0', 300)
        check(out is not None and 'ce: on, and at every boot' in out and re.search(r'the page at http://THIS:80/ce/', out),
              'ce on --disk hd0: the store mounted, cedb and httpd started', f'ce on: {out!r}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and re.search(r'^ce start$', out, re.M) and not re.search(r'^(cedb|httpd) ', out, re.M),
              '/etc/rc: "ce start", and no line of cedb\'s or httpd\'s', f'/etc/rc: {out!r}')
        check(out is not None and re.search(r'^echo rc-tail-kept$', out, re.M) and re.search(r'line 60, ', out),
              '/etc/rc: all its other lines kept, the 4 KB past too', f'/etc/rc: {out!r}')
        out = m.cmd('ce')
        check(out is not None and re.search(r'cedb running, task \d+', out) and re.search(r'httpd running, task \d+', out) and 'holds 1 build' in out,
              'ce: on at boot, cedb and httpd running, the store\'s one build', f'ce: {out!r}')
        # build 2, the 32-bit programs, imported here while cedb serves build 1
        crcs = 'crc32 /var/ce/db/snap/1/*.* /var/ce/db/snap/1/img/*'
        before = m.cmd(crcs, 600)
        t = time.time()
        out = m.cmd(f'ce import --images /var/ce/db/b2/img --src /var/ce/db/b2/src --id 2 --skip-games -q --rev {REV} --made {MADE} --img-g {IMGG}', 3000)
        took = time.time() - t
        check(out is not None and re.search(r'ceimport: build 2 in /var/ce/db/snap/2: \d+ images', out),
              f'ce import: build 2 in {took:.0f} s: ' + (re.search(r'snap/2: (\d+ images, \d+ files)', out or '') or re.search('()', '')).group(1),
              f'ce import: {(out or "")[-800:]!r}')
        after = m.cmd(crcs, 600)
        check(before is not None and before == after and len(before.split('\n')) > 100, f'build 1\'s files unchanged ({len((before or "").split(chr(10))) - 1} CRCs)',
              f'build 1 changed: {before!r} / {after!r}'[:600])
        # the oracle's build 2 is the host's: test-ce-importc has it the same but build.txt's source and tool
        bt = os.path.join(STORE, 'snap', '2', 'build.txt')
        lines = open(bt, encoding='latin-1').read().split('\n')
        lines = ['source: /var/ce/db/b2/img' if l.startswith('source: ') else 'tool: ceimport 1' if l.startswith('tool: ') else l for l in lines]
        open(bt, 'w', encoding='latin-1').write('\n'.join(lines))
        out = m.cmd('ce')
        check(out is not None and 'holds 2 builds' in out, 'ce: the store holds 2 builds', f'ce: {out!r}')
        time.sleep(2)
        the_page()
        apitest()
        apitest('--every', '3', build=1)
        # ceapi lives as long as httpd: the machine's memory after 500 requests, and 2,500 more
        apitest('--pings', '500')
        a = inuse(m)
        apitest('--pings', '2500')
        b = inuse(m)
        if check(a is not None and b is not None, 'memory read (/proc/meminfo)', '/proc/meminfo: no used'):
            check(b - a < 1024, f'memory in use (less the cache) after 500 requests {a} KB, after 3,000 {b} KB: ceapi does not grow',
                  f'memory in use (less the cache) after 500 requests {a} KB, after 3,000 {b} KB: {b - a} KB more')
        # many at once, from the machine itself
        for url, n in ((f'http://127.0.0.1/api/funcs?image={image}&count=50', 200), (f'http://127.0.0.1/api/func?id={mid}', 100)):
            out = m.cmd(f'hload -n {n} -c 8 -t 4 -q "{url}"', 900) or ''
            done = re.search(r'Complete requests:\s+(\d+)', out)
            failed = re.search(r'Failed requests:\s+(\d+)', out)
            rps = re.search(r'Requests per second:\s+([\d.]+)', out)
            check(done and int(done.group(1)) == n and failed and failed.group(1) == '0' and 'Non-2xx' not in out,
                  f'hload -n {n} -c 8 -t 4 {url[16:]}: all {n} answered, none failed ({rps.group(1) if rps else "?"} a second)',
                  f'hload {url}: {out[-600:]!r}')
        apitest('--every', '10')
    finally:
        m.off()

    print('  ---   64: booted again', flush=True)
    m = Machine('b2', keep, disk)
    try:
        if not check(m.ready(), 'booted, from the copy kept on drive 1', 'never booted'): return
        end = time.time() + 180
        st = 0
        while time.time() < end:
            st, _, _ = get('/api/ping', 10)
            if st == 200: break
            time.sleep(3)
        if not check(st == 200, 'ce start, from /etc/rc: /api/ping answers', f'/api/ping: {st} after 180 s'): return
        the_page()
        apitest('--every', '10')
        apitest('--every', '20', build=1)
        out = m.cmd('ce off', 300)
        check(out is not None and 'stopped httpd' in out and 'stopped cedb' in out and 'not started at boot' in out,
              'ce off: httpd and cedb stopped, out of /etc/rc', f'ce off: {out!r}')
        check(nothing_there(), 'nothing answers on port 80', 'something answered on port 80')
        out = m.cmd('cat /etc/rc')
        check(out is not None and not re.search(r'^ce ', out, re.M), '/etc/rc has no ce line', f'/etc/rc: {out!r}')
        check(out is not None and re.search(r'^echo rc-tail-kept$', out, re.M) and re.search(r'line 60, ', out),
              '/etc/rc after ce off: its other lines all still there', f'/etc/rc: {out!r}')
    finally:
        m.off()

main()
sys.exit(fail)
