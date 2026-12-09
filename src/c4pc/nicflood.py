#!/usr/bin/env python3
# nicflood.py GROUP:PORT SECS [PPS] -- a station on QEMU's multicast-socket
# LAN (-netdev socket,mcast=GROUP:PORT,localaddr=127.0.0.1), for
# test-c4pc-nicload.sh: for SECS seconds it floods the LAN with frames
# (PPS a second, 0 as fast as it can), and all along it pings the
# addresses in NICFLOOD_PING (comma-separated) from 192.168.77.99, a
# round each 0.5 s, then goes on pinging for NICFLOOD_AFTER seconds more
# (default 15) with no flood. The frames, in turn:
#   - ARP requests for 192.168.77.200 (no one's), broadcast: every port
#     of the switch and the router take them;
#   - UDP to port 9 of NICFLOOD_UDP's address (MAC,IP: a bridged machine,
#     which drops it);
#   - frames for a MAC no one has (the card in promiscuous mode takes them,
#     the switch drops them);
#   - UDP to the router's outside (the card's own MAC, NICFLOOD_CARD).
# NICFLOOD_MIX weighs them (default bcast:1,other:16,guest:1,card:2: mostly
# frames for no one, as a host's own traffic is to a promiscuous card).
# Answers ARP for 192.168.77.99. Prints, at the end, for each address,
# "ping ADDR during S/R after S/R" (sent/replied), and the frames sent.
import socket, struct, sys, time, threading, os, random

grp, port = sys.argv[1].split(":"); port = int(port)
secs = float(sys.argv[2]); pps = float(sys.argv[3]) if len(sys.argv) > 3 else 0
after = float(os.environ.get("NICFLOOD_AFTER", "15"))
targets = [a for a in os.environ.get("NICFLOOD_PING", "").split(",") if a]
MYMAC = bytes.fromhex("525400999999"); MYIP = socket.inet_aton("192.168.77.99")
BC = b"\xff" * 6

def mac(s): return bytes.fromhex(s.replace(":", ""))
def csum(b):
    if len(b) & 1: b += b"\0"
    s = sum(struct.unpack("!%dH" % (len(b) // 2), b))
    while s >> 16: s = (s & 0xffff) + (s >> 16)
    return (~s) & 0xffff
def ip(proto, src, dst, payload, ident=0):
    h = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload), ident & 0xffff, 0, 64, proto, 0, src, dst)
    return h[:10] + struct.pack("!H", csum(h)) + h[12:] + payload
def udp(src, dst, sp, dp, data):
    u = struct.pack("!HHHH", sp, dp, 8 + len(data), 0) + data
    ps = src + dst + struct.pack("!BBH", 0, 17, len(u))
    return u[:6] + struct.pack("!H", csum(ps + u) or 0xffff) + u[8:]
def arp(op, sha, spa, tha, tpa):
    return struct.pack("!HHBBH6s4s6s4s", 1, 0x0800, 6, 4, op, sha, spa, tha, tpa)

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM, socket.IPPROTO_UDP)
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
s.bind((grp, port))
s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton(grp) + socket.inet_aton("127.0.0.1"))
s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton("127.0.0.1"))
s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_LOOP, 1)
dest = (grp, port)

arpc = {}                     # ip -> mac, learned from what comes
got = {}                      # (addr, seq) -> time
lock = threading.Lock()
stop = False
def rx():
    while not stop:
        try:
            s.settimeout(0.2); d = s.recv(4096)
        except socket.timeout:
            continue
        if len(d) < 14 or d[6:12] == MYMAC: continue
        et = struct.unpack("!H", d[12:14])[0]
        if et == 0x0806 and len(d) >= 42:
            op, sha, spa, tha, tpa = struct.unpack("!H6s4s6s4s", d[20:42])
            with lock: arpc[spa] = sha
            if op == 1 and tpa == MYIP:
                s.sendto(sha + MYMAC + b"\x08\x06" + arp(2, MYMAC, MYIP, sha, spa), dest)
        elif et == 0x0800 and len(d) >= 42 and d[14 + 9] == 1 and d[30:34] == MYIP:
            hl = (d[14] & 15) * 4; icmp = d[14 + hl:]
            if icmp[0] == 0 and len(icmp) >= 8:
                ident, seq = struct.unpack("!HH", icmp[4:8])
                if ident == 0xc4c4:
                    with lock: got[(d[26:30], seq)] = time.time()
