#!/usr/bin/env python3
# ce-importc-test.py -- ceimport (docs/codeengine.md, M2.1) in 64-bit C4IX
# on c4pc-host64w, beside the host importer. test-ce-importc.sh runs it:
#
#   ce-importc-test.py RUN KERNEL DISK W REV MADE IMGG
#
# RUN is c4pc-host64w, KERNEL and DISK the system to boot (from its root
# archive, as the quick tests are). W/stage goes onto an ext2 disk, hd0:
# img/ (the images), src/ (the sources the host's import read), game/ and
# private/ (for the refusals). W/host is the host importer's store of
# img/ as build 1, with REV, MADE and IMGG for build.txt.
#
# In the machine (256 MB, 200 MHz, the MMU): ceimport into /mnt/db as
# build 1, timed, with plan-cegcc's keys and --skip (KEYS); again (refused:
# builds are never rewritten); game/ (refused: a game); private/ (skipped
# by name: nothing stored); img2/ imported as build 2 and dropped (--drop),
# a stray build directory, and --gc; with W/hostg (the host's --games import of
# gamep/: a game and a private game's name), the same with --games into
# /mnt/gy, the private one skipped, and --games with --skip-games refused.
# Off, the stores are read back with debugfs and compared with W/host and
# W/hostg file for file.
import filecmp, os, re, subprocess, sys, threading, time

RUN, KERNEL, DISK, W, REV, MADE, IMGG = sys.argv[1:8]
OUT = os.path.join(W, 'm')
fail = 0

