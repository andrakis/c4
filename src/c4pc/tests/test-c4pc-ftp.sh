#!/bin/bash
# test-c4pc-ftp.sh -- FTP to a C4IX machine from a real client (docs/
# c4pc-network.md "Copying files: FTP", make test-c4pc-ftp): c4pc.elf --hv
# in QEMU with KVM, VM 0 bridged onto QEMU's user network
# (--control-bridge, as GRUB's bridged entry is: its own lease from slirp),
# driven over COM1 (qser.py). On the host, src/c4pc/tests/ftpcheck.py is the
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
#   - binary and big (a duke3d.grp of random bytes, 44,348,015 of them,
#     TYPE I): up in PASV, in PORT and as WinSCP sends one (NAME.filepart,
#     then a rename), each fetched back to the host's CRC-32; into RAM
#     (where a second such file, or a cp of one, stopped at 32 MB: vfs.c's
#     vn_grow) and onto an ext2 disk (hd0, its double indirect blocks).
#     In the machine: crc32 of each, cp (C4IX's, and Busybox's) to another
#     file, RAM to ext2, all the host's CRC-32, again after a remount, and
#     the host's debugfs reads the disk's copies the same
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM and python3.
#   QEMU=path    the emulator   SMP=N   the PC's processors (default 2)
#   PORT=N       the host's ports N+1.. forwarded to the servers (default
#                30000 + PID % 2000; the data ports are found free)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/ftp; mkdir -p $W; rm -f $W/*.done $W/client.log
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-ftp: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "FTP in QEMU (no qemu-system-x86_64 with KVM)"; fi
CP=${PORT:-$((30000 + $$ % 2000))}

# the big file: Duke Nukem 3D's GRP's size, random bytes
BIGCRC=$(python3 -c 'import os,sys,zlib; d=os.urandom(44348015); open(sys.argv[1],"wb").write(d); print("%08x %d" % (zlib.crc32(d), len(d)))' $W/big.bin)
rm -f $W/ser.sock $W/mon.sock $W/s.txt $W/hd.img; truncate -s 1G $W/hd.img
timeout 2400 "$Q" -accel kvm -cpu host -smp ${SMP:-2} -m ${QEMU_MEM:-1536} -machine pc,vmport=off -display none -no-reboot \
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
  timeout 600 python3 src/c4pc/tests/ftpcheck.py $W/mon.sock $ip $((CP + n)) $tag "$@" >> $W/client.log 2>&1
  touch $W/c$n.done
}
( client 1 21 nommu 'tcpsvd: listening on' 1
  client 2 2121 mmu 'tcpsvd: listening on' 2
  client 3 21 ftpserver '^ftpserver: serving /srv3 on port 21,' 1
  client 4 2200 anon-ro '^ftpserver: serving /srv3 on port 2200,' 1 anonymous guest ro
  client 5 2300 big-ram '^ftpserver: serving /srv4 on port 2300,' 1 root secret big $W/big.bin
  client 6 2400 big-ext2 '^ftpserver: serving /vm/srv on port 2400,' 1 root secret big $W/big.bin ) &
cl=$!
# a command whose end is waited for, its next prompt (qser's cmd: crc32 of
# 132 MB takes a while, and an expect on its path matched its own echo)
run () { local -n steps=$1; steps+=("cmd:$2"); }
inram=(); onext2=()
# (three 44 MB RAM files leave some 58 MB of 260: a crc32 that reads a
# file whole, as the images' did before 2026-12-10, stalls the machine.
# winscp.bin's bytes the client fetched back already: it goes first)
run inram "free"
run inram "rm /srv4/winscp.bin"
run inram "crc32 /srv4/pasv.bin"
run inram "crc32 /srv4/port.bin"
run inram "rm /srv4/port.bin"
run inram "cp /srv4/pasv.bin /srv4/cp.bin"
run inram "crc32 /srv4/cp.bin"
run inram "rm /srv4/cp.bin"
run inram "mkfs hd0"
run inram "mkdir /vm"
run inram "mount hd0 /vm"
run inram "mkdir /vm/srv"
run inram "cp /srv4/pasv.bin /vm/fromram.bin"
run inram "rm /srv4/pasv.bin"
run inram "crc32 /vm/fromram.bin"
run onext2 "crc32 /vm/srv/pasv.bin /vm/srv/port.bin /vm/srv/winscp.bin"
run onext2 "cp /vm/srv/pasv.bin /vm/cp.bin"
run onext2 "busybox cp /vm/srv/port.bin /vm/bbcp.bin"
run onext2 "crc32 /vm/cp.bin /vm/bbcp.bin"
run onext2 "umount /vm"
run onext2 "mount hd0 /vm"
run onext2 "crc32 /vm/srv/winscp.bin /vm/cp.bin /vm/bbcp.bin /vm/fromram.bin"
run onext2 "umount /vm"
QSER_T=${QSER_T:-600} python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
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
  "send:mkdir /srv4\\n" "send:ftpserver -p 2300 /srv4\\n" "expect:stop it with" \
  "until:900:$W/c5.done" "send:ftpserver stop\\n" "expect:stopped" "sleep:1" \
  "${inram[@]}" \
  "send:ftpserver -p 2400 /vm/srv\\n" "expect:stop it with" \
  "until:900:$W/c6.done" "send:ftpserver stop\\n" "expect:stopped" "sleep:1" \
  "${onext2[@]}" \
  "send:shutdown\\n" "sleep:10" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
