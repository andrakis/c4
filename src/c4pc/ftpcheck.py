#!/usr/bin/env python3
# ftpcheck.py MON GUEST CPORT TAG [USER PASS [ro]] -- an FTP client
# (Python's ftplib, the way WinSCP and FileZilla talk) against Busybox's
# ftpd in a C4IX machine on QEMU's user network, for test-c4pc-ftp.sh.
#
# MON is QEMU's monitor (a unix socket). The host reaches the guest only
# through forwards (slirp), so each data port the server names, in a 227
# (PASV) or 229 (EPSV) reply, is forwarded from a free host port with
# hostfwd_add, and the client connects there. CPORT is the host port
# already forwarded to the server's control port. GUEST is the machine's
# address, which a 227 must name. Active mode (PORT) needs no forward: the
# server connects back to the host through slirp.
#
# A login as USER with PASS (default root and secret); then, writable:
# LIST of the empty folder, MKD, STOR, LIST again in ls -l's form with the
# folder and the file's size (WinSCP's parser takes no other), NLST, RETR
# and SIZE, a folder's own file, EPSV, PORT's LIST, RETR and STOR, DELE
# and a rename. "ro": LIST and RETR of what is there, STOR and MKD refused.
# "big FILE": TYPE I, then FILE (tens of MB) up in PASV (pasv.bin), PORT
# (port.bin) and as WinSCP sends a big file (winscp.bin.filepart, then
# RNFR/RNTO), each's SIZE and CRC-32 fetched back the host's.
# Prints "TAG: ok ..." or "TAG: FAIL ..." for each check, the listing's
# lines as "TAG: | ...", and "TAG: passed" or "TAG: N FAILED"; exit 1 if one failed.
import ftplib, io, os, re, socket, sys, time, zlib

mon_path, guest, cport, tag = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4]
user = sys.argv[5] if len(sys.argv) > 5 else "root"
password = sys.argv[6] if len(sys.argv) > 6 else "secret"
readonly = len(sys.argv) > 7 and sys.argv[7] == "ro"
# "big FILE": FILE (tens of MB) up in PASV, in PORT, and as WinSCP sends a
# big file (to NAME.filepart, then RNFR/RNTO), each fetched back
bigfile = sys.argv[8] if len(sys.argv) > 8 and sys.argv[7] == "big" else None
fails = 0

def ok(what): print("%s: ok    %s" % (tag, what)); sys.stdout.flush()
def bad(what):
    global fails
    fails += 1
    print("%s: FAIL  %s" % (tag, what)); sys.stdout.flush()
def check(what, cond, extra=""):
    (ok if cond else bad)(what + ("" if cond or not extra else " (" + extra + ")"))

def monitor(cmd):
    m = socket.socket(socket.AF_UNIX); m.settimeout(5); m.connect(mon_path)
    time.sleep(0.2)
    try: m.recv(65536)
    except OSError: pass
    m.send(cmd.encode() + b"\n"); time.sleep(0.3)
    try: r = m.recv(65536)
    except OSError: r = b""
    m.close()
    return r.decode("latin-1")

def free_port():
    s = socket.socket(); s.bind(("127.0.0.1", 0)); p = s.getsockname()[1]; s.close(); return p

forwards = {}
def forward(port):
    if port not in forwards:
        h = free_port()
        monitor("hostfwd_add n0 tcp:127.0.0.1:%d-%s:%d" % (h, guest, port))
        forwards[port] = h
    return forwards[port]

class Client(ftplib.FTP):
    """PASV or EPSV as the server answers them, its port reached by a forward"""
    use_epsv = False
    pasv_host = "?"
    replies = []
    def makepasv(self):
        if self.use_epsv:
            r = self.sendcmd("EPSV")
            self.replies.append(r)
            port = int(re.search(r"\(\|\|\|(\d+)\|\)", r).group(1))
        else:
            r = self.sendcmd("PASV")
            self.replies.append(r)
            n = [int(x) for x in re.search(r"(\d+),(\d+),(\d+),(\d+),(\d+),(\d+)", r).groups()]
            self.pasv_host = "%d.%d.%d.%d" % tuple(n[:4])
            port = n[4] * 256 + n[5]
        return "127.0.0.1", forward(port)

# a Unix listing's line: type and mode, links, owner, group, size, date, name
UNIX = re.compile(r"^([-dl])[-rwxsStT]{9}\s+\d+\s+\S+\s+\S+\s+(\d+)\s+[A-Z][a-z]{2}\s+\d{1,2}\s+(\d\d:\d\d|\d{4})\s+(.+)$")
def listing(f, show=False):
    lines = []
    f.retrlines("LIST", lines.append)
    if show:
        for l in lines: print("%s: | %s" % (tag, l))
    return lines
def parse(lines):
    got = {}
    for l in lines:
        m = UNIX.match(l)
        if m: got[m.group(4)] = (m.group(1), int(m.group(2)))
    return got
def crc(d): return "%08x %d" % (zlib.crc32(d), len(d))
def fetch(f, name):
    buf = io.BytesIO(); f.retrbinary("RETR " + name, buf.write); return buf.getvalue()

data = os.urandom(150000)
want = crc(data)

f = Client()
t0 = time.time()
try:
    f.connect("127.0.0.1", cport, timeout=60)
    f.login(user, password)
    ok("login as %s (%.1f s)" % (user, time.time() - t0))
except Exception as e:
    bad("login as %s: %r" % (user, e)); print("%s: 1 FAILED" % tag); sys.exit(1)
try:
    feat = f.sendcmd("FEAT")
except ftplib.Error as e:
    feat = str(e)
print("%s: FEAT %s" % (tag, " ".join(feat.split())))
print("%s: SYST %s" % (tag, f.sendcmd("SYST")))
f.set_pasv(True)

