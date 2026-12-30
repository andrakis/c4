#!/usr/bin/env python3
# exporter-test.py -- c4exporter (docs/c4ix-metrics.md) in C4IX on
# c4pc-host, scraped from this host as Prometheus would. test-c4exporter.sh
# runs it once for each word size:
#
#   exporter-test.py BITS RUN KERNEL DISK OUT UDP TCP
#
# RUN is c4pc-host or c4pc-host64w, KERNEL and DISK the system to boot, OUT
# where the machines' consoles and drives go. Each machine runs at 200 MHz
# with the MMU, its console this program's pipes (c4pc-host -i), its card
# on a UDP cable to a QEMU with no machine whose user network forwards
# 127.0.0.1:TCP to the machine's 10.4.0.2:9110 (sshd-test.py's way in), an
# ext2 disk mke2fs made as hd0, and drive 1 a folder persist keeps its
# changes on, so booting it again with the same folder is the same machine.
#
# The machine, first boot:
#   - c4exporter: off at boot, not running; nothing answers on 9110
#   - c4exporter -1: the metrics, on its standard output
#   - c4exporter on: serving, the line in /etc/rc
#   - GET /metrics from outside: Prometheus's text format, checked line by
#     line (a TYPE before each family's samples, no series twice, numbers
#     for values, label values escaped), and promtool check metrics if the
#     host has it, its lint aside (node_exporter's own names fail it)
#   - the values: the name (hostname), the kernel (/proc/version), the
#     clock and the boot time beside this host's, the CPUs' seconds adding
#     up to the time between two scrapes and mostly user while spin runs,
#     the load after it, memory, / and the disk mounted at its size,
#     the disk's writes, the card's address and its bytes growing
#   - 404 for another path, the scrape counter counting
# Booted again: serving from /etc/rc. c4exporter off: nothing on 9110, the
# line gone; booted a third time, still off.
import os, re, socket, subprocess, sys, threading, time, urllib.request, urllib.error, shutil

BITS, RUN, KERNEL, DISK, OUT = sys.argv[1:6]
UDP, TCP = int(sys.argv[6]), int(sys.argv[7])
fail = 0

def ok(m): print(f'  ok    {BITS}: {m}', flush=True)
def bad(m):
    global fail
    fail = 1
    print(f'  FAIL  {BITS}: {m}', flush=True)
def check(cond, good, wrong):
    (ok if cond else bad)(good if cond else wrong)
    return cond

class Machine:
    def __init__(s, name, keep, disk):
        s.name = name
        s.dir = os.path.join(OUT, name)
        os.makedirs(s.dir, exist_ok=True)
        s.log = open(os.path.join(s.dir, 'console.out'), 'wb')
        s.buf = b''
        s.pos = 0
        s.n = 0
        s.lock = threading.Lock()
        s.qemu = subprocess.Popen(['qemu-system-x86_64', '-M', 'none', '-nodefaults', '-display', 'none',
            '-netdev', f'user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=on,'
                       f'hostfwd=tcp:127.0.0.1:{TCP}-10.4.0.2:9110',
            '-netdev', f'dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port={UDP + 1},'
                       f'remote.type=inet,remote.host=127.0.0.1,remote.port={UDP}',
            '-netdev', 'hubport,id=h0,hubid=0,netdev=u', '-netdev', 'hubport,id=h1,hubid=0,netdev=c'],
            stdout=open(os.path.join(s.dir, 'qemu.log'), 'wb'), stderr=subprocess.STDOUT)
        cmd = ['timeout', '-k', '30', '3600', RUN, '-s', '--mmu', '-hz', '200', '-m', '64', '-i',
               '--net', f'udp:{UDP}:{UDP + 1}', '--net-id', '1', '-d', DISK, '-w', keep, '--disk', disk, KERNEL]
        s.p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=open(os.path.join(s.dir, 'console.err'), 'wb'))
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

    def send(s, line):
        s.p.stdin.write(line.encode() + b'\n')
        s.p.stdin.flush()

    def cmd(s, line, timeout=300):
        s.n += 1
        start = s.pos
        s.send(f'{line} ; echo @@{s.n}')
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
        s.qemu.terminate(); s.qemu.wait()
        s.log.close()

