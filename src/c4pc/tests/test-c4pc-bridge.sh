#!/bin/bash
# test-c4pc-bridge.sh -- machines bridged onto the PC's LAN (docs/
# c4pc-network.md "Bridged", make test-c4pc-bridge): vm net NAME bridge.
#
# Two PCs, A and B, each c4pc.elf --hv in QEMU with KVM, their e1000s on
# one LAN (QEMU's multicast socket: no root, no DHCP on it), each the
# router's outside address given (--nic-ip 192.168.77.1 and .2). Driven
# over each one's COM1 (qser.py), at once:
#   - A: the control bridged at run time (192.168.77.11), its guest b
#     bridged before it starts (.12), its guest c left inside (NAT);
#     B: the same, .21 and .22, B's b serving / (httpd)
#   - vm net lists each machine's mode, address and MAC (06:..., from
#     the card's MAC and the machine's id)
#   - across the LAN: A's control and b ping B's control and b; A's
#     control's hload of B's b's httpd; and on A's own switch, its
#     control pings its b (the switch keeps that frame off the wire)
#   - A's c, inside, reaches B's b through A's router (NAT) on the LAN
#   - vm net b nat on A takes b back inside: 10.4.0.2 again, the change
#     seen by C4IX at once, and b still reaches B's b, through NAT now
# Then leases (DHCP, dhcp.c): one PC C under QEMU's user network (-nic
# user: slirp leases each MAC its own address, 10.0.2.15 upward), booted
# with --control-bridge, as GRUB's bridged entry is:
#   - the router's lease (the card's MAC) and the control's, each its own
#   - b bridged by DHCP, c inside: each pings the host (10.0.2.2) and
#     loads a file from a server on it (hload); the control too
#   - vm net lists the leases; b taken inside and bridged again gets its
#     lease back, and C4IX follows each change
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM (~/opt/pctools) and python3.
#   QEMU=path    the emulator   SMP=N   each PC's processors (default 2)
#   PORT=N       the LAN's multicast port (default 21000 + PID % 2000)
#   NIC=model    each PC's card (default e1000; tulip: make test-c4pc-tulip)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/bridge; mkdir -p $W; rm -f $W/*.done   # (B waits for A.done, not a fixed 240 s)
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-bridge: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "bridged machines in QEMU (no qemu-system-x86_64 with KVM)"; fi
LANP=${PORT:-$((21000 + $$ % 2000))}

# one PC: NAME, its card's MAC, the router's outside address, then the
# steps; its serial log $W/NAME.lf
pc () {
  local n=$1 mac=$2 nicip=$3; shift 3
  rm -f $W/$n.sock $W/$n.txt $W/$n.img; truncate -s 512M $W/$n.img
  timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-2} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
    -netdev socket,id=lan,mcast=230.0.4.1:$LANP,localaddr=127.0.0.1 -device ${NIC:-e1000},netdev=lan,mac=$mac \
    -serial unix:$W/$n.sock,server=on,wait=off \
    -drive file=$W/$n.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 --nic-ip $nicip -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=180 python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  touch $W/$n.done
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $W/$n.img
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
# the steps both PCs begin with: a disk for the machines, b and c made
setup=("expect:c4ix-sh" "sleep:2"
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1"
  "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it"
  "send:vm create c 0 0 c4ix-text\\n" "expect:vm up c starts it")

pc B 52:54:00:12:34:0b 192.168.77.2/24 "${setup[@]}" \
  "send:vm net b bridge 192.168.77.22/24\\n" "expect:vm: b bridged onto the LAN" \
  "send:vm net control bridge 192.168.77.21/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:1" \
  "send:vm send b httpd -d /\\n" "expect:vm1 b: httpd: serving / on TCP port 80" \
  "send:echo B-ready\\n" "expect:B-ready" "until:240:$W/A.done" \
  "send:shutdown\\n" "sleep:20" &
bp=$!
pc A 52:54:00:12:34:0a 192.168.77.1/24 "${setup[@]}" \
  "send:vm net b bridge 192.168.77.12/24\\n" "expect:vm: b bridged onto the LAN" \
  "send:vm net control bridge 192.168.77.11/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:ifconfig\\n" "expect:RX packets" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:1" \
  "send:vm up c\\n" "expect:vm2 c: c4ix-sh" "sleep:1" \
  "send:vm net\\n" "expect:2 c: " "sleep:1" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" "sleep:20" \
  "send:ping -c 3 192.168.77.21\\n" "expect:rtt min" \
  "send:ping -c 3 192.168.77.12\\n" "expect:rtt min" \
  "send:vm send b ping -c 3 192.168.77.22\\n" "expect:vm1 b: rtt min" \
  "send:hload -q -n 10 -c 2 http://192.168.77.22/\\n" "expect:(longest request)" "sleep:1" \
  "send:vm send c ping -c 3 192.168.77.22\\n" "expect:vm2 c: rtt min" \
  "send:vm send c hload -q -n 10 -c 2 http://192.168.77.22/\\n" "expect:vm2 c:  100%" "sleep:1" \
  "send:vm net b nat\\n" "expect:vm: b inside" "sleep:2" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" "sleep:1" \
  "send:vm send b ping -c 3 192.168.77.22\\n" "expect:vm1 b: rtt min" \
  "send:vm net\\n" "expect:1 b: nat" "sleep:1" \
  "send:shutdown\\n" "sleep:20"
