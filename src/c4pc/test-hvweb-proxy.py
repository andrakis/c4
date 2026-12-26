#!/usr/bin/env python3
# test-hvweb-proxy.py -- hvweb behind nginx (docs/c4pc-hvweb.md, "Behind
# nginx"): the conf's proxy, proxy-only and allow, with hvweb built for Linux.
# Loopback's addresses stand for the machines: 127.0.0.2 is the proxy,
# 127.0.0.1 and 127.0.0.3 browsers that come to hvweb directly, and the
# addresses in X-Forwarded-For the browsers behind the proxy.
#
#   test-hvweb-proxy.py BIN ROOT PORT   (test-hvweb.sh host: hvweb off when it
#                                       starts, and left off; the conf as it was)
#
# The checks, with proxy-only: a browser that connects itself is refused,
# with or without an X-Forwarded-For of its own; through the proxy, a
# forwarded address in allow gets the page and one that is not is refused.
# Without proxy-only (as before it): a browser that connects itself, not in
# allow, gets nothing from an X-Forwarded-For with an allowed address in it.
# Prints "  ok    ..." and "  FAIL  ..." lines; exit 1 on a failure.
import http.client, os, socket, subprocess, sys, time

BIN, ROOT, PORT = sys.argv[1], sys.argv[2], int(sys.argv[3])
env = dict(os.environ, HVWEB_ROOT=ROOT, HVWEB_BIN=BIN)
CONF = os.path.join(ROOT, "etc/hvweb.conf")
LOG = os.path.join(ROOT, "var/log/hvweb.log")
PROXY, DIRECT, OTHER = "127.0.0.2", "127.0.0.1", "127.0.0.3"
fail = 0
def ok(m): print("  ok    " + m, flush=True)
def bad(m):
    global fail
    print("  FAIL  " + m, flush=True); fail = 1
def check(c, m): ok(m) if c else bad(m)

def hv(*a):
    with open(os.path.join(ROOT, "cmd.out"), "w+") as f:
        subprocess.run([BIN] + list(a), env=env, stdout=f, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=30)
        f.seek(0)
        return f.read()

def get(src, xff=None):
    # GET /login from address SRC: the status, 0 when nothing answered
    h = {"X-Forwarded-For": xff} if xff else {}
    c = http.client.HTTPConnection("127.0.0.1", PORT, timeout=10, source_address=(src, 0))
    try:
        c.request("GET", "/login", headers=h)
        r = c.getresponse()
        r.read()
        return r.status
    except (OSError, http.client.HTTPException):
        return 0
    finally:
        c.close()

def conf_with(lines):
    # the conf's own lines without allow and proxy ones, then LINES; written in
    # place, so its mode stays
    keep = [l for l in orig.split("\n") if l and not l.startswith(("allow ", "proxy"))]
    with open(CONF, "r+") as f:
        f.seek(0); f.truncate()
        f.write("\n".join(keep + lines) + "\n")

def restart(src):
    hv("off")
    hv("on", "-p", str(PORT))
    t0 = time.time()
    while time.time() - t0 < 20:
        if get(src, "10.9.9.9") == 200: return True
        time.sleep(0.3)
    return False

orig = open(CONF).read()

# proxy-only: only the proxy connects; allow is for the forwarded addresses.
# DIRECT is in allow too, so that proxy-only alone refuses it
conf_with(["proxy " + PROXY, "proxy-only", "allow " + DIRECT, "allow 10.9.9.0/24"])
if not restart(PROXY):
    bad("hvweb with proxy-only never answered the proxy (%s)" % hv("status").strip().replace("\n", "; "))
    sys.exit(1)
s = get(DIRECT)
check(s == 403, "proxy-only: a browser in allow that connects itself (%s) is refused (%d)" % (DIRECT, s))
s = get(DIRECT, "10.9.9.9")
check(s == 403, "proxy-only: and with an allowed X-Forwarded-For of its own, still refused (%d)" % s)
s = get(PROXY, "10.9.9.9")
check(s == 200, "proxy-only: through the proxy, a browser in allow (10.9.9.9) gets the page (%d)" % s)
s = get(PROXY, "192.168.50.7")
check(s == 403, "proxy-only: through the proxy, a browser not in allow (192.168.50.7) is refused (%d)" % s)
s = get(PROXY, "192.168.50.7, 10.9.9.9")
check(s == 200, "proxy-only: the last forwarded address is the one checked, the one nginx adds (%d)" % s)
log = open(LOG, errors="replace").read()
check(("refused %s (not the proxy)" % DIRECT) in log, "proxy-only: the refused browser logged, \"not the proxy\"")

# without proxy-only, as before it: the proxy and allow's addresses connect
conf_with(["proxy " + PROXY, "allow " + DIRECT, "allow 10.9.9.0/24"])
if not restart(PROXY):
    bad("hvweb without proxy-only never answered the proxy")
    sys.exit(1)
s = get(OTHER, "10.9.9.9")
check(s == 403, "no proxy-only: a browser not in allow (%s) gains nothing by an X-Forwarded-For in allow (%d)" % (OTHER, s))
s = get(DIRECT)
check(s == 200, "no proxy-only: a browser in allow (%s) still connects itself (%d)" % (DIRECT, s))
s = get(PROXY, "192.168.50.7")
check(s == 403, "no proxy-only: through the proxy, a browser not in allow is refused, as before (%d)" % s)

hv("off")
with open(CONF, "r+") as f:
    f.seek(0); f.truncate(); f.write(orig)
sys.exit(fail)
