#!/bin/bash
# test-c4pc-net.sh -- the network between the hypervisor's machines
# (docs/c4pc-network.md, make test-c4pc-net), in QEMU as the hypervisor's
# own checks run: c4pc.elf --hv with KVM, VM 0 (the control C4IX, at its
# text console on COM1) and two guests, a and b, C4IX at their text
# consoles from the ISO's /vm/images, their consoles on COM1 as "vm1 a:"
# and "vm2 b:" lines. Driven over COM1 (qser.py):
#   - hostnames: VM 0 "control", a and b their machines' names in their
#     prompts; `hostname box-a` at a changes its prompt
#   - a password typed at VM 0 over COM1 (Busybox's passwd) is not echoed
#     (console.c's lines not echoed), and the echo is back after it
#   - each machine's card (ifconfig): 10.4.0.1, .2 and .3
#   - ping: VM 0 to a, a to b, b to VM 0 (by name), b to itself (loopback),
#     and to an address nobody has (no replies, the ARP unanswered)
#   - TCP: VM 0 sends b a line (b's nc -l, VM 0's nc through a pipe); a
#     port nobody listens on refused; a file there and back (b's
#     nc -l -e cat echoes VM 0's /bin/sh into its /got: the CRCs the same);
#     b's shell given to VM 0 (nc -l -e sh: ifconfig run there, its output
#     here); a connection round inside VM 0 (localhost), then netstat; a
#     and b talking (lines typed at each, nc -w 4 ending them; nc's waits
#     are upoll's: the console, a pipe, the connection)
#   - httpd on b (-d: in the background): its / listed, a directory's /
#     added, a 404, /bin/sh to VM 0 twice at once (one task, its connections
#     polled: the same bytes), a HEAD typed at a's nc
#   - networks (vm network, vm net; docs/c4pc-network.md "Networks"): lab
#     10.3.0.0/24 and the host-only iso 10.5.0.0/24 made, an overlapping one
#     refused; a onto lab at once (10.3.0.2: its gateway answers, nat does
#     not), b too (a reaches it by name), b onto iso (host-only), the list,
#     lab not deleted while used; a unplugged (no link, no route), both
#     back inside, lab deleted, iso given its way out, /vm/networks.cfg
#   - vm rename of the running b to web: its prompt, ping web; and back
#   - UDP: b listening (nc -u -l 7000), VM 0 sends it a line through a
#     pipe, a talks to it (nc -u b 7000, lines typed at a), b answers a
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), and QEMU with KVM (qemu-system-x86_64).
#   QEMU=path    the emulator   SMP=N   the PC's processors (default 4:
#                the guests on processors of their own)
#   QEMU_MEM=MB  the PC's memory (default 1536: the hypervisor keeps each
#                guest's 128 MB and its boot archive, c4ix.tar, 103 MB
#                since NetSurf and the fonts, beside VM 0's 128 MB and
#                disk.tar; two guests no longer fit in 1024)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/net; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-net: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the network in QEMU (no qemu-system-x86_64 with KVM)"; fi
accel="-accel kvm -cpu host"
rm -f $W/hd.img $W/ser.sock $W/s.txt; truncate -s 512M $W/hd.img
timeout 600 "$Q" $accel -smp ${SMP:-4} -m ${QEMU_MEM:-1536} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=60 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create a 0 0 c4ix-text\\n" "expect:vm up a starts it" "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm up a\\n" "expect:vm1 a: c4ix-sh" "send:vm up b\\n" "expect:vm2 b: c4ix-sh" "sleep:1" \
  "send:hostname\\n" "expect:c4ix@control:/$" "send:vm send a hostname\\n" "expect:vm1 a: c4ix@a:/$" \
  "send:vm send a hostname box-a\\n" "expect:vm1 a: c4ix@box-a:/$" "send:vm send a hostname\\n" "expect:vm1 a: box-a" \
  "send:vm send a hostname a\\n" "expect:vm1 a: c4ix@a:/$" \
  "send:busybox passwd\\n" "expect:New password:" "send:Pw-c0m1-unseen\\n" "expect:Retype password:" \
  "send:Pw-c0m1-unseen\\n" "expect:changed" "expect:c4ix@control:/\$ " \
  "send:echo seen-again\\n" "expect:seen-again" \
  "send:ifconfig\\n" "expect:RX packets" \
  "send:vm send a ifconfig\\n" "expect:vm1 a:         RX packets" \
  "send:vm send b ifconfig\\n" "expect:vm2 b:         RX packets" \
  "send:ping -c 3 a\\n" "expect:rtt min" \
  "send:vm send a ping -c 3 b\\n" "expect:vm1 a: rtt min" \
  "send:vm send a busybox ping -c 2 10.4.0.3\\n" "expect:vm1 a: round-trip min" \
  "send:vm send b ping -c 3 control\\n" "expect:vm2 b: rtt min" \
  "send:vm send b ping -c 2 localhost\\n" "expect:vm2 b: rtt min" \
  "send:ping -c 2 -W 500 10.4.0.99\\n" "expect:packet loss" \
  "send:vm send b nc -l 7100\\n" "expect:vm2 b: nc: listening on TCP port 7100" \
  "send:echo hello over tcp | nc b 7100\\n" "expect:vm2 b: hello over tcp" "sleep:1" \
  "send:nc b 7999\\n" "expect:connection refused" \
  "send:vm send b nc -l -e cat 7102\\n" "expect:vm2 b: nc: listening on TCP port 7102" \
  "send:nc b 7102 < /bin/sh > /got\\n" "send:crc32 /bin/sh /got; echo crc-''done\\n" "expect:crc-done" \
  "send:vm send b echo after-bulk\\n" "expect:vm2 b: after-bulk" \
  "send:vm send b nc -l -e sh 2323\\n" "expect:vm2 b: nc: listening on TCP port 2323" \
  "send:echo ifconfig | nc b 2323\\n" "expect:inet 10.4.0.3" "sleep:2" \
  "send:nc -l 7104 &\\n" "sleep:1" "send:echo looped back over tcp | nc localhost 7104\\n" \
  "expect:connection from 127.0.0.1" "sleep:1" "send:netstat\\n" "expect:resets sent" "sleep:1" \
  "send:vm send b nc -l -w 4 7101\\n" "expect:vm2 b: nc: listening on TCP port 7101" \
  "send:vm send a nc -w 4 b 7101\\n" "expect:vm2 b: nc: connection from 10.4.0.2" \
  "send:vm send a tcp typed at a\\n" "expect:vm2 b: tcp typed at a" \
  "send:vm send b tcp typed at b\\n" "expect:vm1 a: tcp typed at b" "sleep:6" \
  "send:vm send a echo a-free\\n" "expect:vm1 a: a-free" "send:vm send b echo b-free\\n" "expect:vm2 b: b-free" \
  "send:vm send b httpd -d /\\n" "expect:vm2 b: httpd: serving / on TCP port 80" "sleep:1" \
  "send:echo GET / HTTP/1.0 | nc b 80\\n" "expect:</ul>" "sleep:1" \
  "send:echo GET /bin HTTP/1.0 | nc b 80\\n" "expect:Location: /bin/" "sleep:1" \
  "send:echo GET /bin/ HTTP/1.0 | nc b 80\\n" "expect:</ul>" "sleep:1" \
  "send:echo GET /nope HTTP/1.0 | nc b 80\\n" "expect:404 Not Found</h1>" "sleep:1" \
  "send:echo GET /bin/sh HTTP/1.0 | nc b 80 > /web1 &\\n" "send:echo GET /bin/sh HTTP/1.0 | nc b 80 > /web2\\n" "sleep:2" \
  "send:wait\\n" "send:crc32 /web1 /web2\\n" "sleep:1" \
  "send:vm send a nc b 80\\n" "sleep:1" "send:vm send a HEAD /bin/sh HTTP/1.0\\n" "send:vm send a\\n" \
  "expect:vm1 a: Content-Length: " "sleep:1" "send:vm send a echo a-done\\n" "expect:vm1 a: a-done" \
  "send:vm network add lab 10.3.0.0/24\\n" "expect:vm: network lab: 10.3.0.0/24" \
  "send:vm network add iso 10.5.0.0/24 hostonly\\n" "expect:vm: network iso: 10.5.0.0/24" \
  "send:vm network add bad 10.3.0.128/25\\n" "expect:overlaps another" \
  "send:vm net a lab\\n" "expect:vm: a on network lab" "sleep:1" \
  "send:vm send a ifconfig\\n" "expect:vm1 a:         inet 10.3.0.2" \
  "send:vm send a ping -c 2 10.3.0.254\\n" "expect:vm1 a: rtt min" \
  "send:vm send a ping -c 2 -W 500 10.4.0.3\\n" "expect:vm1 a: 2 packets transmitted, 0 received" \
  "send:vm net b lab\\n" "expect:vm: b on network lab" "sleep:1" \
  "send:vm send a ping -c 2 b\\n" "expect:vm1 a: rtt min" \
  "send:vm net b iso\\n" "expect:vm: b on network iso" "sleep:1" \
  "send:vm send b ifconfig\\n" "expect:vm2 b: sockets open" \
  "send:vm send b ping -c 2 10.5.0.254\\n" "expect:vm2 b: rtt min" \
  "send:vm network\\n" "expect:MACHINES" "sleep:1" \
  "send:vm network del lab\\n" "expect:machines are on lab" \
  "send:vm net a none\\n" "expect:vm: a unplugged" "sleep:1" \
  "send:vm send a ifconfig\\n" "expect:vm1 a: lo: flags" \
  "send:vm send a ping -c 1 control\\n" "expect:vm1 a: ping: sendto" \
  "send:vm net a nat\\n" "expect:vm: a inside" "send:vm net b nat\\n" "expect:vm: b inside" "sleep:1" \
  "send:vm send a ping -c 2 b\\n" "expect:vm1 a: rtt min" "send:vm send a ifconfig\\n" "expect:vm1 a: sockets open" \
  "send:vm network del lab\\n" "expect:vm: network lab deleted" \
  "send:vm network set iso outside\\n" "expect:vm: network iso: 10.5.0.0/24, its way out on" \
  "send:cat /vm/networks.cfg\\n" "expect:iso nat 10.5.0.0/24 outside" "sleep:1" \
  "send:vm rename b web\\n" "expect:vm: b is now web" "sleep:2" \
  "send:vm send web hostname\\n" "expect:vm2 web: c4ix@web:/$" "sleep:1" \
  "send:ping -c 2 web\\n" "expect:rtt min" \
  "send:cat /vm/web/vm.cfg\\n" "expect:system c4ix-text" "sleep:1" \
  "send:vm rename web b\\n" "expect:vm: web is now b" "sleep:2" \
  "send:vm send b hostname\\n" "expect:vm2 b: c4ix@b:/$" "sleep:1" \
  "send:vm send b nc -u -l 7000\\n" "expect:vm2 b: nc: listening" \
  "send:echo hello from control | nc -u b 7000\\n" "expect:vm2 b: hello from control" \
  "send:vm send a nc -u b 7000\\n" "sleep:2" "send:vm send a hello from a\\n" "expect:vm2 b: hello from a" \
  "send:vm send b hi from b\\n" "expect:vm1 a: hi from b" "sleep:1" \
  "send:ifconfig\\n" "expect:sockets open" "sleep:1" \
  "send:shutdown\\n" "sleep:30" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
