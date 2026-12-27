#!/usr/bin/env python3
# clock-test.py ADDR LOG [MS] -- test-c4pc-clock's checks of C4IX's clock
# calibration, on a machine whose console is ADDR: a unix socket (QEMU's
# -serial unix:...,server=on), HOST:PORT (VirtualBox's and VMware's TCP
# serial port), or "exec:COMMAND" (COMMAND run on a pty, as at a keyboard:
# c4pc-host -i). Waits for the shell, prints the boot's calibration line
# (from the boot's output, else dmesg), mounts hd0 at /mnt/a and runs
# /mnt/a/clockrate MS (default 3000), timing it by this host's clock, then
# a sleep of 2 s (clockrate s 2000), and checks:
#   - the boot's rate (klog_calibrate's) is within a factor of two of the
#     rate the program ran at (cycles over the machine's ms of a run that
#     reads the clock once a million cycles): the boot times a loop with no
#     interrupts, faster than a program runs, but VirtualBox's 0.16 MHz is
#     out;
#   - cpms after the run (sched.c sched_learn's, from what the CPU ran) is
#     within 10% of the program's rate;
#   - cpustat's busy time over the run, by that cpms, is 90-110% of it (one
#     CPU flat out);
#   - the machine's ms of the run are within 5% of this host's (not with
#     CLOCK_SIM=1: a simulated clock, which need not keep this host's pace);
#   - the sleep, after cpms has moved, takes 1.8-2.6 s of this host's clock
#     (with CLOCK_SIM=1, 2000-2100 ms of the machine's): the rate is the CPU
#     accounting's, and nothing that keeps time reads it.
# Everything read goes to LOG. Exit 0 when all pass.
import os, re, socket, subprocess, sys, time

addr, log = sys.argv[1], open(sys.argv[2], "wb")
ms = int(sys.argv[3]) if len(sys.argv) > 3 else 3000
sim = os.environ.get("CLOCK_SIM") == "1"
proc = None
if addr.startswith("exec:"):
    import pty, select
    master, slave = pty.openpty()
    proc = subprocess.Popen(addr[5:], shell=True, stdin=slave, stdout=slave, stderr=slave, close_fds=True)
    os.close(slave)
    def rd():
        r, _, _ = select.select([master], [], [], 0.05)
        if not r: return b""
        try: return os.read(master, 65536)
        except OSError: return b""
    def wr(b): os.write(master, b)
else:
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
    def rd():
        try: return s.recv(65536)
        except (socket.timeout, OSError): return b""
    def wr(b): s.sendall(b)
seen = b""
def pump():
    global seen
    d = rd()
    if d:
        log.write(d); log.flush(); seen += d
def send(t):
    for ch in t.encode():
        wr(bytes([ch])); time.sleep(0.01)
def quit(code):
    if proc:
        proc.kill(); proc.wait()
    sys.exit(code)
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
    print("clock-test: no %r in %d s (log %s)" % (pat, limit, sys.argv[2]))
    quit(1)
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
# a sleep after the rate moved (clockrate s: umsleep), its lines timed
send("/mnt/a/clockrate s 2000\n")
_, s0 = expect(rb"CR sleep go\r?\n", 30)
slept, s1 = expect(rb"CR slept ms (-?\d+)\r?\n", 60)
sl = s1 - s0
fail = 0
def check(ok, what):
    global fail
    print("  %s  %s" % ("ok   " if ok else "FAIL ", what)); fail |= not ok
boot = int(cal.group(1))
check(rate > 0 and rate <= boot * 2 and boot <= rate * 2, "the boot's %d cycles a ms within a factor of two of the %d the program ran at (%+.1f%%)" % (boot, rate, (boot - rate) * 100.0 / max(rate, 1)))
check(cpms > 0 and abs(cpms - rate) * 10 <= rate, "cpms after the run, %d (before it %s), within 10%% of the program's %d (%+.1f%%)" % (cpms, go.group(1).decode(), rate, (cpms - rate) * 100.0 / max(rate, 1)))
check(900 <= busy <= 1100, "cpustat's busy time %.1f%% of the run's (90-110%%)" % (busy / 10.0))
if sim: print("  --     the machine's %d ms of the run against this host's %.0f: a simulated clock, not checked" % (gms, hms))
else: check(abs(gms - hms) * 20 <= hms, "the machine's %d ms of the run within 5%% of this host's %.0f" % (gms, hms))
gsl = int(slept.group(1))
if sim: check(2000 <= gsl <= 2100, "a 2 s sleep after cpms moved: %d ms of the machine's clock (2000-2100)" % gsl)
else: check(1.8 <= sl <= 2.6, "a 2 s sleep after cpms moved: %.2f s of this host's clock (1.8-2.6), %d ms of the machine's" % (sl, gsl))
send("shutdown\n"); time.sleep(3); pump()
quit(1 if fail else 0)
