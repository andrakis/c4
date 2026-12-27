#!/bin/bash
# test-c4pc-outside.sh -- the machines on the outside network (docs/
# c4pc-network.md "N4", make test-c4pc-outside): c4pc.elf --hv in QEMU with
# KVM and a user-mode network card (-nic user: QEMU's slirp, the host
# 10.0.2.2 and its DNS 10.0.2.3), VM 0 at its text console on COM1 and a
# guest b ("vm1 b:" lines). Driven over COM1 (qser.py):
#   - c4pc found the e1000 and leased 10.0.2.15 via 10.0.2.2 (DHCP), and
#     the machines were given the switch's router, 10.4.0.254
#   - VM 0 and b, through the router's NAT: ping the host; nslookup
#     localhost (the router's DNS, sent on to slirp's); a file from a
#     server on the host, VM 0's to a file (its crc32 the host's) and b's
#     printed (every line of it); hload, 50 requests 4 at once; the HTTP
#     file fetched by libc's BSD sockets (nettest get, N5): VM 0's by
#     address and by a name in /etc/hosts (crc32 the host's), b's printed
#   - a public name looked up, when the host itself can
#   - `vm forward tcp 8080 b:80` and b's httpd: curl on the host at
#     QEMU's forward of a host port to 8080 gets b's / listed; `vm forward`
#     lists it with the router's counts; `vm forward -d` takes it away
#   - networks (docs/c4pc-network.md "Networks"): b onto lab, 10.3.0.0/24,
#     reaches the host through NAT, and a forward to it is made; lab made
#     host-only while b runs: the host no longer reached, its gateway
#     still, no forward into it, and `vm network` says so
#   - the date from the network (sntp, docs/c4ix-files.md F2): an SNTP
#     server on the host that answers 2030-01-01; sntp says it, sntp -s sets
#     it, sntp -p 10 sets it at once and again 10 s on, nothing once pkill
#     has stopped it, and sntp -b, with /etc/ntp.conf's server and "always", sets it
#     again after date -s moved it
#   - the e1000e (82574L) and e1000-82545em cards: the lease, ping and the
#     file, VM 0 alone
#   - MODELS=tulip (make test-c4pc-tulip): every check on the DEC 21143,
#     QEMU's tulip (pc/tulip.c, Hyper-V Gen 1's legacy card's family)
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM (~/opt/pctools), python3 and curl.
#   QEMU=path    the emulator   SMP=N   the PC's processors (default 4)
#   PORT=N       the host's ports N (HTTP), N+1 (the raw file), N+2
#                (forwarded to the PC's 8080); default 18000 + PID % 2000
#   MODELS=...   the cards (default "e1000 e1000e e1000-82545em"; the
#                first gets every check; tulip too)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/outside; mkdir -p $W/www
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-outside: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "the outside network in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v curl > /dev/null || skip_all "the outside network (no curl)"
HP=${PORT:-$((18000 + $$ % 2000))}; RP=$((HP + 1)); FP=$((HP + 2)); NP=$((HP + 3)); TP=$((HP + 4))
# the files: hello.txt over HTTP, raw.txt as it is (a connection gets it,
# then the server's FIN, then the server waits for the other's)
head -c 3000 /dev/urandom | base64 > $W/www/hello.txt
head -c 6000 /dev/urandom | base64 > $W/raw.txt
crc () { python3 -c 'import zlib,sys; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' $1; }
rawcrc=$(crc $W/raw.txt)
hellocrc=$(crc $W/www/hello.txt)
python3 -m http.server $HP --bind 127.0.0.1 --directory $W/www > $W/http.log 2>&1 &
hp=$!
python3 - $RP $W/raw.txt > $W/raw.log 2>&1 <<'EOF' &
import socket, sys, threading
s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", int(sys.argv[1]))); s.listen(8)
d = open(sys.argv[2], "rb").read()
def one(c):
    try:
        c.sendall(d); c.shutdown(socket.SHUT_WR); c.settimeout(20)
        while c.recv(4096): pass
    except OSError: pass
    c.close()
while True:
    c, _ = s.accept(); threading.Thread(target=one, args=(c,), daemon=True).start()
