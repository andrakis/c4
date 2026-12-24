#!/usr/bin/env python3
# apidispatch-test.py -- httpd's -A dispatch (docs/codeengine.md, M1.5) in
# 64-bit C4IX on c4pc-host64w, asked from this host. test-c4ix-apidispatch.sh
# runs it:
#
#   apidispatch-test.py RUN KERNEL DISK OUT UDP TCP SRV
#
# SRV goes onto an ext2 disk (mke2fs -d) that the machine mounts at /srv:
# www/ (static files) and ce1-echo.lisp (tools/ce/ce1-echo.lisp, a CE1
# upstream in c4sp). The machine's card is on a UDP cable to a QEMU whose
# user network forwards 127.0.0.1:TCP to the machine's 10.4.0.2:8080
# (ce-db-test.py's way in). In the machine:
#   httpd -d -p 8081 /srv/www                          its connections at once
#   c4sp /srv/ce1-echo.lisp 7071 &                     the TCP upstream
#   httpd -d -q -p 8080 -Q 1 -A /echo/=pipe:/bin/c4sp,/srv/ce1-echo.lisp \
#         -A /tcp/=tcp:127.0.0.1:7071 /srv/www
# and from here: static files still served; requests through the pipe and
# the TCP upstream, kept alive across both; a type and a big answer passed
# on; HEAD 405; 502 when the pipe's child ends, and the child started
# again; 503 past the queue (-Q 1); 504 when the child takes too long, and
# started again; 502 when the TCP upstream ends, at once after; and two
# connections fewer at once with two upstreams.
import os, re, socket, subprocess, sys, threading, time, json

