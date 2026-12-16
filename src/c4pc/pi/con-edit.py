#!/usr/bin/env python3
# con-edit.py CMD... -- the console's line editor (sh.c's ed_*, ESC _ T e):
# run CMD (c4pc-host -i ..., as the Pi's c4ix.service runs it) on a pty of
# this host's, as someone at its terminal, and at the console's prompt:
#   - Left, Left and X: "echo aXbc" runs, and Up runs it again;
#   - Ctrl-C drops the line typed ("^C"), the kernel giving it to the shell
#     as a key, and the line after it runs;
#   - Tab completes a builtin's name and a directory's;
#   - cat still has the host's own line, and Ctrl-C stops it, showing ^C
#     and no more: the task it was is in dmesg;
#   - shutdown.
# Prints "ok NAME" or "FAIL NAME: WHY" for each; exit 1 if any failed.
import os, pty, re, select, sys, time

pid, fd = pty.fork()
if pid == 0:
    os.execvp(sys.argv[1], sys.argv[1:])
buf = b''
before = b''
def more(t):
    global buf
    r, _, _ = select.select([fd], [], [], t)
    if not r: return False
    try: d = os.read(fd, 4096)
    except OSError: d = b''
    if not d: raise EOFError
    buf += d
    return True
def expect(pat, limit):
    """PAT in what came; what came before it in `before`, the rest kept"""
    global buf, before
    end = time.time() + limit
    while True:
        m = re.search(pat, buf)
        if m:
            before = buf[:m.start()]
            buf = buf[m.end():]
            return m
        if time.time() > end: return None
        try: more(min(0.5, max(0.05, end - time.time())))
        except EOFError: return None
fail = 0
def step(name, good, why):
    global fail
    if good: print('ok ' + name)
    else:
        fail = 1
        print('FAIL %s: %s [%r]' % (name, why, buf[-200:]))
    sys.stdout.flush()
def send(s):
    for b in s:
        os.write(fd, bytes([b]))
        time.sleep(0.02)

PROMPT = rb'c4ix@[^\r\n$]*\$ '
LEFT, UP = b'\x1b[D', b'\x1b[A'
ok = expect(PROMPT, 300)
step('the console\'s prompt, the line on it', ok, 'no prompt')
if ok:
    time.sleep(2)
    try:
        while more(0.3): pass
    except EOFError: pass
    buf = b''
    def runs(keys, out, name):
        send(keys)
        step(name, expect(rb'\n' + out + rb'\r?\n', 60), 'not ' + out.decode())
        expect(PROMPT, 30)
    runs(b'echo abc' + LEFT + LEFT + b'X\r', b'aXbc', 'Left, Left and X: "echo aXbc" runs')
    runs(UP + b'\r', b'aXbc', 'Up and Enter: the line before again')
    send(b'echo never')
    time.sleep(0.5)
    send(b'\x03')
    m = expect(PROMPT, 30)
    step('Ctrl-C drops the line: ^C and a prompt', m and b'^C' in before and b'interrupt' not in before,
         'no ^C, or the kernel\'s interrupt')
    runs(b'echo after\r', b'after', '... and the line after it runs')
    runs(b'ech\t' + b'tabbed\r', b'tabbed', 'Tab completes a builtin: "ech" to "echo "')
    runs(b'echo /et\t\r', b'/etc/', 'Tab completes a directory: "/et" to "/etc/"')
    send(b'cat\r')
    time.sleep(2)
    send(b'typed\r')
    m = expect(rb'typed\r?\n', 30) and expect(rb'typed\r?\n', 30)
    step('cat: the host echoes the line and cat writes it', m, 'not twice')
    send(b'\x03')
    m = expect(PROMPT, 30)
    step('Ctrl-C stops cat: ^C alone, and the prompt is back', m and before == b'^C\r\n', 'before it came %r' % before)
    send(b'dmesg\r')
    step('... and dmesg says which task it was', expect(rb"interrupt: cancelling task \d+ 'cat'", 60), 'no such line')
    expect(PROMPT, 60)
    send(b'shutdown\r')
    end = time.time() + 120
    while time.time() < end:
        try: more(1)
        except EOFError: break
try: os.kill(pid, 15)
except OSError: pass
sys.exit(fail)