EOF
rp=$!
# an SNTP server (RFC 4330): every request answered 2030-01-01 00:00:00 UTC,
# a server's mode and stratum 1, the request's transmit time as its originate
python3 - $NP > $W/ntp.log 2>&1 <<'EOF' &
import socket, struct, sys
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", int(sys.argv[1])))
T = 1893456000 + 2208988800
while True:
    d, a = s.recvfrom(512)
    if len(d) < 48: continue
    r = bytes([0x24, 1, 4, 0xec]) + bytes(20) + d[40:48] + struct.pack(">II", T, 0) + struct.pack(">II", T, 0)
    s.sendto(r, a)
EOF
np=$!
# an https server for tls.test, under a CA made for the run (tls-test-ca.sh),
# whose root the machine gets over http (docs/c4ix-tls.md)
tp=
if bash src/c4pc/tests/tls-test-ca.sh $W/ca > /dev/null; then
  cp $W/ca/ca-rsa.pem $W/www/
  python3 src/c4pc/tests/tls-test-server.py $TP $W/www $W/ca/rsa.crt $W/ca/rsa.key > $W/https.log 2>&1 &
  tp=$!
fi
trap 'kill $hp $rp $np $tp 2> /dev/null; rm -rf $W/ca' EXIT
public=; getent hosts github.com > /dev/null 2>&1 && public=1

# one run: MODEL, then the steps; $L its serial log
run () {
  local model=$1; shift
  rm -f $W/ser.sock $W/s.txt $W/hd.img; truncate -s 512M $W/hd.img
  timeout 900 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-768} -machine pc,vmport=off -display none -no-reboot \
    -nic user,model=$model,hostfwd=tcp:127.0.0.1:$FP-:8080 \
    -serial unix:$W/ser.sock,server=on,wait=off \
    -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
  local q=$!
  QSER_T=120 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "$@" > $W/qser.out
  st=$?
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $W/hd.img
  tr -d '\r' < $W/s.txt > $W/s-$model.lf
  L=$W/s-$model.lf
  [ $st = 0 ] && ok "$model: every step's answer came" || bad "$model: a step's answer never came (qser: $(cat $W/qser.out))"
}
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
own () { grep -qa -- "^$2" $L && ok "$1" || bad "$1 ('$2')"; }
lease () {
  has "$1: c4pc found the card" "c4pc: net: $2, 52:54:00:12:34:56${3-, link up}"
  has "$1: DHCP's lease" "c4pc: net: DHCP: 10.0.2.15/24 via 10.0.2.2, DNS 10.0.2.3"
  has "$1: VM 0 given the router" "net0: gateway and DNS 10.4.0.254 (the switch's router)"
  own "$1: VM 0 pings the host: 3 replies" "3 packets transmitted, 3 received, 0% packet loss"
  c=$(grep -aE "^[0-9a-f]{8} [0-9]+ /raw0$" $L | tail -1 | cut -d' ' -f1,2)
  [ -n "$c" ] && [ "$c" = "$rawcrc" ] && ok "$1: VM 0's copy of the host's file, the same (crc32 and size $c)" || bad "$1: VM 0's copy differs ('$c', the host's '$rawcrc')"
}

