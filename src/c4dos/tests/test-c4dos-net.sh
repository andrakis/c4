#!/bin/bash
# test-c4dos-net.sh -- C4DOS's network, N0 and N1 (plan-c4dos-net.md):
# C4DOS 1.1 under libjs's cli.js, at 32 bits.
#   - the banner says 1.1, and without DEVICE=NET.SYS nothing else changes:
#     IFCONFIG says there is no network;
#   - a DEVICE= file that is not there: DOS 6's "Bad or missing";
#   - NET.SYS refuses with no CLOCK.SYS above it, and with no card, and
#     leaves nothing registered when it does;
#   - with a card (--net udp:, machine 5): its MAC and 10.4.0.6/24 in the
#     banner and in IFCONFIG; an address of one's own, IPCONFIG /RENEW
#     (IPCONFIG passing its words to IFCONFIG) and /RELEASE;
#   - with NET.SYS's idle hook the prompt reads the console without
#     blocking: every line typed is run, and the end of input still ends
#     C4DOS ("system halted").
# N1, against dosnet-peer.mjs at the cable's other end (10.4.0.254: ARP,
# ping, DNS):
#   - PING 10.4.0.254 (ARP asked, every reply), PING localhost (round
#     inside), PING of nobody (100% loss), NSLOOKUP of a name the peer
#     knows and of one it does not;
#   - the peer's pings answered by NET.SYS while C4DOS waits at A:\> (the
#     idle hook) and after.
# N2, on test-wsnet.mjs's relay (its DHCP server, gateway 10.5.0.1):
#   - NET.SYS takes the card's lease, DHCP shows it, keeps it as its own
#     (/OFF) and takes the card's again (/ON); PING reaches the gateway.
# N3, two C4DOS machines on one cable (10.4.0.6 listens, 10.4.0.7 connects):
#   - 1 MB with NC -f, counted on the other side (NC -c), and the rate;
#   - a line of text shown where it comes; a port nobody listens on refused;
#   - NETSTAT's counts.
# N3 against C4IX (its own TCP, net.c), from the tree's src/c4bb/images
# (c4ix32.c4r and disk/: make c4bb-images), or C4IX_IMAGES, a folder with
# the same (a lean worktree's copy):
#   - a round trip: C4IX's nc fetches 1 MB from C4DOS's NC -l -f, and
#     sends what it got back to C4DOS's NC -c -l, whose cksum is the file's
#     (the page's C4IX has no md5sum or cksum of its own: both ways are
#     checked at C4DOS's end). C4DOS listens both times, so it waits for
#     C4IX, which takes some seconds to boot;
#   - C4IX pings C4DOS (between the two, while C4DOS waits at its prompt).
# N3 on c4pc-host (c4pc's own engine: its card, dev.c's console), the
# tree's ./c4pc-host (32-bit words: make c4pc-host), or C4PC_HOST: C4DOS there
# (10.4.0.7) and C4DOS under cli.js (10.4.0.6) on one cable -- NET.SYS's
# banner, PING, 1 MB each way with the cksum checked at both ends.
# N4, FTP between two C4DOS machines (10.4.0.6 serves, 10.4.0.7 asks):
#   - FTPD as it starts, read-only and anonymous: ls, dir, get of 1 MB (its
#     cksum the file's), and a put refused;
#   - FTPD -w: a put that comes (to its RAM disk), and ls and size of it;
#     a 580-byte path, and another drive (B:) read and written, refused with 550;
#   and FETCH from C4IX's httpd in the C4IX leg (its 1 MB's cksum, a 404,
#   -I's headers).
# make test-c4dos-net builds c4dos32.c4r and .dosnet first.
set -u
cd "$(dirname "$0")/../../.."
T=$(mktemp -d "${TMPDIR:-/tmp}/c4dosnet.XXXXXX")
trap 'rm -rf "$T"' EXIT
fail=0
ok()  { echo "test-c4dos-net: $1 OK"; }
bad() { echo "test-c4dos-net: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -25 | sed 's/^/  /'; fail=1; }
has() { grep -qF -- "$2" <<<"$1"; }

for f in c4dos32.c4r .dosnet/NET.SYS .dosnet/ifconfig.c4r .dosnet/ipconfig.c4r .dosnet/ping.c4r .dosnet/nslookup.c4r .dosnet/dhcp.c4r .dosnet/nc.c4r .dosnet/netstat.c4r .dosnet/fetch.c4r .dosnet/ftp.c4r .dosnet/ftpd.c4r; do
  [ -f "$f" ] || { echo "test-c4dos-net: $f is missing (make test-c4dos-net builds it)"; exit 1; }
done

# a free UDP port for the card's cable (never a fixed one: gates run at once)
# Two at once, both held while they are chosen: one at a time, the second
# could be the first again once it was let go, and the two machines' cards
# would then share a port.
ports() { python3 -c 'import socket
a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); a.bind(("127.0.0.1", 0))
b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); b.bind(("127.0.0.1", 0))
print(a.getsockname()[1], b.getsockname()[1])'; }

