#!/bin/bash
# test-pkg-user.sh -- pkg for everyone (plan-pkggui P1; docs/c4ix-packages.md,
# "Looking without root"): what a user who is not root may ask, the INDEX's
# kept copies, pkg show, -n plans, and the lock. make test-pkg-user.
#
# Two sets made from this tree's packages, each signed by a key of the
# test's own (as test-pkg-hist.sh's): A (serial 20261201T000000Z) and B
# (20261202T000000Z, advent-32 and vi-64 a version on), served by a python3
# http.server here at r/ -- A's, B's, or nothing (a 404: the repository gone),
# as the test flips it -- which C4IX on c4pc-host and c4pc-host64w reaches
# through a QEMU user network. /etc/pkg.conf names r/ alone. At 32 bits and
# at 64, with this tree's pkg:
#  - root's pkg update keeps A's INDEX in /var/lib/pkg/index, with
#    INDEX.0.url naming r/; root installs advent-32 (vi-64) from it;
#  - alice: pkg -P show takes root's kept copy, under a day old, without
#    asking r/ (B served, A shown); pkg update fetches B into ~/.cache/pkg,
#    root's copy untouched; with r/ gone, -C shows B; -n -P upgrade plans
#    B's version, -n -P remove says @remove and removes nothing; install and
#    -C update refused;
#  - root, r/ gone: show says its copy is old, with the server's answer, and
#    list -a takes it with a line saying so; upgrade (which changes things)
#    takes no kept copy;
#  - after root has taken B, A served again: alice's pkg update refused, as
#    root's would be (older than one seen before);
#  - the lock: a live pkg's (pid 1's) refuses a remove, a dead one's is taken
#    over, and none is left after;
#  - at 32 bits: remove -n of frotz-32 refused while zork needs it, both
#    planned together, then removed together;
#  - pkg files of zork, not installed (plan-pkggui P2): its file list from
#    r/ (@files ... list, each @file with its size), kept in ~/.cache/pkg;
#    -l with sizes and links' targets; a list that is not the INDEX's
#    refused (t/: zork's list changed); a directory's package read where it
#    lies; a set from before the lists (o/) says its files come with it.
set -u
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
HERE=$(dirname "$0")
W=.c4pc/pkguser
N32=advent-32 N64=vi-64
SA=20261201T000000Z SB=20261202T000000Z
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for t in qemu-system-x86_64 python3 openssl; do
  command -v $t > /dev/null || { echo "test-pkg-user: skipped, no $t"; exit 0; }
