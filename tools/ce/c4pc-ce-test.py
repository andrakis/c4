#!/usr/bin/env python3
# c4pc-ce-test.py -- the code engine on c4pc's hypervisor, as it will run
# there (docs/codeengine.md, "On the hypervisor"; plan-codeengine M2.4).
# test-c4pc-ce.sh runs it:
#
#   c4pc-ce-test.py OUT STAGE STORE PORT
#
# The PC: c4pcw64.elf --hv --mmu --gui in QEMU with KVM, VM 0 the 64-bit
# C4IX (its kernel and disk as initrd modules), driven over COM1. Its hd0
# a blank 4 GB disk (/vm); its hd1 STAGE's ext2 image: the 64-bit kernel
# and boot archive the guests start from, and store.tar, a CES1 store the
# host importer wrote (STORE, the oracle's). QEMU's user network forwards
# 127.0.0.1:PORT to the PC's 8080.
#
#   0. vm create on the 64-bit hypervisor: a machine of its word unless
#      bits= says (its vm.cfg the 64-bit kernel and disk); bits=32
#      taken (its systems from the disc, which is not in: nothing made;
#      test-c4pc-mixed runs one). C4KE and C4DOS of 64-bit words made (c4ke64, c4dos64)
#      and up: C4KE's shell runs hello, C4DOS's prompt RUN mandel.c4r.
#   1. VM 0 makes two 64-bit guests, db and web (vm create ... bits=64:
#      256 MB, a 1 GB disk), and up: each boots the 64-bit C4IX;
#      c4si -a in each puts C4IX on its hd0 (components=base ce,
#      services=ce, swap=0: a guest copies the running system) and asks
#      the hypervisor that it boot from its disk (BOOTDEV, "@boots disk",
#      / on the partition c4si made, hd0p1); its /etc/pkg.conf asks the
#      public repository first, and not the CD it has not ("@repo").
#      Each has args --no-top in its vm.cfg, which every change keeps.
#      Before that, hvprobe (tools/ce/hvprobe.c, built by cc in db) asks
#      as db: STOP and DELETE of web refused; BOOTDEV with web's id in
#      every argument changes only db (vm boots names db alone).
#      db is restarted from inside (reboot): it comes up from its disk (no
#      archive unpacked; c4pc says it starts with --root hd0p1 --no-top),
#      its vm.cfg says boot -, args --root hd0p1 --no-top, archive and
#      archiveroot - (the way back) without being edited. web, stopped: vm
#      boot web archive, then with --root hd7p1 in its archive's args vm
#      boot web disk hd0p1 and vm boot web archive (hd7p1 back), and vm
#      boot web disk; vm up then boots it from its disk.
#   2. The store to db (build 1 the programs, build 2 a game): nc from VM 0
#      into db's /var/ce, tar x into /var/ce/db. db: ce on --roles db. web: ce on --roles api,web
#      --cedb db:7070 (db by its name on the switch).
#   3. vm forward tcp 8080 web:80: from this host, the page and every
#      request of the quick list of each build, each answer the oracle's.
#   4. Both stopped and started again (vm stop, vm up): ce start from
#      /etc/rc on each, and the answers again (a fifth of each build's),
#      the store still there.
import os, re, socket, subprocess, sys, threading, time, urllib.request

OUT, STAGE, STORE, PORT = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
HERE = os.path.dirname(os.path.abspath(__file__))
WWW = os.path.join(HERE, '..', '..', 'src', 'c4ix', 'ce', 'www')
fail = 0

