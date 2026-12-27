#!/bin/bash
# test-pkg-boot.sh [32|64] -- an installed disk whose system pkg upgrades,
# through the boots before and after it (make test-pkg-boot,
# docs/c4ix-packages.md), at 32 bits and at 64. A PC in QEMU with KVM,
# driven over COM1 (qser.py), and for the steps that want a network, which
# C4IX has on a PC only as the hypervisor's control, the same disk on
# c4pc-host with a cable to a QEMU user network, as test-pkg-net.sh's:
#   1. the CD's c4si puts base, busybox and vi on a blank disk
#   2. the disk alone: pkg knows what is installed (the records outlive a
#      boot). Then the state a disk was in that the pkg of 2026-12-16
#      upgraded: programs of /bin 0644, and at 32 bits the records in
#      /etc/pkg/records, which /etc/rc links to /var/lib/pkg, as the Pi had
#   3. on c4pc-host: pkg upgrade over HTTP, a base one version on, whose
#      own files are all 0644 in the package; an account added stays
#   4. the PC booted from the disk again: a shell; the records, the new
#      version; an ordinary user runs programs
#   5. on c4pc-host: a second repository's vi is seen as newer; and asked
#      five times more, the machine started again each time, seconds apart,
#      behind the same router: its ports and sequence numbers are not the
#      last boot's, whose connections the router still has
# /var (docs/c4ix-install.md): what is put there is the disk's at the next
# boot, the page install wrote for httpd too (at 32 bits; at 64 the disk has
# no /var until C4IX makes it), and /var/log is not.
# and the disk read back with debugfs: every file of the new base with its
# bytes, every program 0755.
set -u
cd "$(dirname "$0")/../../.." || exit 1
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
IMAGES=${PKG_IMAGES:-${C4PC_IMAGES:-src/c4bb/images}}
REPO=.c4pc/pkgs
W=.c4pc/pkgboot
rm -rf "${W:?}"; mkdir -p $W/www
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
PATH=$PATH:/sbin
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "packages on a booted disk (no qemu-system-x86_64 with KVM)"; fi
command -v debugfs > /dev/null || skip_all "packages on a booted disk (no debugfs)"
openssl genpkey -algorithm ed25519 -out $W/test.pem 2> /dev/null
keyline () { local pub; pub=$(openssl pkey -in $1 -pubout -outform DER | tail -c 32 | od -An -tx1 | tr -d ' \n')
  echo "ed25519 $(python3 -I -c 'import hashlib, sys; print(hashlib.sha256(bytes.fromhex(sys.argv[1])).hexdigest()[:16])' $pub) $pub"; }
