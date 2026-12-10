#!/usr/bin/env python3
# ssh-pty.py LOG SSH-ARGS... -- test-ssh's interactive login (docs/c4ix-ssh.md,
# S2): OpenSSH's ssh -tt on a pty of this host's, as a person at a terminal
# would run it. The password comes from SSH_ASKPASS (SSH_ASKPASS_REQUIRE=
# force), not from these keys. Then, at C4IX's shell on the far pty:
#   - `echo $TERM $HOME $SSH_TTY $SSH_CONNECTION`: the environment Dropbear
#     gave the shell (TERM from the client, which this sets to xterm; the
#     pty's /dev/pts/N; QEMU's user network's 10.4.0.254 to 10.4.0.2 22);
#   - `ls /`, whose listing has bin and etc;
#   - `spin 100000` (25 minutes of ticks), and Ctrl+C: the prompt comes back
#     (the shell, the session's leader, is spared; S1);
#   - `exit 5`: ssh ends, with the status the shell gave.
# Each step prints "ok STEP" or "FAIL STEP: what came"; the far side's bytes
# go to LOG. Exit 0 when every step passed.
import os, pty, re, select, sys, time

log = open(sys.argv[1], 'wb')
argv = sys.argv[2:]
env = dict(os.environ, TERM='xterm')
pid, fd = pty.fork()
if pid == 0:
    os.execvpe(argv[0], argv, env)

buf = b''
def more(t):
    global buf
    r, _, _ = select.select([fd], [], [], t)
    if not r:
        return False
    try:
        d = os.read(fd, 4096)
    except OSError:
        d = b''
    if not d:
        raise EOFError
    log.write(d); log.flush()
    buf += d
    return True

before = b''     # what came before the last match

def expect(pat, limit):
    """wait until PAT (a regex over bytes) is in what came since the last
    match; True if so, with what came before it in `before`"""
    global buf, before
    end = time.time() + limit
    while True:
        m = re.search(pat, buf)
        if m:
            before = buf[:m.start()]
            buf = buf[m.end():]
            return True
        left = end - time.time()
        if left <= 0:
            return False
        try:
            more(min(left, 1.0))
        except EOFError:
            m = re.search(pat, buf)
            if m:
                before = buf[:m.start()]
                buf = buf[m.end():]
                return True
            return False

def drain(t):
    """what comes in the next T seconds, kept in buf"""
    end = time.time() + t
    while time.time() < end:
        try:
            more(max(0.05, end - time.time()))
        except EOFError:
            return

fail = 0
def step(name, good, why=''):
    global fail
    if good:
        print(f'ok {name}')
    else:
        fail = 1
        tail = buf[-200:].decode('latin-1').replace('\r', '\\r').replace('\n', '\\n')
        print(f'FAIL {name}: {why} [{tail}]')
    sys.stdout.flush()

def send(s):
    os.write(fd, s)

# C4IX's sh: "c4ix@HOST:DIR$" on a line of its own (src/c4ix/user/sh.c)
PROMPT = rb'c4ix@[^\r\n]*\$\r?\n'
t0 = time.time()
ok = expect(PROMPT, 240)
step('a prompt after the login (%.1f s)' % (time.time() - t0), ok, 'no prompt')
if ok:
    # the echo of the line itself has the names, not their values
    send(b'echo $TERM $HOME $SSH_TTY $SSH_CONNECTION\r')
    m = expect(rb'xterm /\S* /dev/pts/\d+ 10\.4\.0\.254 \d+ 10\.4\.0\.2 22\r?\n', 60)
    step('TERM, HOME, SSH_TTY (a pty) and SSH_CONNECTION in the shell', m,
         'not "xterm HOME /dev/pts/N 10.4.0.254 PORT 10.4.0.2 22"')
    expect(PROMPT, 30)
    send(b'ls /\r')
    ok = expect(PROMPT, 60)
    names = re.findall(rb'^(\w+)/?\r?$', before, re.M)
    step('ls / lists bin and etc', ok and b'bin' in names and b'etc' in names, 'no listing')
    # spin with 100000 ticks of 3 M cycles: 25 minutes at 200 MHz
    send(b'spin 100000\r')
    drain(5)
    busy = b'spin: tick' in buf and not re.search(PROMPT, buf)
    step('spin runs: its ticks, no prompt', busy, 'no ticks, or a prompt came back by itself')
    send(b'\x03')
    t1 = time.time()
    ok = expect(PROMPT, 60)
    ok = ok and b'^C' in before and b'spin: finished' not in before
    step('Ctrl+C (echoed ^C) ends spin, the prompt is back (%.1f s)' % (time.time() - t1), ok, 'no prompt after ^C')
    send(b'echo still-here\r')
    step('the shell lives on', expect(rb'still-here\r?\n', 60), 'no echo')
    expect(PROMPT, 30)
    send(b'exit 5\r')
# ssh's end, and its status
end = time.time() + 120
while time.time() < end:
    try:
        more(1.0)
    except EOFError:
        break
try:
    _, st = os.waitpid(pid, 0)
    code = os.waitstatus_to_exitcode(st)
except ChildProcessError:
    code = -1
step('ssh ends with the shell\'s status, 5 (it was %d)' % code, code == 5, 'wrong status')
sys.exit(fail)
