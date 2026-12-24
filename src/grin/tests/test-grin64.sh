#!/bin/bash
# test-grin64: grin, its applications and C4DOS's network at 64 bits
# (plan-c4dos-net.md N5b; the user's D7: "it should work there too").
# 64-bit C4DOS (c4dos-clock.c4r) on c4pc-host64w, with a 32-bit C4DOS under
# cli.js on the cable (--net udp:), as test-c4dos-net's c4pc-host leg:
#   1. at the prompt: NET.SYS finds the card; FTP gets 1 MB from the peer's
#      FTPD (-r: until it listens), its cksum the file's, and puts it back,
#      every byte; PING; NETSTAT;
#   2. grin on c4pc-host64w's display: Program Manager and its groups,
#      PROGMAN.INI written to B:; Calculator; File Transfer gets a file
#      from the peer's FTPD and puts one to it, every byte; Ping.
# The display's script waits on what is drawn (c4pc-host's wait and
# clicktext events), never on a time or a place: --net runs on the wall
# clock, and a loaded machine is slower.
# C4PC_HOST64W: the host (the tree's ./c4pc-host64w).
set -u
cd "$(dirname "$0")/../../.."
T=$(mktemp -d "${TMPDIR:-/tmp}/grin64.XXXXXX")
PEER=
# GRIN64_KEEP=1: the scratch kept, its path said
trap '[ -n "$PEER" ] && kill $PEER 2> /dev/null; if [ -n "${GRIN64_KEEP:-}" ]; then echo "test-grin64: kept $T"; else rm -rf "$T"; fi' EXIT
fail=0
ok()  { echo "test-grin64: $1 OK"; }
bad() { echo "test-grin64: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -25 | sed 's/^/  /'; fail=1; }
has() { grep -qF -- "$2" <<<"$1"; }
H=${C4PC_HOST64W:-./c4pc-host64w}
for f in "$H" c4dos-clock.c4r c4dos32.c4r .grin64/grin.c4r .grinapp64/calc.c4r .grinapp64/nftp.c4r .grinapp64/nping.c4r \
         .dosnet64/NET.SYS .dosnet64/ftp.c4r .dosnet64/ping.c4r .dosnet64/netstat.c4r .dosnet64/ifconfig.c4r \
         .dosnet/NET.SYS .dosnet/ftpd.c4r; do
  [ -e "$f" ] || { echo "test-grin64: $f is missing (make test-grin64 builds it)"; exit 1; }
done
ports() { python3 -c 'import socket
a = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); a.bind(("127.0.0.1", 0))
b = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); b.bind(("127.0.0.1", 0))
print(a.getsockname()[1], b.getsockname()[1])'; }
list() { (cd "$1" && ls -1 | grep -v '^c4dos.dir$'; echo c4dos.dir) > "$1/c4dos.dir"; }

