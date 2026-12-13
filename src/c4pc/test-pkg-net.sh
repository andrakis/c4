#!/bin/bash
# test-pkg-net.sh -- pkg's repositories over HTTP (docs/c4ix-packages.md):
# the packages served by python3's http.server on this host, which C4IX on
# c4pc-host reaches through a QEMU user network (as test-ssh.sh's machines
# do) at 10.4.0.254. make test-pkg-net.
#
# C4IX fetches this tree's pkg with Busybox's wget, then: pkg update (its
# INDEX fetched), games-text over HTTP into a blank target (-R, -P), a
# newer advent-32 from a second repository with pkg upgrade (its new file
# there, the records the new version's), nothing left in /var/cache/pkg,
# and a repository that is not there (404) said so. The target is read
# back with debugfs and e2fsck, as test-pkg.sh does.
set -u
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
HERE=$(dirname "$0")
W=.c4pc/pkgnet
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for t in mke2fs debugfs qemu-system-x86_64 python3; do
  command -v $t > /dev/null || { echo "test-pkg-net: skipped, no $t"; exit 0; }
done
[ -f $REPO/INDEX ] || { echo "test-pkg-net: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
rm -rf $W && mkdir -p $W/www/repo
cp -al $REPO/INDEX $REPO/ix32 $REPO/ix64 $REPO/all $W/www/repo/
python3 -I $HERE/pkgcheck.py extra $REPO $W/extra > /dev/null || { echo "test-pkg-net: pkgcheck extra failed"; exit 1; }
mv $W/extra/newer $W/www/newer
cp .c4pc/bin/c4ix-pkg.c4r $W/www/pkg32.c4r
# three free ports: the web server's, and the cable's two ends
read http udp < <(python3 -I -c 'import socket
s = [socket.socket(socket.AF_INET, t) for t in (socket.SOCK_STREAM, socket.SOCK_DGRAM)]
for x in s: x.bind(("127.0.0.1", 0))
print(s[0].getsockname()[1], s[1].getsockname()[1])')
python3 -I -m http.server $http --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
web=$!
qemu-system-x86_64 -M none -nodefaults -display none \
  -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=off \
  -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
  -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu.log 2>&1 &
qemu=$!
trap 'kill $web $qemu 2> /dev/null' EXIT
mke2fs -q -t ext2 -b 1024 $W/t.img 64M
U=http://10.4.0.254:$http
printf '%s\n' 'mount hd0 /mnt/t' "busybox wget -q -O /bin/pkg $U/pkg32.c4r" \
  "pkg -R /mnt/t --repo $U/repo update" \
  "pkg -R /mnt/t --repo $U/repo -P install games-text" \
  "pkg -R /mnt/t --repo $U/newer upgrade" 'pkg -R /mnt/t list' \
  'ls /mnt/t/var/cache/pkg' 'echo ==cache' \
  "pkg -R /mnt/t --repo $U/nothere update" \
  'cd /' 'umount /mnt/t' 'exit' > $W/in.txt
timeout -k 30 1800 ./c4pc-host --mmu -m 128 --net udp:$udp:$((udp + 1)) --net-id 1 -d $IMAGES/disk --disk $W/t.img $IMAGES/c4ix32.c4r \
  < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
tr -d '\r' < $o > $o.t && mv $o.t $o
grep -qE "^pkg: [0-9]+ packages in 1 repositories$" $o && ok "update: the INDEX over HTTP" || bad "update"
grep -qx "@done games-text" $o && grep -qE "^@progress [0-9]+ [0-9]+ /usr/games/bsdgames/" $o && ok "games-text over HTTP, with -P" || bad "install over HTTP"
grep -qE "^pkg: installing advent-32 0-c4\.[0-9]+ " $o && grep -qE "^i advent-32:ix32 0-c4\.[0-9]+" $o && ok "upgrade: advent-32's newer version" || bad "upgrade"
awk '/^==cache/{exit} {print}' $o | tail -3 | grep -q "\.pkg" && bad "/var/cache/pkg keeps a package" || ok "/var/cache/pkg: nothing kept"
grep -q "nothere/INDEX: the server says 404" $o && ok "a repository that is not there: 404 said" || bad "the missing repository"
grep -q "GET /repo/INDEX" $W/http.log && grep -q "GET /repo/ix32/bsdgames-32_" $W/http.log && ok "the server saw the INDEX and the packages asked for" || bad "the server's log"
echo
python3 -I $HERE/pkgcheck.py has $W/t.img $(ls $REPO/ix32/bsdgames-32_*.pkg) || fail=1
python3 -I $HERE/pkgcheck.py has $W/t.img $(ls $W/www/newer/ix32/advent-32_*.pkg) || fail=1
PATH=$PATH:/sbin e2fsck -fn $W/t.img > $W/fsck.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsck.txt)"
[ $fail = 0 ] && echo "test-pkg-net: OK" || { echo "test-pkg-net: FAILED (logs in $W)"; exit 1; }
