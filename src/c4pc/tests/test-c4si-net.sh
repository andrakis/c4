#!/bin/bash
# test-c4si-net.sh -- the installer's internet source (make test-c4si-net;
# ~/gate/plans/plan-installer.md 2.9 and T8, docs/c4ix-install.md): C4IX
# on c4pc-host with the CD (c4pc.iso) in its drive and a cable to a QEMU
# user network, as test-pkg-net.sh's machines have, where test-tls's server
# (tls-test-server.py) serves repositories over https with a certificate
# under test-tls's throwaway CA, and http.server what the guest fetches
# first (the test's key, its CA, the answers). Two repositories, signed with
# a key of the test's own:
#   newer/  vi-32 a version on (pkgcheck.py bump), and kernel-32 a version
#           on whose kernel says "release 2" in /proc/version where the
#           CD's says "release 1" (pkgcheck.py kernel), nothing else: what
#           source=both takes from the internet, as a CD older than the
#           repository does
#   full/   the CD's packages and those two: enough for source=net alone
# Then, a boot of c4pc-host:
#   --probe-source: both against newer/ (good: two packages there); net
#   against newer/ refused (no base there), against full/ without the CA
#   (the certificate refused, and why), with one that has expired; net
#   against full/ good
#   setup -n -r -c, its keys typed (-k): Packages from: Both checked, the
#   repository alone refused and Both kept; its answers say source=both
#   c4si -a, source=both: vi and the kernel from newer/, the rest from the
#   CD; fetched (said), the kernel's /boot files the repository's, the
#   disk's pkg.conf asking newer/ first with the CA beside it, nothing left
#   in /var/cache/pkg
#   c4si -a --progress, source=net, full/: @fetch lines, @repo, every package from there
# the first disk booted alone in QEMU (KVM), by its own GRUB: the kernel it
# runs is the repository's (release 2), not the CD's;
# c4pc.elf --hv --gui in QEMU (KVM), its user network's host 10.0.2.2 the
# same servers (tls.test there in /etc/hosts):
#   the desktop's installer, a dry run, its keys typed (desktop --install
#   -n -r -c -k): Packages from Both checked, the repository alone refused
#   and Both kept, planned; its answers say source=both, repo=, ca=
#   a guest of the hypervisor (vm create, its own disk), no CD: c4si
#   --probe says a guest with no packages; --probe-source net good, both
#   refused (no CD); setup -k there: Packages from offers this system
#   (copied) or the repository, the repository taken, its answers
#   source=net with no menu; c4si -a --progress source=net: every package
#   fetched, @repo, @boots disk;
# and a second boot of c4pc-host: source=net from a repository that is not
# there: refused before anything is written (the disk's bytes as they were).
set -u
cd "$(dirname "$0")/../../.." || exit 1
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
CDPKGS=.c4pc/iso/pkgs
HERE=src/c4pc/tests
W=.c4pc/c4sinet
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
PATH=$PATH:/sbin
. $HERE/skip.sh
for t in mke2fs debugfs qemu-system-x86_64 python3 openssl ss; do
  command -v $t > /dev/null || skip_all "test-c4si-net: no $t"