# the curls at the forward, when the log says it is made and when taken away
rm -f $W/curl1.out $W/curl2.out
( for i in $(seq 600); do grep -qa "forwarded to b" $W/s.txt 2> /dev/null && break; sleep 1; done; sleep 2
  curl -s -m 15 http://127.0.0.1:$FP/ > $W/curl1.out 2>&1; echo "curl exit $?" >> $W/curl1.out
  for i in $(seq 120); do grep -qa "no longer forwarded" $W/s.txt 2> /dev/null && break; sleep 1; done; sleep 1
  curl -s -m 5 http://127.0.0.1:$FP/ > $W/curl2.out 2>&1; echo "curl exit $?" >> $W/curl2.out ) &
cp=$!

set -- e1000 e1000e e1000-82545em
[ -n "${MODELS:-}" ] && set -- $MODELS
m=$1; shift
# ... and through libc's getaddrinfo, its DNS (N5): nettest get connects, or says why not
pub=(); [ -n "$public" ] && pub=("send:nslookup github.com\\n" "expect:Address:" "sleep:1" \
  "send:nettest get github.com 80 / > /get2\\n" "sleep:5" "cmd:crc32 /get2" \
  "send:busybox nslookup github.com\\n" "expect:Name:      github.com" "sleep:1" \
  "send:busybox wget -S --spider http://github.com/\\n" "expect:HTTP/1.1 301" "sleep:2")
run $m "expect:c4ix-sh" "sleep:2" \
  "send:ifconfig\\n" "expect:RX packets" \
  "send:ping -c 3 10.0.2.2\\n" "expect:rtt min" \
  "send:nslookup localhost 10.4.0.254\\n" "expect:Address:" "sleep:1" \
  "${pub[@]}" \
  "send:echo x | nc 10.0.2.2 $RP > /raw0\\n" "sleep:3" "cmd:crc32 /raw0" \
  "send:hload -q -n 50 -c 4 http://10.0.2.2:$HP/hello.txt\\n" "expect:(longest request)" "sleep:1" \
  "send:nettest get 10.0.2.2 $HP /hello.txt > /get0\\n" "sleep:3" "cmd:crc32 /get0" \
  "send:mkdir /etc\\n" "send:echo 10.0.2.2 thehost > /etc/hosts\\n" "sleep:1" \
  "send:nettest get thehost $HP /hello.txt > /get1\\n" "sleep:3" "cmd:crc32 /get1" \
  "cmd:echo 10.0.2.2 tls.test >> /etc/hosts" "cmd:fetch -q -o /etc/ssl/certs/local/test.pem http://10.0.2.2:$HP/ca-rsa.pem" \
  "cmd:fetch -v -o /get5 https://tls.test:$TP/hello.txt" "cmd:crc32 /get5" "cmd:fetch https://thehost:$TP/hello.txt" \
  "send:sntp 10.0.2.2:$NP\\n" "expect:sntp: 2030-01-01" "sleep:1" \
  "send:sntp -s 10.0.2.2:$NP\\n" "expect:sntp: the date set from" "send:date +%s\\n" "sleep:1" \
  "send:echo server 10.0.2.2:$NP > /etc/ntp.conf\\n" "send:echo always >> /etc/ntp.conf\\n" \
  "send:date -s @1000000000\\n" "sleep:1" "send:sntp -b\\n" "sleep:4" "send:date +%s\\n" "sleep:1" \
  "send:date -s @1000000000\\n" "sleep:1" "send:sntp -p 10\\n" "expect:sntp: the date every 10 s" "sleep:4" "send:date +%s\\n" "sleep:1" \
  "send:date -s @1000000000\\n" "sleep:14" "send:date +%s\\n" "sleep:1" \
  "send:busybox pkill sntp\\n" "sleep:1" "send:date -s @1000000000\\n" "sleep:13" "send:date +%s\\n" "sleep:1" \
  "send:sntp -s\\n" "sleep:3" \
  "send:busybox wget -q -O /get3 http://10.0.2.2:$HP/hello.txt\\n" "sleep:3" "cmd:crc32 /get3" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create b 0 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:1" \
  "send:vm send b ifconfig\\n" "expect:vm1 b:         RX packets" \
  "send:vm send b ping -c 3 10.0.2.2\\n" "expect:vm1 b: rtt min" \
  "send:vm send b nslookup localhost\\n" "expect:vm1 b: Address:" "sleep:1" \
  "send:vm send b nc -w 3 10.0.2.2 $RP\\n" "sleep:8" "send:vm send b echo b-raw-done\\n" "expect:vm1 b: b-raw-done" \
  "send:vm send b hload -q -n 50 -c 4 http://10.0.2.2:$HP/hello.txt\\n" "expect:vm1 b:  100%" "sleep:1" \
  "send:vm send b nettest get 10.0.2.2 $HP /hello.txt\\n" "sleep:5" "send:vm send b echo b-get-done\\n" "expect:vm1 b: b-get-done" \
  "send:vm send b httpd -d /\\n" "expect:vm1 b: httpd: serving / on TCP port 80" "sleep:1" \
  "send:vm forward tcp 8080 b:80\\n" "expect:forwarded to b" "sleep:10" \
  "send:vm forward\\n" "expect:forward tcp 8080" "sleep:1" \
  "send:vm forward -d tcp 8080\\n" "expect:no longer forwarded" "sleep:8" \
  "send:vm forward tcp 45000 b:80\\n" "expect:no --" "sleep:1" \
  "send:vm network add lab 10.3.0.0/24\\n" "expect:vm: network lab:" \
  "send:vm net b lab\\n" "expect:vm: b on network lab" "sleep:2" \
  "send:vm send b ping -c 2 10.0.2.2\\n" "expect:vm1 b: rtt min" \
  "send:vm forward tcp 8081 b:80\\n" "expect:forwarded to b" "send:vm forward\\n" "expect:forward tcp 8081" "sleep:1" \
  "send:vm network set lab hostonly\\n" "expect:host-only" "sleep:2" \
  "send:vm send b ifconfig\\n" "expect:vm1 b: sockets open" \
  "send:vm send b ping -c 2 -W 500 10.0.2.2\\n" "expect:vm1 b: 2 packets transmitted, 0 received" \
  "send:vm send b ping -c 1 10.3.0.254\\n" "expect:vm1 b: 1 packets transmitted" \
  "send:vm forward tcp 8082 b:80\\n" "expect:no --" \
  "send:vm network\\n" "expect:MACHINES" "sleep:1" \
  "send:shutdown\\n" "sleep:30"
kill $cp 2> /dev/null; wait $cp 2> /dev/null
if [ $m = tulip ]; then lease $m "tulip 1011:0019" " (21143)"; else lease $m "e1000 8086:100e"; fi
own "$m: VM 0's ifconfig: the gateway" "        gateway 10.4.0.254  dns 10.4.0.254"
own "$m: VM 0 looks up localhost through the router" "Address: 127.0.0.1"
if [ -n "$public" ]; then
  grep -aqE "^[0-9a-f]{8} [0-9]+ /get2$" $L && ! grep -aq "^nettest: github.com" $L \
    && ok "$m: VM 0's getaddrinfo finds github.com by DNS, and nettest get connects" \
    || bad "$m: nettest get github.com ($(grep -a "^nettest: " $L | head -1))"
  n=$(grep -ac "^Address: " $L); [ "$n" -ge 2 ] && ok "$m: VM 0 looks up github.com ($(grep -a "^Address: " $L | tail -1))" || bad "$m: github.com not found"
  own "$m: VM 0's busybox nslookup finds github.com" "Address 1: [0-9]"
  has "$m: VM 0's busybox wget reaches github.com (its 301)" "HTTP/1.1 301"
else echo "  skip  a public name (the host cannot look up github.com)"; fi
own "$m: VM 0's hload: 50 requests" "Complete requests:      50"
own "$m: VM 0's hload: none failed" "Failed requests:        0"
for g in 0 1 3 5; do
  c=$(grep -aE "^[0-9a-f]{8} [0-9]+ /get$g$" $L | tail -1 | cut -d' ' -f1,2)
  case $g in 0) how="nettest get by address" ;; 1) how="nettest get by /etc/hosts' name" ;; 3) how="busybox wget" ;; 5) how="fetch over https" ;; esac
  [ -n "$c" ] && [ "$c" = "$hellocrc" ] && ok "$m: VM 0's $how: the host's file (crc32 and size $c)" \
    || bad "$m: VM 0's $how ('$c', the host's '$hellocrc')"
