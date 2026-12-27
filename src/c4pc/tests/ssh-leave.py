#!/usr/bin/env python3
"""ssh-leave.py CONSOLE GUEST ME LPORT RPORT -- clients that connect to GUEST's
port 22 and go without logging in (test-ssh.sh, docs/c4ix-ssh.md).

A TCP of its own, on the machine's cable: Ethernet frames in UDP datagrams,
sent to 127.0.0.1:RPORT and taken on LPORT, from address ME. QEMU's user
network is no use here: it gives the machine a FIN whatever its client did,
and it is the reset that matters -- a port scan's, or a Linux client's that
closed before the greeting came. Nor can it be on the same cable: it answers
what the machine sends to ME with resets of its own.

After each, Dropbear's session for it must end: the console (the file
CONSOLE) says so within LIMIT seconds. A line "ok ..." or "FAIL ..." for each.
"""
import os, re, socket, struct, sys, time

LIMIT = 10
TRIES = 20
console, guest, me = sys.argv[1], socket.inet_aton(sys.argv[2]), socket.inet_aton(sys.argv[3])
lport, rport = int(sys.argv[4]), int(sys.argv[5])
MAC = b'\x02\xc4\x00\x00\x00\x50'
FIN, SYN, RST, PSH, ACK = 1, 2, 4, 8, 16
wire = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
wire.bind(('127.0.0.1', lport))
wire.settimeout(0.001)
guest_mac = None


