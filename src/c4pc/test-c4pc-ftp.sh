#!/bin/bash
# test-c4pc-ftp.sh -- FTP to a C4IX machine from a real client (docs/
# c4pc-network.md "Copying files: FTP", make test-c4pc-ftp): c4pc.elf --hv
# in QEMU with KVM, VM 0 bridged onto QEMU's user network
# (--control-bridge, as GRUB's bridged entry is: its own lease from slirp),
# driven over COM1 (qser.py). On the host, src/c4pc/ftpcheck.py is the
# client: Python's ftplib, which talks as WinSCP and FileZilla do (PASV,
# EPSV, PORT, LIST, NLST, MKD, STOR, RETR, SIZE, CWD, DELE, RNFR/RNTO),
# each data port the server names forwarded to it through QEMU's monitor.
#   - ftpserver before root has a password: it serves, and says so; a
#     second on the same port refused; a folder not there refused;
#     ftpserver status lists it, ftpserver stop stops it
#   - Busybox's tcpsvd and ftpd started by hand, as docs/c4pc-network.md
#     says, NOMMU's and the MMU's: root's login; PASV's 227 names the
#     machine's address (it said 0.0.0.0: getsockname of a listener);
#     LIST in ls -l's form with owner and group (it had neither, and
#     WinSCP showed no files), the folder and file made seen with their
#     sizes; every byte back over PASV, EPSV and PORT
#   - ftpserver on port 21 (the MMU's Busybox, chosen by itself): the
#     same checks, and it names the lease to connect to; then ftpserver
#     -r -a: anonymous logins, read-only (STOR and MKD refused)
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM (~/opt/pctools) and python3.
#   QEMU=path    the emulator   SMP=N   the PC's processors (default 2)
#   PORT=N       the host's ports N+1.. forwarded to the servers (default
#                30000 + PID % 2000; the data ports are found free)
set -u
cd "$(dirname "$0")/../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/ftp; mkdir -p $W; rm -f $W/*.done $W/client.log
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-ftp: $f is not built (make c4pc.iso)"; exit 1; }
done
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then echo "  skip  FTP in QEMU (no qemu-system-x86_64 with KVM)"; exit 0; fi
CP=${PORT:-$((30000 + $$ % 2000))}

rm -f $W/ser.sock $W/mon.sock $W/s.txt $W/hd.img; truncate -s 512M $W/hd.img
timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-2} -m 1536 -machine pc,vmport=off -display none -no-reboot \
  -netdev user,id=n0 -device e1000,netdev=n0 \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 --control-bridge -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
# one client: once the serial log has the K-th line PAT, the server's
# control port PORT forwarded from host port CP+N, then ftpcheck.py
client () {
  local n=$1 port=$2 tag=$3 pat=$4 k=$5; shift 5
  for i in $(seq 900); do c=$(grep -ac "$pat" $W/s.txt 2>/dev/null); [ "${c:-0}" -ge $k ] && break; sleep 1; done
  ip=$(grep -aoE "DHCP for vm0 control: 10\.0\.2\.[0-9]+" $W/s.txt | head -1 | sed 's/.*: //')
  echo "$tag: the control's lease, $ip" >> $W/client.log
  python3 - $W/mon.sock "hostfwd_add n0 tcp:127.0.0.1:$((CP + n))-$ip:$port" <<'EOF' >> $W/client.log
import socket, sys, time
m = socket.socket(socket.AF_UNIX); m.connect(sys.argv[1]); time.sleep(0.3); m.recv(65536)
m.send(sys.argv[2].encode() + b"\n"); time.sleep(0.5); m.recv(65536)
EOF
  timeout 600 python3 src/c4pc/ftpcheck.py $W/mon.sock $ip $((CP + n)) $tag "$@" >> $W/client.log 2>&1
  touch $W/c$n.done
}
( client 1 21 nommu 'tcpsvd: listening on' 1
  client 2 2121 mmu 'tcpsvd: listening on' 2
  client 3 21 ftpserver '^ftpserver: serving /srv3 on port 21,' 1
  client 4 2200 anon-ro '^ftpserver: serving /srv3 on port 2200,' 1 anonymous guest ro ) &
