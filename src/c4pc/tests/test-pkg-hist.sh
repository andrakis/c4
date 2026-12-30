#!/bin/bash
# test-pkg-hist.sh -- the sets a repository keeps, and INDEX's serial
# (docs/c4ix-packages.md, "Old sets" and "Serials"; plan-pkghistory.md H1,
# H2). make test-pkg-hist.
#
# Two sets made from this tree's packages, each signed by a key of the
# test's own: A (serial 20261201T000000Z) and B (20261202T000000Z, advent-32
# and vi-64 a version on). tools/pkgsets.py keeps both in one repository
# (repo/: B's INDEX, sets/, the pool), served by a python3 http.server here,
# which C4IX on c4pc-host and c4pc-host64w reaches through a QEMU user
# network (as test-pkg-net.sh's). At 32 bits and at 64, with this tree's pkg:
#  - the package from A (a/: A's INDEX over the same pool), then upgraded
#    from repo/ to B's: the layout is a repository as pkg has always read;
#  - replay/ serves B's INDEX, then A's (as a replay would): B's taken, A's
#    refused ("older than one seen before"), and so stays refused; then an
#    INDEX with no serial (as the signed sets before 2026-12-24 are): refused;
#  - noserial/, with no serial kept for it: an INDEX with no serial taken;
#  - /usr/lib/pkg/serials keeps the highest of each repository;
#  - info shows no serial line.
# And at 32 bits, each older pkg PKG_OLD_BASES has (their base packages'
# /bin/pkg: the sets kept in ~/c4pkgs) reads the new INDEX: update counts
# what this pkg counts, list -a names the first package, and install from
# a/ then upgrade from repo/ bring B's advent-32. Its info shows the serial
# line above the first package's (a note: the one thing an older pkg shows).
set -u
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
HERE=$(dirname "$0")
TOOLS=$HERE/../../../tools
W=.c4pc/pkghist
N32=advent-32 N64=vi-64
SA=20261201T000000Z SB=20261202T000000Z
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for t in mke2fs debugfs qemu-system-x86_64 python3 openssl; do
  command -v $t > /dev/null || { echo "test-pkg-hist: skipped, no $t"; exit 0; }
