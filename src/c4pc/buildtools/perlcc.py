#!/usr/bin/env python3
# perlcc.py -- perl's compiles inside C4IX held to the host's (plan-perl P6).
# perl's package is made by the development build (make perl-built-dev):
# everything inside C4IX but the compiles, which c99-host makes on the host
# (BUILT_PRECOMPILE, BUILT_REPLAY) with c4sc-host32, the compiler C4IX's c99
# runs as c4sc.c4r. This is what shows the two give the same objects on
# perl's own units, without an eleven-hour build:
#
#   perlcc.py kit      after make perl-cc-kit's session (built.sh with
#                      BUILT_XSONLY: miniperl, then the static extensions
#                      only, every compile written down, BUILT_RECORD): the
#                      disk's tree and its record into .c4pc/perl-cc, the
#                      core units' compiles from precompile.log with them,
#                      and each unit compiled on the host, its object kept
#                      as the reference (ref/ID.o). units.tsv lists them.
#   perlcc.py check [-u NAME,...] [-p K/N] [-m MB] [-t MIN]
#                      the units named (by their source's name: regcomp.c),
#                      or piece K of N of them all (pieces of about one
#                      time), compiled inside a fresh
#                      C4IX (512 MB) from the kit's tree, each object held
#                      to its reference byte for byte. Each unit's minutes,
#                      by the host's clock (C4IX's seconds run fast: it
#                      times by cycles at -hz), are in the log.
#
# The inputs are the kit's, the same files on both sides; where they came
# from (xsubpp, run by C4IX's miniperl) does not matter to what is held.
import os, sys, subprocess, shutil, shlex, time

TOP = os.getcwd()
K = os.path.join(TOP, '.c4pc/perl-cc')
W = os.path.join(TOP, '.c4pc/built-work/perl')
BT = os.path.join(TOP, 'src/c4pc/buildtools')
PRE = '/mnt/a/'


def die(m):
    print('perlcc: ' + m)
    sys.exit(1)


def units():
    us = []
    for l in open(K + '/units.tsv'):
        i, cwd, out, args = l.rstrip('\n').split('\t')
        us.append((i, cwd, out, args.split('\x1f')))
    return us


def src_of(args):
    for a in args:
        if a.endswith('.c'):
            return os.path.basename(a)
    return '?'


