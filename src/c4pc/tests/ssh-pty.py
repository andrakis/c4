#!/usr/bin/env python3
# ssh-pty.py LOG SSH-ARGS... -- test-ssh's interactive login (docs/c4ix-ssh.md,
# S2): OpenSSH's ssh -tt on a pty of this host's, as a person at a terminal
# would run it. The password comes from SSH_ASKPASS (SSH_ASKPASS_REQUIRE=
# force), not from these keys. Then, at C4IX's shell on the far pty:
#   - the prompt, "c4ix@HOST:DIR$ ", with nothing after it: no newline, the
#     line typed sits on the prompt's line (sh.c's sh_prompt_inline: a pty's
#     slave is written at once);
#   - `echo $TERM $HOME $SSH_TTY $SSH_CONNECTION`: the environment Dropbear
#     gave the shell (TERM from the client, which this sets to xterm; the
#     pty's /dev/pts/N; QEMU's user network's 10.4.0.254 to 10.4.0.2 22);
#   - `ls /`, whose listing has bin and etc;
#   - sh's line editor (sh.c's ed_*): Left Left and a letter put it inside
#     the line; Up runs the line before again, Up Up the one before that,
#     Down comes back; Ctrl-A, Home, Delete and End, an SS3 Left (ESC O D),
#     Ctrl-W and Ctrl-U; Tab completes a builtin, a directory and two
#     files' shared start, and a second Tab lists the two; Ctrl-C drops a
#     line unrun; a line wider than the
#     terminal edited at its start, and what the terminal shows of it
#     (screen(), a small xterm) is the prompt and the line; a line typed
#     while a command runs is run after it; cat after it has the pty's
#     lines back: what is typed echoed, Ctrl-D its end (ICANON, ECHO);
#   - quotes: `sshd add 'LINE'` pasted, LINE ($C4_KEYLINE) with two spaces
#     and a # in its comment, and authorized_keys has it whole; two lines
#     pasted with a quote open across them: a > prompt, then one command;
#   - the size: this pty is 30x100 when ssh starts, and `stty size` says
#     30 100; top's header is that wide (its hint ends two columns short
#     of the last); the pty made 40x120 while top runs (ssh's
#     window-change, Dropbear's TIOCSWINSZ), top's next header is 120
#     wide; q alone ends it (top's ESC _ T r ESC \ turns the pty's
#     ICANON and ECHO off, console.c's tty_mode: a key at a time), and
#     `stty size` says 40 120;
#   - Busybox's less on the 40x120 pty (seq 1 300 | less): 39 lines and its
#     prompt, Space the next screen, Down a line, q, and the pty's lines
#     back (cat echoes); more as less; clear's ESC [ H ESC [ J; uptime's
#     load average; reset after stty -echo and ESC ( 0, ESC [ ? 25 l: its
#     terminal reset, status 0, and the pty echoing again (plan-shell D11);
#   - btop (ports/btop), when the disk has it: its first frame on the
#     alternate screen, in 24-bit colour (ESC [ 38;2;R;G;B m), with braille
#     graphs, its cpu box's top right corner in column 120; the pty made
#     30x100, the corner drawn again in column 100; q ends it, the screen
#     is the shell's again (ESC [ ? 1049 l) and the prompt is back. The
#     pty goes back to 40x120;
#   - raycast (/usr/src/tests/raycast.c) built by C4IX's cc with cc's
#     defaults (no -conforming), and three frames of it on the pty: its
#     256-colour SGRs (ESC [ 48;5;N m) arrive whole, none as a bare "Nm";
#   - a line of C typed into cat, with octal and hex escapes, built by cc
#     the same way: it prints C's values ("\033" is 27, '\x1b' 27);
#   - a shared library copied over is loaded again (loader.c's shlib_find):
#     junk over /lib/libc.c4s (/lib/lp64/libc.c4s for an LP64 Busybox,
#     C4_BB_LIBC) and busybox does not run; the library back,
#     it does; copied over again while cached, it still does;
#   - `spin 100000` (25 minutes of ticks), and Ctrl+C: the prompt comes back
#     (the shell, the session's leader, is spared; S1);
#   - `exit 5`: ssh ends, with the status the shell gave.
# Each step prints "ok STEP" or "FAIL STEP: what came"; the far side's bytes
# go to LOG. Exit 0 when every step passed.
import fcntl, os, pty, re, select, struct, sys, termios, time