done
for f in c4pc.iso $CDPKGS/INDEX c4pc-host c4pc.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do [ -f $f ] || { echo "test-c4si-net: no $f (make c4pc.iso)"; exit 1; }; done
. $HERE/ports.sh
rm -rf "${W:?}" && mkdir -p $W/www/full
# the repositories: newer/ the two bumped; full/ the CD's and those
vv=$(python3 -I $HERE/pkgcheck.py bump $CDPKGS $W/www/newer vi-32 /usr/share/c4si-net/vi.txt "vi from the internet") || { echo "test-c4si-net: bump vi-32 failed"; exit 1; }
kv=$(python3 -I $HERE/pkgcheck.py kernel $CDPKGS $W/www/newer 32 1 'release 1\n' 'release 2\n') || { echo "test-c4si-net: the release 2 kernel-32 failed"; exit 1; }
for a in ix32 ix64 all; do mkdir -p $W/www/full/$a; cp -l $CDPKGS/$a/* $W/www/full/$a/ 2> /dev/null; done
cp -l $W/www/newer/ix32/* $W/www/full/ix32/
{ cat $CDPKGS/INDEX | sed -e '$a\'; echo; cat $W/www/newer/INDEX; } > $W/www/full/INDEX
openssl genpkey -algorithm ed25519 -out $W/test.pem 2> /dev/null
keyline () { local pub; pub=$(openssl pkey -in $1 -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  echo "ed25519 $(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub) $pub"; }
sign () { local kid; kid=$(keyline $W/test.pem | cut -d' ' -f2); rm -f $1/INDEX.sig
  echo "ed25519 $kid $(openssl pkeyutl -sign -rawin -inkey $W/test.pem -in $1/INDEX | od -An -tx1 | tr -d ' \n')" > $1/INDEX.sig; }
keyline $W/test.pem > $W/www/test.pub
sign $W/www/newer; sign $W/www/full
bash $HERE/tls-test-ca.sh $W/ca > /dev/null || { echo "test-c4si-net: tls-test-ca.sh failed"; exit 1; }
cp $W/ca/trust.pem $W/www/test-ca.pem
printf '127.0.0.1 localhost\n10.4.0.254 tls.test\n' > $W/www/hosts
pids=
serve () {     # serve NAME: the server started on a port of its own, into $NAME
  local name=$1 hp p= try
  for try in $(seq $PORT_TRIES); do
    hp=$(free_ports tcp 1) || break
    case $name in
      http) python3 -I -m http.server $hp --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 & ;;
      good) python3 -I $HERE/tls-test-server.py $hp $W/www $W/ca/rsa.crt $W/ca/rsa.key > $W/good.log 2>&1 & ;;
      expired) python3 -I $HERE/tls-test-server.py $hp $W/www $W/ca/expired.crt $W/ca/expired.key > $W/expired.log 2>&1 & ;;
    esac
    p=$!
    has_port tcp $hp $p && break
    kill $p 2> /dev/null; wait $p 2> /dev/null; p=
  done
  [ -n "$p" ] || { echo "test-c4si-net: the $name server did not start"; kill $pids 2> /dev/null; exit 1; }
  pids="$pids $p"
  printf -v $name %s $hp
}
for s in http good expired; do serve $s; done
nothere=$(free_ports tcp 1)
udp=$(free_ports udp 2) || { echo "test-c4si-net: no UDP ports"; kill $pids; exit 1; }
qemu-system-x86_64 -M none -nodefaults -display none \
  -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=off \
  -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
  -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/qemu.log 2>&1 &
qemu=$!
trap 'kill $pids $qemu 2> /dev/null' EXIT
U=http://10.4.0.254:$http
S=https://tls.test:$good
X=https://tls.test:$expired
N=https://tls.test:$nothere
CA=/etc/pkg/test-ca.pem
truncate -s 160M $W/a.img $W/b.img
answers () { local f=$1; shift; printf '%s\n' "$@" > $W/www/$f; }
answers a.ans mode=install disk=hd0 swap=0 components=vi versions=text default=text timeout=0 eject=0 hostname=neta source=both "repo=$S/newer" "ca=$CA"
answers b.ans mode=install disk=hd1 swap=0 components=vi versions=text default=text timeout=0 eject=0 hostname=netb source=net "repo=$S/full" "ca=$CA"
answers c.ans mode=reinstall disk=hd1 swap=0 components=vi versions=text default=text eject=0 source=net "repo=$N/full" "ca=$CA"
# setup's keys (-k: '|' Enter, '~' Tab, '^' Esc): Welcome; hd0; Tab to
# Packages from, Right: Both (checked, good), Right: the repository alone
# (refused: newer/ has no base), Enter on its notice, Enter; the menu as it
# is; Tab Tab Tab, hd0 typed, Tab, Plan it; Enter at the end
K='||~^[C^[C|||~~~hd0~||'
fetches=('mkdir /etc/pkg' 'mkdir /etc/pkg/keys' "busybox wget -q -O /etc/pkg/keys/test.pub $U/test.pub"
  "busybox wget -q -O /etc/hosts $U/hosts" "busybox wget -q -O $CA $U/test-ca.pem")
printf '%s\n' "${fetches[@]}" \
  "busybox wget -q -O /tmp/a $U/a.ans" "busybox wget -q -O /tmp/b $U/b.ans" \
  'echo ==p1' "c4si --probe-source both --repo $S/newer --ca $CA" \
  'echo ==p2' "c4si --probe-source net --repo $S/newer --ca $CA" \
  'echo ==p3' "c4si --probe-source net --repo $S/full" \
  'echo ==p4' "c4si --probe-source net --repo $X/full --ca $CA" \
  'echo ==p5' "c4si --probe-source net --repo $S/full --ca $CA" \
  'echo ==s' "setup -n -o /tmp/s.ans -r $S/newer -c $CA -k '$K' > /dev/null" 'cat /tmp/s.ans' \
  'echo ==a' 'c4si -a /tmp/a' \
  'echo ==b' 'c4si -a /tmp/b --progress' \
  'echo ==end' 'exit' > $W/in.txt
timeout -k 30 2400 ./c4pc-host --mmu -m 256 --net udp:$udp:$((udp + 1)) --net-id 1 -d $IMAGES/disk --cdrom c4pc.iso \
  --disk $W/a.img --disk $W/b.img $IMAGES/c4ix32.c4r < $W/in.txt > $W/out.txt 2>&1
o=$W/out.txt
tr -d '\r' < $o > $o.t && mv $o.t $o
part () { awk -v a="^==$1\$" -v b="^==$2\$" '$0 ~ b {exit} f {print} $0 ~ a {f = 1}' $o; }
for p in "p1 p2" "p2 p3" "p3 p4" "p4 p5" "p5 s" "s a" "a b" "b end"; do part $p > $W/${p%% *}.txt; done
echo "  ---   the network check (c4si --probe-source)"
grep -qx "@net card 1" $W/p1.txt && grep -qE "^@net addr 10\.4\.0\.[0-9]+ [0-9.]+$" $W/p1.txt && ok "the card, its address (c4pc-host's: on the LAN, no gateway needed)" || bad "the card: $(grep '^@net' $W/p1.txt | head -2 | tr '\n' '|')"
grep -qx "@net index 2 $S/newer" $W/p1.txt && grep -qx "@net newer 2" $W/p1.txt && grep -qx "@net ok" $W/p1.txt && grep -qE "^@comp vi [0-9]+ " $W/p1.txt \
  && ok "both, newer/: the INDEX signed and checked, two packages there and both newer than the CD's, the sizes" || bad "both: $(grep '^@net' $W/p1.txt | tr '\n' '|')"
grep -q "^@net error the repository has no package for the component base" $W/p2.txt && ok "net, newer/: refused, it has no base" || bad "net newer/: $(grep '^@net' $W/p2.txt | tr '\n' '|')"
grep -qE "^@net error .*its certificate was refused: .+" $W/p3.txt && ok "no CA: the certificate refused, and why ($(grep -m1 -o 'refused: .*' $W/p3.txt | cut -c10-70))" || bad "no CA: $(grep '^@net' $W/p3.txt | tr '\n' '|')"
grep -qE "^@net error .*its certificate was refused: .+" $W/p4.txt && ok "an expired certificate refused ($(grep -m1 -o 'refused: .*' $W/p4.txt | cut -c10-70))" || bad "expired: $(grep '^@net' $W/p4.txt | tr '\n' '|')"
grep -qx "@net ok" $W/p5.txt && grep -qE "^@net index [0-9]{2,} $S/full$" $W/p5.txt && ! grep -q "^@net newer" $W/p5.txt && ok "net, full/: good ($(grep -o '^@net index [0-9]*' $W/p5.txt | cut -d' ' -f3) packages)" || bad "net full/: $(grep '^@net' $W/p5.txt | tr '\n' '|')"
echo "  ---   setup's Packages from"
grep -qx "source=both" $W/s.txt && grep -qx "repo=$S/newer" $W/s.txt && grep -qx "ca=$CA" $W/s.txt \
  && ok "setup -k: Both checked and kept, the repository alone refused; its answers say source=both" || bad "setup's answers: '$(grep -E '^(source|repo|ca)=' $W/s.txt | tr '\n' ' ')'"
grep -q "GET /newer/INDEX" $W/good.log && ok "the https server saw the checks" || bad "the https server's log"
# the disks, read back
p1 () { python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[446+8:446+12])[0])' $1; }
dfs () { debugfs -R "$2" "$1?offset=$(( $(p1 $1) * 512 ))" 2> /dev/null; }
ver () { dfs $1 "cat /usr/lib/pkg/records/$2.pkg" | sed -n 's/^version: //p'; }
cdver () { awk -v n="$1" '$1 == "name:" { f = $2 == n } f && $1 == "version:" { print $2; exit }' $CDPKGS/INDEX; }
echo "  ---   source=both (newer/): hd0"
A=$W/a.img
grep -q "c4si: done: " $W/a.txt && ok "c4si -a: done" || bad "c4si -a: $(grep -m3 'c4si: ' $W/a.txt | tail -2 | tr '\n' '|')"
grep -q "c4si:   fetching vi-32 " $W/a.txt && grep -q "c4si:   fetching kernel-32 " $W/a.txt && ! grep -q "fetching base-32" $W/a.txt \
  && ok "vi-32 and kernel-32 fetched, base from the CD" || bad "what was fetched: $(grep 'fetching' $W/a.txt | tr '\n' '|')"
[ "$(ver $A vi-32)" = "$vv" ] && [ "$(ver $A kernel-32)" = "$kv" ] && [ "$(ver $A base-32)" = "$(cdver base-32)" ] \
  && ok "the records: vi-32 $vv and kernel-32 $kv the repository's, base-32 the CD's" || bad "the records: vi '$(ver $A vi-32)' kernel '$(ver $A kernel-32)' base '$(ver $A base-32)'"
dfs $A "cat /boot/c4ix32.c4r" | grep -aq "release 2" && grep -q "/boot/c4ix32.c4r (the repository's kernel package)" $W/a.txt \
  && ok "/boot/c4ix32.c4r: the repository's kernel (release 2), the CD's not copied over it" || bad "/boot's kernel: $(grep '/boot/' $W/a.txt | head -3 | tr '\n' '|')"
dfs $A "cat /usr/share/c4si-net/vi.txt" | grep -qx "vi from the internet" && ok "vi's new file is there" || bad "vi's new file"
dfs $A "cat /etc/pkg.conf" > $W/a-pkg.conf
[ "$(grep -m1 '^repo ' $W/a-pkg.conf)" = "repo $S/newer" ] && grep -qx "ca /etc/pkg/repo-ca.crt" $W/a-pkg.conf && grep -qx "repo /mnt/c4pc/pkgs" $W/a-pkg.conf \
  && dfs $A "cat /etc/pkg/repo-ca.crt" | cmp -s - $W/www/test-ca.pem \
  && ok "/etc/pkg.conf: newer/ first, the CA beside it, the CD's line kept" || bad "/etc/pkg.conf: $(tr '\n' '|' < $W/a-pkg.conf)"
dfs $A "ls /var/cache/pkg" | grep -q "\.pkg" && bad "/var/cache/pkg keeps a package: $(dfs $A 'ls /var/cache/pkg' | tr -s ' \n' ' ')" || ok "/var/cache/pkg: nothing kept"
echo "  ---   source=net (full/), --progress: hd1"
B=$W/b.img
grep -qE "^@done [0-9]+ [0-9]+ hd1$" $W/b.txt && ok "c4si -a --progress: @done" || bad "c4si -a --progress: $(grep -m2 '^@error' $W/b.txt | tr '\n' '|')"
grep -qE "^@fetch base-32 [0-9]+$" $W/b.txt && grep -qE "^@fetch vi-32 [0-9]+$" $W/b.txt && grep -qx "@repo $S/full" $W/b.txt \
  && ok "@fetch for each (base-32's too), @repo $S/full" || bad "@fetch, @repo: $(grep -E '^@(fetch|repo)' $W/b.txt | head -4 | tr '\n' '|')"
awk '/^@progress/ { if ($2 < last) bad = 1; last = $2 } END { exit bad }' $W/b.txt && ok "the progress never goes back, the fetching counted in it" || bad "the progress went back"
[ "$(ver $B vi-32)" = "$vv" ] && [ "$(ver $B kernel-32)" = "$kv" ] && ok "full/: the newest of each (vi-32 $vv, kernel-32 $kv)" || bad "full/'s records: vi '$(ver $B vi-32)' kernel '$(ver $B kernel-32)'"
[ "$(grep -c 'GET /full/ix32/base-32_' $W/good.log)" = 1 ] && ! grep -q "GET /newer/ix32/base-32_" $W/good.log \
  && ok "the server sent base-32 from full/, once" || bad "the server's log: $(grep -c 'base-32_' $W/good.log) base-32 fetches"
for d in a:hd0 b:hd1; do
  f=$W/${d%:*}.img
  dd if=$f of=$f.p1 bs=512 skip=$(p1 $f) status=none
  e2fsck -fn $f.p1 > $W/fsck-${d%:*}.txt 2>&1 && ok "e2fsck: ${d#*:}'s partition 1 is clean" || bad "e2fsck ${d#*:}: $(tail -3 $W/fsck-${d%:*}.txt)"
  rm -f $f.p1
done
# hd0 booted alone by its GRUB (QEMU with KVM, COM1 read by qser.py): the
# kernel it runs, /proc/version's release, is the repository's
echo "  ---   hd0 booted alone"
Q=${QEMU:-$(command -v qemu-system-x86_64)}
if [ -w /dev/kvm ]; then
  timeout 600 "$Q" -accel kvm -cpu host -smp 2 -m 384 -machine pc,vmport=off -display none -no-reboot -nic none \
    -serial unix:$W/boot.sock,server=on,wait=off -drive file=$A,format=raw,if=ide,index=0 -boot c 2> $W/boot-qemu.err &
  q=$!
  QSER_T=240 python3 $HERE/qser.py $W/boot.sock $W/boot.txt "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" \
    "cmd:pkg list" "cmd:echo ==E" "send:shutdown\\n" "sleep:12" > $W/boot-qser.out; st=$?
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/boot.txt > $W/boot.lf
  awk '$0=="==V"{f=1} $0=="==E"{f=0} f' $W/boot.lf > $W/boot-v.txt
  [ $st = 0 ] && grep -q "release 2" $W/boot-v.txt && grep -qE "^i kernel-32:ix32 $kv( |$)" $W/boot-v.txt \
    && ok "it boots the repository's kernel: release 2, kernel-32 $kv" || bad "the disk's boot: $(grep -m1 'release' $W/boot-v.txt)$(tail -1 $W/boot-qser.out)"
elif [ "${C4_NO_SKIP:-0}" = 1 ]; then bad "not tested, and C4_NO_SKIP=1 says it must be: booting hd0 (no KVM)"
else echo "  skip  booting hd0 (no KVM)"
fi
# the desktop's Packages from, and a guest of the hypervisor installing
# from the repository: c4pc.elf --hv --gui in QEMU with KVM, its user
# network's host (10.0.2.2) these servers. Each machine fetches a script
# of the test's and runs it, its parts marked; the guest's lines come on
# COM1 as "vm1 g: ..."
echo "  ---   the desktop's Packages from; a guest of the hypervisor"
if [ -w /dev/kvm ]; then
  U2=http://10.0.2.2:$http
  printf '127.0.0.1 localhost\n10.0.2.2 tls.test\n' > $W/www/hosts2
  get="busybox wget -q -O"
  pre=("mkdir /etc/pkg" "mkdir /etc/pkg/keys" "$get /etc/pkg/keys/test.pub $U2/test.pub" "$get /etc/hosts $U2/hosts2" "$get $CA $U2/test-ca.pem")
  # the desktop's keys: Welcome; hd0; Tab to Packages from, Right: Both
  # (checked, good), Right: the repository alone (refused: newer/ has no
  # base); the boot menu as it is; Plan it (a dry run); Esc closes the
  # window and the desktop
  KD='||~>>|||^'
  printf '%s\n' "${pre[@]}" 'mount cdrom' 'echo ==d' "desktop --install -n -r $S/newer -c $CA -k '$KD'" \
    'echo ==da' 'cat /tmp/installer.answers' 'echo ==de' > $W/www/d.sh
  # setup's in the guest: Welcome; hd0; Tab to Packages from, Right: the
  # repository (a guest has no Both; checked, good), Enter (a guest has
  # no boot menu); Tab to the disk's name, hd0, Tab, Plan it; Enter
  KG='||~^[C|~hd0~||'
  answers g.ans mode=install disk=hd0 swap=0 components=vi hostname=gnet source=net "repo=$S/full" "ca=$CA"
  printf '%s\n' "${pre[@]}" "$get /tmp/g $U2/g.ans" \
    'echo ==gp' 'c4si --probe' 'echo ==gn' "c4si --probe-source net --repo $S/full --ca $CA" \
    'echo ==gb' "c4si --probe-source both --repo $S/newer --ca $CA" \
    'echo ==gs' "setup -n -o /tmp/s.ans -r $S/full -c $CA -k '$KG' > /dev/null" 'cat /tmp/s.ans' \
    'echo ==ga' 'c4si -a /tmp/g --progress' 'echo ==ge' > $W/www/g.sh
  truncate -s 2G $W/t.img; truncate -s 1G $W/vm.img
  timeout 1800 "$Q" -accel kvm -cpu host -smp 4 -m 1024 -machine pc,vmport=off -display none -no-reboot \
    -nic user,model=e1000 -serial unix:$W/hv.sock,server=on,wait=off \
    -drive file=$W/t.img,format=raw,if=ide,index=0 -drive file=$W/vm.img,format=raw,if=ide,index=1 \
    -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/hv-qemu.err &
  q=$!
  QSER_T=900 python3 $HERE/qser.py $W/hv.sock $W/hv.txt "expect:c4ix-sh" "sleep:3" \
    "cmd:$get /tmp/d.sh $U2/d.sh" "send:sh /tmp/d.sh\\n" "expect:==de" "sleep:2" \
    "send:mkfs hd1\\n" "sleep:3" "send:mkdir /vm\\n" "send:mount hd1 /vm\\n" "sleep:1" \
    "send:vm create g 256 512 c4ix-text\\n" "expect:vm up g starts it" \
    "send:vm up g\\n" "expect:vm1 g: c4ix@g:/$" "sleep:2" \
    "send:vm send g $get /tmp/g.sh $U2/g.sh\\n" "sleep:5" "send:vm send g sh /tmp/g.sh\\n" "expect:vm1 g: ==ge" "sleep:2" \
    "send:shutdown\\n" "sleep:15" > $W/hv-qser.out; st=$?
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $W/t.img $W/vm.img
  tr -d '\r' < $W/hv.txt > $W/hv.lf
  [ $st = 0 ] && ok "the PC in QEMU: every step's answer came" || bad "the PC in QEMU: a step's answer never came ($(tail -1 $W/hv-qser.out))"
  awk '$0 == "==da" { f = 1; next } $0 == "==de" { f = 0 } f' $W/hv.lf > $W/d-ans.txt
  grep -qx "installer: source: both" $W/hv.lf && grep -q "^installer: source: The repository alone cannot be used, the choice stays as it was: .*base" $W/hv.lf \
    && ok "desktop --install -k: Both checked and taken, the repository alone refused (no base there) and Both kept" || bad "the desktop's Packages from: $(grep '^installer: source' $W/hv.lf | tr '\n' '|')"
  grep -q "^installer: planned on hd0" $W/hv.lf && grep -qx "source=both" $W/d-ans.txt && grep -qx "repo=$S/newer" $W/d-ans.txt && grep -qx "ca=$CA" $W/d-ans.txt \
    && ok "the desktop's dry run planned, its answers source=both with -r's repository and -c's CA" || bad "the desktop's answers: '$(grep -E '^(source|repo|ca)=' $W/d-ans.txt | tr '\n' ' ')' $(grep -m1 '^installer: planned' $W/hv.lf)"
  sed -n 's/^vm1 g: //p' $W/hv.lf > $W/g.lf
  gpart () { awk -v a="==$1" -v b="==$2" '$0 == b { exit } f { print } $0 == a { f = 1 }' $W/g.lf; }
  for p in "gp gn" "gn gb" "gb gs" "gs ga" "ga ge"; do gpart $p > $W/${p%% *}.txt; done
  grep -qx "@guest 1" $W/gp.txt && grep -qx "@pkgs 0" $W/gp.txt && ok "the guest: c4si --probe says a guest, no packages of a CD" || bad "the guest's probe: $(grep -E '^@(guest|pkgs|cd)' $W/gp.txt | tr '\n' '|')"
  grep -qx "@net ok" $W/gn.txt && grep -qE "^@net index [0-9]{2,} $S/full$" $W/gn.txt && ok "the guest: --probe-source net good ($(grep -o '^@net index [0-9]*' $W/gn.txt | cut -d' ' -f3) packages)" || bad "the guest's net check: $(grep '^@net' $W/gn.txt | tr '\n' '|')"
  grep -q "^@net error c4pc's boot disc (the CD) is not in a drive" $W/gb.txt && ok "the guest: both refused, it has no CD" || bad "the guest's both: $(grep '^@net' $W/gb.txt | tr '\n' '|')"
  grep -qx "source=net" $W/gs.txt && grep -qx "repo=$S/full" $W/gs.txt && grep -qx "ca=$CA" $W/gs.txt && ! grep -q "^versions=" $W/gs.txt \
    && ok "the guest: setup -k, Packages from: the repository taken (no Both), its answers source=net, no menu" || bad "the guest's setup answers: '$(grep -E '^(source|repo|ca|versions)=' $W/gs.txt | tr '\n' ' ')'"
  grep -qE "^@done [0-9]+ [0-9]+ hd0$" $W/ga.txt && grep -qE "^@fetch base-32 [0-9]+$" $W/ga.txt && grep -qE "^@fetch vi-32 [0-9]+$" $W/ga.txt \
    && ok "the guest: c4si -a, source=net: done, base-32 and vi-32 fetched" || bad "the guest's install: $(grep -E '^@(done|error|fetch)' $W/ga.txt | head -4 | tr '\n' '|')"
  grep -qx "@repo $S/full" $W/ga.txt && grep -qx "@boots disk" $W/ga.txt && ok "the guest: its pkg.conf asks the repository first (@repo), and it boots from its disk (@boots disk)" || bad "the guest's @repo, @boots: $(grep -E '^@(repo|boots)' $W/ga.txt | tr '\n' '|')"
elif [ "${C4_NO_SKIP:-0}" = 1 ]; then bad "not tested, and C4_NO_SKIP=1 says it must be: the desktop and a guest in QEMU (no KVM)"
else echo "  skip  the desktop and a guest in QEMU (no KVM)"
fi
# a repository that is not there: refused before anything is written
echo "  ---   a repository that is not there"
md5=$(md5sum < $B)
printf '%s\n' "${fetches[@]}" "busybox wget -q -O /tmp/c $U/c.ans" 'echo ==c' 'c4si -a /tmp/c --progress' 'echo ==end' 'exit' > $W/in2.txt
timeout -k 30 900 ./c4pc-host --mmu -m 256 --net udp:$udp:$((udp + 1)) --net-id 1 -d $IMAGES/disk --cdrom c4pc.iso \
  --disk $W/a.img --disk $W/b.img $IMAGES/c4ix32.c4r < $W/in2.txt > $W/out2.txt 2>&1
tr -d '\r' < $W/out2.txt > $W/c.txt
grep -q "^@error the repository cannot be used: " $W/c.txt && [ "$(md5sum < $B)" = "$md5" ] \
  && ok "refused ($(grep -m1 -o 'cannot be used: .*' $W/c.txt | cut -c17-90)), hd1 as it was" || bad "the missing repository: $(grep -m2 '^@' $W/c.txt | tr '\n' '|')"
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "${W:?}"
[ $fail = 0 ] && echo "test-c4si-net: OK" || { echo "test-c4si-net: FAILED (logs in $W)"; exit 1; }