# GET PATH from the machine through the forward: (status, body, seconds),
# status None if nothing answered
def get(path, timeout=60):
    t = time.time()
    try:
        r = urllib.request.urlopen(f'http://127.0.0.1:{TCP}{path}', timeout=timeout)
        return r.status, r.read().decode('utf-8', 'replace'), time.time() - t, r.headers.get('Content-Type', '')
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode('utf-8', 'replace'), time.time() - t, ''
    except (OSError, socket.timeout, urllib.error.URLError, ConnectionError):
        return None, '', time.time() - t, ''

# nothing serves on the forwarded port: QEMU takes the connection and
# closes it when the machine refuses, so no answer comes
def nothing_there():
    st, body, secs, ct = get('/metrics', 20)
    return st is None

# ---- Prometheus's text format, strictly -------------------------------------
NAME = r'[a-zA-Z_:][a-zA-Z0-9_:]*'
SAMPLE = re.compile(rf'^({NAME})(\{{(.*)\}})? (\S+)( -?\d+)?$')
LABEL = re.compile(r'([a-zA-Z_][a-zA-Z0-9_]*)="((?:[^"\\\n]|\\[\\"n])*)"(,|$)')

def family(name, types):
    if name in types: return name
    for suf in ('_total', '_count', '_sum', '_bucket', '_created'):
        if name.endswith(suf) and name[:-len(suf)] in types: return name[:-len(suf)]
    return None

# the samples {(name, labels tuple): value}, and the problems found
def parse(text):
    errs, types, helps, samples, seen_fam = [], {}, set(), {}, []
    if not text.endswith('\n'): errs.append('the text does not end with a newline')
    for i, line in enumerate(text.split('\n')[:-1], 1):
        if line.startswith('# HELP ') or line.startswith('# TYPE '):
            parts = line.split(' ', 3)
            if len(parts) < 4 or not re.fullmatch(NAME, parts[2]): errs.append(f'line {i}: {line!r}'); continue
            if parts[1] == 'HELP':
                if parts[2] in helps: errs.append(f'line {i}: a second HELP for {parts[2]}')
                helps.add(parts[2])
            else:
                if parts[2] in types: errs.append(f'line {i}: a second TYPE for {parts[2]}')
                if parts[3] not in ('counter', 'gauge', 'untyped', 'summary', 'histogram'): errs.append(f'line {i}: type {parts[3]}')
                if any(parts[2] == f for f in seen_fam): errs.append(f'line {i}: TYPE for {parts[2]} after its samples')
                types[parts[2]] = parts[3]
            continue
        if line.startswith('#') or not line: continue
        m = SAMPLE.match(line)
        if not m: errs.append(f'line {i}: not a sample: {line!r}'); continue
        name, labels, value = m.group(1), m.group(3), m.group(4)
        fam = family(name, types)
        if fam is None: errs.append(f'line {i}: {name} has no TYPE before it')
        else: seen_fam.append(fam)
        lab = []
        if labels:
            rest = labels
            while rest:
                lm = LABEL.match(rest)
                if not lm: errs.append(f'line {i}: labels {labels!r}'); break
                lab.append((lm.group(1), lm.group(2).replace('\\n', '\n').replace('\\"', '"').replace('\\\\', '\\')))
                rest = rest[lm.end():]
            if len(set(k for k, v in lab)) != len(lab): errs.append(f'line {i}: a label twice')
        try: v = float(value)
        except ValueError: errs.append(f'line {i}: value {value!r}'); continue
        key = (name, tuple(sorted(lab)))
        if key in samples: errs.append(f'line {i}: {name}{dict(lab)} twice')
        samples[key] = v
        if fam and types.get(fam) == 'counter' and v < 0: errs.append(f'line {i}: counter {name} is negative')
    return samples, types, errs

def val(samples, name, **labels):
    for (n, lab), v in samples.items():
        if n == name and all(dict(lab).get(k) == want for k, want in labels.items()): return v
    return None
def series(samples, name):
    return [(dict(lab), v) for (n, lab), v in samples.items() if n == name]

def promtool(text):
    tool = shutil.which('promtool') or os.path.expanduser('~/.local/prometheus/promtool')
    if not os.path.exists(tool): return None
    r = subprocess.run([tool, 'check', 'metrics'], input=text.encode(), capture_output=True, timeout=60)
    return r.returncode, (r.stdout + r.stderr).decode('latin-1')

