#!/bin/bash
# test-c4pc-nicload.sh -- the PC's network card under load (make
# test-c4pc-nicload; docs/c4pc-network.md, "The card under load").
#
# First the rings against a card played on Linux (test-e1000.c: late
# sends, floods, a ring out of step, a card that stops sending). Then two
# PCs, A and B, each c4pc.elf --hv in QEMU with KVM, their e1000s on one
# LAN (QEMU's multicast socket, as test-c4pc-bridge), and nicflood.py a
# third station on it:
#   - A's control bridged (192.168.77.11), its guest b bridged (.12); B's
#     control bridged (.21), serving its CD's /boot by httpd;
#   - nicflood.py floods the LAN for NICLOAD_SECS (default 90), 6000
#     frames a second (NICLOAD_PPS; QEMU's socket LAN carries ~8000 to a
#     PC and drops the rest before its card), mostly for no one (in
#     promiscuous mode the card takes those too), some broadcasts, some
#     for b and for A's card, pinging A's router (.1), its control, b and
#     B's control all along;
#   - meanwhile A's b fetches B's c4dos.tar (43 MB) by HTTP three times, a
#     TCP transfer through the flood, frames lost and sent again: each copy
#     the same as the CD's (crc32 and size). The copies go to b's own disk
#     (256 MB, made by vm create, ext2, at /d), not to its root in memory:
#     b has 160 MB and no swap, and a 43 MB file in memory needs one free
#     block of up to 54 MB as it grows (failed so 2026-12-18/19, when b's
#     root was the full one). At the end A stops b and deletes it and its
#     disk image (vm stop b -f, vm delete b -y), and the test removes both
#     PCs' QEMU disks, also when it is cut short;
#   - after the flood the card still works both ways: nicflood's pings
#     all answered, A's control and b ping B; vm network has the card's
#     counts (and the serial line its 30 s accounts, noted).
# Before 2026-12-09, under such a flood A's CPU 0 came to the card once in
# 2 s (VM 0, busy with the broadcasts, ran 20M-instruction slices): 127
# frames taken of 60,000, a ping in 40 answered. (VirtualBox's card
# stopped for good, under an FTP upload.)
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM (~/opt/pctools), python3, gcc -m32.
#   NICLOAD_SECS=N  the flood's seconds   NICLOAD_PPS=N  its frames a second
#   PORT=N          the LAN's multicast port
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/nicload; mkdir -p $W; rm -f $W/*.done $W/*.ready $W/*.txt $W/*.lf
trap 'rm -f $W/A.img $W/B.img' EXIT
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }

# ---- the rings, on Linux ----
if gcc -m32 -O2 -Wall -I src/c4pc src/c4pc/tests/test-e1000.c -o $W/test-e1000 2> $W/test-e1000.err; then
  $W/test-e1000 | tee $W/test-e1000.out | grep -v "^  ok\|^test-c4pc-e1000: passed"
  grep -q "^test-c4pc-e1000: passed" $W/test-e1000.out && ok "the rings against a card played on Linux (test-e1000.c: $(grep -c '^  ok' $W/test-e1000.out) checks)" \
    || bad "the rings against a card played on Linux ($W/test-e1000.out)"
else
  bad "test-e1000.c did not build: $(head -3 $W/test-e1000.err)"
fi

for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/iso/boot/images/c4dos.tar; do
  [ -f $f ] || { echo "test-c4pc-nicload: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then
  [ $fail = 0 ] || { echo "test-c4pc-nicload: FAILED"; exit 1; }
  skip_all "the card under load in QEMU (no qemu-system-x86_64 with KVM)"
fi
LANP=${PORT:-$((23000 + $$ % 2000))}
SECS=${NICLOAD_SECS:-90}
PPS=${NICLOAD_PPS:-6000}

# one PC: NAME, its card's MAC, the router's outside address, then the
# steps; its serial log $W/NAME.lf
pc () {
  local n=$1 mac=$2 nicip=$3; shift 3
  rm -f $W/$n.sock $W/$n.txt $W/$n.img; truncate -s 1G $W/$n.img
  timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-2048} -machine pc,vmport=off -display none -no-reboot \
    -netdev socket,id=lan,mcast=230.0.4.1:$LANP,localaddr=127.0.0.1 -device e1000,netdev=lan,mac=$mac \
    -serial unix:$W/$n.sock,server=on,wait=off \
    -drive file=$W/$n.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 --nic-ip $nicip -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=900 python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  touch $W/$n.done
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $W/$n.img
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
setup=("expect:c4ix-sh" "sleep:2"
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1")
pc B 52:54:00:12:34:0b 192.168.77.2/24 "${setup[@]}" \
  "send:vm net control bridge 192.168.77.21/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:httpd -d /mnt/cdrom/boot &\\n" "expect:httpd: serving" "sleep:1" \
  "send:echo B-ready\\n" "expect:B-ready" "until:1400:$W/A.done" \
  "send:shutdown\\n" "sleep:20" &
bp=$!
# b's three copies, one after another (its shell takes vm send's lines in turn)
get=()
for k in 1 2 3; do
  get+=("send:vm send b busybox wget -q -T 60 -O /d/f http://192.168.77.21/images/c4dos.tar\\n" "sleep:1"
        "send:vm send b crc32 /d/f\\n" "sleep:1" "send:vm send b echo copy-$k-done\\n" "sleep:1")
done
pc A 52:54:00:12:34:0a 192.168.77.1/24 "${setup[@]}" \
  "send:vm create b 160 256 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm net b bridge 192.168.77.12/24\\n" "expect:vm: b bridged onto the LAN" \
  "send:vm net control bridge 192.168.77.11/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:2" \
  "send:vm send b mkfs hd0\\n" "expect:vm1 b: mkfs: done" "send:vm send b mkdir /d\\n" "sleep:1" \
  "send:vm send b mount hd0 /d\\n" "sleep:1" "send:vm send b mount\\n" "expect:vm1 b: /d on hd0" \
  "until:300:$W/B.ready" \
  "send:echo A-ready\\n" "expect:A-ready" "sleep:2" \
  "${get[@]}" \
  "until:1200:$W/flood.done" "sleep:2" \
  "send:ping -c 3 192.168.77.21\\n" "expect:rtt min" \
  "send:vm send b ping -c 3 192.168.77.21\\n" "expect:vm1 b: rtt min" \
  "send:vm send b echo all-done\\n" "expect:vm1 b: all-done" "sleep:1" \
  "send:vm network\\n" "expect:resets (receiving" "sleep:1" \
  "send:vm stop b -f\\n" "expect:vm1 b halted" "sleep:1" \
  "send:vm delete b -y\\n" "expect:vm: b deleted" "sleep:1" \
  "send:shutdown\\n" "sleep:20" &
ap=$!
# B ready (its httpd), then A (b up): the flood
until grep -qa "^B-ready" $W/B.txt 2> /dev/null || [ -e $W/B.done ]; do sleep 1; done
touch $W/B.ready
until [ "$(grep -ac A-ready $W/A.txt 2> /dev/null)" -ge 2 ] || [ -e $W/A.done ]; do sleep 1; done
sleep 3
NICFLOOD_PING=192.168.77.1,192.168.77.11,192.168.77.12,192.168.77.21 NICFLOOD_UDP=06:00:12:34:0a:01,192.168.77.12 \
  NICFLOOD_CARD=52:54:00:12:34:0a,192.168.77.1 timeout 1500 python3 src/c4pc/tests/nicflood.py 230.0.4.1:$LANP $SECS $PPS > $W/flood.out 2>&1
touch $W/flood.done
wait $ap; wait $bp

[ "$(cat $W/A.st)" = 0 ] && ok "A: every step's answer came" || bad "A: a step's answer never came (qser: $(cat $W/A-qser.out))"
[ "$(cat $W/B.st)" = 0 ] && ok "B: every step's answer came" || bad "B: a step's answer never came (qser: $(cat $W/B-qser.out))"
fl=$(grep -a "^nicflood:" $W/flood.out)
n=$(echo "$fl" | sed -E 's/nicflood: ([0-9]+) frames.*/\1/')
[ -n "$n" ] && [ "$n" -ge $((SECS * PPS * 9 / 10)) ] && ok "the flood: ${fl#nicflood: }" || bad "the flood: too few frames ('$fl')"
for a in 192.168.77.1:"A's router" 192.168.77.11:"A's control" 192.168.77.12:"A's b" 192.168.77.21:"B's control"; do
  l=$(grep -a "^ping ${a%%:*} " $W/flood.out)
  last=$(echo "$l" | sed -E 's/.* last ([0-9]+)\/([0-9]+)$/\2 of \1/')
  dur=$(echo "$l" | sed -E 's/.* during ([0-9]+)\/([0-9]+) .*/\2 of \1/')
  [ "$last" = "10 of 10" ] && ok "${a#*:} answers after the flood ($last of the last pings; $dur during it)" \
    || bad "${a#*:} after the flood: $last of the last pings answered ('$l')"