def kit():
    disk = W + '/disk.img'
    if not os.path.exists(disk):
        die('no kept disk (' + disk + '): make perl-cc-kit')
    shutil.rmtree(K, ignore_errors=True)
    os.makedirs(K + '/tree')
    os.makedirs(K + '/ref')
    subprocess.run(['debugfs', '-R', 'dump /c4record.txt ' + K + '/record.txt', disk], capture_output=True)
    subprocess.run(['debugfs', '-R', 'rdump /perl ' + K + '/tree', disk], capture_output=True)
    if not os.path.isdir(K + '/tree/perl') or not os.path.exists(K + '/record.txt'):
        die('the disk has no /perl or no /c4record.txt')
    recs = []
    # the core units, in the tree's top: precompile.log's compiles (the
    # Makefile echoes opmini.c's and its like with an @ in front), and the
    # session's own there (globals.c: it wants uudmap.h, which a C4IX
    # program writes), build32.log's
    for f in ('precompile.log', 'build32.log'):
        for l in open(TOP + '/.c4pc/built/perl/' + f, errors='replace'):
            l = l.strip().lstrip('@')
            if l.startswith('c99 -c ') and l.endswith('.c') and '-DPERL_CORE' in l:
                a = shlex.split(l)[1:]
                recs.append(('perl', os.path.basename(a[-1])[:-2] + '.o', a))
    # the extensions': the record's
    cur = None
    for l in open(K + '/record.txt', errors='replace').read().split('\n'):
        if l.startswith('C '):
            cur = [l[2:], []]
        elif l.startswith('A ') and cur:
            cur[1].append(l[2:])
        elif l.startswith('E ') and cur:
            c = cur[0]
            if c.startswith(PRE):
                recs.append((c[len(PRE):], l[2:], cur[1]))
            cur = None
    env = dict(os.environ, C4_TREE=TOP)
    os.makedirs(K + '/bin', exist_ok=True)
    c99 = K + '/bin/c99'
    if os.path.lexists(c99):
        os.remove(c99)
    os.symlink(BT + '/c99-host', c99)
    env['PATH'] = K + '/bin:' + env['PATH']
    seen, n, bad = set(), 0, 0
    with open(K + '/units.tsv', 'w') as f:
        for cwd, out, args in recs:
            key = (cwd, out)
            if key in seen:
                continue
            seen.add(key)
            n += 1
            i = '%03d' % n
            d = K + '/tree/' + cwd
            t0 = time.time()
            r = subprocess.run(['c99'] + args, cwd=d, env=env, capture_output=True, text=True)
            o = os.path.join(d, out)
            if r.returncode or not os.path.getsize(o):
                print('perlcc: %s %s/%s: the host compile failed: %s' % (i, cwd, out, (r.stdout + r.stderr)[-300:]))
                bad += 1
                continue
            shutil.copy(o, K + '/ref/' + i + '.o')
            f.write('\t'.join([i, cwd, out, '\x1f'.join(args)]) + '\n')
            print('%s %-24s %6.1f s  %s' % (i, src_of(args), time.time() - t0, cwd))
    print('perlcc: kit: %d units in %s (%d failed on the host)' % (n - bad, K, bad))
    return 1 if bad else 0