if bigfile:
    big = open(bigfile, "rb").read()
    bwant = crc(big)
    print("%s: the file: %s" % (tag, bwant))
    f.sendcmd("TYPE I")
    for name, pasv, part in (("pasv.bin", True, False), ("port.bin", False, False), ("winscp.bin", True, True)):
        f.set_pasv(pasv)
        try:
            t0 = time.time()
            f.storbinary("STOR " + (name + ".filepart" if part else name), io.BytesIO(big), 65536)
            if part: f.rename(name + ".filepart", name)
            secs = time.time() - t0
            size = f.size(name)
            check("%s STOR %s%s: %d bytes in %.0f s, SIZE says %s" % ("PASV" if pasv else "PORT", name,
                  " (as .filepart, then renamed)" if part else "", len(big), secs, size), size == len(big))
            d = fetch(f, name)
            check("... RETR %s: %s, the host's %s" % (name, crc(d), bwant), crc(d) == bwant)
        except Exception as e:
            bad("%s: %r" % (name, e))
    f.set_pasv(True)
elif readonly:
    try:
        g = parse(listing(f, True))
        check("PASV LIST, read-only: what is there, in ls -l's form", len(g) > 0, repr(g))
        name = [n for n in g if g[n][0] == "-"][0]
        d = fetch(f, name)
        check("PASV RETR %s, read-only: %d bytes, as LIST said" % (name, len(d)), len(d) == g[name][1])
    except Exception as e:
        bad("read-only LIST and RETR: %r" % e)
    try:
        f.storbinary("STOR nope.bin", io.BytesIO(b"x"))
        bad("STOR read-only: it was taken")
    except ftplib.error_perm as e:
        ok("STOR read-only: refused (%s)" % str(e)[:3])
    except Exception as e:
        bad("STOR read-only: %r" % e)
    try:
        f.mkd("nope")
        bad("MKD read-only: it was made")
    except ftplib.error_perm as e:
        ok("MKD read-only: refused (%s)" % str(e)[:3])
else:
    # passive (PASV): the address in 227 the machine's
    try:
        l0 = listing(f)
        ok("PASV LIST of the empty folder (%d lines)" % len(l0))
    except Exception as e:
        bad("PASV LIST: %r" % e)
    check("PASV's 227 names the machine's address, %s" % guest, f.pasv_host == guest,
          "it said %s: %s" % (f.pasv_host, f.replies[-1:]))
    try:
        f.mkd("duke3d")
        ok("MKD duke3d")
    except Exception as e:
        bad("MKD: %r" % e)
    try:
        f.storbinary("STOR duke3d.grp", io.BytesIO(data))
        ok("PASV STOR duke3d.grp (%d bytes)" % len(data))
    except Exception as e:
        bad("STOR: %r" % e)
    try:
        l1 = listing(f, True)
        g = parse(l1)
        check("LIST: every line in ls -l's form, owner and group too (%d lines)" % len(l1), len(l1) > 0 and len(g) == len(l1))
        check("LIST shows the folder duke3d, a directory", g.get("duke3d", ("?",))[0] == "d", repr(g))
        check("LIST shows duke3d.grp, a file of %d bytes" % len(data), g.get("duke3d.grp") == ("-", len(data)), repr(g))
    except Exception as e:
        bad("LIST after STOR: %r" % e)
    try:
        n = f.nlst()
        check("NLST names both", "duke3d" in n and "duke3d.grp" in n, repr(n))
    except Exception as e:
        bad("NLST: %r" % e)
    try:
        d = fetch(f, "duke3d.grp")
        check("PASV RETR: every byte back", crc(d) == want, "%d bytes" % len(d))
        check("SIZE duke3d.grp", f.size("duke3d.grp") == len(data))
    except Exception as e:
        bad("RETR, SIZE: %r" % e)
    try:
        f.cwd("duke3d"); f.storbinary("STOR inner.txt", io.BytesIO(b"inner\n"))
        g = parse(listing(f))
        check("CWD duke3d, STOR, LIST there", g.get("inner.txt") == ("-", 6), repr(g))
        f.cwd("/")
    except Exception as e:
        bad("CWD and a file inside: %r" % e)

    # EPSV
    f.use_epsv = True
    try:
        g = parse(listing(f))
        check("EPSV LIST", g.get("duke3d.grp") == ("-", len(data)), repr(g))
        check("EPSV RETR: every byte back", crc(fetch(f, "duke3d.grp")) == want)
    except Exception as e:
        bad("EPSV: %r" % e)
    f.use_epsv = False

    # active (PORT): the server connects back, to the host through slirp
    f.set_pasv(False)
    try:
        g = parse(listing(f))
        check("PORT (active) LIST", g.get("duke3d.grp") == ("-", len(data)), repr(g))
        check("PORT RETR: every byte back", crc(fetch(f, "duke3d.grp")) == want)
        f.storbinary("STOR up2.bin", io.BytesIO(data[:5000]))
        g = parse(listing(f))
        check("PORT STOR, then LIST shows it", g.get("up2.bin") == ("-", 5000), repr(g))
    except Exception as e:
        bad("PORT: %r" % e)
    f.set_pasv(True)
    try:
        f.delete("up2.bin"); f.rename("duke3d.grp", "game.grp")
        g = parse(listing(f))
        check("DELE, and RNFR/RNTO", "up2.bin" not in g and g.get("game.grp") == ("-", len(data)), repr(g))
    except Exception as e:
        bad("DELE, RNFR/RNTO: %r" % e)
try:
    f.quit()
    ok("QUIT")
except Exception as e:
    bad("QUIT: %r" % e)
print("%s: %s" % (tag, "passed" if fails == 0 else "%d FAILED" % fails))
sys.exit(1 if fails else 0)