wait $bp

[ "$(cat $W/A.st)" = 0 ] && ok "A: every step's answer came" || bad "A: a step's answer never came (qser: $(cat $W/A-qser.out))"
[ "$(cat $W/B.st)" = 0 ] && ok "B: every step's answer came" || bad "B: a step's answer never came (qser: $(cat $W/B-qser.out))"
L=$W/A.lf
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
# (a line of output may follow the echo of the next step's first letter,
# typed while it was being written: one stray character is allowed)
own () { grep -qa -- "^.\{0,1\}$2" $L && ok "$1" || bad "$1 ('$2')"; }
has "A's control bridged at run time, the change seen (ifconfig)" "        inet 192.168.77.11  netmask 255.255.255.0"
has "A's control's MAC: 06, the card's bytes 2-5, id 0" "        ether 06:00:12:34:0a:00"
has "A's b bridged before it started: its address" "vm1 b: net0: c4net, MAC 06:00:12:34:0a:01, 192.168.77.12/24"
own "vm net: the control on the LAN" "0 control: bridge 192.168.77.11/24 gw 0.0.0.0 dns 0.0.0.0 given, MAC 06:00:12:34:0a:00"
own "vm net: b on the LAN" "1 b: bridge 192.168.77.12/24 gw 0.0.0.0 dns 0.0.0.0 given, MAC 06:00:12:34:0a:01"
own "vm net: c inside" "2 c: nat 10.4.0.3, MAC 52:54:00:c4:00:02"
n=$(grep -ac "^.\{0,1\}3 packets transmitted, 3 received, 0% packet loss" $L)
[ "$n" -ge 2 ] && ok "A's control pings B's control, and its own b, across the switch ($n of 2)" || bad "A's control's pings ($n of 2 answered)"
n=$(grep -ac "^vm1 b: 3 packets transmitted, 3 received, 0% packet loss" $L)
[ "$n" -ge 2 ] && ok "A's b pings B's b, bridged and then through NAT ($n of 2)" || bad "A's b's pings ($n of 2 answered)"
own "A's control's hload of B's b's httpd: 10 requests" "Complete requests:      10"
own "... none failed" "Failed requests:        0"
has "A's c, inside, pings B's b through the router" "vm2 c: 3 packets transmitted, 3 received, 0% packet loss"
has "A's c's hload of B's b: 10 requests" "vm2 c: Complete requests:      10"
has "... none failed" "vm2 c: Failed requests:        0"
has "vm net b nat: b inside again, at once" "vm1 b:         inet 10.4.0.2  netmask 255.255.255.0"
own "vm net: b inside" "1 b: nat 10.4.0.2, MAC 52:54:00:c4:00:01"
grep -qaF "vm1 b: httpd: serving / on TCP port 80" $W/B.lf && ok "B's b serves /" || bad "B's b's httpd did not start"
grep -qaF "        inet 192.168.77.21" $W/B.lf || grep -qaF "vm: control bridged onto the LAN, 192.168.77.21/24" $W/B.lf && ok "B's control bridged" || bad "B's control not bridged"

# ---- leases: PC C on QEMU's user network ----
HP=$((LANP + 1)); mkdir -p $W/www
head -c 3000 /dev/urandom | base64 > $W/www/hello.txt
python3 -m http.server $HP --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
hp=$!
trap 'kill $hp 2> /dev/null' EXIT
rm -f $W/C.sock $W/C.txt $W/C.img; truncate -s 512M $W/C.img
timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-2} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
  -nic user,model=${NIC:-e1000} \
  -serial unix:$W/C.sock,server=on,wait=off \
  -drive file=$W/C.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 --control-bridge -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/C-qemu.err &