def check(argv):
    names, piece, mb, mins = None, None, 512, 80
    while argv:
        a = argv.pop(0)
        if a == '-u':
            names = argv.pop(0).split(',')
        elif a == '-p':
            piece = [int(x) for x in argv.pop(0).split('/')]
        elif a == '-m':
            mb = int(argv.pop(0))
        elif a == '-t':
            mins = int(argv.pop(0))
        else:
            die('check: ' + a + '?')
    if not os.path.exists(K + '/units.tsv'):
        die('no kit (' + K + '): make perl-cc-kit')
    us = units()
    if names:
        sel = [u for u in us if src_of(u[3]) in names]
        miss = set(names) - set(src_of(u[3]) for u in sel)
        if miss:
            die('no such unit: ' + ', '.join(sorted(miss)))
    elif piece:
        # N pieces of about the same time: the biggest units first, each to
        # the piece with least so far. A unit's minutes in C4IX are about
        # 2.5 (perl.h, the same for all) and 3 a MB of its object (av.o 2.6
        # min, regcomp.o's 2.1 MB 8.8; test-c4ix-perl-cc, 2027-01-01)
        k, n = piece
        size = dict((u[0], 150 + 180 * os.path.getsize(K + '/ref/' + u[0] + '.o') / 1e6) for u in us)
        load, part = [0] * n, {}
        for u in sorted(us, key=lambda u: -size[u[0]]):
            j = load.index(min(load))
            load[j] += size[u[0]]
            part[u[0]] = j
        sel = [u for u in us if part[u[0]] == k - 1]
    else:
        sel = us
    tag = 'u' if names else ('p%d-%d' % tuple(piece) if piece else 'all')
    D = os.path.join(TOP, '.c4pc/perl-cc-run', tag)
    shutil.rmtree(D, ignore_errors=True)
    os.makedirs(D)
    # the disk is made from the kit's tree itself, not a copy (a piece is
    # then its disk alone, about 190 MB): its script and its objects' folder
    # beside the tree there, named for the piece, as pieces may run at once
    cc, outd = 'cc-' + tag + '.sh', 'out-' + tag
    shutil.rmtree(K + '/tree/' + outd, ignore_errors=True)
    os.makedirs(K + '/tree/' + outd)
    sh = ['cd /mnt/a/perl']
    for i, cwd, out, args in sel:
        q = ' '.join(shlex.quote(a) for a in args)
        sh.append('echo "perlcc-go %s"' % i)
        sh.append('(cd /mnt/a/%s && rm -f %s && c99 %s; echo "perlcc-cc %s $?"; cp %s /mnt/a/%s/%s.o) 2>&1 | grep -v "^warning"'
                  % (shlex.quote(cwd), shlex.quote(out), q, i, shlex.quote(out), outd, i))
    sh.append('echo perlcc-end')
    with open(K + '/tree/' + cc, 'w') as f:
        f.write('\n'.join(sh) + '\n')
    disk = D + '/disk.img'
    size = int(subprocess.run(['du', '-sm', K + '/tree'], capture_output=True, text=True).stdout.split()[0])
    subprocess.run(['mke2fs', '-q', '-t', 'ext2', '-b', '1024', '-N', '65536', '-d', K + '/tree', disk,
                    '%dM' % max(512, size * 2)], check=True)
    os.remove(K + '/tree/' + cc)
    shutil.rmtree(K + '/tree/' + outd, ignore_errors=True)
    inp = '\n'.join(['mount hd0 /mnt/a',
                     "PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/%s < /dev/null" % cc,
                     'cd /', 'umount /mnt/a', 'exit']) + '\n'
    im = TOP + '/src/c4bb/images'
    print('perlcc: %d units inside C4IX (%d MB), at most %d min: %s' % (len(sel), mb, mins, ' '.join(src_of(u[3]) for u in sel)))
    sys.stdout.flush()
    t0 = time.time()
    go, times = {}, {}
    st = {}
    p = subprocess.Popen(['timeout', str(mins * 60), TOP + '/c4pc-host', '--mmu', '-m', str(mb), '-d', im + '/disk',
                          '--disk', disk, im + '/c4ix32.c4r'], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT)
    p.stdin.write(inp.encode())
    p.stdin.close()
    with open(D + '/session.txt', 'w') as log:
        for raw in p.stdout:
            l = raw.decode('utf-8', 'replace').replace('\r', '').rstrip('\n')
            now = time.time()
            log.write('%7.0f %s\n' % (now - t0, l))
            if l.startswith('perlcc-go '):
                go[l.split()[1]] = now
            elif l.startswith('perlcc-cc '):
                _, i, r = l.split()
                st[i] = r
                times[i] = now - go.get(i, now)
    p.wait()
    subprocess.run(['debugfs', '-R', 'rdump /' + outd + ' ' + D, disk], capture_output=True)
    same = bad = 0
    byid = dict((u[0], u) for u in us)
    for i, cwd, out, args in sel:
        o = D + '/' + outd + '/' + i + '.o'
        r = st.get(i, 'none')
        ok = r == '0' and os.path.exists(o) and open(o, 'rb').read() == open(K + '/ref/' + i + '.o', 'rb').read()
        same += ok
        bad += not ok
        print('%s %-24s %5.1f min  %s%s' % (i, src_of(args), times.get(i, 0) / 60,
              'the same' if ok else 'DIFFERS' if r == '0' and os.path.exists(o) else 'FAILED (c99 %s)' % r,
              '' if ok else '  ' + cwd + '/' + out))
    print('perlcc: %d of %d objects made inside C4IX the host\'s byte for byte, %.0f min' % (same, len(sel), (time.time() - t0) / 60))
    # the disk goes once its objects are held (kept where one differs)
    if not bad:
        os.remove(disk)
        shutil.rmtree(D + '/' + outd, ignore_errors=True)
    return 1 if bad else 0


if __name__ == '__main__':
    if len(sys.argv) < 2:
        die('kit | check [-u NAMES] [-p K/N] [-m MB] [-t MIN]')
    sys.exit(kit() if sys.argv[1] == 'kit' else check(sys.argv[2:]) if sys.argv[1] == 'check' else 1)
