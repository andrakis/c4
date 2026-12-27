#!/usr/bin/env python3
# test-hvweb.py -- hvweb's login and sessions (plan-hvweb W1,
# src/c4ix/user/hvweb.c), driven over HTTP:
#
#   test-hvweb.py host BIN ROOT PORT     hvweb built for Linux (gcc -D HVWEB_HOST),
#                                        its files under ROOT: this runs its commands
#   test-hvweb.py qemu URL SERLOG DIR    hvweb in VM 0 under QEMU, at URL (QEMU's
#                                        forward to the PC's 8080, and hvweb's own vm
#                                        forward to VM 0's); its passwords read from
#                                        the serial log SERLOG, its commands typed by
#                                        qser.py, which waits for DIR/a.done ... d.done
#
# The checks: no cookie gives a 302 to /login (a 401 for /api/); the login
# page; wrong passwords give 401, and after 5 the waits (429, Retry-After)
# grow; the right one sets the cookie (HttpOnly, SameSite=Strict), which
# works; a POST from another site's Origin is refused; logout ends the
# session; a new password (hvweb password) ends every session and the old
# one no longer works; hvweb allow refuses an address not in its lines.
# Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 on a failure.
import http.client, os, re, socket, subprocess, sys, time, urllib.parse

mode = sys.argv[1]
fail = 0
def ok(m): print("  ok    " + m, flush=True)
def bad(m):
    global fail
    print("  FAIL  " + m, flush=True); fail = 1
def check(c, m):
    ok(m) if c else bad(m)

if mode == "host":
    BIN, ROOT, PORT = sys.argv[2], sys.argv[3], int(sys.argv[4])
    HOST, URLPORT = "127.0.0.1", PORT
    env = dict(os.environ, HVWEB_ROOT=ROOT, HVWEB_BIN=BIN)
    def hv(*a):
        # to a file: a command that starts the server again leaves it holding its output
        with open(os.path.join(ROOT, "cmd.out"), "w+") as f:
            subprocess.run([BIN] + list(a), env=env, stdout=f, stderr=subprocess.STDOUT, timeout=30)
            f.seek(0)
            return f.read()
    def password():
        m = re.search(r"^hvweb: password (\S+)$", hv("status"), re.M)
        return m.group(1) if m else None
    def step(name):                     # what qser types in QEMU, here run
        if name == "a": hv("password")
        elif name == "b": hv("allow", "10.9.9.9")
        elif name == "c": hv("allow", "-")
else:
    url = urllib.parse.urlparse(sys.argv[2])
    HOST, URLPORT = url.hostname, url.port
    SER, DIR = sys.argv[3], sys.argv[4]
    def password():
        try: t = open(SER, "rb").read().decode("latin-1")
        except OSError: return None
        m = re.findall(r"hvweb: password ([A-Z2-9]{8})\r?\n", t)
        return m[-1] if m else None
    def step(name):
        open(os.path.join(DIR, name + ".done"), "w").close()

def req(method, path, body=None, cookie=None, origin=None, timeout=20):
    h = {}
    if cookie: h["Cookie"] = "hv=" + cookie
    if origin: h["Origin"] = origin
    if body is not None: h["Content-Type"] = "application/x-www-form-urlencoded"
    c = http.client.HTTPConnection(HOST, URLPORT, timeout=timeout)
    try:
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        return r.status, dict((k.lower(), v) for k, v in r.getheaders()), r.read().decode("utf-8", "replace")
    except (OSError, http.client.HTTPException) as e:
        return 0, {}, str(e)
    finally:
        c.close()
def login(pw, origin=None):
    return req("POST", "/login", "password=" + urllib.parse.quote(pw), origin=origin, timeout=30)
def tok(h):
    m = re.search(r"hv=([0-9a-f]{32})", h.get("set-cookie", ""))
    return m.group(1) if m else None
def wait_for(f, secs, what):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = f()
        if v: return v
        time.sleep(1)
    bad("never: " + what); return None

me = "http://%s:%d" % (HOST, URLPORT)
# up, and its password
st = wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 600, "the server answered at " + me)
if not st: sys.exit(1)
ok("the server answers at " + me)
p1 = wait_for(password, 120, "hvweb status gave the password")
if not p1: sys.exit(1)
check(re.fullmatch(r"[A-HJ-NP-Z2-9]{8}", p1) is not None, "the password: 8 characters from the 32 that cannot be misread")