done
[ -f $REPO/INDEX ] || { echo "test-pkg-user: no $REPO/INDEX (make c4ix-pkgs)"; exit 1; }
[ -f .c4pc/disk64/c4ix-pkg.c4r ] || { echo "test-pkg-user: no .c4pc/disk64/c4ix-pkg.c4r (make .c4pc/disk64.tar)"; exit 1; }
rm -rf $W && mkdir -p $W/www/a $W/www/b
openssl genpkey -algorithm ed25519 -out $W/test.pem 2> /dev/null
keyline () { local pub; pub=$(openssl pkey -in $1 -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  echo "ed25519 $(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub) $pub"; }
sign () { local kid; kid=$(keyline $W/test.pem | cut -d' ' -f2); rm -f $1/INDEX.sig
  echo "ed25519 $kid $(openssl pkeyutl -sign -rawin -inkey $W/test.pem -in $1/INDEX | od -An -tx1 | tr -d ' \n')" > $1/INDEX.sig; }
keyline $W/test.pem > $W/www/test.pub
A=$W/www/a B=$W/www/b
# set A: this tree's packages, its serial SA
cp -al $REPO/ix32 $REPO/ix64 $REPO/all $A/
{ echo "serial: $SA"; grep -v '^serial: ' $REPO/INDEX; } > $A/INDEX
sign $A
# set B: A with advent-32 and vi-64 a version on (pkgcheck.py bump), its serial SB
v32=$(python3 -I $HERE/pkgcheck.py bump $A $W/bump $N32 /usr/share/doc/pkguser.txt "set B") &&
v64=$(python3 -I $HERE/pkgcheck.py bump $A $W/bump $N64 /usr/share/doc/pkguser.txt "set B") ||
  { echo "test-pkg-user: pkgcheck bump failed"; exit 1; }
cp -al $A/ix32 $A/ix64 $A/all $B/
cp $W/bump/ix32/* $B/ix32/ && cp $W/bump/ix64/* $B/ix64/
python3 -I - $A/INDEX $W/bump/INDEX $SB > $B/INDEX << 'EOF'
import sys
a, bump, sb = open(sys.argv[1]).read(), open(sys.argv[2]).read(), sys.argv[3]
new = {s.split('\n', 1)[0]: s.strip('\n') + '\n' for s in bump.split('\n\n') if s.strip()}
out = []
for s in a.split('\n', 1)[1].split('\n\n'):
    out.append(new.get(s.split('\n', 1)[0], s.strip('\n') + '\n'))
sys.stdout.write(f'serial: {sb}\n' + '\n'.join(out))
EOF
sign $B
total=$(grep -c '^name: ' $B/INDEX)
# t/: A, zork's file list changed (its INDEX's files-sha256: no longer it);
# o/: A as a set from before the lists (no files-kb:, files-sha256:)
zp=$(awk '$0 == "name: zork" {on = 1} on && /^file: / {print $2; exit}' $A/INDEX)
zf=${zp%.pkg}.files zv=$(awk '$0 == "name: zork" {on = 1} on && /^version: / {print $2; exit}' $A/INDEX)
[ -n "$zp" ] && [ -f $A/$zf ] || { echo "test-pkg-user: no zork, or no file list beside it ($A/$zf)"; exit 1; }
mkdir -p $W/www/t $W/www/o
cp -al $A/ix32 $A/ix64 $A/all $A/INDEX $A/INDEX.sig $W/www/t/
rm $W/www/t/$zf && { cat $A/$zf; echo "/usr/games/frotz/planted 1 0"; } > $W/www/t/$zf
cp -al $A/ix32 $A/ix64 $A/all $W/www/o/
grep -v '^files-kb: \|^files-sha256: ' $A/INDEX > $W/www/o/INDEX && sign $W/www/o
cp .c4pc/bin/c4ix-pkg.c4r $W/www/pkg32.c4r
cp .c4pc/disk64/c4ix-pkg.c4r $W/www/pkg64.c4r
cat > $W/serve.py << 'EOF'
# the test's web server: www/ as it is, and r/: a/, b/, t/, or nothing
# (404), after a GET of /flip-a, /flip-b, /flip-t or /flip-gone
import http.server, sys
state = {'r': 'a'}
flips = {'/flip-a': 'a', '/flip-b': 'b', '/flip-t': 't', '/flip-gone': 'gone'}
class H(http.server.SimpleHTTPRequestHandler):
    def translate_path(self, path):
        p = path.split('?', 1)[0]
        if p in flips:
            state['r'] = flips[p]
            p = '/test.pub'
        elif p.startswith('/r/'):
            p = '/' + state['r'] + p[len('/r'):]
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
R=$U/r
flip () { echo "busybox wget -q -O /dev/null $U/flip-$1"; }
for w in 32 64; do
  echo "  ---   $w bits"
  if [ $w = 32 ]; then host=./c4pc-host disk=$IMAGES/disk kern=$IMAGES/c4ix32.c4r n=$N32 v=$v32
  else host=./c4pc-host64w disk=.c4pc/disk64 kern=.c4pc/disk64/c4ix.c4r n=$N64 v=$v64; fi
  va=$(awk -v n="$n" '$0 == "name: " n {on = 1} on && /^version: / {print $2; exit}' $A/INDEX)
  {
    printf '%s\n' "busybox wget -q -O /bin/pkg $U/pkg$w.c4r" \
      'mkdir /etc/pkg' 'mkdir /etc/pkg/keys' "busybox wget -q -O /etc/pkg/keys/test.pub $U/test.pub" \
      "echo repo $R > /etc/pkg.conf" "$(flip a)" 'adduser -D alice' \
      'pkg update' 'echo ==k1' 'cat /var/lib/pkg/index/INDEX.0.url' 'head -1 /var/lib/pkg/index/INDEX.0' 'echo ==end' \
      "pkg install $n" 'echo ==k2' 'busybox ls -1 /usr/lib/pkg' 'pkg list' 'echo ==end' \
      'su alice' 'echo ==whoami' 'whoami' 'echo ==end' \
      'echo ==u1' "pkg -P show $n" 'echo ==end' \
      "$(flip b)" 'echo ==u2' "pkg -P show $n" 'echo ==end' \
      'echo ==u3' 'pkg update' "pkg -P show $n" 'busybox ls -1a ~/.cache/pkg' 'head -1 /var/lib/pkg/index/INDEX.0' 'echo ==end' \
      "$(flip gone)" 'echo ==u4' "pkg -C -P show $n" 'echo ==end' \
      'echo ==u5' 'pkg -n -P upgrade' 'echo ==end' \
      'echo ==u6' "pkg -n -P remove $n" 'pkg list' 'echo ==end' \
      'echo ==u7' "pkg install $n" 'pkg -C update' 'echo ==end' \
      "$(flip a)" 'echo ==f1' 'pkg -P files zork' 'busybox ls -1 ~/.cache/pkg' 'echo ==end' \
      'echo ==f2' 'pkg files -l zork' 'echo ==end' \
      "$(flip t)" "rm ~/.cache/pkg/$(basename $zf)" 'echo ==f3' 'pkg files zork' 'echo ==end' \
      'mkdir /tmp/d' 'mkdir /tmp/d/all' "busybox wget -q -O /tmp/d/INDEX $U/a/INDEX" "busybox wget -q -O /tmp/d/$zp $U/a/$zp" \
      'echo ==f4' 'pkg --repo /tmp/d -P files zork' 'echo ==end' \
      'echo ==f5' "pkg --repo $U/o files zork" 'echo ==end' \
      "$(flip gone)" 'exit' \
      'echo ==r1' "pkg -P show $n" 'echo ==end' \
      'echo ==r2' 'pkg list -a' 'echo ==end' \
      'echo ==r3' 'pkg upgrade' 'echo ==end' \
      "$(flip b)" 'pkg update' "$(flip a)" \
      'su alice' 'echo ==u8' 'pkg update' 'echo ==end' 'exit' \
      'echo ==r4' "pkg -n remove $n" 'pkg list' 'echo ==end' \
      'mkdir /usr/lib/pkg/lock' 'echo 1 > /usr/lib/pkg/lock/pid' \
      'echo ==l1' "pkg remove $n" 'echo ==end' \
      'echo 99999 > /usr/lib/pkg/lock/pid' \
      'echo ==l2' "pkg remove $n" 'busybox ls -1 /usr/lib/pkg' 'pkg list' 'echo ==end'
    if [ $w = 32 ]; then
      # B's: root has taken B by now, and A would be refused as a replay;
      # frotz-32 named: the boot disk provides frotz, so zork alone would not bring it
      printf '%s\n' "$(flip b)" 'pkg install frotz-32 zork' \
        'echo ==g1' 'pkg -n -P remove frotz-32' 'echo ==end' \
        'echo ==g2' 'pkg -n -P remove frotz-32 zork' 'echo ==end' \
        'echo ==g3' 'pkg remove frotz-32 zork' 'pkg list' 'echo ==end'
    fi
    printf '%s\n' 'echo ==fin' 'exit'
  } > $W/in$w.txt
  timeout -k 30 1500 $host --mmu -m 192 --net udp:$udp:$((udp + 1)) --net-id 1 -d $disk $kern \
    < $W/in$w.txt 2>&1 | tr -d '\r' > $W/out$w.txt
  o=$W/out$w.txt
  # the lines between ==$1 and ==$2, without the shell's prompts (which the
  # console puts before a command's first line) or empty lines
  sec () { sed 's/^[a-z0-9_-]*@[a-z0-9_-]*:[^ ]*[$#] \{0,1\}//' $o |
    awk -v s="==$1" -v e="==$2" '$0 == s {on = 1; next} $0 == e {on = 0} on && NF'; }
  # a stanza's KEY in section S's pkg show
  key () { sec $1 end | awk -v k="$2: " 'index($0, k) == 1 {print substr($0, length(k) + 1); exit}'; }
  grep -qx "==fin" $o || bad "the session did not reach its end (C4IX's output: $o)"
  k1=$(sec k1 end)
  echo "$k1" | grep -qx "$R" && echo "$k1" | grep -qx "serial: $SA" && ok "root's update: A's INDEX kept, INDEX.0.url names r/" ||
    bad "root's kept copy: $(echo $k1)"
  k2=$(sec k2 end)
  echo "$k2" | grep -qE "^i $n:ix$w $va " && ! echo "$k2" | grep -qx lock && ok "root installs $n $va; no lock left behind" ||
    bad "root's install: $(echo $k2 | head -c 300)"
  [ "$(sec whoami end)" = alice ] && ok "su alice" || bad "su alice: $(sec whoami end)"
  u1=$(sec u1 end)
  echo "$u1" | grep -qE "^@system ix$w compat32 [01] uid 1000$" && ok "show: @system ix$w, uid 1000" || bad "show's @system: $(echo "$u1" | head -1)"
  echo "$u1" | grep -qE "^@index $R kept $SA [0-9]+$" && [ "$(key u1 version)" = "$va" ] && [ "$(key u1 installed)" = "$va" ] &&
    [ "$(key u1 repo)" = "$R" ] && [ "$(key u1 fits)" = yes ] && ok "alice's show: root's kept copy (A), $n $va installed, repo and fits" ||
    bad "alice's first show: $(echo $u1 | head -c 400)"
  [ "$(key u2 version)" = "$va" ] && sec u2 end | grep -qE "^@index $R kept $SA " &&
    ok "... B served: still A's, the kept copy under a day old, r/ not asked" || bad "alice's show with B served: $(sec u2 end | head -3 | tr '\n' ' ')"
  u3=$(sec u3 end)
  echo "$u3" | grep -qx "pkg: $total packages in 1 repositories" && [ "$(key u3 version)" = "$v" ] &&
    echo "$u3" | grep -qx "INDEX.0.url" && echo "$u3" | grep -qx "serial: $SA" &&
    ok "alice's pkg update: B into ~/.cache/pkg ($n $v), root's copy still A's" || bad "alice's update: $(echo $u3 | head -c 400)"
  sec u4 end | grep -qE "^@index $R kept $SB " && [ "$(key u4 version)" = "$v" ] && ok "r/ gone: -C shows alice's kept copy (B)" ||
    bad "-C with r/ gone: $(sec u4 end | head -3 | tr '\n' ' ')"
  sec u5 end | grep -qE "^@need $n $v ix$w [0-9]+$" && ok "alice's -n -P upgrade: @need $n $v" || bad "alice's -n upgrade: $(sec u5 end | tr '\n' ' ')"
  u6=$(sec u6 end)
  echo "$u6" | grep -qE "^@remove $n $va ix$w [0-9]+$" && echo "$u6" | grep -qE "^i $n:ix$w $va " &&
    ok "alice's -n -P remove: @remove $n, and $n is still there" || bad "alice's -n remove: $(echo $u6 | head -c 300)"
  u7=$(sec u7 end)
  echo "$u7" | grep -qx "pkg: only root may change the packages" && echo "$u7" | grep -qx "pkg: -C is for a command that changes nothing" &&
    ok "alice: install refused, -C update refused" || bad "alice's refusals: $(echo $u7 | head -c 300)"
  f1=$(sec f1 end)
  echo "$f1" | grep -qx "@files zork $zv list" && echo "$f1" | grep -qE "^@file /usr/games/frotz/data/zork1.z3 [0-9]+$" &&
    echo "$f1" | grep -qx "$(basename $zf)" && ok "files zork, not installed: its list from r/ (@file with sizes), kept in ~/.cache/pkg" ||
    bad "files of zork from r/: $(echo $f1 | head -c 300)"
  sec f2 end | grep -qE "^/usr/games/frotz/data/zork1.z3 [0-9]+$" && sec f2 end | grep -qE "^/usr/games/bin/zork1 -> /" &&
    ok "files -l zork: sizes, and the links' targets" || bad "files -l: $(sec f2 end | head -3 | tr '\n' ' ')"
  sec f3 end | grep -qx "pkg: zork: its file list is not the one INDEX names (files-sha256)" && ok "a file list that is not the INDEX's: refused" ||
    bad "the changed list: $(sec f3 end | tr '\n' ' ')"
  sec f4 end | grep -qx "@files zork $zv package" && sec f4 end | grep -qE "^@file /usr/games/frotz/data/zork1.z3 [0-9]+$" &&
    ok "a directory with the package and no list: the package read where it lies" || bad "files from a directory: $(sec f4 end | head -3 | tr '\n' ' ')"
  sec f5 end | grep -qx "pkg: zork: has no file list in its repository (a set from before 2026-12-30): its files are known once it is installed" &&
    ok "a set from before the lists: said so" || bad "the set without lists: $(sec f5 end | tr '\n' ' ')"
  r1=$(sec r1 end)
  echo "$r1" | grep -qE "^@index $R old $SA [0-9-]+ .*404" && [ "$(key r1 version)" = "$va" ] &&
    ok "root, r/ gone: show takes its old copy (A), with the server's 404" || bad "root's show with r/ gone: $(echo "$r1" | head -2 | tr '\n' ' ')"
  r2=$(sec r2 end)
  echo "$r2" | grep -q "^pkg: $R: .*its INDEX as it was kept, from before$" && echo "$r2" | grep -qE "^i $n:ix$w $va " &&
    ok "root's list -a with r/ gone: the kept copy, said" || bad "root's list -a: $(echo $r2 | head -c 300)"
  sec r3 end | grep -q "no INDEX from $R" && ok "root's upgrade with r/ gone: no kept copy taken" || bad "root's upgrade: $(sec r3 end | tr '\n' ' ')"
  sec u8 end | grep -qx "pkg: $R: its INDEX is older than one seen before ($SA < $SB): a replay, or a mirror behind" &&
    ok "alice's update of A after root took B: refused" || bad "alice's replay: $(sec u8 end | tr '\n' ' ')"
  sec r4 end | grep -qE "^i $n:ix$w $va " && ! sec r4 end | grep -q "removing" && ok "root's -n remove: nothing removed" ||
    bad "root's -n remove: $(sec r4 end | tr '\n' ' ')"
  sec l1 end | grep -qx "pkg: another pkg is changing the packages: pid 1" && ok "the lock of a live pkg: remove refused" ||
    bad "the live lock: $(sec l1 end | tr '\n' ' ')"
  l2=$(sec l2 end)
  echo "$l2" | grep -qx "pkg: removing $n" && ! echo "$l2" | grep -qx lock && ! echo "$l2" | grep -qE "^i $n:" &&
    ok "a dead pkg's lock: taken over, $n removed, no lock left" || bad "the dead lock: $(echo $l2 | head -c 300)"
  if [ $w = 32 ]; then
    sec g1 end | grep -qx "@error frotz-32 zork depends on it (-f to remove it anyway)" && ok "-n remove frotz-32: zork depends on it" ||
      bad "remove -n frotz-32: $(sec g1 end | tr '\n' ' ')"
    g2=$(sec g2 end)
    echo "$g2" | grep -qE "^@remove frotz-32 " && echo "$g2" | grep -qE "^@remove zork " && ! echo "$g2" | grep -q "^@error" &&
      ok "-n remove frotz-32 zork: both, together" || bad "remove -n of both: $(echo $g2 | head -c 300)"
    g3=$(sec g3 end)
    ! echo "$g3" | grep -qE "^i (frotz-32|zork):" && ! echo "$g3" | grep -q "depends on it" && ok "remove frotz-32 zork: both gone" ||
      bad "remove of both: $(echo $g3 | head -c 300)"
  fi
  grep -q "page fault\|illegal\|panic" $o && bad "something faulted: $(grep -m2 'page fault\|illegal\|panic' $o)" || true
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg-user: OK" || { echo "test-pkg-user: FAILED (logs in $W)"; exit 1; }