log = open(sys.argv[1], 'wb')
argv = sys.argv[2:]
env = dict(os.environ, TERM='xterm')
def winsz(f, rows, cols):
    fcntl.ioctl(f, termios.TIOCSWINSZ, struct.pack('HHHH', rows, cols, 0, 0))
pid, fd = pty.fork()
if pid == 0:
    winsz(0, 30, 100)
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
    heard.extend(d)
    return True

heard = bytearray()   # every byte read, for a check over a whole program's run

def screen(data, cols):
    """the rows an xterm COLS wide shows after DATA, from its top left:
    text with autowrap (the wrap made at the next character), CR, LF, BS,
    and CSI A B C D H J K"""
    rows = {}
    r = c = 0
    pend = False
    i = 0
    while i < len(data):
        m = re.match(rb'\x1b\[([0-9;]*)([A-Za-z])', data[i:])
        if m:
            n = int(m.group(1) or b'0')
            f = m.group(2)
            k = max(n, 1)
            if f == b'A': r = max(0, r - k)
            elif f == b'B': r += k
            elif f == b'C': c = min(cols - 1, c + k)
            elif f == b'D': c = max(0, c - k)
            elif f == b'H': r = c = 0
            elif f == b'K':
                rows[r] = rows.get(r, {}); [rows[r].pop(x, None) for x in range(c, cols)]
            elif f == b'J':
                if n == 2: rows = {}
                else:
                    rows[r] = rows.get(r, {}); [rows[r].pop(x, None) for x in range(c, cols)]
                    for y in [y for y in rows if y > r]: del rows[y]
            pend = False
            i += m.end()
            continue
        b = data[i]
        if b == 13: c = 0; pend = False
        elif b == 10: r += 1; pend = False
        elif b == 8: c = max(0, c - 1); pend = False
        elif b >= 32:
            if pend: r += 1; c = 0; pend = False
            rows.setdefault(r, {})[c] = chr(b)
            if c == cols - 1: pend = True
            else: c += 1
        i += 1
    top = max(rows) if rows else 0
    return [''.join(rows.get(y, {}).get(x, ' ') for x in range(cols)).rstrip() for y in range(top + 1)]
before = b''     # what came before the last match
last = [None]   # the last match itself

def expect(pat, limit):
    """wait until PAT (a regex over bytes) is in what came since the last
    match; True if so, with what came before it in `before`"""
    global buf, before
    end = time.time() + limit
    while True:
        m = re.search(pat, buf)
        if m:
            before = buf[:m.start()]; last[0] = m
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
                before = buf[:m.start()]; last[0] = m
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

