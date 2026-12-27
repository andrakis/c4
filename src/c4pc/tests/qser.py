#!/usr/bin/env python3
# qser.py SOCK LOG STEP... -- drive QEMU's COM1, a unix socket (QEMU the
# server: -serial unix:SOCK,server=on,wait=off), for the tests that run
# c4pc.elf in QEMU (test-c4pc-net.sh). Each STEP is "expect:TEXT" (wait for
# TEXT, QSER_T seconds at most, 120 if not said), "send:TEXT" (\n, \r, \e
# and \d, a down arrow, understood; a byte each 10 ms, as typing), or
# "sleep:S", or "mon:TEXT" (a line to QEMU's monitor, QSER_MON=its unix
# socket: mon:sendkey ctrl-alt-home is the PC's keyboard, which an
# attached guest does not take as it takes the serial line's bytes),
# or "until:S:PATH" (as sleep:S, but over as soon as the file PATH is
# there: another qser's machine done with this one, test-c4pc-bridge.sh),
# or "cmd:TEXT" (TEXT typed as send's, and a newline, then the shell's next
# prompt, QSER_PROMPT or "c4ix@", waited for, as expect's: a command's end,
# where an expect of its output could match its own echo, test-c4pc-ftp.sh),
# or "note:TEXT" (a line "@@ TEXT" written to LOG, not sent: a marker
# for the test to find in LOG on a line of its own, where a guest's
# output could split the echo of a command, test-c4pc-mixed.sh).
# Everything read goes to LOG. Exit 1 on a timeout, 0 when the
# steps are done and QEMU closed the line (or 120 s more passed).
import socket, sys, time, os

path, log = sys.argv[1], open(sys.argv[2], "wb")
limit = float(os.environ.get("QSER_T", "120"))
for _ in range(100):
    try:
        s = socket.socket(socket.AF_UNIX); s.connect(path); break
    except OSError:
        time.sleep(0.1)
s.settimeout(0.2)
seen = b""
mon = None
if os.environ.get("QSER_MON"):
    for _ in range(100):
        try:
            mon = socket.socket(socket.AF_UNIX); mon.connect(os.environ["QSER_MON"]); break
        except OSError:
            time.sleep(0.1)
    mon.settimeout(0.2)

def pump():
    global seen
    try:
        d = s.recv(65536)
    except socket.timeout:
        return True
    if not d:
        return False
    log.write(d); log.flush()
    seen += d
    return True

# \n \r, \e escape, \d the down arrow, \N Ctrl-N (GRUB's own down: its
# x86_64-efi build over a serial line takes no arrow's escape sequence)
def unesc(t):
    return t.replace("\\n", "\n").replace("\\r", "\r").replace("\\e", "\x1b").replace("\\d", "\x1b[B").replace("\\N", "\x0e").encode()

for step in sys.argv[3:]:
    kind, _, arg = step.partition(":")
    if kind == "expect":
        want = arg.encode()
        t0 = time.time()
        while want not in seen:
            if not pump() or time.time() - t0 > limit:
                print("qser: never saw %r" % arg); sys.stdout.flush(); sys.exit(1)
        seen = seen[seen.index(want) + len(want):]
    elif kind == "send":
        for b in unesc(arg):
            s.send(bytes([b])); time.sleep(0.01)
    elif kind == "cmd":
        # what came before is the last prompt's; the echo has no prompt in it
        seen = b""
        for b in unesc(arg + "\\n"):
            s.send(bytes([b])); time.sleep(0.01)
        want = os.environ.get("QSER_PROMPT", "c4ix@").encode()
        t0 = time.time()
        while want not in seen:
            if not pump() or time.time() - t0 > limit:
                print("qser: %r never ended (no prompt after it)" % arg); sys.stdout.flush(); sys.exit(1)
        seen = seen[seen.index(want) + len(want):]
    elif kind == "note":
        log.write(b"\n@@ " + arg.encode() + b"\n"); log.flush()
    elif kind == "mon":
        mon.send(arg.encode() + b"\n"); time.sleep(0.3)
        try: mon.recv(65536)
        except OSError: pass
    elif kind == "sleep":
        t0 = time.time()
        while time.time() - t0 < float(arg):
            if not pump(): break
    elif kind == "until":
        secs, _, there = arg.partition(":")
        t0 = time.time()
        while time.time() - t0 < float(secs) and not os.path.exists(there):
            if not pump(): break
t0 = time.time()
while time.time() - t0 < 120 and pump():
    pass