q=$!
QSER_T=180 python3 src/c4pc/tests/qser.py $W/C.sock $W/C.txt "${setup[@]}" \
  "send:ifconfig\\n" "expect:RX packets" \
  "send:ping -c 3 10.0.2.2\\n" "expect:rtt min" \
  "send:hload -q -n 10 -c 2 http://10.0.2.2:$HP/hello.txt\\n" "expect:(longest request)" "sleep:1" \
  "send:vm net b bridge\\n" "expect:vm: b bridged onto the LAN, waiting" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:1" \
  "send:vm up c\\n" "expect:vm2 c: c4ix-sh" "sleep:3" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" "sleep:1" \
  "send:vm send b ping -c 3 10.0.2.2\\n" "expect:vm1 b: rtt min" \
  "send:vm send b hload -q -n 10 -c 2 http://10.0.2.2:$HP/hello.txt\\n" "expect:vm1 b:  100%" "sleep:1" \
  "send:vm send c ping -c 3 10.0.2.2\\n" "expect:vm2 c: rtt min" \
  "send:vm net\\n" "expect:2 c: " "sleep:1" \
  "send:vm net b nat\\n" "expect:vm: b inside" "sleep:2" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" "sleep:1" \
  "send:vm net b bridge\\n" "expect:vm: b bridged" "sleep:5" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" "sleep:1" \
  "send:vm send b ping -c 3 10.0.2.2\\n" "expect:vm1 b: rtt min" \
  "send:vm rename b web\\n" "expect:c4pc: net: DHCP: vm1 asks as web" "sleep:2" \
  "send:vm send web hostname lanbox\\n" "expect:c4pc: net: DHCP: vm1 asks as lanbox" "sleep:2" \
  "send:vm send web ping -c 2 10.0.2.2\\n" "expect:vm1 web: rtt min" \
  "send:shutdown\\n" "sleep:20" > $W/C-qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
rm -f $W/C.img
tr -d '\r' < $W/C.txt > $W/C.lf
L=$W/C.lf
[ $st = 0 ] && ok "C: every step's answer came" || bad "C: a step's answer never came (qser: $(cat $W/C-qser.out))"
has "C: the router's own lease" "c4pc: net: DHCP: 10.0.2.15/24 via 10.0.2.2, DNS 10.0.2.3"
ctl=$(grep -aoE "c4pc: net: DHCP for vm0 control: 10\.0\.2\.[0-9]+" $L | head -1 | sed 's/.*: //')
[ -n "$ctl" ] && [ "$ctl" != 10.0.2.15 ] && ok "C: the control's own lease ($ctl)" || bad "C: the control's lease ('$ctl')"
has "C: the control has its lease (ifconfig)" "        inet $ctl  netmask 255.255.255.0"
has "C: the control's gateway and DNS, the LAN's" "        gateway 10.0.2.2  dns 10.0.2.3"
own "C: the control pings the host" "3 packets transmitted, 3 received, 0% packet loss"
own "C: the control's hload of the host: 10 requests" "Complete requests:      10"
own "... none failed" "Failed requests:        0"
bip=$(grep -aoE "c4pc: net: DHCP for vm1 b: 10\.0\.2\.[0-9]+" $L | head -1 | sed 's/.*: //')
[ -n "$bip" ] && [ "$bip" != "$ctl" ] && [ "$bip" != 10.0.2.15 ] && ok "C: b's own lease ($bip)" || bad "C: b's lease ('$bip')"
n=$(grep -ac "^vm1 b:         inet $bip  netmask 255.255.255.0" $L)
[ "$n" -ge 2 ] && ok "C: b has it, and has it again after vm net b nat, bridge ($n)" || bad "C: b's address in its ifconfig ($n of 2)"
has "C: b inside between" "vm1 b:         inet 10.4.0.2  netmask 255.255.255.0"
n=$(grep -ac "^vm1 b: 3 packets transmitted, 3 received, 0% packet loss" $L)
[ "$n" -ge 2 ] && ok "C: b pings the host on its lease, before and after ($n)" || bad "C: b's pings ($n of 2)"
has "C: b's hload of the host: 10 requests" "vm1 b: Complete requests:      10"
has "... none failed" "vm1 b: Failed requests:        0"
has "C: c, inside, pings the host through the router" "vm2 c: 3 packets transmitted, 3 received, 0% packet loss"
own "C: vm net: b's lease" "1 b: bridge $bip/24 gw 10.0.2.2 dns 10.0.2.3 lease "
own "C: vm net: c inside" "2 c: nat 10.4.0.3"
has "C: b renamed web: its lease asks as web" "c4pc: net: DHCP: vm1 asks as web"
has "C: hostname lanbox in it: the lease asks as lanbox" "c4pc: net: DHCP: vm1 asks as lanbox"
has "C: its lease still its own" "vm1 web: 2 packets transmitted, 2 received, 0% packet loss"

for p in A B C; do
  grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/$p.lf && { bad "$p: a panic or a fault:"; grep -aE "panic|fault|killing" $W/$p.lf | head -5; }
done
[ $fail = 0 ] && echo "test-c4pc-bridge: passed" || echo "test-c4pc-bridge: FAILED (the serial logs: $W/A.lf, $W/B.lf, $W/C.lf)"
exit $fail
