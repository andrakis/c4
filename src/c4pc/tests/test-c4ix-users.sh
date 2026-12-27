#!/bin/bash
# test-c4ix-users.sh -- users and their tools (plan-users.md U4): the
# sessions of test-c4ix-users.py, at 32 bits (this tree's images), at 64
# (.c4pc/disk64), and without the MMU, at once. Run by test-c4pc.sh, or
# alone (make test-c4ix-users).
set -u
IMAGES=${USERS_IMAGES:-src/c4bb/images}
W=.c4pc/users
rm -rf $W && mkdir -p $W
echo "  ---   users: adduser, su, passwd, login"
if [ ! -f $IMAGES/disk/c4ix-busybox-suid.c4r ]; then echo "  skip  users (no c4ix-busybox-suid.c4r in $IMAGES/disk)"; exit 0; fi
runs="32 nommu"
if [ -x ./c4pc-host64w ] && [ -f .c4pc/disk64/c4ix-busybox-suid.c4r ]; then runs="32 64 nommu"; else echo "  skip  64-bit (no c4pc-host64w or .c4pc/disk64)"; fi
for r in $runs; do
  USERS_IMAGES=$IMAGES timeout 900 python3 -I src/c4pc/tests/test-c4ix-users.py $r > $W/$r.res 2>&1 < /dev/null &
  USERS_IMAGES=$IMAGES timeout 900 python3 -I src/c4pc/tests/test-c4ix-login.py $r > $W/$r.login.res 2>&1 < /dev/null &
done
wait
fail=0
# a setuid file through a package: pkg sets its mode on the disk it fills
if command -v mke2fs > /dev/null && command -v debugfs > /dev/null; then
  python3 -I - $W/r <<'PY'
import gzip, hashlib, io, os, sys, tarfile
d = sys.argv[1]
os.makedirs(d + '/r')
files = {'/bin/suidone': (b'C4R\0' + b'x' * 60, 0o4755), '/bin/plain': (b'C4R\0' + b'y' * 60, 0o755)}
meta = {'+PKG': 'name: suidtest\nversion: 1\narch: all\nsize: 128\npublish: yes\n',
        '+FILES': ''.join(f'{p} {len(b)} {hashlib.sha256(b).hexdigest()}\n' for p, (b, m) in sorted(files.items())),
        '+LINKS': '/bin/asit /bin/suidone\n', '+APPS': ''}
raw = io.BytesIO()
with tarfile.open(fileobj=raw, mode='w', format=tarfile.USTAR_FORMAT) as t:
    def add(n, b, m):
        i = tarfile.TarInfo(n); i.size, i.mode = len(b), m
        t.addfile(i, io.BytesIO(b))
    for n, s in meta.items(): add(n, s.encode(), 0o644)
    for p, (b, m) in sorted(files.items()): add(p.lstrip('/'), b, m)
open(d + '/r/suidtest_1_all.pkg', 'wb').write(gzip.compress(raw.getvalue(), mtime=0))
os.makedirs(d + '/t')
PY
  mke2fs -q -t ext2 -b 1024 -d $W/r $W/pkg.img 4M
  printf '%s\n' 'wait 4' 'mount hd0 /mnt/a' 'pkg -R /mnt/a/t install /mnt/a/r/suidtest_1_all.pkg' 'ls -l /mnt/a/t/bin' 'umount /mnt/a' 'exit' > $W/pkg-in.txt
  timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/pkg.img $IMAGES/c4ix32.c4r < $W/pkg-in.txt > $W/pkg.txt 2>&1
  m () { debugfs -R "stat /t/bin/$1" $W/pkg.img 2> /dev/null | grep -o 'Mode: *[0-9]*' | grep -o '[0-9]*$'; }
  case "$(m suidone) $(m asit) $(m plain)" in
  "04755 04755 "0[67][45][45]) echo "  ok    pkg: a package's setuid file is setuid on the disk, its link too, and no other" ;;
  *) echo "  FAIL  pkg: modes $(m suidone) $(m asit) $(m plain) ($W/pkg.txt)"; fail=1 ;;
  esac
fi
for r in $runs; do
  cat $W/$r.res
  grep -q "the machine ended cleanly" $W/$r.res && ! grep -q "FAIL\|Traceback" $W/$r.res || fail=1
  [ -f $W/$r.login.res ] && { cat $W/$r.login.res; ! grep -q "FAIL\|Traceback" $W/$r.login.res || fail=1; }
done
exit $fail
