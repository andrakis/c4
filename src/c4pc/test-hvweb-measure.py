#!/usr/bin/env python3
# test-hvweb-measure.py -- what the view costs (plan-hvweb W4): hvweb in VM 0
# under QEMU, VM 0 at its desktop with Machines showing a text guest a.
#
#   test-hvweb-measure.py URL SERLOG DIR
#
# Over /ws, as view.js asks (a frame, then TAKEN, 20 a second at most):
#   - VM 0's whole desktop, its first frame: KB, tiles, how long it took
#   - the desktop left alone for 3 s: frames and KB (the clock, the pointer)
#   - Machines' window dragged by its title bar, 8 px each 50 ms for 2 s:
#     frames a second, KB a second, the largest frame
#   - keys typed in a's own view (echo measure-ok): frames and bytes a key
#   - INFO 0's screenpack: SCREEN's asks and the longest one under the lock
# Each printed as "measure: ..." for docs/c4pc-hvweb.md; ok and FAIL lines
# for what must hold (the frames came, the drag was found and moved it).
import base64, hashlib, http.client, os, re, socket, struct, sys, time, urllib.parse

fail = 0
def ok(m): print("  ok    " + m, flush=True)
def bad(m):
    global fail
    print("  FAIL  " + m, flush=True); fail = 1
def check(c, m): ok(m) if c else bad(m)
def say(m): print("measure: " + m, flush=True)

u = urllib.parse.urlparse(sys.argv[1]); HOST, UPORT = u.hostname, u.port
SER, DIR = sys.argv[2], sys.argv[3]
ME = "http://%s:%d" % (HOST, UPORT)
def serial():
    try: return open(SER, "rb").read().decode("latin-1")
    except OSError: return ""
def password():
    m = re.findall(r"hvweb: password ([A-Z2-9]{8})\r?\n", serial())
    return m[-1] if m else None
def req(method, path, body=None, cookie=None, timeout=30):
    h = {}
    if cookie: h["Cookie"] = "hv=" + cookie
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
    def __init__(self, path, cookie):
        self.s = socket.create_connection((HOST, UPORT), timeout=30)
        key = base64.b64encode(os.urandom(16)).decode()
        h = ("GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\n"
             "Sec-WebSocket-Version: 13\r\nCookie: hv=%s\r\nOrigin: %s\r\n\r\n") % (path, HOST, UPORT, key, cookie, ME)
        self.s.sendall(h.encode())
        self.buf = b""
        while b"\r\n\r\n" not in self.buf:
            d = self.s.recv(4096)
            if not d: break
            self.buf += d
        head, _, self.buf = self.buf.partition(b"\r\n\r\n")
        self.status = int(head.split(b" ")[1]) if b" " in head else 0
    def send(self, b, op=2):
        mask = os.urandom(4)
        n = len(b)
        h = bytes([0x80 | op]) + (bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + struct.pack(">H", n))
        self.s.sendall(h + mask + bytes(c ^ mask[i & 3] for i, c in enumerate(b)))
    def recv(self, timeout):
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

TAKEN = bytes([7])
def key(down, code, ch): return struct.pack("<BHBI", 1 if down else 2, code, 0, ch)
def mouse(x, y, b): return struct.pack("<BHHB", 3, x, y, b)
def head(m):
    if len(m) < 16 or m[:4] != b"HVS1": return None
    W, H, frame, n, flags = struct.unpack("<HHIHB", m[4:15])
    return dict(w=W, h=H, frame=frame, tiles=n, flags=flags)

def frames_for(w, secs, during=None):
    """the frames that come in SECS (each taken at once): [(time, bytes, tiles)];
    DURING(t) is called between them, for the keys or the mouse"""
    got, t0 = [], time.time()
    while time.time() - t0 < secs:
        if during: during(time.time() - t0)
        try: op, d = w.recv(0.05)
        except (socket.timeout, TimeoutError): continue
        if op != 2: continue
        hd = head(d)
        got.append((time.time() - t0, len(d), hd["tiles"] if hd else 0))
        w.send(TAKEN)
    return got
def info0(ck):
    s, h, b = req("GET", "/api/info?id=0", cookie=ck)
    try:
        import json
        return json.loads(b or b"{}").get("output", "")
    except ValueError:
        return ""
def view_box(ck):
    m = re.search(r"^view (\d+) (\d+) (\d+) (\d+) (\d+)$", info0(ck), re.M)
    return tuple(int(v) for v in m.groups()) if m else None
def screenpack(ck):
    i = info0(ck)
    m = re.search(r"^screenpack (\d+) (\d+) (\d+) (\d+) (\d+)$", i, re.M)
    if not m: return None
    l = re.search(r"^screenlock (\d+) (\d+)(?: (\d+) (\d+) (\d+))?$", i, re.M)
    # (asks, tiles, bytes, the last's time, the longest; then the time held under the device lock, last and longest;
    # then the held time and the asks' time summed, in ms, over this many asks that packed)
    if not l: return tuple(int(v) for v in m.groups()) + (int(m.group(4)), int(m.group(5)), 0, 0, 0)
    return tuple(int(v) for v in m.groups()) + tuple(int(v or 0) for v in l.groups())

# up, logged in, a at its shell and in Machines' view
if not wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 600, "the server answered at " + ME): sys.exit(1)
pw = wait_for(password, 120, "the password")
s, h, b = req("POST", "/login", "password=" + pw)
m = re.search(r"hv=([0-9a-f]{32})", h.get("set-cookie", ""))
ck = m.group(1) if m else None
check(s == 302 and ck, "logged in (%d)" % s)
if not wait_for(lambda: "Machines shows a" in serial(), 600, "Machines showing a"): sys.exit(1)
time.sleep(4)
box = wait_for(lambda: view_box(ck), 30, "INFO 0's view line (Machines' view of a)")
if not box: sys.exit(1)
vid, vx, vy, vw, vh = box
say("Machines shows machine %d at %d,%d, %dx%d" % box)

