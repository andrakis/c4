#!/usr/bin/env python3
# replay.py W N TREE -- built.sh's BUILT_REPLAY: the compiles a BUILT_RECORD
# session wrote down (/c4record.txt on W/disk.img) run on the host with
# c99-host, in a copy of the disk's /N, and the objects written back onto
# the disk, newer than anything the session made (/c4stamp), so the next
# session's make takes them and goes on. The recording c99
# (/deps/usr/bin/c99) and the record are removed from the disk. If any
# compile fails, nothing is written and the record stays.
import os, subprocess, sys, shutil
W, N, T = sys.argv[1], sys.argv[2], os.path.abspath(sys.argv[3])
disk = W + '/disk.img'
R = os.path.abspath(W + '/replay')

def dbg(req):
    return subprocess.run(['debugfs', '-R', req, disk], capture_output=True, text=True).stdout

shutil.rmtree(R, ignore_errors=True)
os.makedirs(R)
subprocess.run(['debugfs', '-R', 'dump /c4record.txt ' + R + '/record.txt', disk], capture_output=True)
if not os.path.exists(R + '/record.txt'):
    sys.exit('replay: no /c4record.txt on the disk (was the last session BUILT_RECORD?)')
stamp = None
for l in dbg('stat /c4stamp').splitlines():
    l = l.strip()
    if l.startswith('mtime:'):
        stamp = int(l.split()[1].split(':')[0], 16)
if stamp is None:
    sys.exit('replay: no /c4stamp on the disk')
subprocess.run(['debugfs', '-R', 'rdump /' + N + ' ' + R, disk], capture_output=True)
if not os.path.isdir(R + '/' + N):
    sys.exit('replay: rdump of /' + N + ' failed')

recs, cur = [], None
for l in open(R + '/record.txt', errors='replace').read().split('\n'):
    if l.startswith('C '):
        cur = [l[2:], []]
    elif l.startswith('A ') and cur:
        cur[1].append(l[2:])
    elif l.startswith('E ') and cur:
        recs.append((cur[0], cur[1], l[2:]))
        cur = None

# an archive the session made (ar) holds the empty objects: every *.a in
# the tree made after the first of them (its time read here, before the
# compiles below write over the copy's) goes, and make archives the real
# ones (perl's lib/auto/X/X.a depend on miniperl, not on their objects);
# and so does an empty .o not written here, a copy of one
first = None
fakes = [c[len('/mnt/a/'):] + '/' + o for c, _, o in recs if c.startswith('/mnt/a/' + N)]
for f in fakes:
    p = os.path.normpath(R + '/' + f)
    if os.path.exists(p):
        t = os.stat(p).st_mtime
        first = t if first is None or t < first else first
pre = '/mnt/a/'
cmds, ok, bad, seen = [], 0, 0, set()
log = open(W + '/replay.log', 'w')
env = dict(os.environ, C4_TREE=T)
for cwd, args, out in recs:
    if not cwd.startswith(pre + N):
        log.write('outside /%s: %s\n' % (N, cwd)); bad += 1; continue
    rel = cwd[len(pre):]
    hd = R + '/' + rel
    r = subprocess.run([T + '/src/c4pc/buildtools/c99-host'] + args, cwd=hd, env=env,
                       capture_output=True, text=True)
    log.write('== %s: %s\n%s%s' % (rel, ' '.join(args), r.stdout, r.stderr))
    if r.returncode != 0:
        log.write('FAILED %d\n' % r.returncode); bad += 1; continue
    gp = os.path.normpath('/' + rel + '/' + out)
    if gp in seen:
        continue
    seen.add(gp)
    ok += 1
    cmds += ['rm ' + gp, 'write ' + os.path.normpath(hd + '/' + out) + ' ' + gp,
             'sif %s mtime @%d' % (gp, stamp + 2)]
narch = 0
if first is not None:
    for dp, dn, fn in os.walk(R + '/' + N):
        for f in fn:
            p = dp + '/' + f
            if os.path.islink(p):
                continue
            gp = '/' + os.path.relpath(p, R)
            # an archive of empty objects; or a copy of one (Hash::Util's
            # Util.o of HashUtil.o, perl's DynaLoader.o): a c4 object is
            # never empty
            if (f.endswith('.a') and os.stat(p).st_mtime >= first) or \
               (f.endswith('.o') and os.path.getsize(p) == 0 and gp not in seen):
                cmds.append('rm ' + gp)
                narch += 1
# all or nothing: with a compile failed the disk is left as it was, the
# record kept, to replay again once the cause is fixed
if not bad:
    cmds += ['rm /deps/usr/bin/c99', 'rm /c4record.txt', 'rm /c4stamp']
    open(R + '/cmds.txt', 'w').write('\n'.join(cmds) + '\n')
    subprocess.run(['debugfs', '-w', '-f', R + '/cmds.txt', disk], capture_output=True)
else:
    ok = 0
shutil.rmtree(R, ignore_errors=True)
print('replay: %d compiles on the host, %d objects written to the disk, %d archives or copies of empty objects removed, %d failed (%s)'
      % (len(recs), ok, narch if not bad else 0, bad, W + '/replay.log'))
sys.exit(1 if bad else 0)
