#!/bin/bash
# test-pkg-net.sh -- pkg's repositories over HTTP and HTTPS
# (docs/c4ix-packages.md): the packages served by python3's http.server on
# this host, which C4IX on c4pc-host reaches through a QEMU user network (as
# test-ssh.sh's machines do) at 10.4.0.254. make test-pkg-net.
#
# C4IX fetches this tree's pkg with Busybox's wget, then: pkg update (its
# INDEX fetched), games-text over HTTP into a blank target (-R, -P), a
# newer advent-32 from a second repository with pkg upgrade (its new file
# there, the records the new version's), nothing left in /var/cache/pkg,
# and a repository that is not there (404) said so. The target is read
# back with debugfs and e2fsck, as test-pkg.sh does.
#
# Then the same over https (HTTPS H3, docs/c4ix-tls.md), from test-tls's
# server (tls-test-server.py) with a certificate under test-tls's
# throwaway CA (tls-test-ca.sh), which the guest trusts only where pkg is
# told to (--ca, or pkg.conf's ca): update, games-text into a second blank
# target, the upgrade; an INDEX changed after signing still refused by its
# signature; the certificate refused without the CA, and one that has
# expired, each with fetch's reason; pkg.conf's ca line, its https line
# refused and its http line still used; an http repository that sends pkg
# to https (as Lodestar does) followed there. Booted again with no date
# (--date 0): pkg says so, skips only the dates, and updates. And a user's
# plan is root's (plan-pkggui P6, the Packages window's Apply): advent-32
# installed on the machine itself, then `pkg -n -P upgrade` from the newer
# https repository, as root and as alice (her INDEX fetched into her own
# ~/.cache/pkg), say the same @need and @total lines.
set -u
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
HERE=$(dirname "$0")
W=.c4pc/pkgnet
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. $HERE/skip.sh
for t in mke2fs debugfs qemu-system-x86_64 python3 openssl ss; do
  command -v $t > /dev/null || skip_all "test-pkg-net: no $t"
done
[ -f $REPO/INDEX ] || { echo "test-pkg-net: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
. $HERE/ports.sh
rm -rf $W && mkdir -p $W/www/repo
cp -al $REPO/ix32 $REPO/ix64 $REPO/all $W/www/repo/
cp $REPO/INDEX $W/www/repo/
python3 -I $HERE/pkgcheck.py extra $REPO $W/extra > /dev/null || { echo "test-pkg-net: pkgcheck extra failed"; exit 1; }
mv $W/extra/newer $W/www/newer
# a key of the test's own signs what it serves (an HTTP repository must be
# signed: INDEX.sig), its public half in C4IX's /etc/pkg/keys; and the
# repositories pkg must refuse: unsigned, an INDEX changed after it was
# signed, and one signed by a key C4IX has not
openssl genpkey -algorithm ed25519 -out $W/test.pem 2> /dev/null
openssl genpkey -algorithm ed25519 -out $W/other.pem 2> /dev/null
keyline () { local pub; pub=$(openssl pkey -in $1 -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  echo "ed25519 $(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub) $pub"; }
sign () { local k=$1 d=$2 kid; kid=$(keyline $k | cut -d' ' -f2); rm -f $d/INDEX.sig
  echo "ed25519 $kid $(openssl pkeyutl -sign -rawin -inkey $k -in $d/INDEX | od -An -tx1 | tr -d ' \n')" > $d/INDEX.sig; }
keyline $W/test.pem > $W/www/test.pub
sign $W/test.pem $W/www/repo
sign $W/test.pem $W/www/newer
mkdir -p $W/www/unsigned $W/www/tampered $W/www/wrongkey
for d in unsigned tampered wrongkey; do cp $W/www/repo/INDEX $W/www/$d/; done
cp $W/www/repo/INDEX.sig $W/www/tampered/
sed -i 's/^summary: The text games$/summary: The text games, changed/' $W/www/tampered/INDEX
sign $W/other.pem $W/www/wrongkey
cp .c4pc/bin/c4ix-pkg.c4r $W/www/pkg32.c4r
# for https: the CA and its server certificates (tls.test, which the guest's
# /etc/hosts gives as 10.4.0.254)
bash $HERE/tls-test-ca.sh $W/ca > /dev/null || { echo "test-pkg-net: tls-test-ca.sh failed"; exit 1; }
cp $W/ca/trust.pem $W/www/test-ca.pem
printf '127.0.0.1 localhost\n10.4.0.254 tls.test\n' > $W/www/hosts
# the servers, each on a port free now and seen to be its own (ports.sh):
# http.server; https with tls.test's certificate (good) and with one that
# has expired; tls-test-server.py's plain http, for its /redirect/
pids=
serve () {     # serve NAME: the server started on a port of its own, into $NAME
  local name=$1 hp p= try
  for try in $(seq $PORT_TRIES); do
    hp=$(free_ports tcp 1) || break
    case $name in
      http) python3 -I -m http.server $hp --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 & ;;
      good) python3 -I $HERE/tls-test-server.py $hp $W/www $W/ca/rsa.crt $W/ca/rsa.key > $W/good.log 2>&1 & ;;
      expired) python3 -I $HERE/tls-test-server.py $hp $W/www $W/ca/expired.crt $W/ca/expired.key > $W/expired.log 2>&1 & ;;
      redir) python3 -I $HERE/tls-test-server.py $hp $W/www > $W/redir.log 2>&1 & ;;
    esac
    p=$!
    has_port tcp $hp $p && break
    kill $p 2> /dev/null; wait $p 2> /dev/null; p=
  done
  [ -n "$p" ] || { echo "test-pkg-net: the $name server did not start"; kill $pids 2> /dev/null; exit 1; }
  pids="$pids $p"
  printf -v $name %s $hp
}
for s in http good expired redir; do serve $s; done
udp=$(free_ports udp 2) || { echo "test-pkg-net: no UDP ports"; kill $pids; exit 1; }
qemu-system-x86_64 -M none -nodefaults -display none \
  -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=off \
  -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
  -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu.log 2>&1 &