def csum(b):
    if len(b) % 2:
        b += b'\0'
    s = sum(struct.unpack('>%dH' % (len(b) // 2), b))
    while s >> 16:
        s = (s & 65535) + (s >> 16)
    return s ^ 65535


def frame(dst, kind, body):
    wire.sendto((dst + MAC + struct.pack('>H', kind) + body).ljust(60, b'\0'), ('127.0.0.1', rport))


def arp(op, mac, ip):
    frame(mac if op == 2 else b'\xff' * 6, 0x806, struct.pack('>HHBBH', 1, 0x800, 6, 4, op) + MAC + me + mac + ip)


def take():
    """the next IP packet for ME, or None; ARP is answered here"""
    global guest_mac
    try:
        f = wire.recv(4096)
    except socket.timeout:
        return None
    kind = struct.unpack('>H', f[12:14])[0]
    if kind == 0x806 and f[38:42] == me:
        if f[28:32] == guest:
            guest_mac = f[22:28]
        if f[21] == 1:
            arp(2, f[22:28], f[28:32])
    if kind == 0x800 and f[30:34] == me and f[26:30] == guest:
        return f[14:14 + struct.unpack('>H', f[16:18])[0]]
    return None


def session(port):
    """the pid of Dropbear's session for PORT, None before it has one, and
    the line it ended with: "Exit before auth from ...", or "Early exit ..."
    where the client had gone before its session was set up"""
    with open(console, 'rb') as f:
        t = f.read()
    m = re.search(rb'\[(\d+)\] [^\n]*Child connection from %s:%d\r?\n' % (re.escape(socket.inet_ntoa(me).encode()), port), t)
    if not m:
        return None, None
    e = re.search(rb'\[%s\] [^\n]*(Exit before auth|Early exit)[^\n]*' % m.group(1), t[m.end():])
    return int(m.group(1)), e and e.group(0).decode()


class Conn:
    def __init__(self, port):
        self.port, self.seq, self.ack, self.got, self.gone = port, 1000 * port, 0, b'', False
        for _ in range(20):
            self.send(SYN)
            end = time.time() + 1
            while time.time() < end and not self.ack:
                self.step()
            if self.ack:
                break
        if not self.ack:
            raise SystemExit('FAIL no SYN-ACK from port 22')

    def send(self, fl, data=b''):
        t = struct.pack('>HHIIBBHHH', self.port, 22, self.seq & 0xffffffff, self.ack & 0xffffffff, 80, fl, 8192, 0, 0) + data
        c = csum(me + guest + struct.pack('>HH', 6, len(t)) + t)
        t = t[:16] + struct.pack('>H', c) + t[18:]
        ip = struct.pack('>BBHHHBBH', 69, 0, 20 + len(t), 0, 0, 64, 6, 0) + me + guest
        frame(guest_mac, 0x800, ip[:10] + struct.pack('>H', csum(ip)) + ip[12:] + t)
        self.seq += len(data) + (1 if fl & (SYN | FIN) else 0)

    def step(self):
        p = take()
        if not p or p[9] != 6:
            return
        t = p[(p[0] & 15) * 4:]
        sp, dp, seq, ack = struct.unpack('>HHII', t[:12])
        if sp != 22 or dp != self.port:
            return
        fl, data = t[13], t[(t[12] >> 4) * 4:]
        if self.gone:
            # nobody here any more: what Linux says to bytes for a socket closed
            if data:
                self.seq = ack
                self.send(RST)
            return
        if fl & SYN and not self.ack:
            self.seq = 1000 * self.port + 1
            self.ack = seq + 1
            self.send(ACK)
        elif (data or fl & FIN) and seq == self.ack:
            self.got += data
            self.ack += len(data) + (1 if fl & FIN else 0)
            self.send(ACK)

    def until(self, f, what):
        end = time.time() + 30
        while not f():
            if time.time() > end:
                raise SystemExit('FAIL port %d: %s' % (self.port, what))
            self.step()

    def greeted(self):
        self.until(lambda: b'\n' in self.got, 'no greeting')

    def kexinit(self):
        """our greeting sent, and the server's whole KEXINIT here"""
        self.greeted()
        self.send(PSH | ACK, b'SSH-2.0-leave\r\n')
        at = self.got.index(b'\n') + 1
        self.until(lambda: len(self.got) >= at + 4 and len(self.got) >= at + 4 + struct.unpack('>I', self.got[at:at + 4])[0],
                   'no KEXINIT')

    def close(self):
        self.send(FIN | ACK)
        self.gone = True

    def reset(self):
        self.send(RST)
        self.gone = True

    def began(self):
        """whether Dropbear has started a session for it"""
        end = time.time() + 30
        while time.time() < end:
            if session(self.port)[0]:
                return True
            self.step()
        return False

    def ended(self):
        end = time.time() + LIMIT
        while time.time() < end:
            if session(self.port)[1]:
                return True
            self.step()
        return False


def packet(p):
    pad = 8 - (len(p) + 5) % 8
    pad += 8 if pad < 4 else 0
    return struct.pack('>IB', len(p) + pad + 1, pad) + p + os.urandom(pad)


def string(b):
    return struct.pack('>I', len(b)) + b


def closed_greeted(c):
    c.greeted()
    c.close()


def reset_half_greeting(c):
    c.greeted()
    c.send(PSH | ACK, b'SSH-2.0-le')
    c.reset()


def closed_kexinit(c):
    c.kexinit()
    c.close()


def closed_half_packet(c):
    c.kexinit()
    c.send(PSH | ACK, packet(b'\x14' + bytes(200))[:40])
    c.close()


def reset_kex(c):
    # our KEXINIT and a curve25519 key: gone while the server works on its answer
    c.kexinit()
    k = b'\x14' + os.urandom(16) + string(b'curve25519-sha256') + string(b'ssh-ed25519')
    k += 2 * string(b'chacha20-poly1305@openssh.com,aes128-ctr') + 2 * string(b'hmac-sha2-256') + 2 * string(b'none')
    k += 2 * string(b'') + bytes(5)
    c.send(PSH | ACK, packet(k) + packet(b'\x1e' + string(b'\x09' + bytes(31))))
    c.reset()


CASES = [(closed_greeted, 'closed after the greeting'), (reset_half_greeting, 'reset in its own greeting'),
         (closed_kexinit, 'closed after KEXINIT'), (closed_half_packet, 'closed inside a packet'),
         (reset_kex, 'reset in the key exchange')]
while not guest_mac:
    arp(1, bytes(6), guest)
    take()
bad = 0
port = 40000


def check(c, what):
    global bad
    t = time.time()
    if c.ended():
        return time.time() - t
    bad += 1
    print('FAIL a client %s: its session is still there after %d s' % (what, LIMIT), flush=True)
    return None


# gone before the greeting, as soon as the session is there: the reset has to
# come before the session has written all it has to, so a few of each (and
# the machine is kept busy, test-ssh.sh: that is a longer moment)
for how, what in (Conn.reset, 'reset'), (Conn.close, 'closed'):
    worst = 0
    for k in range(TRIES):
        port += 1
        c = Conn(port)
        if not c.began():
            raise SystemExit('FAIL port %d: no session for it' % port)
        how(c)
        t = check(c, '%s before the greeting (number %d)' % (what, k + 1))
        if t is None:
            break
        worst = max(worst, t)
    else:
        print('ok %d clients %s before the greeting: their sessions end (%.1f s at most)' % (TRIES, what, worst), flush=True)
for f, what in CASES:
    port += 1
    c = Conn(port)
    f(c)
    t = check(c, what)
    if t is not None:
        print('ok a client %s: its session ends (%.1f s)' % (what, t), flush=True)
sys.exit(1 if bad else 0)