# a disk DIR with CONFIG.SYS's lines CFG, C4DOS, NET.SYS and its programs
disk() {
  local d="$T/$1"
  rm -rf "$d"; mkdir -p "$d"
  cp c4dos32.c4r .dosnet/NET.SYS .dosnet/*.c4r "$d/"
  printf '%b' "$2" > "$d/config.sys"
  printf '@ECHO OFF\r\n' > "$d/autoexec.bat"
  # the listing C4DOS resolves names by (a floppy's c4dos.dir: src/c4dos/fs/README.md)
  (cd "$d" && ls -1) > "$d/c4dos.dir"
  grep -qx c4dos.dir "$d/c4dos.dir" || echo c4dos.dir >> "$d/c4dos.dir"
}
# disk DIR, CONFIG.SYS lines, then the commands typed; the machine's
# output. NET is cli.js's --net options, if any.
run() {
  disk "$1" "$2"
  printf '%b' "$3" | timeout 120 node libjs/cli.js -d "$T/$1" ${NET:-} "$T/$1/c4dos32.c4r" 2>&1
}

CLK='DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\n'

# 1. no NET.SYS: 1.1's banner, no network
NET= out=$(run plain "$CLK" 'VER\nIFCONFIG\nEXIT\n')
has "$out" "C4DOS version 1.1" && ok "the banner says 1.1" || bad "the banner says 1.1" "$out"
has "$out" "no network: NET.SYS is not loaded" && ok "IFCONFIG without NET.SYS says there is no network" || bad "IFCONFIG without NET.SYS" "$out"

# 2. a driver file that is not there
NET= out=$(run missing "${CLK}DEVICE=NOPE.SYS X=1\r\n" 'EXIT\n')
has "$out" "Bad or missing NOPE.SYS" && has "$out" "Error in CONFIG.SYS line 3" && ok "a missing driver: Bad or missing, and its line" || bad "a missing driver" "$out"

# 3. NET.SYS with no clock above it
NET= out=$(run noclock 'DEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=NET.SYS\r\n' 'IFCONFIG\nEXIT\n')
has "$out" "not installed: needs DEVICE=CLOCK.SYS" && ok "NET.SYS refuses without CLOCK.SYS" || bad "NET.SYS without CLOCK.SYS" "$out"
has "$out" "no network: NET.SYS is not loaded" && ok "... and leaves no table behind" || bad "a refused NET.SYS leaves no table" "$out"

# 4. NET.SYS on a machine with no card
NET= out=$(run nocard "${CLK}DEVICE=NET.SYS\r\n" 'IFCONFIG\nEXIT\n')
has "$out" "not installed: no network card" && ok "NET.SYS refuses with no card" || bad "NET.SYS with no card" "$out"
has "$out" "no network: NET.SYS is not loaded" && ok "... and IFCONFIG says there is no network" || bad "IFCONFIG after a refused NET.SYS" "$out"
has "$out" "C4DOS: system halted" && ok "... and the prompt reads to the end of input" || bad "the end of input with no hooks" "$out"

# 5. a card: machine 5 on a cable nobody is at the other end of; NET.SYS
# named twice (the disk's line, and one of one's own): the second refused,
# the first the one every check below uses
read P1 P2 < <(ports)
NET="--net udp:$P1:127.0.0.1:$P2 --net-id 5" out=$(run card "${CLK}DEVICE=NET.SYS\r\nDEVICE=NET.SYS\r\n" \
  'IFCONFIG\nIFCONFIG NET0 10.9.0.7/16 GW 10.9.0.1 DNS 10.9.0.53\nIPCONFIG /RENEW\nIPCONFIG /RELEASE\nIPCONFIG /ALL\nECHO last line\nEXIT\n')
has "$out" "installed: 52:54:00:c4:00:05  10.4.0.6/24" && ok "NET.SYS installed with the card's MAC and address" || bad "NET.SYS's banner with a card" "$out"
has "$out" "not installed: NET.SYS is loaded already" && ok "... and a second DEVICE=NET.SYS refused" || bad "a second NET.SYS" "$out"
has "$out" "inet 10.4.0.6/24 (mask 255.255.255.0), from the card" && ok "IFCONFIG shows the card's address" || bad "IFCONFIG with a card" "$out"
has "$out" "inet 10.9.0.7/16 (mask 255.255.0.0), fixed (IFCONFIG)" && has "$out" "gateway 10.9.0.1, DNS 10.9.0.53" \
  && ok "IFCONFIG sets an address, gateway and DNS of its own" || bad "IFCONFIG NET0 a.b.c.d/n GW DNS" "$out"
[ "$(grep -c 'inet 10.4.0.6/24 (mask 255.255.255.0), from the card' <<<"$out")" -ge 2 ] && ok "IPCONFIG /RENEW: the card's address again" || bad "IPCONFIG /RENEW" "$out"
has "$out" "inet none, none" && ok "IPCONFIG /RELEASE: no address" || bad "IPCONFIG /RELEASE" "$out"
has "$out" "last line" && has "$out" "C4DOS: system halted" && ok "the nonblocking prompt runs every line, and ends at the end of input" || bad "the prompt with NET.SYS's idle hook" "$out"

# 6. N1: machine 5 (10.4.0.6) and the peer (10.4.0.254) on one cable. The
# commands are typed at once; the peer starts pinging 12 s in, by when
# they are done and C4DOS waits at the prompt; EXIT comes at 20 s.
read P1 P2 < <(ports)
node src/c4dos/tests/dosnet-peer.mjs --port $P2 --to $P1 --ping-after 12000 --pings 5 > "$T/peer.log" 2>&1 &
PEER=$!
sleep 0.5
disk n1 "${CLK}DEVICE=NET.SYS\r\n"
out=$( { printf 'PING -c 3 10.4.0.254\nNSLOOKUP example.test 10.4.0.254\nNSLOOKUP nosuch.test 10.4.0.254\nPING -c 2 localhost\nPING -c 1 -W 500 10.4.0.99\nECHO commands done\n'; sleep 20; printf 'IFCONFIG\nEXIT\n'; } \
  | timeout 120 node libjs/cli.js -d "$T/n1" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/n1/c4dos32.c4r" 2>&1 )
kill $PEER 2>/dev/null; wait $PEER 2>/dev/null
peer=$(cat "$T/peer.log")
has "$out" "3 packets transmitted, 3 received, 0% packet loss" && has "$out" "bytes from 10.4.0.254: icmp_seq=3" \
  && ok "PING 10.4.0.254: ARP asked and every reply" || bad "PING 10.4.0.254" "$out
$peer"
has "$peer" "arp request from 10.4.0.6" && ok "... the peer was asked by ARP" || bad "the peer asked by ARP" "$peer"
has "$out" "Address: 192.0.2.7" && ok "NSLOOKUP example.test: the peer's DNS" || bad "NSLOOKUP example.test" "$out"
has "$out" "** cannot find nosuch.test" && ok "NSLOOKUP of a name DNS does not know" || bad "NSLOOKUP nosuch.test" "$out"
has "$out" "PING localhost (127.0.0.1)" && has "$out" "bytes from 127.0.0.1: icmp_seq=2" && ok "PING localhost: round inside" || bad "PING localhost" "$out"
has "$out" "1 packets transmitted, 0 received, 100% packet loss" && ok "PING of nobody: 100% loss" || bad "PING 10.4.0.99" "$out"
# answered at once (within 500 ms), not when the next line came: the
# prompt's idle loop, the console read without blocking
n=$(grep -cE "reply from 10\.4\.0\.6 seq [0-9]+ in [0-9]{1,3} ms" <<<"$peer")
fast=$(grep -oE "reply from 10\.4\.0\.6 seq [0-9]+ in [0-9]+ ms" <<<"$peer" | awk '$7 < 500' | wc -l)
[ "$fast" -ge 4 ] && ok "the peer's pings answered at the prompt, at once ($fast of 5 within 500 ms)" || bad "the peer's pings answered at the prompt ($fast of 5 within 500 ms, $n answered)" "$peer"
has "$out" "commands done" && has "$out" "C4DOS: system halted" && ok "... and the prompt went on to EXIT" || bad "the prompt after N1's commands" "$out"

# 7. N2: the relay's lease (test-wsnet.mjs's own relay, no internet)
disk n2 "${CLK}DEVICE=NET.SYS\r\n"
w=$(timeout 180 node libjs/tests/test-wsnet.mjs --c4dos "$T/n2" 2>&1)
for what in "the card leases its address" "DHCP shows the lease, its gateway and DNS" "PING reaches the gateway through the relay" \
            "DHCP /OFF keeps it as its own" "DHCP /ON, the card's again"; do
  grep -qF "ok    C4DOS: $what" <<<"$w" && ok "on the relay: $what" || bad "on the relay: $what" "$w"
done

# 8. N3: TCP between two C4DOS machines. A listens twice (a count, then a
# line); B sends 1 MB, waits with PING, sends the line, tries a port A
# does not listen on. A's EXIT comes once B has ended.
read P1 P2 < <(ports)
disk n3a "${CLK}DEVICE=NET.SYS\r\n"
disk n3b "${CLK}DEVICE=NET.SYS\r\n"
head -c 1048576 /dev/urandom > "$T/n3b/BIG.BIN"
printf 'hello over tcp\r\n' > "$T/n3b/HELLO.TXT"
(cd "$T/n3b" && ls -1) > "$T/n3b/c4dos.dir"
( { printf 'NC -v -d -c -l 7000\nNC -d -l 7001\nNETSTAT\n'; sleep 60; printf 'EXIT\n'; } \
  | timeout 150 node libjs/cli.js -d "$T/n3a" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/n3a/c4dos32.c4r" > "$T/n3a.out" 2>&1 ) &
A=$!
sleep 1
b=$(printf 'NC -v -f BIG.BIN 10.4.0.6 7000\nPING -c 3 -i 1000 10.4.0.6\nNC -f HELLO.TXT 10.4.0.6 7001\nNC 10.4.0.6 7999\nNETSTAT\nEXIT\n' \
  | timeout 150 node libjs/cli.js -d "$T/n3b" --net udp:$P2:127.0.0.1:$P1 --net-id 6 "$T/n3b/c4dos32.c4r" 2>&1)
wait $A
a=$(cat "$T/n3a.out")
has "$a" "0 bytes sent, 1048576 received" && ok "TCP: 1 MB from one C4DOS to another, every byte" || bad "TCP: 1 MB across" "$a
--- B:
$b"
has "$b" "1048576 bytes sent" && ok "... the sender says so too" || bad "the 1 MB sender" "$b"
sum8=$(printf '%08x' "$(cksum < "$T/n3b/BIG.BIN" | cut -d' ' -f1)")
has "$a" "cksum of what came: $sum8 1048576" && ok "... and its cksum is the file's" || bad "the 1 MB's cksum ($sum8)" "$a"
rate=$(grep -o "1048576 received in [0-9]* ms ([0-9]* KB/s)" <<<"$a" | head -1)
[ -n "$rate" ] && echo "test-c4dos-net: (1 MB: $rate)"
has "$a" "hello over tcp" && ok "TCP: a line shown where it came" || bad "TCP: the line across" "$a"
has "$b" "port 7999: refused" && ok "TCP: a port nobody listens on, refused" || bad "TCP: refused" "$b"
has "$a" "TCP: " && grep -q "segments sent" <<<"$a" && ok "NETSTAT's counts" || bad "NETSTAT" "$a"

# 9. N3 against C4IX: C4DOS 10.4.0.6, C4IX 10.4.0.7
I=${C4IX_IMAGES:-src/c4bb/images}
if [ -n "$I" ] && [ -f "$I/c4ix32.c4r" ] && [ -d "$I/disk" ]; then
  read P1 P2 < <(ports)
  disk n3x "${CLK}DEVICE=NET.SYS\r\n"
  head -c 1048576 /dev/urandom > "$T/n3x/BIG.BIN"
  (cd "$T/n3x" && ls -1) > "$T/n3x/c4dos.dir"
  sum=$(printf '%08x' "$(cksum < "$T/n3x/BIG.BIN" | cut -d' ' -f1)")
  # C4DOS listens with the file, then for it back; C4IX fetches it, pings
  # (C4DOS at its prompt meanwhile, then listening again), sends it back
  ( { printf 'NC -v -f BIG.BIN -l 7000\nNC -v -d -c -l 7001\nPING -c 3 10.4.0.7\nFETCH -q -v http://10.4.0.7:8080/in.bin\nFETCH http://10.4.0.7:8080/nope\nFETCH -I http://10.4.0.7:8080/in.bin\nNETSTAT\n'; sleep 150; printf 'EXIT\n'; } \
    | timeout 300 node libjs/cli.js -d "$T/n3x" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/n3x/c4dos32.c4r" > "$T/n3x.out" 2>&1 ) &
  D=$!
  x=$(printf 'nc 10.4.0.6 7000 > /tmp/in.bin < /dev/null\nping -c 3 10.4.0.6\nnc 10.4.0.6 7001 < /tmp/in.bin\nhttpd -p 8080 -d /tmp\nping -c 20 10.4.0.6\nexit\n' \
    | timeout 300 node libjs/cli.js --mmu -d "$I/disk" --net udp:$P2:127.0.0.1:$P1 --net-id 6 "$I/c4ix32.c4r" 2>&1)
  kill $D 2>/dev/null; wait $D 2>/dev/null
  d=$(cat "$T/n3x.out")
  has "$d" "1048576 bytes sent, 0 received" && ok "TCP: 1 MB from C4DOS's NC -l -f to C4IX's nc" || bad "TCP: C4DOS to C4IX" "$d
--- C4IX:
$x"
  rate=$(grep -o "1048576 bytes sent, 0 received in [0-9]* ms ([0-9]* KB/s)" <<<"$d" | head -1)
  [ -n "$rate" ] && echo "test-c4dos-net: (C4DOS to C4IX, 1 MB: $rate)"
  has "$d" "0 bytes sent, 1048576 received" && has "$d" "cksum of what came: $sum 1048576" \
    && ok "TCP: ... and back from C4IX's nc to C4DOS's NC -c: every byte, the file's cksum both ways" || bad "TCP: C4IX back to C4DOS (cksum $sum)" "$d
--- C4IX:
$x"
  rate=$(grep -o "0 bytes sent, 1048576 received in [0-9]* ms ([0-9]* KB/s)" <<<"$d" | head -1)
  [ -n "$rate" ] && echo "test-c4dos-net: (C4IX to C4DOS, 1 MB: $rate)"
  has "$x" "3 packets transmitted, 3 received" && ok "C4IX pings C4DOS" || bad "C4IX pings C4DOS" "$x"
  has "$d" "FETCH: 1048576 bytes in" && has "$d" "cksum $sum 1048576" && ok "FETCH: 1 MB from C4IX's httpd, its cksum the file's" || bad "FETCH from C4IX's httpd ($sum)" "$d"
  rate=$(grep -o "FETCH: 1048576 bytes in [0-9]* ms ([0-9]* KB/s)" <<<"$d" | head -1)
  [ -n "$rate" ] && echo "test-c4dos-net: ($rate)"
  has "$d" "/nope: HTTP 404" && ok "FETCH: a 404 said so" || bad "FETCH: a 404" "$d"
  has "$d" "Content-Length: 1048576" && ok "FETCH -I: the headers" || bad "FETCH -I" "$d"
else
  echo "test-c4dos-net: SKIP the C4IX leg (no $I/c4ix32.c4r and $I/disk: make c4bb-images, or C4IX_IMAGES)"
fi

# 10. N3 on c4pc-host: C4DOS there is 10.4.0.7, C4DOS under cli.js 10.4.0.6
H=${C4PC_HOST:-./c4pc-host}
if [ -n "$H" ] && [ -x "$H" ]; then
  read P1 P2 < <(ports)
  disk n3h1 "${CLK}DEVICE=NET.SYS\r\n"
  disk n3h2 "${CLK}DEVICE=NET.SYS\r\n"
  head -c 1048576 /dev/urandom > "$T/n3h2/BIG.BIN"
  head -c 1048576 /dev/urandom > "$T/n3h1/BACK.BIN"
  (cd "$T/n3h1" && ls -1) > "$T/n3h1/c4dos.dir"
  (cd "$T/n3h2" && ls -1) > "$T/n3h2/c4dos.dir"
  up=$(printf '%08x' "$(cksum < "$T/n3h2/BIG.BIN" | cut -d' ' -f1)")
  down=$(printf '%08x' "$(cksum < "$T/n3h1/BACK.BIN" | cut -d' ' -f1)")
  # cli.js listens for c4pc-host's 1 MB, then sends its own to it
  ( { printf 'NC -v -d -c -l 7000\nNC -v -f BACK.BIN -l 7001\n'; sleep 90; printf 'EXIT\n'; } \
    | timeout 200 node libjs/cli.js -d "$T/n3h1" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/n3h1/c4dos32.c4r" > "$T/n3h1.out" 2>&1 ) &
  D=$!
  sleep 1
  h=$(printf 'PING -c 3 10.4.0.6\nNC -v -f BIG.BIN 10.4.0.6 7000\nPING -c 2 10.4.0.6\nNC -v -d -c 10.4.0.6 7001\nNETSTAT\nEXIT\n' \
    | timeout 200 "$H" -hz 200 -d "$T/n3h2" --net udp:$P2:127.0.0.1:$P1 --net-id 6 "$T/n3h2/c4dos32.c4r" 2>&1)
  kill $D 2>/dev/null; wait $D 2>/dev/null
  c=$(cat "$T/n3h1.out")
  has "$h" "installed: 52:54:00:c4:00:06  10.4.0.7/24" && ok "c4pc-host: NET.SYS finds the card" || bad "c4pc-host: NET.SYS's card" "$h"
  has "$h" "3 packets transmitted, 3 received" && ok "c4pc-host: PING across the cable" || bad "c4pc-host: PING" "$h"
  has "$c" "cksum of what came: $up 1048576" && ok "c4pc-host: 1 MB to cli.js, its cksum the file's" || bad "c4pc-host: 1 MB to cli.js ($up)" "$c
--- c4pc-host:
$h"
  has "$h" "cksum of what came: $down 1048576" && ok "c4pc-host: 1 MB from cli.js, its cksum the file's" || bad "c4pc-host: 1 MB from cli.js ($down)" "$h
--- cli.js:
$c"
  rate=$(grep -o "1048576 bytes sent, 0 received in [0-9]* ms ([0-9]* KB/s)" <<<"$h" | head -1)
  [ -n "$rate" ] && echo "test-c4dos-net: (c4pc-host to cli.js, 1 MB: $rate)"
  rate=$(grep -o "0 bytes sent, 1048576 received in [0-9]* ms ([0-9]* KB/s)" <<<"$h" | head -1)
  [ -n "$rate" ] && echo "test-c4dos-net: (cli.js to c4pc-host, 1 MB: $rate)"
else
  echo "test-c4dos-net: SKIP the c4pc-host leg (no $H: make c4pc-host, or C4PC_HOST)"
fi

# 11. N4: FTP between two C4DOS machines. A serves twice (read-only, then
# -w); B logs in twice, from scripts, PINGing between.
read P1 P2 < <(ports)
RAM='DEVICE=RAMDISK.SYS SIZE=4194304\r\n'
# A has a second drive, B: (writable, cli.js's -w), with a file on it:
# FTPD serves A:'s root, and must not reach B:
disk n4a "${CLK}${RAM}DEVICE=DRIVES.SYS\r\nDEVICE=NET.SYS\r\n"
mkdir -p "$T/n4home"
printf 'secret on B:\r\n' > "$T/n4home/SECRET.TXT"
printf 'SECRET.TXT\nc4dos.dir\n' > "$T/n4home/c4dos.dir"
disk n4b "${CLK}${RAM}DEVICE=NET.SYS\r\n"
head -c 1048576 /dev/urandom > "$T/n4a/BIG.BIN"
printf 'hello over ftp\r\n' > "$T/n4b/HELLO.TXT"
printf 'open 10.4.0.6\r\nanonymous\r\nguest\r\nls\r\ndir\r\nget BIG.BIN\r\ncksum BIG.BIN\r\nput HELLO.TXT\r\nbye\r\n' > "$T/n4b/FTP1.TXT"
# the writable session also tries what FTPD must refuse: a path far past
# its buffers (580 bytes), and another drive (B:, which A has), read and written
LONG=$(printf 'A%.0s' $(seq 580))
printf 'open 10.4.0.6\r\nanonymous\r\nguest\r\nput HELLO.TXT\r\nquote RETR /%s\r\nget B:\\SECRET.TXT S.TXT\r\nput HELLO.TXT B:\\X.TXT\r\nget B:\\X.TXT S2.TXT\r\nls\r\nsize HELLO.TXT\r\nbye\r\n' "$LONG" > "$T/n4b/FTP2.TXT"
(cd "$T/n4a" && ls -1) > "$T/n4a/c4dos.dir"
(cd "$T/n4b" && ls -1) > "$T/n4b/c4dos.dir"
sum4=$(printf '%08x' "$(cksum < "$T/n4a/BIG.BIN" | cut -d' ' -f1)")
( { printf 'FTPD -n 1\nFTPD -w -n 1\n'; sleep 60; printf 'EXIT\n'; } \
  | timeout 150 node libjs/cli.js -d "$T/n4a" -w "$T/n4home" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/n4a/c4dos32.c4r" > "$T/n4a.out" 2>&1 ) &
A=$!
sleep 1
f=$(printf 'FTP -s:FTP1.TXT\nPING -c 3 10.4.0.6\nFTP -s:FTP2.TXT\nEXIT\n' \
  | timeout 150 node libjs/cli.js -d "$T/n4b" --net udp:$P2:127.0.0.1:$P1 --net-id 6 "$T/n4b/c4dos32.c4r" 2>&1)
kill $A 2>/dev/null; wait $A 2>/dev/null
a=$(cat "$T/n4a.out")
has "$a" "anyone may log in (anonymous), read-only" && ok "FTPD: anonymous and read-only as it starts" || bad "FTPD's start" "$a"
has "$f" "230 Login successful." && ok "FTP: an anonymous login" || bad "FTP's login" "$f
--- FTPD:
$a"
grep -qx "BIG.BIN" <<<"$(tr -d '\r' <<<"$f")" && has "$f" "-rw-r--r-- 1 dos dos" && ok "FTP: ls and dir" || bad "FTP: ls and dir" "$f"
has "$f" "ftp: 1048576 bytes received" && has "$f" "cksum $sum4 1048576 BIG.BIN" && ok "FTP: get of 1 MB, its cksum the file's" || bad "FTP: get ($sum4)" "$f
--- FTPD:
$a"
rate=$(grep -o "ftp: 1048576 bytes received in [0-9]* ms ([0-9]* KB/s)" <<<"$f" | head -1)
[ -n "$rate" ] && echo "test-c4dos-net: ($rate)"
has "$f" "550 Permission denied" && ok "FTP: put refused by a read-only FTPD" || bad "FTP: the read-only put" "$f"
has "$f" "ftp: 16 bytes sent" && has "$a" "FTPD: received /HELLO.TXT, 16 bytes" && ok "FTP: put to FTPD -w" || bad "FTP: put" "$f
--- FTPD:
$a"
grep -qx "HELLO.TXT" <<<"$(tr -d '\r' <<<"$f")" && has "$f" "213 16" && ok "FTP: ls and size see it" || bad "FTP: ls and size of the put" "$f"
[ "$(grep -c '^550 No such file.' <<<"$(tr -d '\r' <<<"$f")")" -ge 2 ] && ! has "$f" "ftp: 14 bytes received" && ! has "$f" "ftp: 16 bytes received" && ok "FTPD: a 580-byte path and B:\\ refused (550), and the session goes on" || bad "FTPD: an over-long path, or B:\\, not refused" "$f"
grep -q '^550 Permission denied.$' <<<"$(tr -d '\r' <<<"$f")" && [ ! -e "$T/n4home/X.TXT" ] && ! grep -qi "received.*X.TXT" <<<"$a" && ok "FTPD -w: a put to B:\\ refused, nothing written there" || bad "FTPD -w: the put to B:\\" "$f
--- FTPD:
$a"

[ $fail = 0 ] && echo "test-c4dos-net: all passed" || echo "test-c4dos-net: FAILED"
exit $fail