# 1. the whole desktop
w = WS("/ws?id=0", ck)
check(w.status == 101, "VM 0's view opens (%d)" % w.status)
t0 = time.time()
op, d = w.recv(30)
took = time.time() - t0
hd = head(d)
check(op == 2 and hd and hd["flags"] & 4, "VM 0's first frame: anew (%s)" % hd)
w.send(TAKEN)
say("the whole desktop: %dx%d, %d tiles, %.1f KB, %.0f ms from the view's open to its frame" % (hd["w"], hd["h"], hd["tiles"], len(d) / 1024, took * 1000))
sp = screenpack(ck)
if sp: say("SCREEN after it: %d asks, the last %d us (%d us under the device lock), the longest %d us (%d us under the lock)" % (sp[0], sp[3], sp[5], sp[4], sp[6]))

# 2. left alone
g = frames_for(w, 3)
say("the desktop left alone 3 s: %d frames, %.1f KB" % (len(g), sum(x[1] for x in g) / 1024))

# 3. Machines' window dragged by its title bar: found by trying, from above the
# window (the wallpaper) down: a press there and a short drag; the one that
# moves the view is the title bar
def try_drag(x, y):
    before = view_box(ck)
    w.send(mouse(x, y, 0)); time.sleep(0.05)
    w.send(mouse(x, y, 1)); time.sleep(0.1)
    for k in range(1, 4): w.send(mouse(x + 10 * k, y + 6 * k, 1)); time.sleep(0.08)
    w.send(mouse(x + 30, y + 18, 0)); time.sleep(0.6)
    frames_for(w, 0.3)
    after = view_box(ck)
    return after and before and (after[1] != before[1] or after[2] != before[2])
tx, ty = vx + vw // 2, None
for y in range(max(30, vy - 220), vy - 4, 6):
    if try_drag(tx, y): ty = y; break
check(ty is not None, "Machines' title bar found above its view (a drag there moved it)%s" % ("" if ty is None else ": y %d" % ty))
if ty is not None:
    b2 = view_box(ck)
    x, y = tx + 30, ty + 18                 # where the title bar is now
    w.send(mouse(x, y, 1)); time.sleep(0.1)
    steps = [0]
    def drag(t):
        k = int(t / 0.05)
        if k > steps[0] and k <= 40:
            steps[0] = k
            w.send(mouse(x + 8 * k if k <= 20 else x + 8 * (40 - k), y + 2 * (k if k <= 20 else 40 - k), 1))
    g = frames_for(w, 2.5, drag)
    w.send(mouse(x, y, 0))
    secs = 2.0
    n = len([f for f in g if f[0] <= secs + 0.1])
    kb = sum(f[1] for f in g) / 1024
    big = max([f[1] for f in g] or [0]) / 1024
    tiles = sum(f[2] for f in g)
    say("Machines' window dragged 2 s (40 moves of 8 px): %d frames (%.1f a second), %.1f KB (%.1f KB a second), the largest %.1f KB, %d tiles" %
        (len(g), n / secs, kb, kb / secs, big, tiles))
    check(len(g) >= 8, "the drag's frames came: %d in 2.5 s" % len(g))
    sp = screenpack(ck)
    if sp: say("SCREEN after the drag: %d asks, the longest %d us, of it %d us under the device lock" % (sp[0], sp[4], sp[6]))
    if sp and sp[9]: say("SCREEN on average: an ask %.2f ms, of it %.2f ms under the device lock (%d asks that packed; until 2026-12-26 the whole ask was held)" % (sp[8] / sp[9], sp[7] / sp[9], sp[9]))
w.close()

# 4. keys in a's own view
w = WS("/ws?id=%d" % vid, ck)
op, d = w.recv(30); hd = head(d); w.send(TAKEN)
say("a's text screen, its first frame: %d tiles, %.1f KB" % (hd["tiles"] if hd else -1, len(d) / 1024))
frames_for(w, 1)
text = "echo measure-ok\n"
sent = [0]
def typing(t):
    k = int(t / 0.12)
    while sent[0] < len(text) and sent[0] <= k:
        c = text[sent[0]]
        code = 13 if c == "\n" else 189 if c == "-" else 32 if c == " " else ord(c.upper())
        ch = 13 if c == "\n" else ord(c)
        w.send(key(1, code, ch)); w.send(key(0, code, ch))
        sent[0] += 1
g = frames_for(w, len(text) * 0.12 + 1.5, typing)
seen = "vm%d a: measure-ok" % vid in serial()
check(seen and g, "keys typed in a's view: a printed measure-ok, %d frames" % len(g))
say("%d keys typed in a's view (one each 120 ms): %d frames, %.1f KB, %.0f bytes a key, the largest frame %.1f KB" %
    (len(text), len(g), sum(f[1] for f in g) / 1024, sum(f[1] for f in g) / len(text), max([f[1] for f in g] or [0]) / 1024))
w.close()
sp = screenpack(ck)
if sp: say("SCREEN in all: %d asks, %d tiles, %.1f KB, the longest ask %d us under the device lock" % (sp[0], sp[1], sp[2] / 1024, sp[4]))
open(os.path.join(DIR, "m.done"), "w").close()
sys.exit(fail)