def main():
    keep = os.path.join(OUT, 'keep')
    disk = os.path.join(OUT, 'disk.img')
    os.makedirs(os.path.join(OUT, 'src'), exist_ok=True)
    with open(os.path.join(OUT, 'src', 'hello.txt'), 'w') as f: f.write('hello\n')
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '1024', '-d', os.path.join(OUT, 'src'), disk, '8M'], check=True)

    print(f'  ---   {BITS}: first boot (a fresh image)', flush=True)
    m = Machine('a1', keep, disk)
    try:
        if not check(m.ready(), 'booted, its system unpacked onto drive 1', 'never booted'): return
        out = m.cmd('c4exporter')
        check(out is not None and 'off at boot' in out and 'not running' in out, 'c4exporter: off at boot, not running', f'c4exporter: {out!r}')
        check(nothing_there(), 'nothing answers on 9110 from outside', 'something answered on 9110')
        out = m.cmd('mount hd0 /mnt/m')
        out = m.cmd('cat /mnt/m/hello.txt')
        check(out is not None and 'hello' in out, 'hd0 (ext2) mounted at /mnt/m', f'the disk: {out!r}')
        m.cmd('cp /bin/ls /mnt/m/ls.copy')
        m.cmd('sync')
        out = m.cmd('cat /proc/stat')
        check(out is not None and re.search(r'^cpu0 \d+ \d+ \d+ \d+$', out, re.M) and re.search(r'^cpms \d+$', out, re.M),
              '/proc/stat: cpu0 USER SYSTEM IDLE NAP, cpms', f'/proc/stat: {out!r}')
        out = m.cmd('cat /proc/loadavg')
        check(out is not None and re.search(r'^\d+\.\d\d \d+\.\d\d \d+\.\d\d \d+/\d+ \d+$', out, re.M),
              f'/proc/loadavg: Linux\'s form ({(out or "").strip()})', f'/proc/loadavg: {out!r}')
        out = m.cmd('cat /proc/diskstats')
        check(out is not None and re.search(r'^hd0 \d+ \d+ [1-9]\d* [1-9]\d*$', out, re.M),
              f'/proc/diskstats: hd0 with its writes ({(out or "").strip()})', f'/proc/diskstats: {out!r}')
        out = m.cmd('cat /proc/version')
        check(out is not None and 'sysname C4IX' in out and re.search(rf'^bits {BITS}$', out, re.M) and re.search(r'^image \d+ [0-9a-f]{8}$', out, re.M),
              '/proc/version: C4IX, its bits, its image\'s size and id', f'/proc/version: {out!r}')
        host = (m.cmd('hostname') or '').strip()
        out = m.cmd('c4exporter -1')
        s1, t1, e1 = parse((out or '').replace('\r', ''))
        check(out and not e1 and val(s1, 'node_load1') is not None, f'c4exporter -1: {len(s1)} samples on its standard output, well formed',
              f'c4exporter -1: {e1[:5]} {(out or "")[:300]!r}')
        out = m.cmd('c4exporter on', 300)
        check(out is not None and re.search(r'c4exporter: on: /metrics on TCP port 9110', out), 'c4exporter on: serving on 9110',
              f'c4exporter on: {out!r}')
        out = m.cmd('cat /etc/rc')
        check(out is not None and re.search(r'^c4exporter -d$', out, re.M), '/etc/rc has "c4exporter -d"', f'/etc/rc: {out!r}')
        out = m.cmd('netstat')
        check(out is not None and re.search(r':9110\s.*LISTEN', out), 'netstat: listening on 9110', f'netstat: {out!r}')

        st, body, secs, ct = get('/metrics')
        if not check(st == 200, f'GET /metrics from outside: 200, {len(body)} bytes in {secs:.2f} s', f'GET /metrics: {st} {body[:200]!r}'): return
        check(ct.startswith('text/plain') and 'version=0.0.4' in ct, f'Content-Type {ct}', f'Content-Type {ct!r}')
        with open(os.path.join(OUT, 'metrics-1.txt'), 'w') as f: f.write(body)
        s, types, errs = parse(body)
        check(not errs, f'the text format: {len(s)} samples of {len(types)} families, each typed first, none twice',
              f'the text format: {errs[:8]}')
        pt = promtool(body)
        if pt is None: print(f'  skip  {BITS}: promtool (none on this host)', flush=True)
        else:
            rc, msg = pt
            # its lint wants snake_case and _total on counters, which
            # node_exporter's own names (node_memory_MemTotal_bytes) break
            hard = [l for l in msg.split('\n') if l.strip() and 'error while linting' not in l and
                    not re.search(r'camelCase|should have "_total" suffix|non-histogram and non-summary metrics should not have', l)]
            check(not hard, 'promtool check metrics: parsed, nothing but naming lint', f'promtool: {msg[:600]!r}')
        want = ['node_uname_info', 'c4ix_kernel_info', 'node_time_seconds', 'node_boot_time_seconds', 'c4ix_uptime_seconds',
                'node_cpu_seconds_total', 'node_load1', 'node_load5', 'node_load15', 'node_procs_running', 'node_forks_total',
                'node_context_switches_total', 'node_memory_MemTotal_bytes', 'node_memory_MemFree_bytes',
                'node_memory_MemAvailable_bytes', 'node_memory_SwapTotal_bytes', 'node_filesystem_size_bytes',
                'node_filesystem_avail_bytes', 'node_disk_written_bytes_total', 'node_network_receive_bytes_total',
                'node_network_transmit_bytes_total', 'node_network_up', 'c4ix_tasks', 'c4ix_exporter_scrapes_total']
        missing = [w for w in want if not series(s, w)]
        check(not missing, f'every metric there ({len(want)} looked for)', f'missing: {missing}')

        u = series(s, 'node_uname_info')
        u = u[0][0] if u else {}
        check(u.get('sysname') == 'C4IX' and u.get('nodename') == host and u.get('machine') == f'c4m{BITS}',
              f'node_uname_info: C4IX, nodename {u.get("nodename")!r} (hostname says {host!r}), {u.get("machine")}', f'node_uname_info: {u}')
        k = series(s, 'c4ix_kernel_info')
        k = k[0][0] if k else {}
        check(k.get('bits') == BITS and re.fullmatch(r'[0-9a-f]{8}', k.get('image_id', '')) and 'mmu' in k.get('flags', ''),
              f'c4ix_kernel_info: {k}', f'c4ix_kernel_info: {k}')
        now = time.time()
        t, boot, up = val(s, 'node_time_seconds'), val(s, 'node_boot_time_seconds'), val(s, 'c4ix_uptime_seconds')
        check(t is not None and abs(t - now) < 120, f'node_time_seconds {t:.0f}, this host\'s clock {now:.0f}', f'node_time_seconds {t}, host {now}')
        check(boot is not None and up and abs(t - boot - up) < 2 and 0 < up < 3600, f'up {up:.1f} s (the machine\'s clock), and node_boot_time_seconds that long before',
              f'boot {boot}, up {up}, time {t}')
        total = val(s, 'node_memory_MemTotal_bytes')
        free = val(s, 'node_memory_MemFree_bytes')
        check(total and 16 << 20 <= total <= 64 << 20 and 0 < free < total, f'memory: {total / 1048576:.1f} MB, {free / 1048576:.1f} MB free',
              f'memory: total {total}, free {free}')
        root = val(s, 'node_filesystem_size_bytes', mountpoint='/')
        mnt = val(s, 'node_filesystem_size_bytes', mountpoint='/mnt/m', device='hd0', fstype='ext2')
        avail = val(s, 'node_filesystem_avail_bytes', mountpoint='/mnt/m')
        check(root and root == total, f'/ in memory: {root / 1048576:.1f} MB (the heap)', f'/: {root}, memory {total}')
        check(mnt is not None and abs(mnt - (8 << 20)) <= (1 << 20) and 0 < avail < mnt,
              f'/mnt/m: hd0 ext2, {mnt / 1048576:.1f} MB, {avail / 1048576:.1f} MB free', f'/mnt/m: {mnt} {avail} {series(s, "node_filesystem_size_bytes")}')
        wr = val(s, 'node_disk_written_bytes_total', device='hd0')
        check(wr is not None and wr >= 4096, f'hd0: {wr / 1024:.0f} KB written since boot (ls copied to it)', f'hd0 written: {wr}')
        ni = series(s, 'node_network_info')
        ni = [l for l, v in ni if l.get('device') == 'net0']
        check(ni and ni[0].get('ip') == '10.4.0.2' and val(s, 'node_network_up', device='net0') == 1,
              f'net0 up, 10.4.0.2, {ni[0].get("address") if ni else ""}', f'net0: {ni}')
        rx1 = val(s, 'node_network_receive_bytes_total', device='net0')
        sc1 = val(s, 'c4ix_exporter_scrapes_total')
        cpus = sorted(set(l['cpu'] for l, v in series(s, 'node_cpu_seconds_total')))
        check(cpus and all(val(s, 'node_cpu_seconds_total', cpu=c, mode=md) is not None for c in cpus for md in ('user', 'system', 'idle')),
              f'node_cpu_seconds_total: user, system and idle for CPUs {",".join(cpus)}', f'cpus: {cpus}')

        # idle: the CPUs' seconds add up to the time between two scrapes
        time.sleep(10)
        st, body2, secs, ct = get('/metrics')
        s2, _, errs = parse(body2)
        dt = val(s2, 'c4ix_uptime_seconds') - up
        busy = sum(val(s2, 'node_cpu_seconds_total', cpu=c, mode=md) - val(s, 'node_cpu_seconds_total', cpu=c, mode=md)
                   for c in cpus for md in ('user', 'system'))
        all_ = sum(val(s2, 'node_cpu_seconds_total', cpu=c, mode=md) - val(s, 'node_cpu_seconds_total', cpu=c, mode=md)
                   for c in cpus for md in ('user', 'system', 'idle'))
        check(0.6 < all_ / (dt * len(cpus)) < 1.6, f'{dt:.1f} s between scrapes: the CPUs\' seconds add up to {all_:.1f} '
              f'(x{all_ / (dt * len(cpus)):.2f} of {len(cpus)} CPU{"s" if len(cpus) > 1 else ""})', f'dt {dt}, cpu seconds {all_}')
        check(busy / all_ < 0.5, f'... {busy / all_ * 100:.0f}% busy, with nothing running', f'busy {busy}, all {all_}')
        check(val(s2, 'c4ix_exporter_scrapes_total') == sc1 + 1, 'c4ix_exporter_scrapes_total counted the scrape', f'scrapes {sc1} -> {val(s2, "c4ix_exporter_scrapes_total")}')
        rx2 = val(s2, 'node_network_receive_bytes_total', device='net0')
        check(rx2 > rx1, f'net0 received {rx2 - rx1:.0f} bytes between them (the scrape\'s request)', f'rx {rx1} -> {rx2}')

        # busy: spin for a while (30 s at 200 MHz), the CPU's time mostly
        # user, and the load
        m.cmd('spin 2000 > /dev/null & true')
        time.sleep(1)
        st, body3, secs, ct = get('/metrics')
        s3, _, _ = parse(body3)
        time.sleep(12)
        st, body4, secs, ct = get('/metrics')
        s4, _, _ = parse(body4)
        with open(os.path.join(OUT, 'metrics-4.txt'), 'w') as f: f.write(body4)
        user = sum(val(s4, 'node_cpu_seconds_total', cpu=c, mode='user') - val(s3, 'node_cpu_seconds_total', cpu=c, mode='user') for c in cpus)
        all_ = sum(val(s4, 'node_cpu_seconds_total', cpu=c, mode=md) - val(s3, 'node_cpu_seconds_total', cpu=c, mode=md)
                   for c in cpus for md in ('user', 'system', 'idle'))
        check(user / all_ > 0.8 / len(cpus), f'spin running: {user / all_ * 100:.0f}% of the CPUs\' time is user', f'user {user}, all {all_}')
        l1 = val(s4, 'node_load1')
        check(l1 is not None and l1 >= 0.1, f'node_load1 {l1} with spin running', f'node_load1 {l1}')
        check(val(s4, 'node_procs_running') >= 1, f'node_procs_running {val(s4, "node_procs_running"):.0f}', 'node_procs_running 0')
        st, body, secs, ct = get('/nothing')
        check(st == 404, 'GET /nothing: 404', f'GET /nothing: {st}')
        m.cmd('umount /mnt/m')
    finally:
        m.off()

    print(f'  ---   {BITS}: booted again', flush=True)
    m = Machine('a2', keep, disk)
    try:
        if not check(m.ready(), 'booted, from the copy kept on drive 1', 'never booted'): return
        st = None
        for i in range(30):
            st, body, secs, ct = get('/metrics', 20)
            if st == 200: break
            time.sleep(2)
        s, _, errs = parse(body)
        check(st == 200 and not errs and val(s, 'c4ix_exporter_scrapes_total') == 1, 'serving at boot, from /etc/rc', f'GET /metrics: {st} {errs[:3]}')
        out = m.cmd('c4exporter')
        check(out is not None and 'on at boot (c4exporter -d)' in out and 'running, task' in out, 'c4exporter: on at boot, running', f'c4exporter: {out!r}')
        # its pid file: /var/run's, root's, 0644; /var/run root's, 0755
        out = m.cmd('busybox ls -l /var/run/c4exporter.pid; busybox ls -ld /var/run; busybox ls /tmp')
        check(out is not None and re.search(r'^-rw-r--r--\s+\d+\s+root\s+root\b.*c4exporter\.pid', out, re.M)
              and re.search(r'^drwxr-xr-x\s+\d+\s+root\s+root\b', out, re.M) and 'c4exporter.pid' not in out.split('/var/run')[-1],
              'the pid file is /var/run/c4exporter.pid, root\'s 0644, in root\'s 0755 /var/run; none in /tmp', f'ls: {out!r}')
        # one an older c4exporter started: its pid file in /tmp, root's
        m.cmd('busybox mv /var/run/c4exporter.pid /tmp/c4exporter.pid')
        out = m.cmd('c4exporter')
        check(out is not None and 'running, task' in out, 'the old pid file (/tmp, root\'s): still running', f'c4exporter: {out!r}')
        out = m.cmd('c4exporter off', 300)
        check(out is not None and 'stopped' in out and 'not started at boot' in out, 'c4exporter off: stopped, out of /etc/rc', f'c4exporter off: {out!r}')
        check(nothing_there(), 'nothing answers on 9110', 'something answered on 9110')
        out = m.cmd('cat /etc/rc')
        check(out is not None and 'c4exporter' not in out, '/etc/rc has no c4exporter line', f'/etc/rc: {out!r}')
        out = m.cmd('busybox ls /tmp')
        check(out is not None and 'c4exporter.pid' not in out, '... the old pid file gone', f'ls /tmp: {out!r}')
        # a pid file someone else wrote is not believed: not a task to stop,
        # nor a server already running
        m.cmd('adduser -D mallory')
        m.cmd('su mallory -c "echo 1 > /tmp/c4exporter.pid"')
        out = m.cmd('su mallory -c "echo 1 > /var/run/c4exporter.pid"')
        ls = m.cmd('busybox ls /var/run')
        check(out is not None and "can't create" in out and 'Permission denied' in out and ls is not None and 'c4exporter.pid' not in ls,
              'a user cannot write in /var/run', f'write: {out!r}, ls /var/run: {ls!r}')
        out = m.cmd('c4exporter')
        check(out is not None and 'not running' in out, 'a user\'s /tmp/c4exporter.pid saying 1: not running', f'c4exporter: {out!r}')
        out = m.cmd('c4exporter off', 300)
        check(out is not None and 'was off' in out and 'stopped' not in out, '... c4exporter off: "was off", nothing killed', f'c4exporter off: {out!r}')
        out = m.cmd('c4exporter -d')
        check(out is not None and 'serving /metrics' in out and 'already running' not in out,
              '... c4exporter -d starts a server, not "already running"', f'c4exporter -d: {out!r}')
        out = m.cmd('c4exporter off', 300)
        check(out is not None and 'stopped' in out, '... and c4exporter off stops that one', f'c4exporter off: {out!r}')
        out = m.cmd('busybox ls -d /proc/1; busybox ls -l /tmp/c4exporter.pid')
        check(out is not None and re.search(r'^/proc/1$', out, re.M) and re.search(r'\bmallory\b', out),
              '... task 1 still there, and mallory\'s file left be', f'ls: {out!r}')
    finally:
        m.off()

    print(f'  ---   {BITS}: booted a third time', flush=True)
    m = Machine('a3', keep, disk)
    try:
        if not check(m.ready(), 'booted', 'never booted'): return
        time.sleep(5)
        out = m.cmd('c4exporter')
        check(out is not None and 'off at boot' in out and 'not running' in out, 'still off', f'c4exporter: {out!r}')
        check(nothing_there(), 'nothing answers on 9110', 'something answered on 9110')
    finally:
        m.off()

main()
sys.exit(fail)