done
has "$m: VM 0's fetch refuses a name the certificate has not" "certificate refused: wrong-host"
own "$m: VM 0's sntp: the host's SNTP server's date" "sntp: 2030-01-01 00:00:0"
n=$(grep -acE "^18934560[0-9][0-9]$" $L); [ "$n" -ge 2 ] && ok "$m: sntp -s sets the date, and sntp -b with /etc/ntp.conf's always sets it again ($n dates)" \
  || bad "$m: sntp -s and -b: $(grep -aE "^1[0-9]{9}$" $L | tr '\n' ' ')"
# sntp -p 10: the date at once, and again 10 s on after it was set wrong; once
# pkill has stopped it, a wrong date stays wrong (2001-09-09, 12 s on)
d=$(grep -aE "^1[0-9]{9}$" $L | tr '\n' ' ')
[ "$n" -eq 4 ] && ok "$m: sntp -p 10 sets the date at once and again within its period (2030's dates: $n)" \
  || bad "$m: sntp -p 10: 2030's dates $n, not 4 ($d)"
grep -aqE "^10000000(1[0-9]|2[0-9])$" $L && ok "$m: ... and once stopped (busybox pkill sntp) it sets nothing more" \
  || bad "$m: sntp -p after pkill: no 2001 date of 12 s on ($d)"
