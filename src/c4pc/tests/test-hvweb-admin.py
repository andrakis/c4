#!/usr/bin/env python3
# test-hvweb-admin.py -- hvweb's admin API (plan-hvweb W5): vm's verbs, vm.cfg
# and the window's text through /api/vm, /api/set, /api/info, /api/log and
# /api/host, each answer checked against what vm itself says:
#
#   test-hvweb-admin.py host BIN ROOT PORT   hvweb built for Linux: what is refused
#                                            (verbs, arguments, a form, no JSON)
#   test-hvweb-admin.py qemu URL SERLOG DIR  hvweb in VM 0 under QEMU, /vm on hd0:
#                                            a c4ix-text machine created, started,
#                                            sent a line, stopped, its memory
#                                            changed, renamed, moved onto a network
#                                            of its own, a forward added and taken
#                                            away, deleted; the pages' files
import http.client, json, os, re, subprocess, sys, time, urllib.parse

mode = sys.argv[1]
fail = 0
def ok(m): print("  ok    " + m, flush=True)
def bad(m):
    global fail
    print("  FAIL  " + m, flush=True); fail = 1
def check(c, m): ok(m) if c else bad(m)

if mode == "host":
    BIN, ROOT, PORT = sys.argv[2], sys.argv[3], int(sys.argv[4])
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
    SER, DIR = sys.argv[3], sys.argv[4]
    def serial():
        try: return open(SER, "rb").read().decode("latin-1")
        except OSError: return ""
    def password():
        m = re.findall(r"hvweb: password ([A-Z2-9]{8})\r?\n", serial())
        return m[-1] if m else None
ME = "http://%s:%d" % (HOST, UPORT)

def req(method, path, body=None, cookie=None, ctype="application/json", origin=ME, timeout=320):
    h = {}
    if cookie: h["Cookie"] = "hv=" + cookie
    if origin and method == "POST": h["Origin"] = origin
    if body is not None: h["Content-Type"] = ctype
    c = http.client.HTTPConnection(HOST, UPORT, timeout=timeout)
    try:
        c.request(method, path, body=body, headers=h)
        r = c.getresponse()
        return r.status, dict((k.lower(), v) for k, v in r.getheaders()), r.read().decode("utf-8", "replace")
    except (OSError, http.client.HTTPException) as e:
        return 0, {}, str(e)
    finally:
        c.close()
def wait_for(f, secs, what):
    t0 = time.time()
    while time.time() - t0 < secs:
        v = f()
        if v: return v
        time.sleep(1)
    bad("never: " + what); return None

if not wait_for(lambda: req("GET", "/login", timeout=5)[0] == 200, 600, "the server answered at " + ME): sys.exit(1)
pw = wait_for(password, 120, "the password")
s, h, b = req("POST", "/login", "password=" + pw, ctype="application/x-www-form-urlencoded")
m = re.search(r"hv=([0-9a-f]{32})", h.get("set-cookie", ""))
ck = m.group(1) if m else None
check(s == 302 and ck, "logged in (%d)" % s)

def vm(*args, expect=200):
    s, h, b = req("POST", "/api/vm", json.dumps({"args": list(args)}), cookie=ck)
    try: j = json.loads(b)
    except ValueError: j = {}
    return s, j.get("status"), j.get("output", b)
def setting(name, key, value):
    s, h, b = req("POST", "/api/set", json.dumps({"name": name, "key": key, "value": value}), cookie=ck)
    try: j = json.loads(b)
    except ValueError: j = {}
    return s, j.get("status"), j.get("output", b)