def ok(m): print(f'  ok    {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

os.makedirs(OUT, exist_ok=True)
MIRROR = re.compile(r'vm\d+ [^\s:]+: [^\n]*\n')

class PC:
    def __init__(s):
        s.sock = os.path.join(OUT, 'com1.sock')
        img = os.path.join(OUT, 'hd0.img')
        for f in (s.sock, img):
            if os.path.exists(f): os.unlink(f)
        with open(img, 'wb') as f: f.truncate(4096 << 20)   # /vm: two guests' 1 GB disks
        s.q = subprocess.Popen(['timeout', '-k', '30', '3000', 'qemu-system-x86_64', '-accel', 'kvm', '-cpu', 'host', '-smp', '4',
            '-m', os.environ.get('QEMU_MEM', '1536'), '-machine', 'pc,vmport=off', '-display', 'none', '-no-reboot',
            '-nic', f'user,model=e1000,hostfwd=tcp:127.0.0.1:{PORT}-:8080',
            '-serial', f'unix:{s.sock},server=on,wait=off',
            '-drive', f'file={img},format=raw,if=ide,index=0',
            '-drive', f'file={STAGE},format=raw,if=ide,index=1',
            '-kernel', 'c4pcw64.elf', '-append', '--hv --mmu --no-store --no-cdrom --gui 1024x768 -- --no-top',
            '-initrd', '.c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive'],
            stdout=open(os.path.join(OUT, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        for _ in range(200):
            try:
                s.c = socket.socket(socket.AF_UNIX); s.c.connect(s.sock); break
            except OSError:
                time.sleep(0.1)
        s.log = open(os.path.join(OUT, 'com1.txt'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.g = 0
        s.lock = threading.Lock()
        threading.Thread(target=s._read, daemon=True).start()

    def _read(s):
        while True:
            try: b = s.c.recv(65536)
            except OSError: break
            if not b: break
            s.log.write(b)
            s.log.flush()
            with s.lock: s.buf += b.replace(b'\r', b'')

    def expect(s, pat, timeout):
        rx = re.compile(pat.encode(), re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: m = rx.search(s.buf, s.pos)
            if m:
                s.pos = m.end()
                return m
            if s.q.poll() is not None: return None
            time.sleep(0.2)
        return None

    def send(s, text):
        for ch in text.encode():
            s.c.sendall(bytes([ch]))
            time.sleep(0.004)

    # LINE at VM 0's shell: its own output (the guests' lines taken out)
    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        echo = f"{line} ; echo @@'{s.n}'\n"
        s.send(echo)
        done = re.compile(rf'^@@{s.n}$', re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: raw = bytes(s.buf[start:])
            out = MIRROR.sub('', raw.decode('latin-1'))
            i = out.find(echo)
            m = done.search(out, i + len(echo) if i >= 0 else 0)
            if m:
                k = [x for x in re.finditer(rb'@@%d(?!\d)' % s.n, raw)][-1]
                s.pos = start + k.end()
                return out[i + len(echo):m.start()] if i >= 0 else out[:m.start()]
            if s.q.poll() is not None: return None
            time.sleep(0.2)
        return None

    # LINE typed at guest NAME's console (vm send): its console's lines until
    # the marker it echoes after, the "vmN NAME: " taken off; None if never
    def gcmd(s, name, line, timeout=300):
        s.g += 1
        with s.lock: start = len(s.buf)
        s.cmd(f"vm send {name} '{line} ; echo @@g{s.g}'", 60)
        rx = re.compile(rf'^vm\d+ {name}: @@g{s.g}$', re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: raw = s.buf[start:].decode('latin-1')
            m = rx.search(raw)
            if m:
                lines = [l.split(': ', 1)[1] for l in raw[:m.start()].split('\n') if re.match(rf'vm\d+ {name}: ', l)]
                return '\n'.join(l for l in lines if '@@g' not in l) + '\n'
            if s.q.poll() is not None: return None
            time.sleep(0.3)
        return None

    # guest NAME's console, a line matching PAT, from AT (a buf offset)
    def gwait(s, name, pat, at, timeout):
        rx = re.compile(rf'^vm\d+ {name}: .*{pat}', re.M)
        end = time.time() + timeout
        while time.time() < end:
            with s.lock: m = rx.search(s.buf.decode('latin-1'), at)
            if m: return m
            if s.q.poll() is not None: return None
            time.sleep(0.5)
        return None

    def off(s):
        try: s.send('shutdown\n')
        except OSError: pass
        try: s.q.wait(120)
        except subprocess.TimeoutExpired:
            s.q.kill(); s.q.wait()
        s.log.close()

def get(path, timeout=60):
    try:
        with urllib.request.urlopen(f'http://127.0.0.1:{PORT}{path}', timeout=timeout) as r:
            return r.status, r.headers.get('Content-Type', ''), r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.headers.get('Content-Type', ''), e.read()
    except OSError as e:
        return 0, '', str(e).encode()

def apitest(*extra):
    r = subprocess.run(['node', os.path.join(HERE, 'ce-apitest.mjs'), 'http', f'127.0.0.1:{PORT}', STORE, '--label', 'web: ', *extra])
    if r.returncode: bad('the answers through VM 0\'s forward to web (above)')
    return r.returncode == 0

def the_page():
    st, ty, body = get('/ce/')
    return st == 200 and body == open(os.path.join(WWW, 'index.html'), 'rb').read()

def cfg(pc, name, lines):
    pc.cmd(f'rm -f /vm/{name}/vm.cfg', 30)
    for l in lines: pc.cmd(f"echo '{l}' >> /vm/{name}/vm.cfg", 30)

# vm stop NAME, and its halt seen (c4pc: "hv: vmN NAME halted")
def stop(pc, name):
    with pc.lock: at = len(pc.buf)
    pc.cmd(f'vm stop {name}', 300)
    rx = re.compile(rf'hv: vm\d+ {name} halted')
    end = time.time() + 300
    while time.time() < end:
        with pc.lock:
            if rx.search(pc.buf.decode('latin-1'), at): return True
        time.sleep(0.5)
    return check(False, '', f'{name}: never halted after vm stop')

def boot_wait(pc, name, at, what):
    # the system unpacked (from its archive) or its disk mounted, then its prompt
    m = pc.gwait(name, r'c4ix@' + name + r':\S*\$', at, 900)
    return check(m is not None, f'{name}: {what}, at its prompt', f'{name}: never at its prompt ({what})')

def main():
    pc = PC()
    try:
        m = pc.expect(r'unpacking \S+ in the background as task (\d+)', 600)
        if not check(m is not None and pc.expect(r'c4ix@\S*:\S*\$', 300) is not None, 'VM 0 booted (c4pcw64.elf --hv, the 64-bit C4IX)', 'VM 0 never booted (com1.txt)'):
            return
        pc.cmd(f'wait {m.group(1).decode()}', 900)
        out = pc.cmd('vm', 60)
        if not check(out is not None and 'control' in out, 'vm: the hypervisor, VM 0 the control', f'vm: {out!r}'): return
        for line in ['mkfs hd0', 'mkdir /vm', 'mount hd0 /vm', 'mkdir /mnt/s', 'mount hd1 /mnt/s']:
            pc.cmd(line, 300)
        out = pc.cmd('ls /mnt/s', 60)
        if not check(out is not None and 'store.tar' in out and 'c4ix64.c4r' in out, 'hd1: the 64-bit kernel, disk64.tar, store.tar', f'hd1: {out!r}'): return

        # ---- 0. vm create's word ----
        # /vm/images: the systems vm create's machines are made of, here
        # from hd1 (vm images copies them from the C4PC disc, which this PC has not)
        pc.cmd('mkdir /vm/images ; cp /mnt/s/c4ix64.c4r /vm/images/c4ix64.c4r ; cp /mnt/s/disk64.tar /vm/images/c4ix64.tar', 600)
        pc.cmd('cp /mnt/s/c4ke64.c4r /mnt/s/c4ke64.tar /mnt/s/c4dos64.c4r /mnt/s/c4dos64.tar /vm/images', 300)
        out = pc.cmd('vm create x 0 0 c4ix-text ; cat /vm/x/vm.cfg', 120)
        check(out is not None and 'C4IX 64-bit, its text console' in out and 'kernel /vm/images/c4ix64.c4r' in out and 'boot /vm/images/c4ix64.tar' in out,
              'vm create with no bits=: a 64-bit machine on the 64-bit hypervisor (c4ix64.c4r, c4ix64.tar)', f'vm create x: {out!r}')
        pc.cmd('vm delete x -y', 60)
        # bits=32: the 64-bit hypervisor runs 32-bit machines too (plan-mixedword),
        # their systems from the C4PC disc, which this VM 0 has none of: said, nothing made
        out = pc.cmd('vm create y 0 0 c4ix-text bits=32 ; ls /vm', 120)
        check(out is not None and 'runs 64-bit machines' not in out and 'the C4PC disc is not in a drive' in out and not re.search(r'^y/?$', out, re.M),
              'vm create bits=32 on the 64-bit hypervisor: not refused for its word; with no disc, its systems not there, nothing made', f'vm create y: {out!r}')
        # C4KE and C4DOS of 64-bit words: made, up, a program run in each
        for g, system, kern, boot, ready, line, said in (
                ('k', 'c4ke', 'c4ke64.c4r', 'c4ke64.tar', r'c4sh>', 'hello', r'yello'),
                ('d', 'c4dos', 'c4dos64.c4r', 'c4dos64.tar', r'A:\\>', 'RUN mandel.c4r', r'Mandelbrot rendered in')):
            out = pc.cmd(f'vm create {g} 0 0 {system} ; cat /vm/{g}/vm.cfg', 120)
            check(out is not None and f'kernel /vm/images/{kern}' in out and f'boot /vm/images/{boot}' in out and '64-bit' in out,
                  f'vm create {g} 0 0 {system}: its 64-bit system ({kern}, {boot})', f'vm create {g}: {out!r}')
            with pc.lock: at = len(pc.buf)
            out = pc.cmd(f'vm up {g}', 300)
            if not check(pc.gwait(g, ready, at, 300) is not None, f'{g}: the 64-bit {system} up, at its prompt', f'{g}: no prompt ({ready})'): continue
            time.sleep(2)
            with pc.lock: at = len(pc.buf)
            pc.cmd(f"vm send {g} '{line}'", 60)
            check(pc.gwait(g, said, at, 300) is not None, f'{g}: {line} in it ("{said}")', f'{g}: {line}: no "{said}"')
            stop(pc, g)
            pc.cmd(f'vm delete {g} -y', 60)

        # ---- 1. the guests: made, installed, booted from their disks ----
        t0 = time.time()
        for g in ('db', 'web'):
            out = pc.cmd(f'vm create {g} 256 1024 c4ix-text bits=64', 900)
            check(out is not None and 'C4IX 64-bit, its text console' in out, f'{g}: vm create {g} 256 1024 c4ix-text bits=64 (a 1 GB disk)',
                  f'{g}: vm create: {out!r}')
            # an argument of its own, which the boot device's changes keep
            cfg(pc, g, ['system c4ix-text', 'kernel /vm/images/c4ix64.c4r', 'boot /vm/images/c4ix64.tar', 'mb 256', 'mmu yes',
                        f'disk /vm/{g}/disk0.img', 'args --no-top', 'autostart no'])
            out = pc.cmd(f'cat /vm/{g}/vm.cfg', 60)
            check(out is not None and re.search(r'^args --no-top$', out, re.M), f'{g}: args --no-top in its vm.cfg', f'{g}: vm.cfg: {out!r}')
            with pc.lock: at = len(pc.buf)
            out = pc.cmd(f'vm up {g}', 300)
            check(out is not None and f'{g} up' in out, f'{g}: vm up', f'{g}: vm up: {out!r}')
            check(pc.gwait(g, r'host: c4m .*64-bit words', at, 300) is not None, f'{g}: boots the 64-bit C4IX ("64-bit words")',
                  f'{g}: no "64-bit words" from its kernel')
            m = pc.gwait(g, r'unpacking \S+ in the background as task (\d+)', at, 900)
            if not check(m is not None and boot_wait(pc, g, at, 'booted from the archive'), f'{g}: its system unpacking', f'{g}: never booted'): return
            pc.gcmd(g, f'wait {m.group(1)}', 900)

        # ---- a guest asks for itself alone (hvprobe, built in db) ----
        out = pc.cmd('vm info web', 60)
        wid = re.search(r'^id (\d+)', out or '', re.M)
        wid = wid.group(1) if wid else '0'
        pc.cmd("vm send db 'nc -l 9001 > /tmp/hvprobe.c'", 60)
        time.sleep(3)
        pc.cmd('cat /mnt/s/hvprobe.c | nc db 9001', 120)
        out = pc.gcmd('db', f'cc -o /tmp/hvprobe.c4r /tmp/hvprobe.c ; /tmp/hvprobe.c4r {wid}', 600) or ''
        check(re.search(r'^hvprobe: stop other: -1$', out, re.M) and re.search(r'^hvprobe: delete other: -1$', out, re.M),
              f'db: STOP and DELETE of web (id {wid}) refused: VM 0\'s alone', f'hvprobe: {out[-600:]!r}')
        check(re.search(r'^hvprobe: bootdev 3: -1$', out, re.M) and re.search(r'^hvprobe: bootdev disk, other in A2-A3: 0$', out, re.M)
              and re.search(r'^hvprobe: bootdev archive, other in A1-A3: 0$', out, re.M),
              'db: BOOTDEV 3 refused; BOOTDEV disk and archive, web\'s id in the other arguments, taken', f'hvprobe: {out[-600:]!r}')
        # last, web's id as the root's address too: refused, or hvprobe
        # killed by db's kernel for the device's read of its address
        check(re.search(r'^hvprobe: bootdev disk, other in A1-A3: -1$', out, re.M) or re.search(r'hvprobe\.c4r\): page fault: a device\'s read', out),
              'db: BOOTDEV disk with web\'s id as the root\'s address: refused (or hvprobe killed in db)', f'hvprobe: {out[-600:]!r}')
        out = pc.cmd('vm boots ; vm info web ; cat /vm/web/vm.cfg', 60) or ''
        check('db boots from its archive' in out and not re.search(r'web boots|web asked', out)
              and re.search(r'^state running', out, re.M) and re.search(r'^boot /vm/images/c4ix64\.tar$', out, re.M),
              'whatever db gave, only db was asked for (vm boots: db, its archive last); web running, its vm.cfg as it was',
              f'vm boots, web: {out!r}')

        for g in ('db', 'web'):
            for l in ('mode=install', 'disk=hd0', 'swap=0', 'components=base ce', 'services=ce', f'hostname={g}'):
                pc.gcmd(g, f'echo {l} >> /tmp/a', 60)
            out = pc.gcmd(g, 'c4si -a /tmp/a --progress', 1500)
            check(out is not None and re.search(r'^@done \d+ \d+ hd0', out, re.M), f'{g}: c4si -a: C4IX on its hd0 (base, ce; ce on at boot)',
                  f'{g}: c4si: {(out or "")[-800:]!r}')
            check(out is not None and re.search(r'^@boots disk', out, re.M), f'{g}: c4si asked the hypervisor that it boot from its disk (@boots disk)',
                  f'{g}: no "@boots disk" from c4si: {(out or "")[-400:]!r}')
            check(out is not None and re.search(r'^@repo https://pkgs\.jaithe\.dev/$', out, re.M), f'{g}: c4si: its pkg.conf asks the public repository (@repo)',
                  f'{g}: no "@repo" from c4si: {(out or "")[-400:]!r}')
            out = pc.gcmd(g, 'uname -m ; ls /bin/ce /bin/cedb /bin/c4sp', 60)
            if g == 'db':
                # restarted from inside, as a person would after an install
                with pc.lock: at = len(pc.buf)
                pc.cmd(f'vm send {g} reboot', 60)
                if not check(pc.expect(rf'hv: vm\d+ {g} restarting', 300) is not None, f'{g}: reboot: the hypervisor restarts it', f'{g}: never restarted'): return
                if not boot_wait(pc, g, at, 'restarted'): return
                with pc.lock: since = bytes(pc.buf[at:])
                check(re.search(rb'vm\d+ ' + g.encode() + rb' starts from its disk: --root hd0p1 --no-top$', since, re.M),
                      f'{g}: c4pc restarted it with --root hd0p1 --no-top (its own argument kept)',
                      f'{g}: no "starts from its disk: --root hd0p1 --no-top" from c4pc')
                check(not re.search(rb'vm\d+ ' + g.encode() + rb': .*unpacking \S+ in the background', since),
                      f'{g}: came up from its disk (no boot archive unpacked)', f'{g}: unpacked its archive again after the restart')
                out = pc.cmd(f'vm boots ; cat /vm/{g}/vm.cfg', 60)
                check(out is not None and re.search(r'^boot -$', out, re.M) and re.search(r'^args --root hd0p1 --no-top$', out, re.M)
                      and re.search(r'^archive /vm/images/c4ix64\.tar$', out, re.M) and re.search(r'^archiveroot -$', out, re.M),
                      f'{g}: its vm.cfg says so by itself: boot -, args --root hd0p1 --no-top, archive and archiveroot - kept',
                      f'{g}: vm.cfg: {out!r}')
                out = pc.gcmd(g, 'cat /etc/pkg.conf', 60) or ''
                repos = re.findall(r'^repo (\S+)', out, re.M)
                check(repos[:1] == ['https://pkgs.jaithe.dev/'] and '/mnt/c4pc/pkgs' not in repos,
                      f'{g}: /etc/pkg.conf on its disk: the public repository first, not the CD it has not ({repos})',
                      f'{g}: /etc/pkg.conf: {out!r}')
            else:
                stop(pc, g)
                out = pc.cmd(f'vm boot {g} archive ; cat /vm/{g}/vm.cfg', 60)
                check(out is not None and re.search(r'^boot /vm/images/c4ix64\.tar$', out, re.M) and re.search(r'^args --no-top$', out, re.M),
                      f'{g}: vm boot {g} archive: its archive again, args --no-top (no --root, as it had)', f'{g}: vm.cfg: {out!r}')
                # an archive's own --root: the way back puts it back
                cfg(pc, g, ['system c4ix-text', 'kernel /vm/images/c4ix64.c4r', 'boot /vm/images/c4ix64.tar', 'mb 256', 'mmu yes',
                            f'disk /vm/{g}/disk0.img', 'args --root hd7p1 --no-top', 'autostart no'])
                out = pc.cmd(f'vm boot {g} disk hd0p1 ; cat /vm/{g}/vm.cfg', 60)
                check(out is not None and re.search(r'^boot -$', out, re.M) and re.search(r'^args --root hd0p1 --no-top$', out, re.M)
                      and re.search(r'^archiveroot hd7p1$', out, re.M),
                      f'{g}: vm boot {g} disk hd0p1: boot -, args --root hd0p1 --no-top, archiveroot hd7p1 kept', f'{g}: vm.cfg: {out!r}')
                out = pc.cmd(f'vm boot {g} archive ; cat /vm/{g}/vm.cfg', 60)
                check(out is not None and re.search(r'^boot /vm/images/c4ix64\.tar$', out, re.M) and re.search(r'^args --root hd7p1 --no-top$', out, re.M),
                      f'{g}: vm boot {g} archive: its archive and its own --root hd7p1 back', f'{g}: vm.cfg: {out!r}')
                out = pc.cmd(f'vm boot {g} disk ; cat /vm/{g}/vm.cfg', 60)
                check(out is not None and re.search(r'^boot -$', out, re.M) and re.search(r'^args --root hd0p1 --no-top$', out, re.M),
                      f'{g}: vm boot {g} disk: boot -, args --root hd0p1 --no-top', f'{g}: vm.cfg: {out!r}')
                with pc.lock: at = len(pc.buf)
                out = pc.cmd(f'vm up {g}', 300)
                if not boot_wait(pc, g, at, 'booted from its own disk (--root hd0p1)'): return
        print(f'  ---   the guests made, installed and booted from their disks in {time.time() - t0:.0f} s', flush=True)

        # ---- 2. the store to db; the roles ----
        out = pc.gcmd('db', 'ce', 60)
        check(out is not None and 'on at boot' in out, 'db: ce on at boot (services=ce)', f'db: ce: {out!r}')
        pc.cmd("vm send db 'nc -l 9000 > /var/ce/s.tar'", 60)
        time.sleep(3)
        t = time.time()
        pc.cmd('cat /mnt/s/store.tar | nc db 9000', 900)
        out = pc.gcmd('db', 'ce init ; tar x -C /var/ce/db /var/ce/s.tar > /dev/null ; rm /var/ce/s.tar ; cat /var/ce/db/MANIFEST', 900)
        check(out is not None and 'build 1 snap/1' in out and 'build 2 snap/2' in out, f'db: the store from VM 0 (nc, tar x) in {time.time() - t:.0f} s: builds 1 and 2 (a game)', f'db: the store: {out!r}')
        out = pc.gcmd('db', 'ce on --roles db', 300)
        check(out is not None and 'cedb on port 7070 (roles db)' in out, 'db: ce on --roles db: cedb alone', f'db: ce on: {out!r}')
        out = pc.gcmd('web', 'ce on --roles api,web --cedb db:7070', 300)
        check(out is not None and 'asks the cedb at db:7070' in out, 'web: ce on --roles api,web --cedb db:7070', f'web: ce on: {out!r}')

        # ---- 3. from this host, through VM 0's forward ----
        out = pc.cmd('vm forward tcp 8080 web:80', 60)
        check(out is not None and 'forwarded to web port 80' in out, 'vm forward tcp 8080 web:80', f'vm forward: {out!r}')
        time.sleep(2)
        check(the_page(), 'the page at /ce/, from web through VM 0 and QEMU', f'/ce/: {get("/ce/")[:2]}')
        apitest()                   # build 2, the newest: the game
        apitest('--build', '1')     # the programs

        # ---- 4. both stopped and started: ce from /etc/rc, the store kept ----
        for g in ('db', 'web'):
            stop(pc, g)
        for g in ('db', 'web'):
            with pc.lock: at = len(pc.buf)
            pc.cmd(f'vm up {g}', 300)
            boot_wait(pc, g, at, 'started again')
        end = time.time() + 180
        st = 0
        while time.time() < end:
            st = get('/api/ping', 30)[0]
            if st == 200: break
            time.sleep(3)
        check(st == 200, 'both started again: ce start from /etc/rc on each, /api/ping answers', f'after the restart: /api/ping {st}')
        check(the_page(), 'the page again', f'/ce/ after the restart: {get("/ce/")[:2]}')
        apitest('--every', '5')
        apitest('--build', '1', '--every', '5')
    finally:
        pc.off()

main()
sys.exit(fail)
