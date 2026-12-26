#!/usr/bin/env python3
# ptytail-client.py MODE OUT SSH-ARGS... -- test-ptytail's client: OpenSSH's
# ssh run three ways, all it writes to standard output kept in OUT, and its
# exit status printed last ("status N"):
#   pty      on a pty of this host's that is never written to, so the client
#            sends nothing, not even EOF: the far end's output ends because
#            the command has ended. ssh's own "Connection to ... closed."
#            comes on the same pty, and is cut off OUT
#   eof      standard input /dev/null: ssh sends EOF at once
#   eof:N    standard input a pipe, closed once N bytes have come: EOF
#            partway through, as script(1) sends it at its own input's end
import os, pty, select, subprocess, sys

mode, out, args = sys.argv[1], sys.argv[2], sys.argv[3:]
got = bytearray()

def drain(fd, closeat=None, onclose=None):
    while True:
        r, _, _ = select.select([fd], [], [], 600)
        if not r:
            print('timed out after %d bytes' % len(got)); break
        try:
            b = os.read(fd, 65536)
        except OSError:
            break
        if not b:
            break
        got.extend(b)
        if closeat is not None and len(got) >= closeat and onclose:
            onclose(); onclose = None

if mode == 'pty':
    pid, fd = pty.fork()
    if pid == 0:
        os.execvp(args[0], args)
    drain(fd)
    _, st = os.waitpid(pid, 0)
    st = os.waitstatus_to_exitcode(st)
    k = got.rfind(b'Connection to ')
    if k >= 0:
        del got[k:]
else:
    n = int(mode.split(':')[1]) if ':' in mode else None
    p = subprocess.Popen(args, stdin=subprocess.DEVNULL if n is None else subprocess.PIPE,
                         stdout=subprocess.PIPE)
    drain(p.stdout.fileno(), n, (lambda: p.stdin.close()) if n is not None else None)
    st = p.wait()
open(out, 'wb').write(bytes(got))
print('status', st)
