#!/usr/bin/env python3
# clock-test.py ADDR LOG [MS] -- test-c4pc-clock's checks of C4IX's clock
# calibration, on a machine whose COM1 is ADDR: a unix socket (QEMU's
# -serial unix:...,server=on) or HOST:PORT (VirtualBox's and VMware's TCP
# serial port). Waits for the shell, prints the boot's calibration line
# (from the boot's output, else dmesg), mounts hd0 at /mnt/a and runs /mnt/a/clockrate MS (default
# 3000), timing it by this host's clock, and checks:
#   - the boot's rate (klog_calibrate's) is within a factor of two of the
#     rate the program ran at (cycles over the machine's ms of a run that
#     reads the clock once a million cycles): the boot times a loop with no
#     interrupts, faster than a program runs, but VirtualBox's 0.16 MHz is
#     out;
#   - cpms after the run (sched.c sched_learn's, from what the CPU ran) is
#     within 10% of the program's rate;
#   - cpustat's busy time over the run, by that cpms, is 90-110% of it (one
#     CPU flat out);
#   - the machine's ms of the run are within 5% of this host's.
# Everything read goes to LOG. Exit 0 when all pass.
import os, re, socket, sys, time

addr, log = sys.argv[1], open(sys.argv[2], "wb")
ms = int(sys.argv[3]) if len(sys.argv) > 3 else 3000
for _ in range(600):
    try:
        if os.path.exists(addr) or "/" in addr:
            s = socket.socket(socket.AF_UNIX); s.connect(addr)
        else:
            h, p = addr.rsplit(":", 1); s = socket.create_connection((h, int(p)), 5)
        break
    except OSError:
        time.sleep(0.5)
else:
    sys.exit("clock-test: no line at %s" % addr)
s.settimeout(0.05)
seen = b""
def pump():
    global seen
    try:
        d = s.recv(65536)
    except socket.timeout:
        return
    except OSError:
        return
    if d:
        log.write(d); log.flush(); seen += d
def send(t):
    for ch in t.encode():
        s.sendall(bytes([ch])); time.sleep(0.01)
def expect(pat, limit, poke=None):
    """the first match of PAT after the mark, waiting LIMIT s; and when it came"""
    global mark
    end = time.time() + limit; last = 0
    while time.time() < end:
        m = re.compile(pat).search(seen, mark)
        if m:
            mark = m.end(); return m, time.monotonic()
        if poke and time.time() - last > 5: send(poke); last = time.time()
        pump()
    sys.exit("clock-test: no %r in %d s (log %s)" % (pat, limit, sys.argv[2]))
mark = 0
expect(rb"c4ix@[^\r\n]*\$ ?$|c4ix@\S*\$ ", 600, "\n")
# the boot's line: on the console as it booted (c4pc's text entries), else dmesg's
CAL = rb"clock calibrated: (\d+) cycles a millisecond[^\r\n]*\r?\n"
cal = re.compile(CAL).search(seen)
if not cal:
    send("dmesg\n")
    cal, _ = expect(CAL, 30)
print("boot:", cal.group(0).decode(errors="replace").strip())
send("mount hd0 /mnt/a\n"); time.sleep(2); pump()
send("/mnt/a/clockrate %d\n" % ms)
go, t0 = expect(rb"CR go cpms (\d+)\r?\n", 60)
done, t1 = expect(rb"CR done ms (\d+) cycles (\d+) rate (\d+) cpms (\d+) busy (-?\d+) permille\r?\n", ms / 1000 * 3 + 60)
gms, rate, cpms, busy = int(done.group(1)), int(done.group(3)), int(done.group(4)), int(done.group(5))
hms = (t1 - t0) * 1000
print("run: %s" % done.group(0).decode().strip())
print("host: %.0f ms by this host's clock, the machine's %d" % (hms, gms))
fail = 0
def check(ok, what):
    global fail
    print("  %s  %s" % ("ok   " if ok else "FAIL ", what)); fail |= not ok
boot = int(cal.group(1))
check(rate > 0 and rate <= boot * 2 and boot <= rate * 2, "the boot's %d cycles a ms within a factor of two of the %d the program ran at (%+.1f%%)" % (boot, rate, (boot - rate) * 100.0 / max(rate, 1)))
check(cpms > 0 and abs(cpms - rate) * 10 <= rate, "cpms after the run, %d (before it %s), within 10%% of the program's %d (%+.1f%%)" % (cpms, go.group(1).decode(), rate, (cpms - rate) * 100.0 / max(rate, 1)))
check(900 <= busy <= 1100, "cpustat's busy time %.1f%% of the run's (90-110%%)" % (busy / 10.0))
check(abs(gms - hms) * 20 <= hms, "the machine's %d ms of the run within 5%% of this host's %.0f" % (gms, hms))
send("shutdown\n"); time.sleep(3); pump()
sys.exit(1 if fail else 0)