qemu=$!
trap 'kill $pids $qemu 2> /dev/null' EXIT
mke2fs -q -t ext2 -b 1024 $W/t.img 64M
mke2fs -q -t ext2 -b 1024 $W/u.img 64M
U=http://10.4.0.254:$http
S=https://tls.test:$good
X=https://tls.test:$expired
R=http://10.4.0.254:$redir
CA=/etc/pkg/test-ca.pem
# pkg.conf for the second part: the CA, an https repository whose
# certificate has expired, then an http one
printf '%s\n' '# test-pkg-net' "ca $CA" "repo $X/repo" "repo $U/repo" > $W/www/pkg.conf
printf '%s\n' 'mount hd0 /mnt/t' "busybox wget -q -O /bin/pkg $U/pkg32.c4r" \
  'mkdir /etc/pkg' 'mkdir /etc/pkg/keys' "busybox wget -q -O /etc/pkg/keys/test.pub $U/test.pub" \
  "pkg --repo $U/unsigned update" "pkg --repo $U/tampered update" "pkg --repo $U/wrongkey update" \
  "pkg -R /mnt/t --repo $U/repo update" \
  "pkg -R /mnt/t --repo $U/repo -P install games-text" \
  "pkg -R /mnt/t --repo $U/newer upgrade" 'pkg -R /mnt/t list' \
  'ls /mnt/t/var/cache/pkg' 'echo ==cache' \
  "pkg -R /mnt/t --repo $U/nothere update" \
  'cd /' 'umount /mnt/t' \
  "busybox wget -q -O /etc/hosts $U/hosts" "busybox wget -q -O $CA $U/test-ca.pem" \
  'mkdir /mnt/u' 'mount hd1 /mnt/u' \
  'echo ==https' "pkg --ca $CA --repo $S/repo update" \
  "pkg -R /mnt/u --ca $CA --repo $S/repo -P install games-text" \
  "pkg -R /mnt/u --ca $CA --repo $S/newer upgrade" 'pkg -R /mnt/u list' \
  "pkg --ca $CA --repo $S/tampered update" \
  'adduser -D alice' "pkg --ca $CA --repo $S/repo -y install advent-32" \
  'echo ==plan' "pkg --ca $CA --repo $S/newer -n -P upgrade" \
  'echo ==userplan' "su alice -c 'pkg --ca $CA --repo $S/newer -n -P upgrade'" 'echo ==plandone' \
  'echo ==refused' "pkg --repo $S/repo update" \
  'echo ==expired' "pkg --ca $CA --repo $X/repo update" \
  'echo ==conf' "busybox wget -q -O /etc/pkg.conf $U/pkg.conf" 'pkg update' \
  'echo ==redirect' "pkg --ca $CA --repo '$R/redirect/0?to=$S/repo' update" \
  'echo ==end' 'cd /' 'umount /mnt/u' 'exit' > $W/in.txt
