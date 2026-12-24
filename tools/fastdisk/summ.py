#!/usr/bin/env python3
# summ.py LOG...: each run's tests as a table: what, KB/s, the disk
# commands (hd0+hd1 reads, writes) it took, its busy cycles
import re, sys

def parse(path):
    t = open(path, "rb").read().decode("latin-1").replace("\r", "")
    out = []
    cmd = None; db = None; last_ds = None; up = None; upcmd = None
    rows = []
    for ln in t.split("\n"):
        m = re.search(r"c4ix@[^$]*\$ (.*)$", ln)
        if m:
            cmd = m.group(1).strip()
            if cmd.startswith(("cat /mnt", "busybox-mmu cat", "cp ")) and up is not None: upcmd = cmd
            continue
        m = re.match(r"DB (raw write|raw read|write|read): (\d+) KB in (\d+) ms, (\d+) KB/s", ln)
        if m:
            db = {"what": cmd, "kb": int(m.group(2)), "ms": int(m.group(3)), "kbs": int(m.group(4)), "busy": 0}
            rows.append(db); continue
        m = re.match(r"DB   cpu\d busy (\d+) kcyc", ln)
        if m and db: db["busy"] += int(m.group(1)); continue
        m = re.match(r"hd(\d) (\d+) (\d+) (\d+) (\d+)$", ln)
        if m:
            if cmd == "cat /proc/diskstats":
                pass
            d = int(m.group(1)); v = [int(x) for x in m.group(2, 3, 4, 5)]
            if d == 0: cur = v
            else:
                tot = [a + b for a, b in zip(cur, v)]
                if last_ds is not None and rows:
                    dl = [a - b for a, b in zip(tot, last_ds)]
                    rows[-1].setdefault("ds", dl)
                last_ds = tot
            continue
        m = re.match(r"(\d+\.\d+) \d+\.\d+$", ln)
        if m and cmd == "cat /proc/uptime":
            u = float(m.group(1))
            if up is not None and upcmd:
                rows.append({"what": upcmd, "kb": 16384 if "cat" in upcmd else 4096, "ms": int((u - up) * 1000),
                             "kbs": int((16384 if "cat" in upcmd else 4096) / max(u - up, 0.001)), "busy": 0})
            up = u; upcmd = None; continue
        if cmd and cmd.startswith(("cat /mnt", "busybox-mmu cat", "cp ")) and up is not None:
            upcmd = cmd
    return rows

for p in sys.argv[1:]:
    print("==", p)
    for r in parse(p):
        ds = r.get("ds")
        dss = "rd %6d cmds wr %6d cmds" % (ds[0], ds[2]) if ds else ""
        w = r["what"].replace("/mnt/a/dbench64.c4r", "D").replace("/mnt/a/dbench.c4r", "D")
        print("  %-42s %8d KB/s %7d ms  busy %8d kcyc  %s" % (w[:42], r["kbs"], r["ms"], r["busy"], dss))
