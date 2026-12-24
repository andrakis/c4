#!/usr/bin/env python3
# or1k-expect.py TIMEOUT PROMPT_RE CMDFILE -- COMMAND...
# Runs COMMAND with a pipe for stdin and its output (stdout+stderr) copied to
# our stdout. Waits for PROMPT_RE (a bytes regex) at the end of the output,
# reports the seconds it took the first time, then sends CMDFILE's lines one
# per prompt. After the last one's prompt it kills COMMAND. Exit 0 if every
# command ran, 1 on a timeout.
import os, re, sys, time, subprocess, select, signal
tmo = float(sys.argv[1]); pr = re.compile(sys.argv[2].encode()); cmds = open(sys.argv[3]).read().splitlines()
argv = sys.argv[sys.argv.index('--') + 1:]
t0 = time.time()
p = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
buf = b''; first = None; i = 0; rc = 1
while time.time() - t0 < tmo:
    r, _, _ = select.select([p.stdout], [], [], 0.2)
    if r:
        d = os.read(p.stdout.fileno(), 65536)
        if not d: break
        sys.stdout.buffer.write(d); sys.stdout.flush()
        buf = (buf + d)[-4096:]
    if pr.search(buf[-64:]):
        if first is None:
            first = time.time() - t0
            print('\n[expect] first prompt after %.2f s' % first, flush=True)
        if i == len(cmds):
            rc = 0; break
        buf = b''
        p.stdin.write((cmds[i] + '\n').encode()); p.stdin.flush(); i += 1
if rc: print('\n[expect] TIMEOUT after %.1f s (%d of %d commands sent)' % (time.time() - t0, i, len(cmds)), flush=True)
else: print('\n[expect] done after %.2f s' % (time.time() - t0), flush=True)
try: os.killpg(p.pid, signal.SIGKILL)
except Exception: pass
sys.exit(rc)