done
[ -f $REPO/INDEX ] || { echo "test-pkg-hist: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
[ -f .c4pc/disk64/c4ix-pkg.c4r ] || { echo "test-pkg-hist: no .c4pc/disk64/c4ix-pkg.c4r (make .c4pc/disk64.tar)"; exit 1; }
rm -rf $W && mkdir -p $W/www $W/a $W/b
openssl genpkey -algorithm ed25519 -out $W/test.pem 2> /dev/null
keyline () { local pub; pub=$(openssl pkey -in $1 -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  echo "ed25519 $(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub) $pub"; }
sign () { local kid; kid=$(keyline $W/test.pem | cut -d' ' -f2); rm -f $1/INDEX.sig
  echo "ed25519 $kid $(openssl pkeyutl -sign -rawin -inkey $W/test.pem -in $1/INDEX | od -An -tx1 | tr -d ' \n')" > $1/INDEX.sig; }
keyline $W/test.pem > $W/www/test.pub
# set A: this tree's packages, its serial SA
cp -al $REPO/ix32 $REPO/ix64 $REPO/all $W/a/
{ echo "serial: $SA"; grep -v '^serial: ' $REPO/INDEX; } > $W/a/INDEX
sign $W/a
# set B: A with advent-32 and vi-64 a version on (pkgcheck.py bump), its serial SB
v32=$(python3 -I $HERE/pkgcheck.py bump $W/a $W/bump $N32 /usr/share/doc/pkghist.txt "set B") &&
v64=$(python3 -I $HERE/pkgcheck.py bump $W/a $W/bump $N64 /usr/share/doc/pkghist.txt "set B") ||
  { echo "test-pkg-hist: pkgcheck bump failed"; exit 1; }
cp -al $W/a/ix32 $W/a/ix64 $W/a/all $W/b/
cp $W/bump/ix32/* $W/b/ix32/ && cp $W/bump/ix64/* $W/b/ix64/
python3 -I - $W/a/INDEX $W/bump/INDEX $SB > $W/b/INDEX << 'EOF'
import sys
a, bump, sb = open(sys.argv[1]).read(), open(sys.argv[2]).read(), sys.argv[3]
new = {s.split('\n', 1)[0]: s.strip('\n') + '\n' for s in bump.split('\n\n') if s.strip()}
out = []
for s in a.split('\n', 1)[1].split('\n\n'):
    out.append(new.get(s.split('\n', 1)[0], s.strip('\n') + '\n'))
sys.stdout.write(f'serial: {sb}\n' + '\n'.join(out))
EOF
sign $W/b
# the repository: both sets (B the newest); a/, A's INDEX over the same pool;
# noserial/, A's INDEX without its serial; replay/ (serve.py), B's or A's
python3 -I $TOOLS/pkgsets.py add $W/www/repo $W/a --commit aaaaaaaa --link > /dev/null &&
python3 -I $TOOLS/pkgsets.py add $W/www/repo $W/b --commit bbbbbbbb --link > /dev/null ||
  { echo "test-pkg-hist: pkgsets add failed"; exit 1; }
python3 -I $TOOLS/pkgsets.py check $W/www/repo --key $W/www/test.pub || bad "pkgsets check of the repository"
for d in a noserial; do
  mkdir -p $W/www/$d && cp -al $W/www/repo/ix32 $W/www/repo/ix64 $W/www/repo/all $W/www/$d/
done
cp $W/www/repo/sets/$SA-aaaaaaaa/INDEX $W/www/repo/sets/$SA-aaaaaaaa/INDEX.sig $W/www/a/
grep -v '^serial: ' $W/a/INDEX > $W/www/noserial/INDEX && sign $W/www/noserial
first=$(sed -n '2s/^name: //p' $W/www/repo/INDEX)
total=$(grep -c '^name: ' $W/www/repo/INDEX)
cp .c4pc/bin/c4ix-pkg.c4r $W/www/pkg32.c4r
cp .c4pc/disk64/c4ix-pkg.c4r $W/www/pkg64.c4r
# the older pkgs: /bin/pkg from each older base-32 at hand
nold=0
for b in ${PKG_OLD_BASES:-}; do
  [ -f "$b" ] || continue
  nold=$((nold + 1))
  tar -xzOf "$b" bin/pkg > $W/www/old$nold.c4r 2> /dev/null && [ -s $W/www/old$nold.c4r ] || { bad "no bin/pkg in $b"; continue; }
  echo "$(basename $b)" > $W/old$nold.name
done
cat > $W/serve.py << 'EOF'
# the test's web server: www/ as it is, and replay/: repo/'s INDEX, or a/'s
# after a GET of /flip-a, noserial/'s after /flip-n (/flip-b: repo/'s again)
import http.server, os, sys
state = {'replay': 'repo'}
flips = {'/flip-a': 'a', '/flip-b': 'repo', '/flip-n': 'noserial'}
class H(http.server.SimpleHTTPRequestHandler):
    def translate_path(self, path):
        p = path.split('?', 1)[0]
        if p in flips:
            state['replay'] = flips[p]
            p = '/test.pub'
        elif p.startswith('/replay/'):
            p = '/' + state['replay'] + p[len('/replay'):]
        return super().translate_path(p)
http.server.test(HandlerClass=lambda *a, **k: H(*a, directory=sys.argv[2], **k), port=int(sys.argv[1]), bind='127.0.0.1')
EOF
read http udp < <(python3 -I -c 'import socket
s = [socket.socket(socket.AF_INET, t) for t in (socket.SOCK_STREAM, socket.SOCK_DGRAM)]
for x in s: x.bind(("127.0.0.1", 0))
print(s[0].getsockname()[1], s[1].getsockname()[1])')
python3 -I $W/serve.py $http $W/www > $W/http.log 2>&1 &
web=$!
qemu-system-x86_64 -M none -nodefaults -display none \
  -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=off \
  -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
  -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu.log 2>&1 &
qemu=$!
trap 'kill $web $qemu 2> /dev/null' EXIT
U=http://10.4.0.254:$http
T=/mnt/t
for w in 32 64; do
  echo "  ---   $w bits"
  if [ $w = 32 ]; then host=./c4pc-host disk=$IMAGES/disk kern=$IMAGES/c4ix32.c4r n=$N32 v=$v32
  else host=./c4pc-host64w disk=.c4pc/disk64 kern=.c4pc/disk64/c4ix.c4r n=$N64 v=$v64; fi
  mke2fs -q -t ext2 -b 1024 $W/t$w.img 64M
  {
    printf '%s\n' "mount hd0 $T" "busybox wget -q -O /bin/pkg $U/pkg$w.c4r" \
      'mkdir /etc/pkg' 'mkdir /etc/pkg/keys' "busybox wget -q -O /etc/pkg/keys/test.pub $U/test.pub" \
      "busybox wget -q -O /dev/null $U/flip-b" \
      "pkg -R $T --repo $U/a install $n" "pkg -R $T --repo $U/repo upgrade" "pkg -R $T list" \
      'echo ==serials1' "cat $T/usr/lib/pkg/serials" 'echo ==end' \
      "pkg -R $T --repo $U/replay update" "busybox wget -q -O /dev/null $U/flip-a" \
      "pkg -R $T --repo $U/replay update" "pkg -R $T --repo $U/replay upgrade" \
      "busybox wget -q -O /dev/null $U/flip-n" "pkg -R $T --repo $U/replay update" \
      "pkg -R $T --repo $U/noserial update" \
      'echo ==serials2' "cat $T/usr/lib/pkg/serials" 'echo ==end' \
      'echo ==info' "pkg -R $T --repo $U/repo info $first" 'echo ==end' 'echo ==newend'
    if [ $w = 32 ]; then
      k=1
      while [ $k -le $nold ]; do
        printf '%s\n' "busybox wget -q -O /bin/pkgo$k $U/old$k.c4r" "chmod 755 /bin/pkgo$k" "mkdir $T/o$k" \
          "echo ==old$k" "pkgo$k -R $T/o$k --repo $U/repo update" "pkgo$k -R $T/o$k --repo $U/repo list -a" \
          "echo ==oldinfo$k" "pkgo$k -R $T/o$k --repo $U/repo info $first" "echo ==oldinst$k" \
          "pkgo$k -R $T/o$k --repo $U/a install $N32" "pkgo$k -R $T/o$k --repo $U/repo upgrade" "pkgo$k -R $T/o$k list" \
          "echo ==oldend$k"
        k=$((k + 1))
      done
    fi
    printf '%s\n' 'cd /' "umount $T" 'exit'
  } > $W/in$w.txt
  timeout -k 30 1800 $host --mmu -m 192 --net udp:$udp:$((udp + 1)) --net-id 1 -d $disk --disk $W/t$w.img $kern \
    < $W/in$w.txt 2>&1 | tr -d '\r' > $W/out$w.txt
  o=$W/out$w.txt
  # the lines between ==$1 and ==$2, without the shell's prompts (which the
  # console puts before a command's first line) or empty lines
  sec () { sed 's/^[a-z0-9_-]*@[a-z0-9_-]*:[^ ]*[$#] \{0,1\}//' $o |
    awk -v s="==$1" -v e="==$2" '$0 == s {on = 1; next} $0 == e {on = 0} on && NF'; }
  # this pkg's part, before the older pkgs'
  awk '$0 == "==newend" {exit} {print}' $o > $o.new
  ins=$(grep -E "^pkg: installing $n " $o.new | awk '{print $4}')
  [ "$(echo "$ins" | wc -l)" = 2 ] && [ "$(echo "$ins" | head -1)" != "$v" ] && ok "$n from set A ($(echo "$ins" | head -1))" ||
    bad "$n from a/: $(echo $ins)"
  [ "$(echo "$ins" | tail -1)" = "$v" ] && grep -qE "^i $n:ix$w $v " $o.new && ok "upgrade from the layout: set B's $n $v" ||
    bad "upgrade from repo/ to $n $v"
  s1=$(sec serials1 end)
  echo "$s1" | grep -qx "$SA $U/a" && echo "$s1" | grep -qx "$SB $U/repo" &&
    ok "/usr/lib/pkg/serials: a/'s $SA, repo/'s $SB" || bad "serials after the upgrade: $(echo $s1)"
  grep -qE "^pkg: $total packages in 1 repositories$" $o.new && ok "replay/: B's INDEX taken ($total packages)" || bad "replay/ update"
  [ "$(grep -c "^pkg: $U/replay: its INDEX is older than one seen before ($SA < $SB): a replay, or a mirror behind$" $o.new)" = 2 ] &&
    ok "replay/: A's INDEX after B's refused, by update and by upgrade" || bad "the replay: $(grep "replay:" $o.new | head -3)"
  grep -qx "pkg: $U/replay: its INDEX has no serial, but one from $SB was seen before: a replay, or a mirror behind" $o.new &&
    ok "replay/: an INDEX with no serial (signed, as the sets before serials are) after B's: refused" ||
    bad "the replay with no serial: $(grep "replay:" $o.new | tail -2)"
  s2=$(sec serials2 end)
  echo "$s2" | grep -qx "$SB $U/replay" && ! echo "$s2" | grep -q "noserial" && [ $(echo "$s2" | wc -l) = 3 ] &&
    ok "serials: replay/ stays at $SB, an INDEX with no serial keeps none" || bad "serials at the end: $(echo $s2)"
  [ "$(grep -c "^pkg: $total packages in 1 repositories$" $o.new)" = 2 ] && ok "noserial/, with no serial kept for it: an INDEX with no serial taken" ||
    bad "noserial/ update"
  inf=$(sec info end)
  echo "$inf" | head -1 | grep -qx "name: $first" && ! echo "$inf" | grep -q '^serial:' &&
    ok "info $first: its stanza, no serial line" || bad "info $first: $(echo "$inf" | head -2)"
  python3 -I $HERE/pkgcheck.py has $W/t$w.img $(ls $W/b/ix$w/${n}_${v}_ix$w.pkg) || fail=1
  if [ $w = 32 ]; then
    k=1
    while [ $k -le $nold ]; do
      nm=$(cat $W/old$k.name 2> /dev/null)
      od=$(sec old$k oldinfo$k)
      echo "$od" | grep -qE "^pkg: $total packages in 1 repositories$" && echo "$od" | grep -qE "^  $first:[a-z0-9]+ " &&
        ok "$nm's pkg: update counts $total, list -a names $first" || bad "$nm's pkg on the new INDEX: $(echo "$od" | head -3)"
      oi=$(sec oldinfo$k oldinst$k)
      echo "$oi" | grep -q '^serial:' && echo "  note  $nm's pkg: info $first shows the serial line above its stanza" ||
        { echo "$oi" | grep -qx "name: $first" && ok "$nm's pkg: info $first shows no serial line" || bad "$nm's info $first"; }
      oo=$(sec oldinst$k oldend$k)
      echo "$oo" | grep -qE "^i $N32:ix32 $v32 " && ok "$nm's pkg: $N32 from a/, upgraded from repo/ to $v32" ||
        bad "$nm's pkg: install and upgrade: $(echo "$oo" | grep -i -E 'pkg:|^i ' | head -4)"
      k=$((k + 1))
    done
    [ $nold -gt 0 ] || echo "  note  no older pkg at hand (PKG_OLD_BASES): their part not run"
  fi
  PATH=$PATH:/sbin e2fsck -fn $W/t$w.img > $W/fsck$w.txt 2>&1 && ok "e2fsck: the target is clean" || bad "e2fsck: $(tail -3 $W/fsck$w.txt)"
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg-hist: OK" || { echo "test-pkg-hist: FAILED (logs in $W)"; exit 1; }