s, h, b = req("GET", "/")
check(s == 302 and h.get("location") == "/login", "no cookie: / is a 302 to /login (%d %s)" % (s, h.get("location")))
s, h, b = req("GET", "/api/session")
check(s == 401, "no cookie: /api/session is a 401 (%d)" % s)
s, h, b = req("GET", "/login")
check(s == 200 and 'name="password"' in b and "text/html" in h.get("content-type", ""), "the login page (%d)" % s)
s, h, b = req("GET", "/api/session", cookie="0" * 32)
check(s == 401, "a made-up cookie: 401 (%d)" % s)

# wrong passwords: 5 free, then the waits
codes = [login("WRONGPW%d" % k)[0] for k in range(5)]
check(codes == [401] * 5, "5 wrong passwords: 401 each (%s)" % codes)
s, h, b = login("WRONGPW5")
check(s == 429 and "retry-after" in h, "the 6th at once: 429, Retry-After %s (%d)" % (h.get("retry-after"), s))
s, h, b = login(p1)
check(s == 429, "... even the right one, while it waits (%d)" % s)
time.sleep(1.3)
s, h, b = login("WRONGPW6")
check(s == 401, "after the wait, a wrong one checked again: 401 (%d)" % s)
s, h, b = login("WRONGPW7")
ra = int(h.get("retry-after", "0") or 0)
check(s == 429 and ra >= 1, "... and the wait has grown: 429, Retry-After %d (%d)" % (ra, s))
time.sleep(ra + 0.5)
t0 = time.time()
s, h, b = login(p1)
took = time.time() - t0
c1 = tok(h)
sc = h.get("set-cookie", "")
check(s == 302 and h.get("location") == "/" and c1, "the right password: a 302 to / and a session cookie (%d, took %.2f s)" % (s, took))
check("HttpOnly" in sc and "SameSite=Strict" in sc and "Path=/" in sc, "the cookie is HttpOnly, SameSite=Strict (%s)" % sc.split(";", 1)[-1].strip())
s, h, b = req("GET", "/api/session", cookie=c1)
check(s == 200 and '"ok":true' in b, "the cookie works: /api/session (%d %s)" % (s, b.strip()))
s, h, b = req("GET", "/", cookie=c1)
check(s == 200 and "text/html" in h.get("content-type", ""), "the cookie works: the page (%d)" % s)
codes = [login("WRONGPW8")[0] for k in range(2)]
check(codes == [401, 401], "a login that works cleared the count: wrong ones are 401 again (%s)" % codes)

# another site's page
s, h, b = login(p1, origin="http://evil.example")
check(s == 403, "a login POSTed from another site's page: 403 (%d)" % s)
s, h, b = req("POST", "/logout", "", cookie=c1, origin="http://evil.example")
check(s == 403, "a logout POSTed from another site's page: 403 (%d)" % s)
s, h, b = req("GET", "/api/session", cookie=c1)
check(s == 200, "... and the session is still there (%d)" % s)
s, h, b = req("POST", "/logout", "", cookie=c1, origin=me)
check(s == 302 and h.get("location") == "/login", "logout from its own page: a 302 to /login (%d)" % s)
s, h, b = req("GET", "/api/session", cookie=c1)
check(s == 401, "... and the session has ended (%d)" % s)
s, h, b = login(p1, origin=me)
c2 = tok(h)
check(s == 302 and c2, "logged in again, from its own page's Origin (%d)" % s)

# a head that cannot fit with its body: 413 at once, not a wait (review 9)
def raw(data, src=None, wait=5):
    s = socket.socket()
    s.settimeout(wait)
    if src: s.bind((src, 0))
    s.connect((HOST, URLPORT))
    if data: s.sendall(data)
    return s
def answer_of(s):
    b = b""
    try:
        while True:
            d = s.recv(4096)
            if not d: break
            b = b + d
    except OSError: pass
    s.close()
    return b.decode("latin-1")
t0 = time.time()
a = answer_of(raw(b"POST /login HTTP/1.0\r\nContent-Length: 2048\r\nX-Pad: " + b"a" * 7800 + b"\r\n\r\n"))
check(a.startswith("HTTP/1.0 413"), "a head of 7.8 KB with a body of 2 KB: 413 at once (%s, %.1f s)" % (a.split("\r\n")[0], time.time() - t0))