RUN, KERNEL, DISK, OUT = sys.argv[1:5]
UDP, TCP = int(sys.argv[5]), int(sys.argv[6])
SRV = sys.argv[7]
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
                       f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:8080',
            '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 1},'
                       f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP}',
            '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
            stdout=open(os.path.join(s.dir, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        cmd = ['timeout', '-k', '30', '1800', RUN, '-s', '--mmu', '-hz', '200', '-m', '128', '-i',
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
            if s.p.poll() is not None: return None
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

# ---- HTTP, raw: requests one after another on a connection ----
class Conn:
    def __init__(s, timeout=30):
        s.s = socket.create_connection(('127.0.0.1', TCP), timeout=timeout)
        s.buf = b''
    def ask(s, path, method='GET', ka=True):
        s.s.sendall(f'{method} {path} HTTP/1.1\r\nHost: m\r\n{"" if ka else "Connection: close" + chr(13) + chr(10)}\r\n'.encode('latin-1'))
        return s.read(method)
    def more(s):
        d = s.s.recv(65536)
        if not d: raise EOFError('the connection ended')
        s.buf += d
    def read(s, method='GET'):
        while b'\r\n\r\n' not in s.buf: s.more()
        h, s.buf = s.buf.split(b'\r\n\r\n', 1)
        lines = h.decode('latin-1').split('\r\n')
        st = int(lines[0].split()[1])
        hd = {}
        for l in lines[1:]:
            k, _, v = l.partition(':')
            hd[k.strip().lower()] = v.strip()
        n = 0 if method == 'HEAD' else int(hd.get('content-length', '-1'))
        if n < 0:
            try:
                while True: s.more()
            except EOFError: pass
            body, s.buf = s.buf, b''
        else:
            while len(s.buf) < n: s.more()
            body, s.buf = s.buf[:n], s.buf[n:]
        return st, hd, body
    def close(s): s.s.close()

ASKED = ['']    # the last path get() asked for, for a FAIL that says so

def get(path, method='GET', timeout=30):
    ASKED[0] = f'{method} {path}'
    c = Conn(timeout)
    try: return c.ask(path, method, ka=False)
    finally: c.close()

def js(body):
    try: return json.loads(body.decode('latin-1'))
    except ValueError: return None

def srv_disk():
    os.makedirs(OUT, exist_ok=True)
    disk = os.path.join(OUT, 'srv.img')
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-d', SRV, disk, '16M'], check=True)
    return disk

def main():
    keep = os.path.join(OUT, 'keep')
    disk = srv_disk()
    index = open(os.path.join(SRV, 'www', 'index.html'), 'rb').read()
    m = Machine('m', keep, disk)
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        m.cmd('mkdir /srv')
        m.cmd('mount hd0 /srv')
        out = m.cmd('ls /srv /srv/www')
        if not check(out is not None and 'ce1-echo.lisp' in out and 'index.html' in out, '/srv mounted (hd0, ext2)', f'ls /srv: {out!r}'): return
        # without upstreams: its connections at once
        at = len(m.buf)
        m.cmd('httpd -d -p 8081 /srv/www', 60)
        time.sleep(3)
        g = re.search(r'httpd: serving /srv/www on TCP port 8081, (\d+) connections at once', m.buf[at:].decode('latin-1'))
        cap0 = int(g.group(1)) if g else None
        check(cap0 is not None, f'httpd without upstreams: {cap0} connections at once', f'httpd -p 8081: {m.buf[at:].decode("latin-1")[-600:]!r}')
        # the TCP upstream, in the background; then httpd with both
        m.send('c4sp /srv/ce1-echo.lisp 7071 &')
        time.sleep(3)
        at = len(m.buf)
        m.cmd('httpd -d -q -p 8080 -Q 1 -A /echo/=pipe:/bin/c4sp,/srv/ce1-echo.lisp -A /tcp/=tcp:127.0.0.1:7071 /srv/www', 60)
        time.sleep(3)
        tail = m.buf[at:].decode('latin-1')
        g = re.search(r'httpd: serving /srv/www on TCP port 8080, (\d+) connections at once', tail)
        cap1 = int(g.group(1)) if g else None
        check(g is not None and '/echo/ to pipe:/bin/c4sp,/srv/ce1-echo.lisp' in tail and '/tcp/ to tcp:127.0.0.1:7071' in tail,
              f'httpd with two upstreams: {cap1} connections at once', f'httpd -A: {tail[-800:]!r}')
        if cap0 is not None and cap1 is not None:
            check(cap0 - cap1 == 2, f'two upstreams take two fds each: {cap0} and {cap1} connections at once', f'{cap0} and {cap1} connections at once')

        # static files, as before
        st, hd, body = get('/index.html')
        check(st == 200 and body == index, 'a static file served as before (/index.html)', f'/index.html: {st} {body[:80]!r}')
        st, hd, body = get('/')
        check(st == 200 and body == index, '... and / as its index.html', f'/: {st} {body[:80]!r}')

        # the pipe, and TCP
        st, hd, body = get('/echo/x?a=1&b=%20')
        j = js(body)
        check(st == 200 and hd.get('content-type') == 'application/json' and j and j.get('got') == 'GET /echo/x?a=1&b=%20' and j.get('via') == 'pipe',
              'through the pipe: the request as it came, its answer as JSON', f'/echo/x: {st} {hd} {body[:200]!r}')
        st, hd, body = get('/tcp/y')
        j = js(body)
        check(st == 200 and j and j.get('got') == 'GET /tcp/y' and j.get('via') == 'tcp', 'through TCP', f'/tcp/y: {st} {body[:200]!r}')
        st, hd, body = get('/echo')
        j = js(body)
        check(st == 200 and j and j.get('got') == 'GET /echo', 'the prefix without its /: passed on', f'/echo: {st} {body[:200]!r}')
        st, hd, body = get('/echoes')
        check(st == 404, 'a path only beginning like the prefix: not passed on (404)', f'/echoes: {st} {body[:200]!r}')

        # kept alive, across both upstreams and a file
        c = Conn()
        try:
            seen = []
            for path in ['/echo/a', '/tcp/b', '/echo/c', '/index.html', '/tcp/d', '/echo/text', '/echo/big?n=200000', '/echo/e']:
                st, hd, body = c.ask(path)
                seen.append((path, st, hd.get('connection'), hd.get('content-type'), len(body), body))
            good = all(x[1] == 200 and x[2] == 'keep-alive' for x in seen)
            check(good, f'{len(seen)} requests on one kept connection: pipe, TCP and a file', f'kept: {[(x[0], x[1], x[2]) for x in seen]}')
            ns = [js(x[5]).get('n') for x in seen if x[0] in ('/echo/a', '/echo/c', '/echo/e')]
            check(ns == sorted(ns) and len(set(ns)) == 3, f'... the pipe child the same one throughout (its count {ns})', f'counts {ns}')
            t = seen[5]
            check(t[3] == 'text/plain' and t[5] == b'hello\n', "... an upstream's own type passed on (text/plain)", f'/echo/text: {t[3]} {t[5]!r}')
            b = seen[6]
            check(b[4] == 200010 and b[5] == b'{"big":"' + b'x' * 200000 + b'"}', '... a 200 KB answer passed on whole', f'/echo/big: {b[4]} bytes')
        except (OSError, EOFError) as e:
            bad(f'kept connection: {e}')
        finally:
            c.close()
        c = Conn()
        try:
            st, hd, body = c.ask('/echo/h', 'HEAD')
            check(st == 405 and not body, 'HEAD to an upstream: 405', f'HEAD /echo/h: {st} {body!r}')
        except (OSError, EOFError) as e:
            bad(f'HEAD: {e}')
        finally:
            c.close()

        # the pipe's child ends: 502, and it is started again
        st, hd, body = get('/echo/die')
        j = js(body)
        check(st == 502 and j and 'error' in j, "the pipe's child ends unanswered: 502, as JSON", f'/echo/die: {st} {body[:200]!r}')
        st, hd, body = get('/echo/again')
        j = js(body)
        check(st == 200 and j and j.get('n') == 1, '... and a new child answers the next request (its count 1)', f'/echo/again: {st} {body[:200]!r}')

        # 503 past the queue: one answering, one waiting (-Q 1), then one too many
        res = {}
        def slow(name, path):
            try: res[name] = get(path)
            except (OSError, EOFError) as e: res[name] = (0, {}, str(e).encode())
        a = threading.Thread(target=slow, args=('a', '/echo/sleep?ms=3000')); a.start()
        time.sleep(1)
        b = threading.Thread(target=slow, args=('b', '/echo/b')); b.start()
        time.sleep(1)
        st, hd, body = get('/echo/c')
        a.join(30); b.join(30)
        check(st == 503 and res.get('a', (0,))[0] == 200 and res.get('b', (0,))[0] == 200,
              'one answering, one waiting, the next: 503; the two answered', f'503: {st} {body[:100]!r}; a {res.get("a", (0,))[0]}, b {res.get("b", (0,))[0]}')

        # 504: no answer begun in 5 s; the child killed, and a new one
        t0 = time.time()
        st, hd, body = get('/echo/sleep?ms=9000', timeout=60)
        dt = time.time() - t0
        check(st == 504 and 4 <= dt < 9, f'an upstream 5 s without an answer: 504 (after {dt:.1f} s)', f'/echo/sleep 9 s: {st} after {dt:.1f} s {body[:100]!r}')
        st, hd, body = get('/echo/after')
        j = js(body)
        check(st == 200 and j and j.get('n') == 1, '... and a new child answers the next (its count 1)', f'/echo/after: {st} {body[:200]!r}')

        # the TCP upstream ends: 502, and at once after (nothing to connect to)
        st, hd, body = get('/tcp/die')
        check(st == 502, 'the TCP upstream ends unanswered: 502', f'/tcp/die: {st} {body[:200]!r}')
        t0 = time.time()
        st, hd, body = get('/tcp/z')
        dt = time.time() - t0
        check(st == 502 and dt < 3, f'... and with nothing listening there: 502 at once ({dt:.1f} s)', f'/tcp/z: {st} after {dt:.1f} s {body[:200]!r}')

        # still serving files, and the pipe
        st, hd, body = get('/index.html')
        check(st == 200 and body == index, 'files still served after all that', f'/index.html: {st}')
        out = m.cmd('ps')
        n = len(re.findall(r'c4sp', out or ''))
        check(n == 1, 'one c4sp child left (ps)', f'ps: {out!r}')
    except (OSError, EOFError) as e:
        # an answer that never came (check-full on c4pc 0dd3c979, host load
        # 11: GET /echo/after timed out, the machine idle meanwhile): say
        # which request, whether httpd still serves a file, and what runs
        bad(f'{ASKED[0]}: no answer ({e!r})')
        try:
            st, hd, body = get('/index.html', timeout=15)
            print(f'        after it: GET /index.html {st}, {len(body)} bytes', flush=True)
        except (OSError, EOFError) as e2:
            print(f'        after it: GET /index.html no answer either ({e2!r})', flush=True)
        out = m.cmd('ps', 60)
        print('        ps: ' + (out or '(no answer)').strip().replace('\n', '\n            '), flush=True)
    finally:
        m.off()

main()
sys.exit(fail)