def ok(m): print(f'  ok    {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

class Machine:
    def __init__(s, keep, disk):
        os.makedirs(OUT, exist_ok=True)
        s.log = open(os.path.join(OUT, 'console.out'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '256', '-i',
               '-d', DISK, '-w', keep, '--disk', disk, KERNEL]
        s.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=open(os.path.join(OUT, 'console.err'), 'wb'))
        threading.Thread(target=s._read, daemon=True).start()

    def _read(s):
        fd = s.p.stdout.fileno()
        while True:
            b = os.read(fd, 4096)
            if not b: break
            s.log.write(b)
            s.log.flush()
            with s.lock: s.buf += b

    def expect(s, pat, timeout):
        rx = re.compile(pat.encode(), re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: m = rx.search(s.buf, s.pos)
            if m:
                s.pos = m.end()
                return m
            if s.p.poll() is not None:
                time.sleep(0.5)
                with s.lock: m = rx.search(s.buf, s.pos)
                if m: s.pos = m.end(); return m
                return None
            time.sleep(0.2)
        return None

    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        s.p.stdin.write(f'{line} ; echo @@{s.n}\n'.encode())
        s.p.stdin.flush()
        m = s.expect(rf'^@@{s.n}\r?$', timeout)
        if not m: return None
        out = s.buf[start:m.start()].decode('latin-1').replace('\r', '')
        echo = f'{line} ; echo @@{s.n}\n'
        i = out.find(echo)
        return out[i + len(echo):] if i >= 0 else out

    def ready(s):
        m = s.expect(r'unpacking \S+ in the background as task (\d+)', 600)
        if not m: return False
        if not s.expect(r'c4ix@\S*:\S*\$', 300): return False
        return s.cmd(f'wait {m.group(1).decode()}', 1800) is not None

    def off(s):
        s.p.terminate()
        try: s.p.wait(30)
        except subprocess.TimeoutExpired:
            s.p.kill(); s.p.wait()
        s.log.close()

def du(d):
    n = 0
    for r, _, fs in os.walk(d):
        for f in fs: n += os.path.getsize(os.path.join(r, f))
    return n

def files(d):
    out = []
    for r, _, fs in os.walk(d):
        for f in fs: out.append(os.path.relpath(os.path.join(r, f), d))
    return sorted(out)

def counts(line):
    m = re.search(r'build 1 in \S+: (.*skipped)', line or '')
    return m.group(1) if m else None

CI = 'ceimport'
# plan-cegcc's keys and --skip, as test-ce-importc.sh gives the host's import
KEYS = '--compiler "c4lc test" --cflags "-O -mfuse -g" --set cmp-test --skipped "tests/quake.c4r: gcc failed" --skipped two --skip c4ix-echo.c4r'

def main():
    global CI
    if os.path.exists(os.path.join(W, 'stage', 'ceimport.c4r')): CI = '/mnt/ceimport.c4r'
    stage, host = os.path.join(W, 'stage'), os.path.join(W, 'host')
    disk = os.path.join(W, 'disk.img')
    mb = (du(stage) + du(host)) * 14 // 10 // 1048576 + 64
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-d', stage, disk, f'{mb}M'], check=True)
    print(f'  ---   the images and sources on an ext2 disk of {mb} MB', flush=True)
    want = counts(open(os.path.join(W, 'host.out'), encoding='latin-1').read())

    m = Machine(os.path.join(OUT, 'keep'), disk)
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        out = m.cmd('mkdir /mnt ; mount hd0 /mnt ; ls /mnt')
        if not check(out is not None and 'img' in out and 'src' in out, 'hd0 mounted at /mnt: img/, src/', f'mount: {out!r}'): return
        t = time.time()
        out = m.cmd(f'{CI} --images /mnt/img --src /mnt/src --db /mnt/db --id 1 --skip-games --rev {REV} --made {MADE} --img-g {IMGG} {KEYS}', 3000)
        took = time.time() - t
        got = counts(out)
        if not check(got is not None and got == want, f'ceimport: build 1 in {took:.0f} s: {got}',
                     f'ceimport ({took:.0f} s): {(out or "")[-1500:]!r}; the host\'s: {want}'): return
        out = m.cmd(f'{CI} -q --images /mnt/img --src /mnt/src --db /mnt/db --id 1 --skip-games', 600)
        check(out is not None and 'never rewritten' in out, 'a build already in the manifest is never rewritten', f'again: {out!r}')
        if os.listdir(os.path.join(W, 'stage', 'game')):
            out = m.cmd(f'{CI} -q --images /mnt/game --db /mnt/g --id 1', 600)
            check(out is not None and 'games are refused' in out, "a game's image is refused (hangman)", f'game: {out!r}')
        out = m.cmd(f'{CI} --images /mnt/private --db /mnt/p --id 1 --skip-games ; ls /mnt/p', 600)
        check(out is not None and 'a private game' in out and 'MANIFEST' not in out, "a private game's image is never stored",
              f'private: {out!r}')
        if os.path.isdir(os.path.join(W, 'hostg')):
            out = m.cmd(f'{CI} --images /mnt/gamep --src /mnt/src --db /mnt/gy --id 1 --games --label "bsd games" --rev {REV} --made {MADE} --img-g {IMGG}', 1200)
            check(out is not None and 'skip c4ix-bloodreg.c4r: a private game' in out and counts(out) == counts(open(os.path.join(W, 'hostg.out'), encoding='latin-1').read()),
                  f'--games: the game imported, the private one skipped: {counts(out or "")}', f'--games: {(out or "")[-800:]!r}')
            out = m.cmd(f'{CI} -q --images /mnt/gamep --db /mnt/gb --id 1 --games --skip-games', 300)
            check(out is not None and 'not both' in out, '--games and --skip-games together: refused', f'both: {out!r}')
        out = m.cmd(f'{CI} -q --images /mnt/img2 --src /mnt/src --db /mnt/db --id 2 ; {CI} --drop 2 --db /mnt/db ; {CI} -q --drop 9 --db /mnt/db ; '
                    f'mkdir /mnt/db/snap/7 ; {CI} --gc --db /mnt/db ; ls /mnt/db/snap ; ls /mnt/db', 600)
        check(out is not None and 'build 2 out of the manifest' in out and 'build 9 is not in the manifest' in out
              and 'removed /mnt/db/snap/2' in out and 'removed /mnt/db/snap/7' in out and re.search(r'^1/?$', out, re.M) and 'LOCK' not in out,
              '--drop 2 (a build imported for it), then --gc: snap/2 and a stray snap/7 removed; build 1 kept; --drop 9 refused; no LOCK left',
              f'drop, gc: {out!r}')
        m.cmd('sync ; umount /mnt', 300)
    finally:
        m.off()

    # the machine's store, read back
    back = os.path.join(W, 'back')
    os.makedirs(back, exist_ok=True)
    subprocess.run(['debugfs', '-R', f'rdump /db {os.path.abspath(back)}', disk], check=True, capture_output=True)
    same(host, os.path.join(back, 'db'), '')
    if os.path.isdir(os.path.join(W, 'hostg')):
        subprocess.run(['debugfs', '-R', f'rdump /gy {os.path.abspath(back)}', disk], check=True, capture_output=True)
        same(os.path.join(W, 'hostg'), os.path.join(back, 'gy'), 'the games build: ')

# the store DB the machine wrote (read back) the host's HOST, file for file
def same(host, db, what):
    a, b = os.path.join(host, 'snap', '1'), os.path.join(db, 'snap', '1')
    if not os.path.isdir(b):
        check(False, '', f'{what}no {b}'); return
    fa, fb = files(a), files(b)
    if not check(fa == fb, f'{what}the snapshot: the same {len(fa)} files', f'{what}files: only the host\'s {sorted(set(fa) - set(fb))[:8]}, only the machine\'s {sorted(set(fb) - set(fa))[:8]}'):
        return
    differ = [f for f in fa if f != 'build.txt' and not filecmp.cmp(os.path.join(a, f), os.path.join(b, f), shallow=False)]
    check(not differ, f'{what}every file byte for byte the host\'s ({du(a) / 1048576:.0f} MB)', f'{what}{len(differ)} differ: {differ[:12]}')
    strip = lambda p: [l for l in open(p, encoding='latin-1').read().split('\n') if not re.match(r'^(source|tool): ', l)]
    check(strip(os.path.join(a, 'build.txt')) == strip(os.path.join(b, 'build.txt')), f"{what}build.txt the host's but its source and tool lines",
          f"{what}build.txt: {open(os.path.join(b, 'build.txt'), encoding='latin-1').read()!r}")
    check(open(os.path.join(host, 'MANIFEST'), 'rb').read() == open(os.path.join(db, 'MANIFEST'), 'rb').read(),
          f"{what}MANIFEST the host's", f'{what}MANIFEST differs')

main()
sys.exit(fail)