has "b given the router" "vm1 b: net0: gateway and DNS 10.4.0.254 (the switch's router)"
has "b pings the host through NAT: 3 replies" "vm1 b: 3 packets transmitted, 3 received, 0% packet loss"
has "b looks up localhost" "vm1 b: Address: 127.0.0.1"
# b's nc printed the file, and its nettest get the other: every line, in order
printed () { python3 - $1 $L <<'EOF'
import sys
want = open(sys.argv[1]).read().split("\n")[:-1]
# a guest's line is whole, but may follow VM 0's line typed at its prompt
got = [l[l.index("vm1 b: ") + 7:] for l in open(sys.argv[2], errors="replace").read().split("\n") if "vm1 b: " in l]
for i in range(len(got)):
    if got[i:i + len(want)] == want: sys.exit(0)
sys.exit(1)
EOF
}
printed $W/raw.txt && ok "b's copy of the host's file, every line" || bad "b's copy of the host's file differs"
printed $W/www/hello.txt && ok "b's nettest get: the host's HTTP file, every line" || bad "b's nettest get: the host's HTTP file differs"
has "b's hload: 50 requests" "vm1 b: Complete requests:      50"
has "b's hload: none failed" "vm1 b: Failed requests:        0"
grep -qaF '<li><a href="bin/">bin/</a></li>' $W/curl1.out && ok "the host's curl at the forward: b's / listed" || bad "the host's curl at the forward ($(tail -1 $W/curl1.out))"
has "b's httpd served it" "vm1 b: 10.0.2.2 GET / 200"
own "vm forward: the forward listed" "forward tcp 8080 10.4.0.2:80"
own "vm forward: the router's counts" "nat flows "
grep -aE "^(nic|nat) " $L | tail -2 | sed 's/^/        /'
grep -qaF '<li><a href="bin/">' $W/curl2.out && bad "the forward taken away, but curl still reached b" || ok "the forward taken away: curl gets nothing ($(tail -1 $W/curl2.out))"
own "a port the router uses is not forwarded" "vm: forward tcp 45000: no --"
has "networks: b on lab reaches the host through NAT" "vm1 b: 2 packets transmitted, 2 received, 0% packet loss"
own "networks: a forward to b on lab" "forward tcp 8081 10.3.0.2:80"
has "networks: lab host-only, the host is not reached" "vm1 b: 2 packets transmitted, 0 received, 100% packet loss"
has "networks: host-only, its gateway still answers" "vm1 b: 1 packets transmitted, 1 received"
has "networks: b's ifconfig says host-only" "vm1 b: net0: flags=UP,BROADCAST,RUNNING  mtu 1500  (c4net, host-only"
own "networks: no forward into a host-only network" "vm: forward tcp 8082: no --"
own "networks: lab listed host-only" "lab       nat      10.3.0.0/24       10.3.0.254       host-only  b"
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "$m: a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
for m in "$@"; do
  suffix=", link up"
  case $m in e1000e) card="e1000e 8086:10d3";; e1000-82545em) card="e1000 8086:100f";; tulip) card="tulip 1011:0019"; suffix=" (21143)";; *) card="e1000 8086:";; esac
  run $m "expect:c4ix-sh" "sleep:2" \
    "send:ping -c 3 10.0.2.2\\n" "expect:rtt min" \
    "send:echo x | nc 10.0.2.2 $RP > /raw0\\n" "sleep:3" "cmd:crc32 /raw0" \
    "send:shutdown\\n" "sleep:15"
  lease $m "$card" "$suffix"
  grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "$m: a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
done
[ $fail = 0 ] && echo "test-c4pc-outside: passed" || echo "test-c4pc-outside: FAILED (the serial logs: $W/s-*.lf)"
exit $fail