kill $cl 2> /dev/null; wait $cl 2> /dev/null
# the disk's copies as the host's debugfs reads them
dbgcrc=
if command -v debugfs > /dev/null; then
  for f in /srv/pasv.bin /srv/port.bin /srv/winscp.bin /cp.bin /bbcp.bin /fromram.bin; do
    rm -f $W/dump.bin
    debugfs -R "dump $f $W/dump.bin" $W/hd.img > /dev/null 2>&1
    dbgcrc="$dbgcrc$f $( [ -f $W/dump.bin ] && python3 -c 'import sys,zlib; d=open(sys.argv[1],"rb").read(); print("%08x %d" % (zlib.crc32(d), len(d)))' $W/dump.bin)
"
  done
fi
rm -f $W/hd.img $W/dump.bin $W/big.bin
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
ip=$(grep -aoE "DHCP for vm0 control: 10\.0\.2\.[0-9]+" $L | head -1 | sed 's/.*: //')
[ -n "$ip" ] && ok "the control's own lease ($ip)" || bad "the control's lease"
has "ftpserver serves, and says how" "ftpserver: serving /srv3 on port 2100, uploads allowed, logins by password (Busybox ftpd, the MMU build"
has "... at the machine's address" "  connect to ftp://$ip:2100/ as a user with a password"
has "... bridged: the LAN reaches it" "(this machine is bridged onto the PC's LAN"
has "... root with no password: said" "NOTE: root has no password"
has "a second on its port refused" "ftpserver: already serving on port 2100"
has "a folder not there refused" "ftpserver: /nowhere: no such folder"
has "ftpserver status lists it" "ftpserver: port 2100, task "
has "ftpserver stop stops it" "ftpserver: stopped the one on port 2100"
has "ftpserver on port 21: ftp://ADDRESS/" "  connect to ftp://$ip/ as a user with a password"
has "ftpserver -r -a: read-only and anonymous, said" "ftpserver: serving /srv3 on port 2200, read-only, logins by password or anonymous"
has "ftpserver status: none at the end" "ftpserver: none running"
for t in nommu mmu ftpserver anon-ro big-ram big-ext2; do
  grep -a "^$t: " $W/client.log | grep -v "^$t: | \|^$t: FEAT\|^$t: SYST\|^$t: the control" | sed 's/^/    /'
  grep -qa "^$t: passed" $W/client.log && ok "$t: the client's checks passed" || bad "$t: the client's checks"
done
# the big file in the machine: crc32's "CRC SIZE PATH", the host's CRC and size
same () { grep -qaxF -- "$BIGCRC $2" $L && ok "$1" || bad "$1 ($(grep -a " $2\$" $L | head -1), the host's $BIGCRC)"; }
same "in RAM: the PASV upload, crc32 in the machine" /srv4/pasv.bin
same "in RAM: the PORT upload" /srv4/port.bin
same "in RAM: cp to a second 44 MB RAM file" /srv4/cp.bin
same "cp from RAM onto ext2" /vm/fromram.bin
same "on ext2: the PASV upload" /vm/srv/pasv.bin
same "on ext2: the PORT upload" /vm/srv/port.bin
same "on ext2: cp" /vm/cp.bin
same "on ext2: Busybox's cp" /vm/bbcp.bin
n=$(grep -acxF -- "$BIGCRC /vm/fromram.bin" $L)
[ "$n" -ge 2 ] && grep -qaxF -- "$BIGCRC /vm/srv/winscp.bin" $L && ok "on ext2, after a remount: the same" || bad "on ext2, after a remount ($n)"
grep -qa "no room" $L && { bad "a file ran out of room:"; grep -a "no room" $L | head -3; }
if [ -n "$dbgcrc" ]; then
  n=$(printf '%s' "$dbgcrc" | grep -c " $BIGCRC\$")
  [ "$n" = 6 ] && ok "the host's debugfs reads the disk's six copies the same" || { bad "debugfs's copies ($n of 6 the host's)"; printf '%s' "$dbgcrc"; }
fi
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && echo "test-c4pc-ftp: passed" || echo "test-c4pc-ftp: FAILED (the serial log: $W/s.lf, the client's: $W/client.log)"
exit $fail