# what is refused, here and there
s, st, out = vm("attach", "b"); check(s == 400 and st == 400, "vm attach: not the page's (400)")
s, st, out = vm("disk", "b", "/etc/shadow"); check(s == 400, "vm disk with a file outside /vm: 400")
s, st, out = vm("create", "x;y", "64", "0"); check(s == 400, "a machine's name with a ';': 400")
s, st, out = vm("send", "b", "a\nb"); check(s == 400, "a line with a newline in it: 400")
s, st, out = vm("mkdisk", "/vm/../etc/x", "8"); check(s == 400, "a /vm path with ..: 400")
s, st, out = vm("mkdisk", "/vm/x/d.img", "8", "--fast"); check(s == 400, "vm mkdisk with a flag not --sparse: 400 (%d)" % s)
# create's words (review 3): a system's name, key=value, an ISO under /vm; no other path
s, st, out = vm("create", "x", "64", "0", "etc/hvweb/password"); check(s == 400, "vm create with a relative path (etc/hvweb/password): 400 (%d)" % s)
s, st, out = vm("create", "x", "64", "0", "c4ix.iso"); check(s == 400, "vm create with a file's name (c4ix.iso, not under /vm): 400 (%d)" % s)
s, st, out = vm("create", "x", "64", "0", "net=../x"); check(s == 400, "vm create net=../x: 400 (%d)" % s)
s, st, out = vm("network", "add", "lab", "../../etc"); check(s == 400, "vm network add with ..: 400 (%d)" % s)
s, h, b = req("POST", "/api/vm", "args=list", cookie=ck, ctype="application/x-www-form-urlencoded")
check(s == 415, "a plain form to /api/vm: 415 (%d)" % s)
s, h, b = req("POST", "/api/vm", json.dumps({"args": ["list"]}), cookie=ck, origin="http://evil.example")
check(s == 403, "/api/vm from another site's page: 403 (%d)" % s)
s, h, b = req("POST", "/api/vm", json.dumps({"args": ["list"]}))
check(s == 401, "/api/vm without a session: 401 (%d)" % s)
s, st, out = setting("b", "kernel", "/etc/x"); check(s == 400, "a vm.cfg key the page may not set: 400")
s, st, out = setting("b", "mb", "4096"); check(s == 400, "mb out of range: 400")
s, h, b = req("GET", "/", cookie=ck)
check(s == 200 and "/admin.js" in b and 'id="mlist"' in b, "the admin page (%d)" % s)
s, h, b = req("GET", "/admin.js", cookie=ck)
check(s == 200 and "api/vm" in b, "/admin.js, built in (%d)" % s)

if mode == "host":
    s, st, out = vm("create", "x", "64", "0", "c4ix-text", "cpus=2", "net=10.3.0.0/24")
    check(s == 200 and st not in (None, 400), "vm create x 64 0 c4ix-text cpus=2 net=10.3.0.0/24: the page may (status %s)" % st)
    # DISK_MB left out (the form's Disk empty): vm create's default disk
    s, st, out = vm("create", "x", "64", "c4ix-text")
    check(s == 200 and st not in (None, 400), "vm create x 64 c4ix-text, no DISK_MB: the page may (status %s)" % st)
    s, st, out = vm("create", "x"); check(s == 400, "vm create x, no MB: 400 (%d)" % s)
    s, st, out = vm("list")
    check(s == 200 and st not in (None, 0), "no vm here: vm list's job runs and fails, and says so (status %s)" % st)
    s, h, b = req("GET", "/api/host", cookie=ck)
    check(s == 404, "no hypervisor here: /api/host is 404 (%d)" % s)
    sys.exit(fail)

# in QEMU: the machine t1's life, through the API
s, st, out = vm("create", "t1", "64", "0", "c4ix-text")
check(s == 200 and st == 0 and "vm up t1" in out, "vm create t1 64 0 c4ix-text: made (%s)" % out.strip().splitlines()[-1:] )
s, st, out = vm("up", "t1")
check(st == 0, "vm up t1 (%s)" % out.strip()[-80:])
s, st, out = vm("list")
check(st == 0 and re.search(r"\bt1\b", out), "vm (the list) names t1, once up (%s)" % out.strip().replace("\n", " | ")[-120:])
ok_run = wait_for(lambda: '"name":"t1","state":"running"' in req("GET", "/api/machines", cookie=ck)[2], 120, "t1 running in /api/machines")
if ok_run: ok("t1 running, as /api/machines says")
tid = None
s, h, b = req("GET", "/api/machines", cookie=ck)
for mm in json.loads(b or "[]"):
    if mm["name"] == "t1": tid = mm["id"]
s, h, b = req("GET", "/api/info?id=%s" % tid, cookie=ck)
j = json.loads(b or "{}")
check(s == 200 and re.search(r"^name t1$", j.get("output", ""), re.M) and re.search(r"^mb 64$", j.get("output", ""), re.M),
      "/api/info?id=%s: INFO's lines, name t1, mb 64" % tid)
