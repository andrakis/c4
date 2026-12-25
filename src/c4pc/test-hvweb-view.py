#!/usr/bin/env python3
# test-hvweb-view.py -- hvweb's view (plan-hvweb W3), driven as view.js
# drives it, over a WebSocket of its own:
#
#   test-hvweb-view.py host BIN ROOT PORT OUT   hvweb built for Linux: the page, the
#                                               WebSocket's handshake and refusals,
#                                               "no screen" (there is no hypervisor)
#   test-hvweb-view.py qemu URL SERLOG DIR OUT  hvweb in VM 0 under QEMU, with a text
#                                               guest b: its frames, keys typed at it
#                                               (echo hvweb-view-ok, seen on COM1),
#                                               VM 0's own display
# OUT: a folder for the frames that came (frame-N-K.bin), which
# test-hvweb-view.js unpacks with view.js and compares with this one's
# unpacking (OUT/sums.txt). Prints ok and FAIL lines; exit 1 on a failure.
import base64, hashlib, http.client, os, re, socket, struct, subprocess, sys, time, urllib.parse, zlib

mode = sys.argv[1]
fail = 0
def ok(m): print("  ok    " + m, flush=True)
def bad(m):
    global fail
    print("  FAIL  " + m, flush=True); fail = 1
def check(c, m): ok(m) if c else bad(m)

if mode == "host":
    BIN, ROOT, PORT, OUT = sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
    HOST, UPORT = "127.0.0.1", PORT
    env = dict(os.environ, HVWEB_ROOT=ROOT, HVWEB_BIN=BIN)
    def password():
        with open(os.path.join(ROOT, "cmd.out"), "w+") as f:
            subprocess.run([BIN, "status"], env=env, stdout=f, stderr=subprocess.STDOUT, timeout=30)
            f.seek(0); t = f.read()
        m = re.search(r"^hvweb: password (\S+)$", t, re.M)
        return m.group(1) if m else None
    def serial(): return ""
else:
    u = urllib.parse.urlparse(sys.argv[2]); HOST, UPORT = u.hostname, u.port
    SER, DIR, OUT = sys.argv[3], sys.argv[4], sys.argv[5]
    def serial():
        try: return open(SER, "rb").read().decode("latin-1")
        except OSError: return ""
    def password():
        m = re.findall(r"hvweb: password ([A-Z2-9]{8})\r?\n", serial())
        return m[-1] if m else None
os.makedirs(OUT, exist_ok=True)
ME = "http://%s:%d" % (HOST, UPORT)

def req(method, path, body=None, cookie=None, origin=None, timeout=20):
    h = {}
    if cookie: h["Cookie"] = "hv=" + cookie
    if origin: h["Origin"] = origin
    if body is not None: h["Content-Type"] = "application/x-www-form-urlencoded"
    c = http.client.HTTPConnection(HOST, UPORT, timeout=timeout)
    try:
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        return r.status, dict((k.lower(), v) for k, v in r.getheaders()), r.read()
    except (OSError, http.client.HTTPException) as e:
        return 0, {}, str(e).encode()
    finally:
        c.close()
def wait_for(f, secs, what):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = f()
        if v: return v
        time.sleep(1)
    bad("never: " + what); return None

class WS:
    """a WebSocket client, as a browser's: masked frames"""
    def __init__(self, path, cookie, origin=ME):
        self.s = socket.create_connection((HOST, UPORT), timeout=30)
        key = base64.b64encode(os.urandom(16)).decode()
        h = "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n" % (path, HOST, UPORT, key)
        if cookie: h += "Cookie: hv=%s\r\n" % cookie
        if origin: h += "Origin: %s\r\n" % origin
        self.s.sendall((h + "\r\n").encode())
        self.buf = b""
        while b"\r\n\r\n" not in self.buf:
            d = self.s.recv(4096)
            if not d: break
            self.buf += d
        head, _, self.buf = self.buf.partition(b"\r\n\r\n")
        self.head = head.decode("latin-1")
        self.status = int(self.head.split(" ")[1]) if " " in self.head else 0
        want = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()).decode()
        m = re.search(r"Sec-WebSocket-Accept: (\S+)", self.head)
        self.accept_ok = bool(m) and m.group(1) == want
    def send(self, b, op=2):
        mask = os.urandom(4)
        n = len(b)
        h = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n))
        self.s.sendall(h + mask + bytes(c ^ mask[i & 3] for i, c in enumerate(b)))
    def recv(self, timeout=10):
        self.s.settimeout(timeout)
        def need(n):
            while len(self.buf) < n:
                d = self.s.recv(65536)
                if not d: raise EOFError
                self.buf += d
        need(2)
        op, n = self.buf[0] & 15, self.buf[1] & 127
        hl = 2
        if n == 126: need(4); n = struct.unpack(">H", self.buf[2:4])[0]; hl = 4
        elif n == 127: need(10); n = struct.unpack(">Q", self.buf[2:10])[0]; hl = 10
        need(hl + n)
        d = self.buf[hl:hl + n]; self.buf = self.buf[hl + n:]
        return op, d
    def close(self):
        try: self.s.close()
        except OSError: pass