timeout -k 30 1800 ./c4pc-host --mmu -m 128 --net udp:$udp:$((udp + 1)) --net-id 1 -d $IMAGES/disk --disk $W/t.img --disk $W/u.img $IMAGES/c4ix32.c4r \
  < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
tr -d '\r' < $o > $o.t && mv $o.t $o
# the output's parts: before ==https (http), and from each marker to the next
part () { awk -v a="^==$1\$" -v b="^==$2\$" '$0 ~ b {exit} f {print} $0 ~ a {f = 1}' $o; }
awk '/^==https$/ {exit} {print}' $o > $W/http.txt
for p in "https refused" "refused expired" "expired conf" "conf redirect" "redirect end"; do part $p > $W/${p%% *}.txt; done
h=$W/http.txt
grep -qE "^pkg: [1-9][0-9]* packages in 1 repositories$" $h && ok "update: the INDEX over HTTP, its signature good" || bad "update"
grep -q "unsigned: has no INDEX.sig: an unsigned repository is refused" $h && ok "an unsigned HTTP repository: refused" || bad "the unsigned repository"
grep -q "tampered: INDEX's signature is wrong" $h && ok "an INDEX changed after signing: refused" || bad "the changed INDEX"
grep -q "wrongkey: is signed by a key /etc/pkg/keys has not" $h && ok "an INDEX signed by a key C4IX has not: refused" || bad "the other key"
grep -qx "@done games-text" $h && grep -qE "^@progress [0-9]+ [0-9]+ /usr/games/bsdgames/" $h && ok "games-text over HTTP, with -P" || bad "install over HTTP"
grep -qE "^pkg: installing advent-32 0-c4\.[0-9.]+ " $h && grep -qE "^i advent-32:ix32 0-c4\.[0-9.]+" $h && ok "upgrade: advent-32's newer version" || bad "upgrade"
awk '/^==cache/{exit} {print}' $h | tail -3 | grep -q "\.pkg" && bad "/var/cache/pkg keeps a package" || ok "/var/cache/pkg: nothing kept"
grep -q "nothere/INDEX: the server says 404" $h && ok "a repository that is not there: 404 said" || bad "the missing repository"
grep -q "GET /repo/INDEX" $W/http.log && grep -q "GET /repo/ix32/bsdgames-32_" $W/http.log && ok "the server saw the INDEX and the packages asked for" || bad "the server's log"
echo "  ---   https"
h=$W/https.txt
grep -qE "^pkg: [1-9][0-9]* packages in 1 repositories$" $h && ok "update: the INDEX over https, its certificate under --ca's root" || bad "update over https: $(grep -m2 '^pkg:' $h | tr '\n' '|')"
grep -qx "@done games-text" $h && grep -qE "^@progress [0-9]+ [0-9]+ /usr/games/bsdgames/" $h && ok "games-text over https, with -P" || bad "install over https"
grep -qE "^pkg: installing advent-32 0-c4\.[0-9.]+ " $h && grep -qE "^i advent-32:ix32 0-c4\.[0-9.]+" $h && ok "upgrade over https: advent-32's newer version" || bad "upgrade over https"
grep -q "tampered: INDEX's signature is wrong" $h && ok "over https too, an INDEX changed after signing: refused" || bad "the changed INDEX over https"
grep -qE "repo/INDEX: its certificate was refused: .+" $W/refused.txt && ok "without the CA: the certificate refused, and why ($(grep -m1 -o 'refused: .*' $W/refused.txt | cut -c10-80))" ||
  bad "without the CA: $(grep -m2 '^pkg:' $W/refused.txt | tr '\n' '|')"