wait_for(lambda: "t1: c4ix-sh" in serial() or "vm%s t1:" % tid in serial(), 60, "t1's shell")
time.sleep(2)
s, st, out = vm("send", "t1", "echo hvweb-admin-ok")
check(st == 0, "vm send t1 echo hvweb-admin-ok (%s)" % out.strip())
if wait_for(lambda: "t1: hvweb-admin-ok" in serial(), 30, "t1 printed the line sent"): ok("... t1 printed it (COM1)")
s, h, b = req("GET", "/api/log?which=%d&max=16384" % (tid + 1), cookie=ck)
check(s == 200 and "hvweb-admin-ok" in json.loads(b or "{}").get("output", ""), "/api/log of t1's console has the line")
s, st, out = vm("stop", "t1", "-f")
check(st == 0, "vm stop t1 -f (%s)" % out.strip())
if wait_for(lambda: '"name":"t1","state":"halted"' in req("GET", "/api/machines", cookie=ck)[2], 60, "t1 halted"): ok("t1 halted")
s, st, out = setting("t1", "mb", "96")
check(s == 200 and st == 0, "/api/set t1 mb 96 (%s)" % out.strip())
# New disk image (admin.js HVNEWDISK): vm mkdisk --sparse, not over a file there, then its vm.cfg's disk
s, st, out = vm("mkdisk", "/vm/t1/disk1.img", "64", "--sparse")
check(st == 0 and "sparse" in out, "vm mkdisk /vm/t1/disk1.img 64 --sparse (%s)" % out.strip())
s, st, out = vm("mkdisk", "/vm/t1/disk1.img", "64", "--sparse")
check(st != 0 and "there already" in out, "... again: refused, the file is there (%s)" % out.strip())
s, st, out = setting("t1", "disk", "/etc/shadow")
check(s == 400, "/api/set disk with a file outside /vm: 400 (%d)" % s)
s, st, out = setting("t1", "disk", "/vm/t1/disk1.img")
check(s == 200 and st == 0, "/api/set t1 disk /vm/t1/disk1.img (%s)" % out.strip())
s, st, out = vm("up", "t1")
wait_for(lambda: '"name":"t1","state":"running"' in req("GET", "/api/machines", cookie=ck)[2], 120, "t1 running again")
s, h, b = req("GET", "/api/info?id=%s" % tid, cookie=ck)
check(re.search(r"^mb 96$", json.loads(b or "{}").get("output", ""), re.M), "... started again, its INFO says mb 96")
check(re.search(r"^blk0 [0-9]+ [0-9]+ 67108864 ", json.loads(b or "{}").get("output", ""), re.M), "... and its hd0 the new 64 MB image")
s, st, out = vm("rename", "t1", "t2")
check(st == 0, "vm rename t1 t2 (%s)" % out.strip())
check('"name":"t2"' in req("GET", "/api/machines", cookie=ck)[2], "... /api/machines names t2")
s, st, out = vm("network", "add", "lab", "10.3.0.0/24")
check(st == 0, "vm network add lab 10.3.0.0/24 (%s)" % out.strip())
s, st, out = vm("net", "t2", "lab")
check(st == 0, "vm net t2 lab (%s)" % out.strip())
s, st, out = vm("network")
check(st == 0 and re.search(r"lab.*10\.3\.0\.0/24", out) and "t2" in out, "vm network: lab, 10.3.0.0/24, with t2 on it")
s, st, out = vm("forward", "tcp", "8081", "t2:80")
check(st == 0 and "forwarded to t2" in out, "vm forward tcp 8081 t2:80 (%s)" % out.strip())
s, st, out = vm("forward")
check(st == 0 and "8081" in out, "vm forward lists 8081")
s, st, out = vm("forward", "-d", "tcp", "8081")
check(st == 0 and "no longer forwarded" in out, "vm forward -d tcp 8081 (%s)" % out.strip())
s, h, b = req("GET", "/api/host", cookie=ck)
check(s == 200 and json.loads(b or "{}").get("output"), "/api/host: HOST's lines")
s, st, out = vm("delete", "t2")
check(st != 0 and out, "vm delete t2 while it runs: refused (%s)" % out.strip()[-60:])
vm("stop", "t2", "-f")
wait_for(lambda: '"name":"t2","state":"halted"' in req("GET", "/api/machines", cookie=ck)[2], 60, "t2 halted")
s, st, out = vm("delete", "t2")
check(st == 0, "vm delete t2, once stopped (%s)" % out.strip()[-60:])
check('"name":"t2"' not in req("GET", "/api/machines", cookie=ck)[2], "... gone from /api/machines")
s, st, out = vm("network", "del", "lab")
check(st == 0, "vm network del lab (%s)" % out.strip())
open(os.path.join(DIR, "w5.done"), "w").close()
sys.exit(fail)