def key(down, code, mods, ch): return struct.pack("<BHBI", 1 if down else 2, code, mods, ch)
TAKEN = bytes([7])

def unpack(m, scr, w):
    """a SCREEN message applied to scr (a list of w*h ints): its head, or None"""
    if len(m) < 16 or m[:4] != b"HVS1": return None
    W, H, frame, n, flags = struct.unpack("<HHIHB", m[4:15])
    pos = 16
    for _ in range(n):
        x, y, tw, th, kind = struct.unpack("<HHBBB", m[pos:pos + 7]); pos += 7
        if x + tw > W or y + th > H: return None
        np_ = tw * th
        if kind == 0:
            c = m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2]; pos += 3
            for j in range(th):
                for i in range(tw): scr[(y + j) * w + x + i] = c
        elif kind == 3:
            for k in range(np_):
                scr[(y + k // tw) * w + x + k % tw] = m[pos] << 16 | m[pos + 1] << 8 | m[pos + 2]; pos += 3
        else:
            nc = m[pos]; pos += 1
            pal = [m[pos + 3 * k] << 16 | m[pos + 3 * k + 1] << 8 | m[pos + 3 * k + 2] for k in range(nc)]; pos += 3 * nc
            if kind == 2:
                k = 0
                while k < np_:
                    ix, l = m[pos] & 15, (m[pos] >> 4) + 1; pos += 1
                    for _ in range(l): scr[(y + k // tw) * w + x + k % tw] = pal[ix]; k += 1
            else:
                bits = 1 if nc <= 2 else 2 if nc <= 4 else 4
                rowb = (tw * bits + 7) // 8
                for j in range(th):
                    for i in range(tw):
                        b = i * bits
                        scr[(y + j) * w + x + i] = pal[(m[pos + (b >> 3)] >> (8 - bits - (b & 7))) & ((1 << bits) - 1)]
                    pos += rowb
    return dict(w=W, h=H, frame=frame, tiles=n, flags=flags) if pos == len(m) else None

def screen_sum(scr): return "%08x" % (zlib.crc32(struct.pack("<%dI" % len(scr), *scr)) & 0xffffffff)
sums = []

# up, and logged in
if not wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 600, "the server answered at " + ME): sys.exit(1)
pw = wait_for(password, 120, "the password")
s, h, b = req("POST", "/login", "password=" + pw, timeout=30)
m = re.search(r"hv=([0-9a-f]{32})", h.get("set-cookie", ""))
ck = m.group(1) if m else None
check(s == 302 and ck, "logged in (%d)" % s)

# the page
s, h, b = req("GET", "/view?id=1", cookie=ck)
check(s == 200 and b'<canvas id="screen"' in b and b'/view.js' in b, "/view: the page, its canvas and view.js (%d)" % s)
s, h, b = req("GET", "/view.js", cookie=ck)
check(s == 200 and "javascript" in h.get("content-type", "") and b"HV.unpack" in b, "/view.js, built in (%d, %d bytes)" % (s, len(b)))
s, h, b = req("GET", "/hvweb.css", cookie=ck)
check(s == 200 and "text/css" in h.get("content-type", ""), "/hvweb.css (%d)" % s)
s, h, b = req("GET", "/view.js")
check(s == 302, "... and not without a session (%d)" % s)

# the WebSocket's refusals
w = WS("/ws?id=1", None); check(w.status == 401, "/ws without a session: 401 (%d)" % w.status); w.close()
w = WS("/ws?id=1", ck, origin="http://evil.example"); check(w.status == 403, "/ws from another site's page: 403 (%d)" % w.status); w.close()
w = WS("/ws?id=1", ck, origin=None); check(w.status == 403, "/ws with no Origin: 403 (%d)" % w.status); w.close()
w = WS("/ws?id=9", ck); check(w.status == 400, "/ws of no such machine: 400 (%d)" % w.status); w.close()

if mode == "host":
    w = WS("/ws?id=1", ck)
    check(w.status == 101 and w.accept_ok, "the WebSocket's handshake: 101, Sec-WebSocket-Accept right (%d)" % w.status)
    op, d = w.recv(10)
    check(op == 1 and b'"screen":false' in d, "no hypervisor here: the view says there is no screen (%d %r)" % (op, d[:40]))
    w.send(b"", op=9); op, d = w.recv(10)
    check(op == 10, "a ping: a pong (%d)" % op)
    views = [WS("/ws?id=%d" % k, ck) for k in range(3)]
    check([v.status for v in views[:2]] == [101, 101] and views[2].status == 503, "3 views at most: the 4th is 503 (%s)" % [v.status for v in views])
    for v in views: v.close()
    w.close()
    open(os.path.join(OUT, "sums.txt"), "w").close()
    sys.exit(fail)

# QEMU: b's text screen
s, h, b = req("GET", "/api/machines", cookie=ck)
check(s == 200 and b'"name":"control"' in b, "/api/machines (%s)" % b.decode()[:120].strip())
if not wait_for(lambda: b'"name":"b","state":"running"' in req("GET", "/api/machines", cookie=ck)[2], 300, "b running in /api/machines"): sys.exit(1)
# b booted to its shell, and still: running is not yet quiet
if not wait_for(lambda: "vm1 b: c4ix-sh" in serial(), 300, "b's shell"): sys.exit(1)
time.sleep(3)
w = WS("/ws?id=1", ck)
check(w.status == 101 and w.accept_ok, "b's view: the WebSocket opens, Sec-WebSocket-Accept right (%d)" % w.status)
scr = [0] * (640 * 400)
op, d = w.recv(20)
hd = unpack(d, scr, 640)
open(os.path.join(OUT, "frame-1-0.bin"), "wb").write(d)
check(op == 2 and hd and hd["w"] == 640 and hd["h"] == 400 and hd["flags"] & 2 and hd["flags"] & 4 and hd["tiles"] == 1000,
      "b's first frame: 640x400, a text screen, anew, all 1000 tiles (%s, %d bytes)" % (hd, len(d)))
sums.append("frame-1-0.bin 640 400 " + screen_sum(scr))
w.send(TAKEN)
# nothing changes: nothing comes
try:
    op, d = w.recv(2); quiet = False
except (socket.timeout, TimeoutError):
    quiet = True
check(quiet, "nothing changed: no frame for 2 s")
# typed: echo hvweb-view-ok
t0 = time.time()
for c in "echo hvweb-view-ok\n":
    code = 13 if c == "\n" else 189 if c == "-" else 32 if c == " " else ord(c.upper())
    ch = 13 if c == "\n" else ord(c)
    w.send(key(1, code, 0, ch)); w.send(key(0, code, 0, ch))
seen = wait_for(lambda: "vm1 b: hvweb-view-ok" in serial(), 30, "b printed what was typed in its view")
if seen: ok("keys typed in b's view: b printed hvweb-view-ok (%.1f s)" % (time.time() - t0))
# its frames: the lines that changed, not the screen
n, tiles, anews, k = 0, [], [], 1
end = time.time() + 6
while time.time() < end:
    try: op, d = w.recv(max(0.1, end - time.time()))
    except (socket.timeout, TimeoutError): break
    if op != 2: continue
    hd = unpack(d, scr, 640)
    open(os.path.join(OUT, "frame-1-%d.bin" % k), "wb").write(d); k += 1
    if hd: tiles.append(hd["tiles"]); anews.append(bool(hd["flags"] & 4))
    w.send(TAKEN)
# what changed, never the screen anew (a line at the foot of a full screen
# scrolls it: then most tiles change)
check(tiles and max(tiles) < 1000 and not any(anews), "... and its frames brought what changed, none anew: %d frames, %s tiles" % (len(tiles), tiles[:12]))
sums.append("frame-1-0.bin+%d 640 400 %s" % (k - 1, screen_sum(scr)))
w.close()

# b's text screen as its cells (W8): /ws?id=1&text=1
def text_apply(m, cells):
    """a text message applied to cells (cols*rows of char | colours << 8): (head, cells changed), or None"""
    if len(m) < 20 or m[:4] != b"HVT1": return None
    cols, rows, frame, n, flags = struct.unpack("<HHIHB", m[4:15])
    cur = m[16] | m[17] << 8
    pos, nc = 20, 0
    for _ in range(n):
        r, c, k = m[pos], m[pos + 1], m[pos + 2]; pos += 3
        if r >= rows or c + k > cols: return None
        for i in range(k): cells[r * cols + c + i] = m[pos] | m[pos + 1] << 8; pos += 2
        nc += k
    return (dict(cols=cols, rows=rows, frame=frame, runs=n, flags=flags, cur=cur), nc) if pos == len(m) else None
def row_text(cells, r): return "".join(chr(v & 255) if 32 <= (v & 255) < 127 else " " for v in cells[r * 80:(r + 1) * 80]).rstrip()
w = WS("/ws?id=1&text=1", ck)
cells = [0x0720] * 2000
op, d = w.recv(20) if w.status == 101 else (0, b"")
t = text_apply(d, cells) if op == 2 else None
open(os.path.join(OUT, "text-0.bin"), "wb").write(d)
check(t and t[0]["cols"] == 80 and t[0]["rows"] == 25 and t[0]["flags"] & 4 and t[1] == 2000,
      "b's view as text: its first message HVT1, 80x25, anew, all 2000 cells (%s, %d bytes)" % (t and t[0], len(d)))
w.send(TAKEN)
kt = 1
def text_frames(secs):
    global kt
    got = []
    end = time.time() + secs
    while time.time() < end:
        try: op, d = w.recv(max(0.1, end - time.time()))
        except (socket.timeout, TimeoutError): break
        if op != 2: continue
        r = text_apply(d, cells)
        open(os.path.join(OUT, "text-%d.bin" % kt), "wb").write(d); kt += 1
        got.append(r)
        w.send(TAKEN)
    return got
text_frames(1.5)
for c in "echo hvweb-text-ok\n":
    code = 13 if c == "\n" else 189 if c == "-" else 32 if c == " " else ord(c.upper())
    ch = 13 if c == "\n" else ord(c)
    w.send(key(1, code, 0, ch)); w.send(key(0, code, 0, ch))
wait_for(lambda: "vm1 b: hvweb-text-ok" in serial(), 30, "b printed what was typed in its text view")
got = text_frames(4)
rows = [row_text(cells, r) for r in range(25)]
check(got and all(got) and "hvweb-text-ok" in rows, "... its cells after echo hvweb-text-ok: the line is a row of them (%d messages, %s)" %
      (len(got), [r for r in rows if "hvweb-text" in r]))
# one character, no Enter: one cell (and the cursor)
text_frames(1)
w.send(key(1, ord("X"), 0, ord("x"))); w.send(key(0, ord("X"), 0, ord("x")))
got = text_frames(2)
n1 = sum(g[1] for g in got if g)
check(got and all(got) and n1 == 1 and any(g[0]["flags"] & 8 for g in got if g),
      "... a character typed: %d cell%s sent, the cursor moved (%d messages)" % (n1, "" if n1 == 1 else "s", len(got)))
w.send(key(1, 8, 0, 8)); w.send(key(0, 8, 0, 8))
text_frames(1)
open(os.path.join(OUT, "text-sums.txt"), "w").write("%d %08x\n" % (kt, zlib.crc32(struct.pack("<2000H", *cells)) & 0xffffffff))
open(os.path.join(OUT, "text-row.txt"), "w").write("hvweb-text-ok\n")
w.close()

# VM 0's own display
w = WS("/ws?id=0", ck)
op, d = w.recv(20) if w.status == 101 else (0, b"")
scr0 = [0] * (1024 * 768)
hd = unpack(d, scr0, 1024)
open(os.path.join(OUT, "frame-0-0.bin"), "wb").write(d)
check(w.status == 101 and op == 2 and hd and hd["w"] == 1024 and hd["h"] == 768 and hd["flags"] & 4 and hd["tiles"] == 3072,
      "VM 0's own display: 1024x768, anew, all 3072 tiles (%s, %d bytes)" % (hd, len(d)))
sums.append("frame-0-0.bin 1024 768 " + screen_sum(scr0))
w.send(TAKEN)
w.close()
# a view of a session that has ended closes
s, h, b = req("POST", "/login", "password=" + pw, timeout=30)
m2 = re.search(r"hv=([0-9a-f]{32})", h.get("set-cookie", "")); c2 = m2.group(1) if m2 else None
w = WS("/ws?id=1", c2); w.recv(20); w.send(TAKEN)
req("POST", "/logout", "", cookie=c2, origin=ME)
closed = False
end = time.time() + 5
while time.time() < end:
    try:
        op, d = w.recv(max(0.1, end - time.time()))
        if op == 8: closed = True; break
    except (socket.timeout, TimeoutError, EOFError):
        break
check(closed, "logged out: its open view closed within 5 s")
w.close()
open(os.path.join(OUT, "sums.txt"), "w").write("\n".join(sums) + "\n")
open(os.path.join(DIR, "v.done"), "w").close()
sys.exit(fail)
