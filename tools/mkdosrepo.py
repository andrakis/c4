#!/usr/bin/env python3
# mkdosrepo.py -- a C4DOS update repository (plan-c4dos-net.md N8,
# n8-design.md): what UPDATE fetches, checks and installs.
#
#   tools/mkdosrepo.py --disk DIR --image FILE --version 1.2 --bits 32
#                      --out OUTDIR [--sign KEY.pem] [--serial STAMP]
#
# The system is the C4DOS image (staged as C4DOS32.C4R or C4DOS64.C4R) and
# the disk's NET, GRIN and BIN directories, each file at its path. Not
# CONFIG.SYS or AUTOEXEC.BAT (the person's, or the site's), nor the games.
#
# OUTDIR/INDEX, text, inside the signed bytes:
#   serial: STAMP                       UTC, 20261224T013000Z, as mkpkg's
#   c4dos MAJOR.MINOR BITS
#   file PATH SIZE SHA256               a line each, PATH with '/'
# OUTDIR/INDEX.sig: "ed25519 KEYID SIG", as mkpkg's (KEYID the first 16 hex
# digits of the SHA-256 of the public key; SIG R then S), made with
# openssl from KEY.pem. The files beside INDEX at their paths.
#
# STAMP is the time of the tree's last commit, as mkpkg's: the same tree
# gives the same bytes, a later commit a later serial. --serial another.
import argparse, hashlib, os, re, shutil, subprocess, sys, time

ap = argparse.ArgumentParser(description='a C4DOS update repository')
ap.add_argument('--disk', required=True, help='the system drive: NET, GRIN and BIN are taken from it')
ap.add_argument('--image', required=True, help='the C4DOS image (c4dos32.c4r, c4dos-clock.c4r)')
ap.add_argument('--version', required=True, help='MAJOR.MINOR: the image\'s')
ap.add_argument('--bits', required=True, choices=('32', '64'))
ap.add_argument('--out', required=True)
ap.add_argument('--sign', help='an Ed25519 private key (PEM): INDEX.sig')
ap.add_argument('--serial', metavar='STAMP', help='the INDEX\'s serial (YYYYMMDDTHHMMSSZ, UTC)')
ap.add_argument('--dirs', default='NET,GRIN,BIN', help='the system drive\'s directories taken (NET,GRIN,BIN)')
args = ap.parse_args()

def die(m):
    print(f'mkdosrepo: {m}', file=sys.stderr)
    sys.exit(1)

if not re.fullmatch(r'\d+\.\d+', args.version):
    die(f'--version {args.version}: not MAJOR.MINOR')
if args.serial:
    serial = args.serial
else:
    t = subprocess.run(['git', 'log', '-1', '--format=%ct'], capture_output=True, text=True).stdout.strip()
    serial = time.strftime('%Y%m%dT%H%M%SZ', time.gmtime(int(t) if t else time.time()))
if not re.fullmatch(r'\d{8}T\d{6}Z', serial):
    die(f'--serial {serial}: not a time YYYYMMDDTHHMMSSZ')

# what is taken: (path in the repository and on the drive, the file)
files = [(f'C4DOS{args.bits}.C4R', args.image)]
for d in args.dirs.split(','):
    top = os.path.join(args.disk, d)
    if not os.path.isdir(top):
        continue
    for root, dirs, names in os.walk(top):
        dirs.sort()
        for n in sorted(names):
            if n.lower() in ('c4dos.dir', 'manifest.json', 'index.json'):
                continue
            src = os.path.join(root, n)
            files.append((os.path.relpath(src, args.disk).replace(os.sep, '/'), src))
for p, _ in files:
    if not re.fullmatch(r'[A-Za-z0-9_./-]+', p) or '..' in p.split('/') or len(p) > 200:
        die(f'{p}: not a path UPDATE takes')

shutil.rmtree(args.out, ignore_errors=True)
os.makedirs(args.out)
lines = [f'serial: {serial}', f'c4dos {args.version} {args.bits}']
for p, src in files:
    data = open(src, 'rb').read()
    dst = os.path.join(args.out, *p.split('/'))
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    open(dst, 'wb').write(data)
    lines.append(f'file {p} {len(data)} {hashlib.sha256(data).hexdigest()}')
index = os.path.join(args.out, 'INDEX')
open(index, 'w', newline='\n').write('\n'.join(lines) + '\n')

if args.sign:
    der = subprocess.run(['openssl', 'pkey', '-in', args.sign, '-pubout', '-outform', 'DER'], capture_output=True, check=True).stdout
    keyid = hashlib.sha256(der[-32:]).hexdigest()[:16]
    raw = subprocess.run(['openssl', 'pkeyutl', '-sign', '-rawin', '-inkey', args.sign, '-in', index],
                         capture_output=True, check=True).stdout
    if len(raw) != 64:
        die(f'openssl gave a {len(raw)}-byte signature, not Ed25519\'s 64')
    open(os.path.join(args.out, 'INDEX.sig'), 'w', newline='\n').write(f'ed25519 {keyid} {raw.hex()}\n')
total = sum(os.path.getsize(s) for _, s in files)
print(f'mkdosrepo: C4DOS {args.version} at {args.bits} bits, {len(files)} files, {total} bytes, serial {serial}'
      + (' (INDEX signed)' if args.sign else '') + f': {args.out}')