# slow heads (review 2): 4 an address; a session's request still answered
time.sleep(1)                       # the connections before closed and seen
slow = [raw(b"GET / HTTP/1.0\r\nX-A: ") for k in range(2)]
time.sleep(0.5)
s, h, b = req("GET", "/api/session", cookie=c2)
check(s == 200, "2 heads coming slowly from here: a session's request still answered (%d)" % s)
slow.append(raw(b"GET / HTTP/1.0\r\nX-A: "))
slow.append(raw(b"GET / HTTP/1.0\r\nX-A: "))
time.sleep(0.5)
a = answer_of(raw(b"GET /login HTTP/1.0\r\n\r\n"))
check(a.startswith("HTTP/1.0 503"), "a 5th from the same address while 4 heads come: 503 (%s)" % a.split("\r\n")[0])
for x in slow: x.close()
time.sleep(2)                       # their closes seen (QEMU's way is slow)
# a head that never ends: closed when its time is up, however often a byte comes
HEAD_S = 3 if mode == "host" else 10
d = raw(b"GET / HTTP/1.0\r\n", wait=1)
t0 = time.time(); shut = None
while time.time() - t0 < HEAD_S + 8:
    try:
        d.sendall(b"X")
        if d.recv(4096) == b"": shut = time.time() - t0; break
    except socket.timeout: pass
    except OSError: shut = time.time() - t0; break
d.close()
check(shut is not None and HEAD_S - 1 <= shut < HEAD_S + 3, "a byte a second, the head never whole: closed after %s s (its limit %d s)" % ("%.1f" % shut if shut is not None else "never", HEAD_S))
if mode == "host":
    # from 4 more addresses, 4 heads each: the oldest closed for the newest,
    # and 3 connections kept for whole requests
    many = []
    for n in range(2, 6):
        for k in range(4): many.append(raw(b"GET / HTTP/1.0\r\nX-A: ", src="127.0.0.%d" % n)); time.sleep(0.05)
    time.sleep(0.5)
    s, h, b = req("GET", "/api/session", cookie=c2)
    check(s == 200, "16 slow heads from 4 addresses: a session's request still answered (%d)" % s)
    gone = 0
    for x in many[:3]:
        x.settimeout(1)
        try: gone = gone + (x.recv(10) == b"")
        except OSError: gone = gone + 1
    check(gone == 3, "... the oldest heads closed for the newer (%d of the first 3)" % gone)
    for x in many: x.close()
time.sleep(0.5)

# a new password: every session ends
step("a")
p2 = wait_for(lambda: (lambda p: p if p and p != p1 else None)(password()), 300, "a new password")
if p2:
    wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 120, "the server back after hvweb password")
    s, h, b = req("GET", "/api/session", cookie=c2)
    check(s == 401, "hvweb password: the session it had has ended (%d)" % s)
    s, h, b = login(p1)
    check(s == 401, "... the old password no longer works (%d)" % s)
    s, h, b = login(p2)
    check(s == 302 and tok(h), "... the new one does (%d)" % s)
    # /usr/share/hvweb's pages before the built-in ones; /view as index.html, the
    # machines and the chosen one's screen side by side (host only)
    if mode == "host" and tok(h):
        c3, sh = tok(h), os.path.join(ROOT, "usr/share/hvweb")
        os.makedirs(sh, exist_ok=True)
        for n in ("index.html", "view.js"):
            with open(os.path.join(sh, n), "w") as f: f.write("<!-- shared %s -->\n" % n)
        s, h, b = req("GET", "/view?id=0", cookie=c3)
        check(s == 200 and "shared index.html" in b and "text/html" in h.get("content-type", ""), "/view comes from /usr/share/hvweb/index.html when it is there (%d %s)" % (s, h.get("content-type")))
        s, h, b = req("GET", "/view.js", cookie=c3)
        check(s == 200 and "shared view.js" in b, "... and /view.js from its view.js (%d)" % s)
        for n in ("index.html", "view.js"): os.remove(os.path.join(sh, n))
        s, h, b = req("GET", "/view?id=2", cookie=c3)
        check(s == 200 and 'id="screen"' in b and 'id="mlist"' in b and "shared" not in b, "... the built-in page again once they are gone: the list and the screen in one (%d)" % s)
        s, h, b = req("GET", "/", cookie=c3)
        check(s == 200 and 'id="screen"' in b and 'id="mlist"' in b and '/view.js' in b, "/: the machines and the chosen one's screen side by side (%d)" % s)

# allow: only 10.9.9.9 -- not this address
step("b")
s = wait_for(lambda: req("GET", "/login", timeout=5)[0] == 403, 300, "hvweb allow 10.9.9.9 refused this address")
if s: ok("hvweb allow 10.9.9.9: this address refused (403)")
step("c")
s = wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 300, "hvweb allow - let it in again")
if s: ok("hvweb allow -: any address again")
step("d")
sys.exit(fail)