grep -qE "repo/INDEX: its certificate was refused: .+" $W/expired.txt && ok "an expired certificate refused ($(grep -m1 -o 'refused: .*' $W/expired.txt | cut -c10-80))" ||
  bad "the expired certificate: $(grep -m2 '^pkg:' $W/expired.txt | tr '\n' '|')"
grep -qE "^pkg: [1-9][0-9]* packages in 2 repositories$" $W/conf.txt && grep -q "$X/repo/INDEX: its certificate was refused" $W/conf.txt &&
  ok "pkg.conf: its ca line read, the https line refused, the http line used" || bad "pkg.conf's lines: $(grep '^pkg:' $W/conf.txt | tr '\n' '|')"
grep -q "sends pkg to $S/repo/INDEX" $W/redirect.txt && grep -qE "^pkg: [1-9][0-9]* packages in 1 repositories$" $W/redirect.txt &&
  ok "an http repository that sends pkg to https: followed there" || bad "the redirect to https: $(grep '^pkg:' $W/redirect.txt | tr '\n' '|')"
# a user's plan: root's (the plan lines alone; a user's has no others)
plan () { awk -v a="^==$1\$" -v b="^==$2\$" '$0 ~ b {exit} f {print} $0 ~ a {f = 1}' $o | grep -E '^@(need|remove|total) ' ; }
plan plan userplan > $W/plan-root.txt; plan userplan plandone > $W/plan-user.txt
grep -q "^@need advent-32 " $W/plan-root.txt && cmp -s $W/plan-root.txt $W/plan-user.txt &&
  ok "a user's pkg -n -P upgrade over https: root's plan ($(grep -c . $W/plan-root.txt) lines)" ||
  bad "a user's upgrade plan: root's $(tr '\n' '|' < $W/plan-root.txt) hers $(tr '\n' '|' < $W/plan-user.txt)"
grep -q "GET /repo/ix32/bsdgames-32_" $W/good.log && grep -q "GET /redirect/0" $W/redir.log && ok "the https server saw the packages asked for" || bad "the https server's log"
# with no date: pkg says so, and checks the rest of the certificate
printf '%s\n' "busybox wget -q -O /bin/pkg $U/pkg32.c4r" 'mkdir /etc/pkg' 'mkdir /etc/pkg/keys' \
  "busybox wget -q -O /etc/pkg/keys/test.pub $U/test.pub" "busybox wget -q -O /etc/hosts $U/hosts" "busybox wget -q -O $CA $U/test-ca.pem" \
  "pkg --ca $CA --repo $S/repo update" 'exit' > $W/in2.txt
timeout -k 30 900 ./c4pc-host --mmu -m 128 --date 0 --net udp:$udp:$((udp + 1)) --net-id 1 -d $IMAGES/disk $IMAGES/c4ix32.c4r \
  < $W/in2.txt > $W/out2.txt 2>&1
tr -d '\r' < $W/out2.txt > $W/nodate.txt
grep -q "^pkg: this machine has no date" $W/nodate.txt && grep -qE "^pkg: [1-9][0-9]* packages in 1 repositories$" $W/nodate.txt &&
  ok "no date: said, and the INDEX over https all the same" || bad "no date: $(grep '^pkg:' $W/nodate.txt | tr '\n' '|')"
echo
python3 -I $HERE/pkgcheck.py has $W/t.img $(ls $REPO/ix32/bsdgames-32_*.pkg) || fail=1
python3 -I $HERE/pkgcheck.py has $W/t.img $(ls $W/www/newer/ix32/advent-32_*.pkg) || fail=1
python3 -I $HERE/pkgcheck.py has $W/u.img $(ls $REPO/ix32/bsdgames-32_*.pkg) || fail=1
python3 -I $HERE/pkgcheck.py has $W/u.img $(ls $W/www/newer/ix32/advent-32_*.pkg) || fail=1
for d in t u; do
  PATH=$PATH:/sbin e2fsck -fn $W/$d.img > $W/fsck-$d.txt 2>&1 && ok "e2fsck: target $d is clean" || bad "e2fsck $d: $(tail -3 $W/fsck-$d.txt)"
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg-net: OK" || { echo "test-pkg-net: FAILED (logs in $W)"; exit 1; }