threading.Thread(target=rx, daemon=True).start()

def ping(a, seq):
    dst = socket.inet_aton(a)
    with lock: m = arpc.get(dst)
    if m is None:   # ask, and send this one broadcast: it is counted lost
        s.sendto(BC + MYMAC + b"\x08\x06" + arp(1, MYMAC, MYIP, b"\0" * 6, dst), dest)
        return
    body = struct.pack("!BBHHH", 8, 0, 0, 0xc4c4, seq) + b"nicload" * 8
    body = body[:2] + struct.pack("!H", csum(body)) + body[4:]
    s.sendto(m + MYMAC + b"\x08\x00" + ip(1, MYIP, dst, body, seq), dest)

udpt = os.environ.get("NICFLOOD_UDP", "")
card = os.environ.get("NICFLOOD_CARD", "")
mix = dict(w.split(":") for w in os.environ.get("NICFLOOD_MIX", "bcast:1,other:16,guest:1,card:2").split(","))
frames = [BC + MYMAC[:5] + b"\x01\x08\x06" + arp(1, MYMAC[:5] + b"\x01", socket.inet_aton("192.168.77.98"), b"\0" * 6, socket.inet_aton("192.168.77.200")),
          mac("06:aa:bb:cc:dd:ee") + MYMAC + b"\x08\x00" + ip(17, MYIP, socket.inet_aton("192.168.77.201"), udp(MYIP, socket.inet_aton("192.168.77.201"), 9, 9, b"x" * 1000))]
if udpt:
    m, a = udpt.split(","); a = socket.inet_aton(a)
    frames.append(mac(m) + MYMAC + b"\x08\x00" + ip(17, MYIP, a, udp(MYIP, a, 9999, 9, b"y" * 1400)))
if card:
    m, a = card.split(","); a = socket.inet_aton(a)
    frames.append(mac(m) + MYMAC + b"\x08\x00" + ip(17, MYIP, a, udp(MYIP, a, 9999, 9, b"z" * 200)))

# the mix: each kind as often as its weight says (bcast, other, guest, card)
kinds = ["bcast", "other"] + (["guest"] if udpt else []) + (["card"] if card else [])
frames = [f for f, k in zip(frames, kinds) for _ in range(int(mix.get(k, "1")))]
sent = {}
def send_round(seq):
    for a in targets:
        sent.setdefault(a, []).append((seq, time.time()))
        ping(a, seq)
t0 = time.time(); seq = 0; nf = 0; nextp = t0
phase_end = t0 + secs
while time.time() < phase_end:
    now = time.time()
    if now >= nextp:
        seq += 1; send_round(seq); nextp = now + 0.5
    if pps:
        due = int((now - t0) * pps)
        if nf >= due: time.sleep(0.0005); continue
    for f in frames:
        try: s.sendto(f, dest)
        except OSError: time.sleep(0.001)
    nf += len(frames)
flood_end = time.time(); lastseq = seq
while time.time() < flood_end + after:
    seq += 1; send_round(seq); time.sleep(0.5)
time.sleep(1); stop = True
print("nicflood: %d frames in %.1f s (%d a second)" % (nf, flood_end - t0, nf / max(flood_end - t0, 0.001)))
for a in targets:
    k = socket.inet_aton(a)
    d = [q for q, _ in sent.get(a, []) if q <= lastseq]; e = [q for q, _ in sent.get(a, []) if q > lastseq]
    dr = sum(1 for q in d if (k, q) in got); er = sum(1 for q in e if (k, q) in got)
    # the last 10 rounds of the ones after: every one answered?
    tail = e[-10:]; tr = sum(1 for q in tail if (k, q) in got)
    print("ping %s during %d/%d after %d/%d last %d/%d" % (a, len(d), dr, len(e), er, len(tail), tr))
sys.stdout.flush()