cl=$!
QSER_T=300 python3 src/c4pc/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /srv\\n" "send:mkdir /srv2\\n" "send:mkdir /srv3\\n" "sleep:1" \
  "send:ftpserver -p 2100 /srv3\\n" "expect:stop it with" "sleep:1" \
  "send:ftpserver -p 2100 /srv3\\n" "expect:already serving" "sleep:1" \
  "send:ftpserver /nowhere\\n" "expect:no such folder" "sleep:1" \
  "send:ftpserver status\\n" "expect:port 2100, task" "sleep:1" \
  "send:ftpserver stop\\n" "expect:stopped the one on port 2100" "sleep:1" \
  "send:ftpserver status\\n" "expect:none running" "sleep:1" \
  "send:busybox passwd\\n" "expect:New password:" "sleep:1" "send:secret\\n" "expect:Retype" "sleep:1" "send:secret\\n" \
  "expect:changed" "sleep:1" \
  "send:/usr/busybox/bin/tcpsvd -vE 0 21 /usr/busybox/bin/ftpd -w /srv &\\n" "sleep:3" \
  "until:700:$W/c1.done" "send:kill %1\\n" "sleep:2" \
  "send:/usr/busybox/mmu/bin/tcpsvd -vE 0 2121 /usr/busybox/mmu/bin/ftpd -w /srv2 &\\n" "sleep:3" \
  "until:700:$W/c2.done" "send:kill %1\\n" "sleep:2" \
  "send:ftpserver /srv3\\n" "expect:stop it with" \
  "until:700:$W/c3.done" "send:ftpserver stop\\n" "expect:stopped" "sleep:1" \
  "send:ftpserver -r -a -p 2200 /srv3\\n" "expect:stop it with" \
  "until:700:$W/c4.done" "send:ftpserver status\\n" "expect:port 2200, task" "sleep:1" \
  "send:ftpserver stop -p 2200\\n" "expect:stopped" "sleep:1" \
  "send:ftpserver status\\n" "expect:none running" "sleep:1" \
  "send:shutdown\\n" "sleep:10" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
kill $cl 2> /dev/null; wait $cl 2> /dev/null
rm -f $W/hd.img
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
ip=$(grep -aoE "DHCP for vm0 control: 10\.0\.2\.[0-9]+" $L | head -1 | sed 's/.*: //')
[ -n "$ip" ] && ok "the control's own lease ($ip)" || bad "the control's lease"
has "ftpserver serves, and says how" "ftpserver: serving /srv3 on port 2100, uploads allowed, logins as root (Busybox ftpd, the MMU build"
has "... at the machine's address" "  connect to ftp://$ip:2100/ as root"
has "... bridged: the LAN reaches it" "(this machine is bridged onto the PC's LAN"
has "... root with no password: said" "NOTE: root has no password"
has "a second on its port refused" "ftpserver: already serving on port 2100"
has "a folder not there refused" "ftpserver: /nowhere: no such folder"
has "ftpserver status lists it" "ftpserver: port 2100, task "
has "ftpserver stop stops it" "ftpserver: stopped the one on port 2100"
has "ftpserver on port 21: ftp://ADDRESS/" "  connect to ftp://$ip/ as root"
has "ftpserver -r -a: read-only and anonymous, said" "ftpserver: serving /srv3 on port 2200, read-only, logins as root or anonymous"
has "ftpserver status: none at the end" "ftpserver: none running"
for t in nommu mmu ftpserver anon-ro; do
  grep -a "^$t: " $W/client.log | grep -v "^$t: | \|^$t: FEAT\|^$t: SYST\|^$t: the control" | sed 's/^/    /'
  grep -qa "^$t: passed" $W/client.log && ok "$t: the client's checks passed" || bad "$t: the client's checks"
done
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && echo "test-c4pc-ftp: passed" || echo "test-c4pc-ftp: FAILED (the serial log: $W/s.lf, the client's: $W/client.log)"
exit $fail
