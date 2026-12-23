#!/usr/bin/env python3
# rttrelay.py PA PB DELAY_MS LOSSFILE -- a long, lossy wire between two
# QEMU PCs (test-c4pc-longrtt.sh): each PC's e1000 on a UDP socket netdev
# (-netdev socket,udp=127.0.0.1:PA,localaddr=127.0.0.1:PA+1, and PB the
# same), each Ethernet frame one datagram. What A sends to PA comes out to
# B's PB+1 DELAY_MS later, and back the same way: a round trip of twice
# DELAY_MS, as netem's delay would give, which needs root. LOSSFILE, read
# again whenever it changes, holds the share of frames dropped, in percent
# (0 none, 1 one in a hundred), each way, chosen by a seeded random so a
# run repeats. RTTRELAY_KBPS=N (default 0: none): each way a link of N
# kilobytes a second, frames waiting for it in a queue of RTTRELAY_QKB
# (default 384) kilobytes, one that finds it full dropped (a home
# router's): without one, bursts at the relay's speed overran QEMU's
# socket, which dropped them where nobody counts. On SIGTERM: the counts,
# one line, to stdout.
# RTTRELAY_PCAP=FILE: each frame's first 96 bytes as it comes in, a pcap
# (Ethernet) for tcpdump or a script; the MACs say which way it went.
import os, random, select, signal, socket, struct, sys, time, collections

pa, pb, delay, lossfile = int(sys.argv[1]), int(sys.argv[2]), float(sys.argv[3]) / 1000.0, sys.argv[4]
rnd = random.Random(4021)
sa = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); sa.bind(("127.0.0.1", pa))
sb = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); sb.bind(("127.0.0.1", pb))
for s in (sa, sb):
    s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 4 << 20)
to = {sa: (sb, ("127.0.0.1", pb + 1)), sb: (sa, ("127.0.0.1", pa + 1))}
kbps = float(os.environ.get("RTTRELAY_KBPS", "0")) * 1024
qmax = float(os.environ.get("RTTRELAY_QKB", "384")) * 1024
qs = {sa: collections.deque(), sb: collections.deque()}   # each way: (when, socket to send from, address, frame), in time order
free = {sa: 0.0, sb: 0.0}          # when each way's link is free
loss, lmt = 0.0, None
n = {"ab": 0, "ba": 0, "dropab": 0, "dropba": 0, "fullab": 0, "fullba": 0, "bytes": 0, "sendfail": 0}
pcap = None
if os.environ.get("RTTRELAY_PCAP"):
    pcap = open(os.environ["RTTRELAY_PCAP"], "wb")
    pcap.write(struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 96, 1))
done = False

def stop(*_):
    global done
    done = True
signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGINT, stop)

def readloss():
    global loss, lmt
    try:
        m = os.stat(lossfile).st_mtime
    except OSError:
        return
    if m == lmt:
        return
    lmt = m
    try:
        loss = float(open(lossfile).read().strip() or "0") / 100.0
    except ValueError:
        pass
    sys.stderr.write("rttrelay: loss %.2f%%\n" % (loss * 100))

last = 0.0
while not done:
    now = time.monotonic()
    if now - last > 0.2:
        readloss()
        last = now
    wait = 0.2
    for q in qs.values():
        while q and q[0][0] <= now:
            _, out, addr, f = q.popleft()
            try:
                out.sendto(f, addr)
            except OSError:
                n["sendfail"] += 1
        if q:
            wait = max(0.0, min(wait, q[0][0] - now))
    try:
        r, _, _ = select.select([sa, sb], [], [], wait)
    except InterruptedError:
        continue
    for s in r:
        try:
            f = s.recv(65536)
        except OSError:
            continue
        d = "ab" if s is sa else "ba"
        n[d] += 1
        n["bytes"] += len(f)
        if pcap:
            t = time.time()
            pcap.write(struct.pack("<IIII", int(t), int((t % 1) * 1e6), min(len(f), 96), len(f)) + f[:96])
        if loss and rnd.random() < loss:
            n["drop" + d] += 1
            continue
        out, addr = to[s]
        t = time.monotonic()
        if kbps:
            # the link: sent when it is free, past a full queue dropped
            if (free[s] - t) * kbps > qmax:
                n["full" + d] += 1
                continue
            free[s] = max(free[s], t) + len(f) / kbps
            t = free[s]
        qs[s].append((t + delay, out, addr, f))
print("rttrelay: A to B %d frames (%d dropped, %d at a full queue), B to A %d (%d, %d), %d bytes, round trip %d ms, %s, %d sends failed"
      % (n["ab"], n["dropab"], n["fullab"], n["ba"], n["dropba"], n["fullba"], n["bytes"], int(delay * 2000),
         "a link of %d KB/s each way, a queue of %d KB" % (kbps / 1024, qmax / 1024) if kbps else "no link speed", n["sendfail"]))
if pcap:
    pcap.close()
sys.stdout.flush()