# the peer: 32-bit C4DOS under cli.js, 10.4.0.6, serving its B: ($T/pb) by
# FTPD, writable, one session; then at the prompt, which answers pings
peer() {   # peer AUTOEXEC-LINE
  rm -rf "$T/p" "$T/pb"; mkdir -p "$T/p" "$T/pb"
  cp c4dos32.c4r .dosnet/NET.SYS .dosnet/ftpd.c4r "$T/p/"
  printf 'DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=DRIVES.SYS HOME=B:\r\nDEVICE=NET.SYS\r\n' > "$T/p/config.sys"
  printf '@ECHO OFF\r\n%s\r\n' "$1" > "$T/p/autoexec.bat"
  list "$T/p"
}
peer_go() {
  ( sleep 600 | timeout 600 node libjs/cli.js -d "$T/p" -w "$T/pb" --net udp:$P1:127.0.0.1:$P2 --net-id 5 "$T/p/c4dos32.c4r" > "$T/peer.out" 2>&1 ) &
  PEER=$!
}
peer_stop() { kill $PEER 2> /dev/null; wait $PEER 2> /dev/null; PEER=; }
# 64-bit C4DOS's disk, 10.4.0.7, the 64-bit programs on it
CFG='DEVICE=CLOCK.SYS\r\nDEVICE=RAMDISK.SYS SIZE=4194304\r\nDEVICE=CONSOLE.SYS FLUSH\r\n'
mkdisk() {   # mkdisk DIR CONFIG AUTOEXEC
  rm -rf "$1"; mkdir -p "$1"
  cp c4dos-clock.c4r "$1/c4dos64.c4r"
  cp .dosnet64/NET.SYS .dosnet64/*.c4r "$1/"
  printf '%b' "$2" > "$1/config.sys"
  printf '@ECHO OFF\r\n%b' "$3" > "$1/autoexec.bat"
}

# ---- 1. at the prompt
echo "  ---   64-bit C4DOS's network, at the prompt"
read P1 P2 < <(ports)
peer 'FTPD -v -w -n 1 B:'
head -c 1048576 /dev/urandom > "$T/pb/BIG.BIN"
list "$T/pb"
sum=$(printf '%08x' "$(cksum < "$T/pb/BIG.BIN" | cut -d' ' -f1)")
mkdisk "$T/a" "${CFG}DEVICE=NET.SYS\r\n" ''
printf 'open 10.4.0.6\r\nanonymous\r\nguest\r\nbinary\r\nget BIG.BIN\r\ncksum BIG.BIN\r\nput BIG.BIN UP.BIN\r\nbye\r\n' > "$T/a/GET.TXT"
list "$T/a"
peer_go
out=$(printf 'VER\nIFCONFIG\nFTP -r:30 -s:GET.TXT\nPING -c 3 10.4.0.6\nNETSTAT\nEXIT\n' |
      timeout 300 "$H" -hz 200 -d "$T/a" --net udp:$P2:127.0.0.1:$P1 --net-id 6 "$T/a/c4dos64.c4r" 2>&1)
sleep 1; peer_stop
pout=$(cat "$T/peer.out")
has "$out" "C4DOS version 1.1" && ok "64-bit C4DOS 1.1 boots with NET.SYS" || bad "64-bit C4DOS's banner" "$out"
has "$out" "installed: 52:54:00:c4:00:06  10.4.0.7/24" && ok "NET.SYS at 64 bits finds the card" || bad "NET.SYS at 64 bits: the card" "$out"
has "$out" "cksum $sum 1048576 BIG.BIN" && ok "FTP at 64 bits: 1 MB from the 32-bit peer's FTPD, its cksum the file's" || bad "FTP at 64 bits: get ($sum)" "$out"
if has "$pout" "FTPD: received /UP.BIN, 1048576 bytes" && cmp -s "$T/pb/BIG.BIN" "$T/pb/UP.BIN"; then
  ok "... and put back to it, every byte"
else bad "FTP at 64 bits: put" "$pout"; fi
has "$out" "3 packets transmitted, 3 received" && ok "PING at 64 bits" || bad "PING at 64 bits" "$out"
grep -qE "tcp +[0-9.]+:[0-9]+ +[0-9.]+:[0-9]+|Proto|sockets" <<<"$out" && ok "NETSTAT at 64 bits" || bad "NETSTAT at 64 bits" "$out"

# ---- 2. grin on the display
echo "  ---   grin at 64 bits, on c4pc-host64w's display"
read P1 P2 < <(ports)
peer 'FTPD -v -w -n 1 B:'
printf 'a file the peer serves over FTP\r\n%.0s' $(seq 200) > "$T/pb/SERVE.TXT"
list "$T/pb"
mkdisk "$T/g" "${CFG}DEVICE=DRIVES.SYS HOME=B:\r\nDEVICE=HEAP.SYS\r\nDEVICE=NET.SYS\r\n" 'GRIN\r\n'
cp .grin64/grin.c4r .grinapp64/*.c4r "$T/g/"
list "$T/g"
mkdir -p "$T/gb"
# a command by File > Run...
run() { printf '0 clicktext File\n0 wait Run...\n0 clicktext Run...\n0 wait Command Line:\n0 type %s|\n' "$1"; }
{
  echo "0 wait Program Manager"
  echo "0 shot $T/progman.png"
  run CALC
  echo "0 wait Calculator"
  echo "0 type 12*3="
  echo "0 wait 36"
  run "NFTP 10.4.0.6"
  echo "0 wait Name a server"
  echo "0 clicktext Connect"
  echo "0 wait SERVE.TXT"
  echo "0 clicktext SERVE.TXT"
  echo "0 clicktext Get"
  echo "0 wait Got SERVE.TXT"
  # Tab to Put file: (Server, User, Password, Get into, Put file)
  echo "0 key 9 9 0"; echo "0 key 9 9 0"; echo "0 key 9 9 0"; echo "0 key 9 9 0"
  echo "0 type A:CALC.C4R"
  echo "0 clicktext Put"
  echo "0 wait Put CALC.C4R"
  echo "0 shot $T/nftp.png"
  run "NPING 10.4.0.6"
  echo "0 wait Start"
  echo "0 clicktext Start"
  echo "0 wait Reply from 10.4.0.6"
  echo "0 shot $T/end.png"
  echo "0 quit"
} > "$T/ev.txt"
peer_go
timeout -k 10 400 "$H" -hz 200 --gui 640x480 --events "$T/ev.txt" --texts "$T/texts.txt" \
  --net udp:$P2:127.0.0.1:$P1 --net-id 6 -d "$T/g" -w "$T/gb" "$T/g/c4dos64.c4r" < /dev/null > "$T/g.out" 2> "$T/g.err"
st=$?
sleep 1; peer_stop
pout=$(cat "$T/peer.out")
texts=$(cut -d' ' -f3- "$T/texts.txt" 2> /dev/null | sort -u)
missed=$(grep -E "not drawn|drawn to click" "$T/g.err")
[ $st = 0 ] && [ -z "$missed" ] && ok "the display's script ran through, every wait met" || bad "the display's script: status $st" "$missed
$(tail -5 "$T/g.out")"
n=0; for g in "Program Manager" Main Accessories Network "File Manager" "DOS Prompt" "Control Panel"; do grep -qxF "$g" <<<"$texts" && n=$((n + 1)); done
[ $n = 7 ] && ok "grin at 64 bits draws Program Manager and its groups" || bad "Program Manager at 64 bits ($n of 7)" "$texts"
grep -q "^Version=5" "$T/gb/PROGMAN.INI" 2> /dev/null && grep -q "^\[Network\]" "$T/gb/PROGMAN.INI" &&
  ok "... and writes PROGMAN.INI to B:" || bad "PROGMAN.INI at 64 bits" "$(cat "$T/gb/PROGMAN.INI" 2> /dev/null)"
grep -qE "(^| )36\.?$" <<<"$texts" && ok "Calculator at 64 bits: 12*3= is 36" || bad "Calculator at 64 bits" "$(grep -i calc <<<"$texts")"
if grep -q "^Got SERVE.TXT: $(stat -c %s "$T/pb/SERVE.TXT") bytes" <<<"$texts" && cmp -s "$T/pb/SERVE.TXT" "$T/gb/SERVE.TXT"; then
  ok "File Transfer at 64 bits: Get, every byte"
else bad "File Transfer at 64 bits: Get" "$(grep -E "SERVE|Got|files\." <<<"$texts")"; fi
if has "$pout" "FTPD: received /CALC.C4R, $(stat -c %s .grinapp64/calc.c4r) bytes" && cmp -s .grinapp64/calc.c4r "$T/pb/CALC.C4R"; then
  ok "... Put, every byte"
else bad "File Transfer at 64 bits: Put" "$pout"; fi
grep -q "^Reply from 10.4.0.6: seq" <<<"$texts" && ok "Ping at 64 bits" || bad "Ping at 64 bits" "$(grep -iE "ping|reply" <<<"$texts")"

[ $fail = 0 ] && echo "test-grin64: all passed" || { echo "test-grin64: FAILED"; exit 1; }