# ... at the start of a line: VM 0's own output, not a guest's
own () { grep -qa -- "^$2" $L && ok "$1" || bad "$1 ('$2')"; }
own "hostname: VM 0 is control" "control$"
has "passwd at VM 0 over COM1: the password changed" "changed"
grep -qaF "Pw-c0m1-unseen" $L && bad "passwd: the password was echoed over COM1" || ok "passwd: the password typed over COM1, never shown"
grep -qa '^c4ix@control:/\$ echo seen-again' $L && ok "passwd: the echo is back after it" || bad "passwd: the echo is back after it"
has "hostname: a's prompt has its machine's name" "vm1 a: c4ix@a:/$"
has "hostname: ... and b's" "vm2 b: c4ix@b:/$"
has "hostname: a renamed, in its prompt" "vm1 a: c4ix@box-a:/$"
own "VM 0's card: 10.4.0.1" "        inet 10.4.0.1  netmask 255.255.255.0"
has "a's card: 10.4.0.2" "vm1 a:         inet 10.4.0.2"
has "b's card: 10.4.0.3" "vm2 b:         inet 10.4.0.3"
has "the kernel found the card" "vm1 a: net0: c4net, MAC 52:54:00:c4:00:01, 10.4.0.2/24"
own "VM 0 pings a: 3 replies" "3 packets transmitted, 3 received, 0% packet loss"
has "a pings b: 3 replies" "vm1 a: 3 packets transmitted, 3 received, 0% packet loss"
has "a's busybox ping reaches b: 2 replies" "vm1 a: 2 packets transmitted, 2 packets received, 0% packet loss"
has "b pings VM 0 by its name: 3 replies" "vm2 b: 3 packets transmitted, 3 received, 0% packet loss"
has "b pings itself (loopback)" "vm2 b: 2 packets transmitted, 2 received, 0% packet loss"
own "nobody at 10.4.0.99: no replies" "2 packets transmitted, 0 received, 100% packet loss"
has "the replies came from b" "vm1 a: 64 bytes from 10.4.0.3: icmp_seq=3 ttl=64"
has "TCP: VM 0 to b through a pipe" "vm2 b: hello over tcp"
has "TCP: b took the connection from VM 0" "vm2 b: nc: connection from 10.4.0.1"
own "TCP: nobody on b's port 7999, refused" "nc: b port 7999: connection refused"
# crc32's "CRC SIZE NAME" lines for /bin/sh and the copy that went to b and back
# (crc-done, its quotes keeping its echo from matching, waited for before
# the next line is typed: its echo would land inside crc32's lines)
c1=$(grep -aE "^[0-9a-f]{8} [0-9]+ /bin/sh$" $L | tail -1 | cut -d' ' -f1,2)
c2=$(grep -aE "^[0-9a-f]{8} [0-9]+ /got$" $L | tail -1 | cut -d' ' -f1,2)
[ -n "$c1" ] && [ "$c1" = "$c2" ] && ok "TCP: /bin/sh to b and back, the same (crc32 and size $c1)" || bad "TCP: the copy to b and back differs ('$c1' and '$c2')"
own "TCP: b's shell, run from VM 0 (its ifconfig here)" "        inet 10.4.0.3  netmask"
# (printed by the nc in the background: VM 0's prompt may come first, on the
# same line; the typed line's echo has "echo" there and does not match)
own "TCP: round inside VM 0 (localhost)" '\(c4ix@control:/\$ \)*looped back over tcp$'
own "netstat: the connection closing (TIME_WAIT)" "tcp .*TIME_WAIT"
has "TCP: a to b, typed at a" "vm2 b: tcp typed at a"
has "TCP: b answers a" "vm1 a: tcp typed at b"
has "TCP: nc -w ended the talk" "vm1 a: a-free"
grep -aE "^tcp: [0-9]+ segments" $L | tail -1 | sed 's/^/        VM 0 /'
own "httpd: the answer's head" "HTTP/1.0 200 OK"
own "httpd: b's / listed" '<li><a href="bin/">bin/</a></li>'
has "httpd: b says what it served" "vm2 b: 10.4.0.1 GET / 200"
own "httpd: a directory without its /, sent there" "Location: /bin/"
own "httpd: /bin/ listed" '<li><a href="sh">sh</a></li>'
own "httpd: a file nobody has" "<html><body><h1>404 Not Found</h1></body></html>"
# /bin/sh to VM 0 twice at once (two connections, polled by the one httpd): the same bytes
c3=$(grep -aE "^[0-9a-f]{8} [0-9]+ /web1$" $L | tail -1 | cut -d' ' -f1,2)
c4=$(grep -aE "^[0-9a-f]{8} [0-9]+ /web2$" $L | tail -1 | cut -d' ' -f1,2)
[ -n "$c3" ] && [ "$c3" = "$c4" ] && ok "httpd: /bin/sh twice at once, the same (crc32 and size $c4)" || bad "httpd: the two copies differ ('$c3' and '$c4')"
[ "$(grep -ac "vm2 b: 10.4.0.1 GET /bin/sh 200" $L)" -ge 2 ] && ok "httpd: both served" || bad "httpd: not both served"
has "httpd: a's HEAD, typed at its nc" "vm2 b: 10.4.0.2 HEAD /bin/sh 200"
has "httpd: its length, at a" "vm1 a: Content-Length: "
has "networks: a on lab, 10.3.0.2 (vm1: its base + 2)" "vm1 a:         inet 10.3.0.2"
has "networks: lab's gateway and DNS, the router" "vm1 a:         gateway 10.3.0.254  dns 10.3.0.254"
has "networks: a pings lab's gateway" "vm1 a: 64 bytes from 10.3.0.254"
has "networks: lab does not reach nat (a to b's 10.4.0.3)" "vm1 a: 2 packets transmitted, 0 received, 100% packet loss"
has "networks: a reaches b on lab, by its name" "vm1 a: 64 bytes from 10.3.0.3"
own "networks: a subnet overlapping lab refused" "vm: network bad: its subnet overlaps another network's"
has "networks: b on the host-only iso" "vm2 b: net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, host-only"
has "networks: b pings iso's gateway" "vm2 b: 64 bytes from 10.5.0.254"
own "networks: vm network lists lab with its machines" "lab       nat      10.3.0.0/24       10.3.0.254       outside    a"
own "networks: iso, host-only" "iso       nat      10.5.0.0/24       10.5.0.254       host-only  b"
own "networks: lab not deleted with a on it" "vm: machines are on lab"
has "networks: a unplugged (no link)" "vm1 a: net0: flags=BROADCAST  mtu 1500  (c4net, no link"
has "networks: unplugged, ping has no route" "vm1 a: ping: sendto"
[ "$(grep -ac "vm1 a:         inet 10.4.0.2 " $L)" -ge 2 ] && ok "networks: a back inside, 10.4.0.2 again" || bad "networks: a not back at 10.4.0.2"
own "networks: lab deleted once empty" "vm: network lab deleted"
own "networks: kept in /vm/networks.cfg" "iso nat 10.5.0.0/24 outside"
has "UDP: VM 0 to b through a pipe" "vm2 b: hello from control"
has "UDP: a to b, typed at a" "vm2 b: hello from a"
has "UDP: b answers a" "vm1 a: hi from b"
own "rename: b is web, while it runs" "vm: b is now web (running"
has "rename: the hypervisor says so" "c4pc: hv: vm2 b is now web"
has "rename: web's own hostname" "vm2 web: web"
has "rename: ... and its prompt" "vm2 web: c4ix@web:/$"
own "rename: VM 0 pings it by the new name" "PING web (10.4.0.3)"
own "rename: and back to b" "vm: web is now b (running"
# every ping's round trip a few ms at most (the guests' naps end for a frame)
worst=$(grep -aoE "time=[0-9]+ ms" $L | grep -oE "[0-9]+" | sort -n | tail -1)
[ -z "$worst" ] || [ "$worst" -le 20 ] && ok "every round trip under 20 ms (the slowest ${worst:-<1} ms)" || bad "a round trip took $worst ms"
grep -aE "rtt min|^vm[12] [ab]: rtt min" $L | sed 's/^/        /'
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-net: passed" || echo "test-c4pc-net: FAILED (the serial log: $L)"
exit $fail