sign () { echo "ed25519 $(keyline $W/test.pem | cut -d' ' -f2) $(openssl pkeyutl -sign -rawin -inkey $W/test.pem -in $1/INDEX | od -An -tx1 | tr -d ' \n')" > $1/INDEX.sig; }
keyline $W/test.pem > $W/www/test.pub
read http udp < <(python3 -I -c 'import socket
s = [socket.socket(socket.AF_INET, t) for t in (socket.SOCK_STREAM, socket.SOCK_DGRAM)]
for x in s: x.bind(("127.0.0.1", 0))
print(s[0].getsockname()[1], s[1].getsockname()[1])')
python3 -I -m http.server $http --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
web=$!
"$Q" -M none -nodefaults -display none \
  -netdev user,id=u,net=10.4.0.0/24,host=10.4.0.254,dhcpstart=10.4.0.100,restrict=off \
  -netdev dgram,id=c,local.type=inet,local.host=127.0.0.1,local.port=$((udp + 1)),remote.type=inet,remote.host=127.0.0.1,remote.port=$udp \
  -netdev hubport,id=h0,hubid=0,netdev=u -netdev hubport,id=h1,hubid=0,netdev=c > $W/cable.log 2>&1 &
cable=$!; trap 'kill $web $cable 2> /dev/null' EXIT
U=http://10.4.0.254:$http

# asuser BITS: a program that runs another as a user (test-tls's)
asuser () {
  local b=$1 libc=$IMAGES/build/lib/libc.c4s cc="./c4sc-host32 -c 400000" ln=./c4rlink32
  [ $b = 64 ] && { libc=.c4pc/d64/lib/libc.c4s; cc=./c4sc-host; ln=./c4rlink; }
  $cc compile -O -conforming -fno-builtin -c -I src/c4ix/libc/include src/c4pc/tests/tls-asuser.c $W/as$b.c4o > $W/as$b.log 2>&1 &&
    $ln $W/as$b.c4o -l $libc -o $W/www/asuser$b.c4r >> $W/as$b.log 2>&1
}
# one boot of $w's machine: NAME HOW (cd, disk) STEPS...; the log $W/NAME.lf
boot () {
  local n=$1 how=$2; shift 2
  local k=(-drive file=$D,format=raw,if=ide,index=0)
  case $how$w in
    cd32) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    cd64) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pcw64.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive") ;;
    *) k+=(-boot c) ;;
  esac
  timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-384} -machine pc,vmport=off -display none -no-reboot \
    -nic none -serial unix:$W/$n.sock,server=on,wait=off "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-240} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out; echo $? > $W/$n.st
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/$n.txt > $W/$n.lf
  [ "$(cat $W/$n.st)" = 0 ] || bad "$w: boot $n: a step's answer never came ($(tail -1 $W/$n-qser.out))"
}
# the same disk on c4pc-host, with the network: NAME COMMANDS...
hosted () {
  local n=$1 m=./c4pc-host k=$IMAGES/c4ix32.c4r; shift
  [ $w = 64 ] && { m=./c4pc-host64w; k=.c4pc/disk64/c4ix.c4r; }
  printf '%s\n' "$@" shutdown > $W/$n.in
  timeout -k 10 900 $m --mmu -m 256 --net udp:$udp:$((udp + 1)) --net-id 1 --disk $D $k --root hd0p1 --no-top < $W/$n.in 2>&1 | tr -d '\r' > $W/$n.lf
}
# what of $1 is on the disk as $2, put there from here
put () { debugfs -w -R "write $1 $2" "$D?offset=$off" > $W/put.log 2>&1; }
sec () { awk -v a="==$2" -v b="==$3" '$0==a{on=1;next} $0==b{on=0} on' $W/$1.lf; }
END=("send:shutdown\\n" "sleep:12")
for w in ${1:-32 64}; do
  echo "  ---   $w bits"
  D=$W/hd$w.img; truncate -s 1G $D
  asuser $w || bad "$w: asuser did not build ($W/as$w.log)"
  v2=$(python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/www/r2-$w base-$w /usr/share/pkgboot.txt "a newer base") || bad "$w: the newer base"
  v3=$(python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/www/r3-$w vi-$w /usr/share/pkgvi.txt "a newer vi") || bad "$w: the newer vi"
  sign $W/www/r2-$w; sign $W/www/r3-$w
  t=text; [ $w = 64 ] && t=text64
  comps="busybox vi"; svc=; [ $w = 32 ] && { comps="busybox vi httpd"; svc=httpd; }
  s=(); for l in mode=install disk=hd0 "components=$comps" "services=$svc" versions=$t swap=0; do s+=("cmd:echo $l >> /tmp/a"); done
  boot a$w cd "expect:c4ix-sh" "sleep:2" "cmd:mount cdrom" "${s[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" "${END[@]}"
  off=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[454:458])[0] * 512)' $D)
  # the disk's first boot: the records; then the bad state
  state=("cmd:chmod 644 /bin/ls /bin/cat /bin/vi")
  [ $w = 32 ] && state+=("cmd:mkdir /etc/pkg/records" "cmd:cp /usr/lib/pkg/records/*.* /etc/pkg/records" "cmd:rm -r /usr/lib/pkg/records" \
    "cmd:echo mkdir /var/lib >> /etc/rc" "cmd:echo ln -s /etc/pkg/records /var/lib/pkg >> /etc/rc")
  boot b$w disk "expect:c4ix-sh" "sleep:8" "cmd:echo ==L" "cmd:pkg list" "cmd:echo ==M" \
    "cmd:echo ann:x:1000:1000::/home/ann:/bin/sh >> /etc/passwd" \
    "cmd:mkdir /var/www" "cmd:echo kept here > /var/www/kept.txt" "cmd:echo this boot > /var/log/mine" "${state[@]}" "${END[@]}"
  sec b$w L M | grep -q "^i base-$w:ix$w " && sec b$w L M | grep -q "^i vi-$w:ix$w " && ok "$w: booted from its disk, pkg has its records" || bad "$w: pkg list after the first boot: '$(sec b$w L M | grep "^i" | tr '\n' ' ')'"
  put $W/www/test.pub /etc/pkg/keys/test.pub; put $W/www/asuser$w.c4r /bin/asuser
  hosted c$w 'echo ==U' "pkg --repo $U/r2-$w upgrade" 'echo ==V' 'pkg repair' 'chmod 755 /bin/asuser'
  sec c$w U V | grep -q "^pkg: installing base-$w $v2 " && ok "$w: base upgraded over HTTP to $v2" || bad "$w: the upgrade: '$(sec c$w U V | tail -4 | tr '\n' ' ')'"
  [ $w = 32 ] && { sec c$w U V | grep -q "^pkg: the records are in /usr/lib/pkg/records now, moved from /var/lib/pkg" && ok "$w: the records moved, from where the Pi had them" || bad "$w: the records were not moved"
                   sec c$w U V | grep -qE "^pkg: [0-9]+ programs made 0755" && ok "$w: programs left 0644 put right" || bad "$w: the 0644 programs"; }
  boot d$w disk "expect:c4ix-sh" "sleep:8" "cmd:echo ==L" "cmd:pkg list" "cmd:echo ==A" "cmd:asuser 1000 ls /usr/share" "cmd:asuser 1000 cat /usr/share/pkgboot.txt" \
    "cmd:echo ==N" "cmd:echo ==O" "cmd:cat /etc/passwd" "cmd:echo ==P" \
    "cmd:cat /var/www/kept.txt" "cmd:cat /var/www/index.html" "cmd:ls /var/log" "cmd:grep -c ext2 /var/log/kernel" "cmd:echo ==Q" "${END[@]}"
  hosted e$w 'echo ==N' "pkg --repo $U/r3-$w -n upgrade" 'echo ==O'
  grep -q "c4ix-sh -- " $W/d$w.lf && sec d$w L A | grep -qF "i base-$w:ix$w $v2 " && sec d$w L A | grep -q "^i vi-$w:ix$w " && ok "$w: booted again: a shell, and the records with the new base" || bad "$w: after the upgrade: '$(sec d$w L A | tail -3 | tr '\n' ' ')'"
  sec d$w A N | grep -q "asuser: uid 1000 euid 1000" && sec d$w A N | grep -qx "pkgboot.txt" && sec d$w A N | grep -qx "a newer base" && ok "$w: an ordinary user runs programs" || bad "$w: a user's ls and cat: '$(sec d$w A N | tail -4 | tr '\n' ' ')'"
  sec e$w N O | grep -qF "vi-$w $v3 " && ok "$w: a later upgrade sees vi $v3" || bad "$w: pkg -n upgrade: '$(sec e$w N O | tail -3 | tr '\n' ' ')'"
  n=0; for i in 1 2 3 4 5; do hosted p$w-$i 'echo ==N' "pkg --repo $U/r3-$w -n upgrade" 'echo ==O'; sec p$w-$i N O | grep -qF "vi-$w $v3 " && n=$((n + 1)); done
  [ $n = 5 ] && ok "$w: started again five times in a row, the server answers each time" || bad "$w: the server answered $n of 5 boots in a row: '$(cat $W/p$w-*.lf | grep -m1 "^pkg: http")'"
  sec d$w P Q | grep -qx "kept here" && ok "$w: a file put in /var/www is there at the next boot" || bad "$w: /var/www: '$(sec d$w P Q | head -4 | tr '\n' ' ')'"
  [ $w = 32 ] && { sec d$w P Q | grep -q "httpd serves /var/www" && ok "$w: so is the page install wrote for httpd" || bad "$w: install's /var/www/index.html is not seen"; }
  sec d$w P Q | grep -qx "kernel" && ! sec d$w P Q | grep -qx "mine" && ok "$w: /var/log is this boot's: the kernel's log, not the last boot's files" || bad "$w: /var/log: '$(sec d$w P Q | tr '\n' ' ')'"
  sec d$w O P | grep -q "^ann:x:1000" && ok "$w: the account added is there" || bad "$w: /etc/passwd lost ann"
  grep -aqiE "page fault|permission denied|cannot start" $W/c$w.lf $W/d$w.lf && bad "$w: $(grep -aiE -m1 'page fault|permission denied|cannot start' $W/c$w.lf $W/d$w.lf)"
  python3 -I src/c4pc/tests/pkgcheck.py has "$D?offset=$off" $(ls $W/www/r2-$w/ix$w/base-${w}_*.pkg) > $W/has$w.txt
  debugfs -R "stat /bin/su" "$D?offset=$off" 2> /dev/null | grep -q "Mode:  04755" && ok "$w: pkg repair made su setuid again (the package had it 0644)" || bad "$w: /bin/su: $(debugfs -R 'stat /bin/su' "$D?offset=$off" 2> /dev/null | grep -o 'Mode: *[0-7]*')"
  # (but /etc/passwd, the account in it)
  grep -v "/etc/passwd is not there with its bytes" $W/has$w.txt | grep -q "^  " && { bad "$w: the disk against the package:"; grep "^  " $W/has$w.txt | head -8; } || ok "$w: every file of the new base on the disk, every program 0755 ($(grep -o '[0-9]* files' $W/has$w.txt))"
  dd if=$D of=$W/p.img bs=1M skip=$((off / 1048576)) status=none; e2fsck -fn $W/p.img > $W/fsck$w.txt 2>&1 && ok "$w: e2fsck: the disk is clean" || bad "$w: e2fsck: $(tail -2 $W/fsck$w.txt | head -1)"
  truncate -s 0 $D $W/p.img
done
[ $fail = 0 ] && echo "test-pkg-boot: OK" || { echo "test-pkg-boot: FAILED (logs in $W)"; exit 1; }