# C4IX's sh: "c4ix@HOST:DIR$ ", the input on its line (src/c4ix/user/sh.c)
PROMPT = rb'c4ix@[^\r\n$]*\$ '
t0 = time.time()
ok = expect(PROMPT, 240)
step('a prompt after the login (%.1f s)' % (time.time() - t0), ok, 'no prompt')
if ok:
    # nothing after "$ " -- no newline: the shell waits on the prompt's line
    drain(2)
    step('the prompt ends "$ ", no newline after it', buf == b'', 'more came after it')
    # the pty's echo of the line comes straight after "$ " (buf was empty)
    send(b'echo on-the-line\r')
    ok = expect(rb'echo on-the-line\r?\non-the-line\r?\n', 60) and before == b''
    step('... and the line typed sits on it: "$ echo on-the-line"', ok, 'not on the prompt\'s line')
    expect(PROMPT, 30)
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
    # sh's line editor: keys as an xterm sends them
    LEFT, RIGHT, UP, DOWN = b'\x1b[D', b'\x1b[C', b'\x1b[A', b'\x1b[B'
    def runs(keys, out, name):
        send(keys)
        step(name, expect(rb'\n' + out + rb'\r?\n', 60), 'not ' + out.decode())
        expect(PROMPT, 30)
    runs(b'echo abc' + LEFT + LEFT + b'X\r', b'aXbc', 'Left, Left and X: "echo aXbc" runs')
    runs(UP + b'\r', b'aXbc', 'Up and Enter: the line before runs again')
    runs(b'echo two\r', b'two', 'echo two')
    runs(UP + UP + b'\r', b'aXbc', 'Up, Up: the line before that')
    runs(UP + UP + UP + DOWN + b'\r', b'two', 'Up three times (past the oldest), Down: the newer one')
    runs(b'cho home\x01e\r', b'home', 'Ctrl-A and a letter at the start')
    runs(b'xecho del\x1b[H\x1b[3~\x1b[Fete\r', b'delete', 'Home, Delete, End')
    runs(b'echo ab\x1bODZ\r', b'aZb', 'an SS3 Left (ESC O D)')
    runs(b'echo junk\x17kept\r', b'kept', 'Ctrl-W takes the word before')
    runs(b'rubbish\x15echo clean\r', b'clean', 'Ctrl-U takes the line')
    # Tab (ed_complete): a builtin's name, a directory's; two files'
    # shared start, then a second Tab lists both and draws the line again
    runs(b'ech\ttabbed\r', b'tabbed', 'Tab completes a builtin: "ech" to "echo "')
    runs(b'echo /et\t\r', b'/etc/', 'Tab completes a directory: "/et" to "/etc/"')
    send(b'echo x > /tmp/tab-alpha1\r')
    expect(PROMPT, 30)
    send(b'echo x > /tmp/tab-alpha2\r')
    expect(PROMPT, 30)
    send(b'echo /tmp/tab-a\t')
    ok = expect(rb'tab-alpha', 30)
    send(b'\t')
    ok = ok and expect(rb'\ntab-alpha1 +tab-alpha2\r*\n', 30) and expect(PROMPT + rb'echo /tmp/tab-alpha', 30)
    step('Tab: "tab-a" to the "tab-alpha" two files share; Tab again lists them, and the line', ok, 'no list')
    runs(b'1\r', b'/tmp/tab-alpha1', '... and the line goes on: /tmp/tab-alpha1')
    send(b'echo never\x03')
    ok = expect(rb'echo never\^C\r?\n', 60) and expect(PROMPT, 30)
    send(b'echo after\r')
    ok = ok and expect(rb'\nafter\r?\n', 60) and b'\nnever' not in before
    step('Ctrl-C drops the line unrun, and a new prompt', ok, 'not ^C and a prompt')
    # a line wider than the 100 columns, and an S put in at its sixth character
    expect(PROMPT, 30)
    shown = last[0].group(0)
    mark = len(heard)
    line = b'echo ' + b'w' * 110 + b' end'
    send(line + b'\x01' + RIGHT * 5 + b'S')
    drain(3)
    want = (shown + line[:5] + b'S' + line[5:]).decode()
    rows = screen(shown + bytes(heard[mark:]), 100)
    ok = len(rows) == 2 and rows[0] + rows[1] == want and len(rows[0]) == 100
    step('a line wider than the terminal, edited at its start: the screen shows it whole', ok,
         'the screen: ' + repr(rows))
    send(b'\r')
    step('... and runs', expect(rb'\nSw{110} end\r?\n', 60), 'not Sw..w end')
    # typed while a command runs: the pty's lines echo it, and the shell runs it next
    expect(PROMPT, 30)
    send(b'spin 100\r')
    time.sleep(0.3)
    send(b'echo ahead\r')
    step('a line typed while spin runs, run after it', expect(rb'\nahead\r?\n', 120), 'not ahead')
    expect(PROMPT, 30)
    # cat has the pty as it was: its lines echoed (ECHO), and Ctrl-D its end (ICANON's VEOF)
    send(b'cat\r')
    time.sleep(1)
    send(b'typed\r')
    ok = expect(rb'\ntyped\r?\ntyped\r?\n', 60)
    send(b'\x04')
    ok = ok and expect(PROMPT, 60)
    step('cat after it: its line echoed by the pty, Ctrl-D ends it (ICANON, ECHO back)', ok,
         'no echo, or Ctrl-D did not end cat')
    # sh's quotes (docs/c4ix-design.md 6.1). A key's line pasted -- one
    # write -- between sshd add ' and ': its two spaces and # arrive.
    key = os.environ.get('C4_KEYLINE', '').encode()
    if key:
        send(b"sshd add '" + key + b"'\r")
        step("sshd add 'LINE', pasted: the key is added", expect(rb"the key is added", 120), 'not added')
        expect(PROMPT, 30)
        send(b'cat /root/.ssh/authorized_keys\r')
        ok = expect(PROMPT, 60)
        ok = ok and re.search(rb'^' + re.escape(key) + rb'\r?$', before, re.M)
        step('... and authorized_keys has its line whole, spaces and # and all', ok, 'not that line')
    # two lines pasted at once, a quote open across them: the shell asks
    # for the rest (>) and runs them as one command, the newline kept
    send(b'echo "one  two\rthree" four\r')
    ok = expect(rb'\n> ', 60) and expect(rb'one  two\r?\nthree four\r?\n', 60)
    step('a two-line paste with a quote open across it: > and one command', ok, 'not one  two / three four')
    expect(PROMPT, 30)
    # the terminal's size, and top's screen that size, then resized
    send(b'stty size\r')
    step('stty size says the 30x100 ssh started on', expect(rb'\n30 100\r?\n', 60), 'not 30 100')
    expect(PROMPT, 30)
    # top's header: home, the line, its hint ending at column COLS-2, erase
    HDR = rb'\x1b\[H([^\x1b\r\n]*)h for help, q to quit\x1b\[K'
    send(b'top\r')
    ok = expect(HDR, 60)
    w = len(last[0].group(1)) + 21 if ok else -1
    step('top on the pty: its header 98 wide (it was %d)' % w, w == 98, 'not 98')
    winsz(fd, 40, 120)
    t1 = time.time()
    ok = False
    while not ok and time.time() < t1 + 30:
        ok = expect(HDR, t1 + 30 - time.time())
        w = len(last[0].group(1)) + 21 if ok else -1
        ok = ok and w == 118
    step('resized to 40x120, top draws 118 wide (%.1f s)' % (time.time() - t1), ok, 'no header 118 wide')
    send(b'q')
    step('q alone ends top: its keys come one at a time', expect(PROMPT, 30), 'no prompt')
    drain(1)
    send(b'stty size\r')
    step('stty size says 40 120', expect(rb'\n40 120\r?\n', 60), 'not 40 120')
    expect(PROMPT, 30)
    # Busybox's pager and terminal tools (re-vendored 2026-12-27, plan-shell
    # D11), on this 40x120 pty: less shows the first 39 lines and its prompt,
    # Space the next screen, Down a line more, q ends it, and the pty's lines
    # are back after it (cat echoes); more is less
    send(b'seq 1 300 | less\r')
    ok = expect(rb'\x1b\[K39\r\n', 60)
    drain(2)
    step('less: the first screen, 39 lines of a 40-row pty', ok and not re.search(rb'\x1b\[K4[0-9]\r\n', buf), 'no line 39, or more than a screen')
    send(b' ')
    step('less: Space, the next screen (to 78)', expect(rb'\x1b\[K78\r\n', 30), 'no line 78')
    send(DOWN)
    step('less: Down, a line more (79)', expect(rb'\x1b\[K79\r\n', 30), 'no line 79')
    send(b'q')
    step('less: q ends it', expect(PROMPT, 30), 'no prompt')
    send(b'cat\r')
    time.sleep(1)
    send(b'after-less\r')
    ok = expect(rb'after-less\r?\nafter-less\r?\n', 30)
    step('... and the pty is a line at a time and echoes again (cat)', ok, 'not echoed, then copied')
    send(b'\x04')
    expect(PROMPT, 30)
    send(b'seq 1 300 | more\r')
    ok = expect(rb'\x1b\[K39\r\n', 60)
    send(b'q')
    step('more pages as less does, and q ends it', ok and expect(PROMPT, 30), 'no screen, or no prompt')
    send(b'clear\r')
    step('clear: ESC [ H ESC [ J', expect(rb'\x1b\[H\x1b\[J', 30), 'no home and erase')
    expect(PROMPT, 30)
    send(b'uptime\r')
    step('uptime: up, and the load average', expect(rb'up .*load average: \d+\.\d+, \d+\.\d+, \d+\.\d+', 30), 'no load average')
    expect(PROMPT, 30)
    # reset: a pty left with no echo (Busybox's stty, which reset runs too)
    # and a terminal with a strange character set and no cursor, put right
    send(b'busybox stty -echo\r')
    expect(PROMPT, 30)
    send(b'cat\r')
    drain(1)
    buf = b''
    send(b'no-echo\r')
    drain(3)
    step('stty -echo: what is typed is not echoed, only copied', buf.count(b'no-echo') == 1, 'echoed')
    send(b'\x04')
    expect(PROMPT, 30)
    send(b"printf '\\033(0\\033[?25l'; reset; echo \"reset rc $?\"\r")
    ok = expect(rb'\x1bc\x1b\(B\x1b\[m\x1b\[J\x1b\[\?25h', 30)
    step('reset: the terminal reset (ESC c, ESC ( B, ESC [ m, ESC [ J, ESC [ ? 25 h)', ok, 'not those')
    step('... and its status 0', expect(rb'reset rc 0', 30), 'not 0')
    expect(PROMPT, 30)
    send(b'cat\r')
    time.sleep(1)
    send(b'echoed-again\r')
    ok = expect(rb'echoed-again\r?\nechoed-again\r?\n', 30)
    step('... and stty sane: the pty echoes again (cat)', ok, 'not echoed')
    send(b'\x04')
    expect(PROMPT, 30)
    expect(PROMPT, 30)
    # btop, where the disk has it (a clone of c4 without ports/btop has not)
    send(b'ls /bin/btop\r')
    has_btop = expect(rb'\n/bin/btop\r?\n', 30)
    expect(PROMPT, 30)
    if has_btop:
        CORNER = lambda cols: rb'\x1b\[1;' + str(cols).encode() + rb'f\xe2\x95\xae'   # ESC [ 1 ; COLS f, then a rounded corner
        mark = len(heard)
        send(b'btop\r')
        t1 = time.time()
        ok = expect(rb'\x1b\[\?1049h', 180) and expect(CORNER(120), 180)
        step('btop on the pty: its cpu box 120 wide (%.1f s)' % (time.time() - t1), ok, 'no corner in column 120')
        # its graphs come with the update after its boxes and clock, two seconds on
        ok = expect(rb'\xe2[\xa0-\xa3][\x80-\xbf]', 60)
        step('btop: braille graphs (%.1f s)' % (time.time() - t1), ok, 'no braille')
        winsz(fd, 30, 100)
        t1 = time.time()
        ok = expect(CORNER(100), 120)
        step('resized to 30x100, btop draws its cpu box 100 wide (%.1f s)' % (time.time() - t1), ok, 'no corner in column 100')
        send(b'q')
        ok = expect(rb'\x1b\[\?1049l', 60) and expect(PROMPT, 60)
        step('q ends btop: the shell\'s screen and prompt are back', ok, 'no prompt')
        run = bytes(heard[mark:])
        n = len(re.findall(rb'\x1b\[38;2;\d+;\d+;\d+m', run))
        step('btop drew in 24-bit colour (%d colours set) and never 256 (38;5;)' % n,
             n > 100 and b'\x1b[38;5;' not in run, 'too few 38;2; or a 38;5;')
        winsz(fd, 40, 120)
    else:
        print('skip btop: /bin/btop is not on the disk (ports/btop)')
    # raycast from its source on the disk, built by C4IX's own cc with
    # cc's defaults (no -conforming), as someone logged in would build it;
    # then three frames on this pty. Every 256-colour SGR comes whole:
    # ESC [ 48;5;N m, never a bare "Nm" left of one as text (2026-12-13:
    # c4lc's default "\033" is a NUL then "33", and raycast put none of
    # its escapes, only each colour's number)
    send(b'cc -o /tmp/rc.c4r /usr/src/tests/raycast.c\r')
    t1 = time.time()
    ok = expect(PROMPT, 600)
    step('cc builds /usr/src/tests/raycast.c, no -conforming (%.1f s)' % (time.time() - t1),
         ok and not re.search(rb'rror|refused|not compile', before), 'no prompt, or an error')
    mark = len(heard)
    send(b'/tmp/rc.c4r 21x21 -s 7 -d -n 3 -g 80x22\r')
    t1 = time.time()
    ok = expect(rb'\x1b\[\?25h\x1b\[0m', 180) and expect(PROMPT, 60)
    run = bytes(heard[mark:])
    sgr = len(re.findall(rb'\x1b\[48;5;\d{1,3}m', run))
    bare = re.findall(rb'(?<![\x1b\[;\d])\d{1,3}m', run)
    ends = len(re.findall(rb'\x1b\[H\r\n', run))   # each frame's end: home, and puts' newline
    step('raycast on the pty: %d 256-colour SGRs whole (ESC [ 48;5;N m), %d bare "Nm" (%.1f s)'
         % (sgr, len(bare), time.time() - t1),
         ok and sgr >= 300 and not bare and b'\x1b[2J' in run and b'\x1b[H' in run,
         'its end never came, too few whole, or a bare one: %r' % bare[:5])
    step('... and a newline after each of its 3 frames, from puts', ends == 3, '%d' % ends)
    # C's escapes in cc's default mode (c4lc-design 14.20; '\t' was 8 and
    # "\r" 10 until 2026-12-17):
    # until 2026-12-14 "\033[0m"[0] was 0 here (a NUL, then "33"), '\x1b'
    # was 'b', "\0012"[1] '0' and '\101' '1': "0 98 48 49 120". The
    # source goes in through cat, which leaves its backslashes alone
    send(b'cat > /tmp/esc.c\r')
    time.sleep(1)
    send(rb"""int main() { printf("esc %d %d %d %d %d %d %d\n", "\033[0m"[0], '\x1b', "\0012"[1], '\101', "\x41G"[1], '\t', "\r"[0]); return 0; }""" + b'\r')
    time.sleep(1)
    send(b'\x04')
    ok = expect(PROMPT, 60)
    send(b'cc -o /tmp/esc.c4r /tmp/esc.c\r')
    t1 = time.time()
    ok = ok and expect(PROMPT, 300) and not re.search(rb'rror|refused|not compile', before)
    send(b'/tmp/esc.c4r\r')
    ok = ok and expect(rb'esc (\d+) (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)', 60)
    got = last[0].group(0).decode() if ok else ''
    step('cc, no -conforming: the escapes are C\'s, "%s" (%.1f s)' % (got, time.time() - t1),
         ok and got == 'esc 27 27 50 65 71 9 13', 'wanted "esc 27 27 50 65 71 9 13"')
    expect(PROMPT, 30)
    # A shared library copied over is read again by the next program
    # (loader.c's shlib_find): until 2026-12-14 the code cached at its
    # first load went on being given out until a reboot, and on c4pi a
    # new /bin/sh, needing the new libc4ix's uptyattr, could not load.
    # Busybox loads /lib/libc.c4s: junk there, it does not run; the file
    # back, it does; copied over again while cached, it still does. An LP64
    # Busybox (PORTS_LP64=1, plan-lp64 L6) loads /lib/lp64/libc.c4s: test-ssh.sh
    # reads which from the disk's image (its format byte, 4 for LP64) and
    # says it in C4_BB_LIBC
    lib = os.environ.get('C4_BB_LIBC', '/lib/libc.c4s').encode()
    def bb(name, want):
        send(b'busybox echo libc-here\r')
        ok = expect(PROMPT, 60)
        step(name, ok and (re.search(rb'^libc-here\r?$', before, re.M) is not None) == want,
             'busybox ran' if not want else 'busybox did not run')
    send(b'busybox echo libc-here\r')
    ok = expect(PROMPT, 60)
    if ok and re.search(rb'^libc-here\r?$', before, re.M):
        send(b'cp ' + lib + b' /tmp/libc.keep\r')
        expect(PROMPT, 60)
        send(b'echo junk > ' + lib + b'\r')
        expect(PROMPT, 30)
        bb('junk copied over %s: busybox does not load the cached one' % lib.decode(), False)
        send(b'cp /tmp/libc.keep ' + lib + b'\r')
        expect(PROMPT, 60)
        bb('... the library back: busybox runs', True)
        send(b'cp /tmp/libc.keep ' + lib + b'\r')
        expect(PROMPT, 60)
        bb('... copied over again while cached: busybox runs on the new copy', True)
    else:
        print('skip the library check: no busybox on the disk')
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