done
host=$(python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' .c4pc/iso/boot/images/c4dos.tar)
L=$W/A.lf
n=$(grep -ac "^vm1 b: $host /d/f" $L)
[ "$n" = 3 ] && ok "A's b fetched B's c4dos.tar three times through the flood, each the CD's ($host)" \
  || bad "A's b's copies of c4dos.tar: $n of 3 the CD's ($host): $(grep -a '^vm1 b: .* /d/f$\|wget' $L | head -3 | tr '\n' ' ')"
n=$(grep -ac "^.\{0,1\}3 packets transmitted, 3 received, 0% packet loss" $L)
[ "$n" -ge 1 ] && ok "A's control pings B after the flood" || bad "A's control's ping of B after the flood"
grep -qa "^vm1 b: 3 packets transmitted, 3 received, 0% packet loss" $L && ok "A's b pings B after the flood" || bad "A's b's ping of B after the flood"
card=$(grep -a "^the PC's card (e1000): " $L | tail -1)
[ -n "$card" ] && ok "vm network: ${card#the PC\'s card }" || bad "vm network: no line for the PC's card"
grep -a "^c4pc: hv: the PC's card, the last 30 s: " $L | sed "s/^c4pc: hv: /  note  A: /"
for p in A B; do
  grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/$p.lf && { bad "$p: a panic or a fault:"; grep -aE "panic|fault|killing" $W/$p.lf | head -5; }
  grep -a "c4pc: net: e1000: " $W/$p.lf | head -3 | sed "s/^/  note  $p: /"
done
[ $fail = 0 ] && echo "test-c4pc-nicload: passed" || echo "test-c4pc-nicload: FAILED (the serial logs: $W/A.lf, $W/B.lf; $W/flood.out)"
exit $fail
