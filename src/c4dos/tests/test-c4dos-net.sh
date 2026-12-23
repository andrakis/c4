#!/bin/bash
# test-c4dos-net.sh -- C4DOS's network, N0 (plan-c4dos-net.md): C4DOS 1.1
# under libjs's cli.js, at 32 bits.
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
# make test-c4dos-net builds c4dos32.c4r and .dosnet first.
set -u
cd "$(dirname "$0")/../../.."
T=$(mktemp -d "${TMPDIR:-/tmp}/c4dosnet.XXXXXX")
trap 'rm -rf "$T"' EXIT
fail=0
ok()  { echo "test-c4dos-net: $1 OK"; }
bad() { echo "test-c4dos-net: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -25 | sed 's/^/  /'; fail=1; }
has() { grep -qF -- "$2" <<<"$1"; }

for f in c4dos32.c4r .dosnet/NET.SYS .dosnet/ifconfig.c4r .dosnet/ipconfig.c4r; do
  [ -f "$f" ] || { echo "test-c4dos-net: $f is missing (make test-c4dos-net builds it)"; exit 1; }
done

# a free UDP port for the card's cable (never a fixed one: gates run at once)
port() { python3 -c 'import socket; s=socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])'; }

# disk DIR, CONFIG.SYS lines, then the commands typed; the machine's
# output. NET is cli.js's --net options, if any.
run() {
  local d="$T/$1" cfg="$2" keys="$3"
  rm -rf "$d"; mkdir -p "$d"
  cp c4dos32.c4r .dosnet/NET.SYS .dosnet/ifconfig.c4r .dosnet/ipconfig.c4r "$d/"
  printf '%b' "$cfg" > "$d/config.sys"
  printf '@ECHO OFF\r\n' > "$d/autoexec.bat"
  # the listing C4DOS resolves names by (a floppy's c4dos.dir: src/c4dos/fs/README.md)
  printf 'config.sys\nautoexec.bat\nc4dos.dir\nc4dos32.c4r\nNET.SYS\nifconfig.c4r\nipconfig.c4r\n' > "$d/c4dos.dir"
  printf '%b' "$keys" | timeout 120 node libjs/cli.js -d "$d" ${NET:-} "$d/c4dos32.c4r" 2>&1
}

CLK='DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\n'

# 1. no NET.SYS: 1.1's banner, no network
NET= out=$(run plain "$CLK" 'VER\nIFCONFIG\nEXIT\n')
has "$out" "C4DOS version 1.1" && ok "the banner says 1.1" || bad "the banner says 1.1" "$out"
has "$out" "no network: add DEVICE=NET.SYS" && ok "IFCONFIG without NET.SYS says there is no network" || bad "IFCONFIG without NET.SYS" "$out"

# 2. a driver file that is not there
NET= out=$(run missing "${CLK}DEVICE=NOPE.SYS X=1\r\n" 'EXIT\n')
has "$out" "Bad or missing NOPE.SYS" && has "$out" "Error in CONFIG.SYS line 3" && ok "a missing driver: Bad or missing, and its line" || bad "a missing driver" "$out"

# 3. NET.SYS with no clock above it
NET= out=$(run noclock 'DEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=NET.SYS\r\n' 'IFCONFIG\nEXIT\n')
has "$out" "not installed: needs DEVICE=CLOCK.SYS" && ok "NET.SYS refuses without CLOCK.SYS" || bad "NET.SYS without CLOCK.SYS" "$out"
has "$out" "no network: add DEVICE=NET.SYS" && ok "... and leaves no table behind" || bad "a refused NET.SYS leaves no table" "$out"

# 4. NET.SYS on a machine with no card
NET= out=$(run nocard "${CLK}DEVICE=NET.SYS\r\n" 'IFCONFIG\nEXIT\n')
has "$out" "not installed: no network card" && ok "NET.SYS refuses with no card" || bad "NET.SYS with no card" "$out"
has "$out" "no network: add DEVICE=NET.SYS" && ok "... and IFCONFIG says there is no network" || bad "IFCONFIG after a refused NET.SYS" "$out"
has "$out" "C4DOS: system halted" && ok "... and the prompt reads to the end of input" || bad "the end of input with no hooks" "$out"

# 5. a card: machine 5 on a cable nobody is at the other end of
P1=$(port); P2=$(port)
NET="--net udp:$P1:127.0.0.1:$P2 --net-id 5" out=$(run card "${CLK}DEVICE=NET.SYS\r\n" \
  'IFCONFIG\nIFCONFIG NET0 10.9.0.7/16 GW 10.9.0.1 DNS 10.9.0.53\nIPCONFIG /RENEW\nIPCONFIG /RELEASE\nIPCONFIG /ALL\nECHO last line\nEXIT\n')
has "$out" "installed: 52:54:00:c4:00:05  10.4.0.6/24" && ok "NET.SYS installed with the card's MAC and address" || bad "NET.SYS's banner with a card" "$out"
has "$out" "inet 10.4.0.6/24 (mask 255.255.255.0), from the card" && ok "IFCONFIG shows the card's address" || bad "IFCONFIG with a card" "$out"
has "$out" "inet 10.9.0.7/16 (mask 255.255.0.0), fixed (IFCONFIG)" && has "$out" "gateway 10.9.0.1, DNS 10.9.0.53" \
  && ok "IFCONFIG sets an address, gateway and DNS of its own" || bad "IFCONFIG NET0 a.b.c.d/n GW DNS" "$out"
[ "$(grep -c 'inet 10.4.0.6/24 (mask 255.255.255.0), from the card' <<<"$out")" -ge 2 ] && ok "IPCONFIG /RENEW: the card's address again" || bad "IPCONFIG /RENEW" "$out"
has "$out" "inet none, none" && ok "IPCONFIG /RELEASE: no address" || bad "IPCONFIG /RELEASE" "$out"
has "$out" "last line" && has "$out" "C4DOS: system halted" && ok "the nonblocking prompt runs every line, and ends at the end of input" || bad "the prompt with NET.SYS's idle hook" "$out"

[ $fail = 0 ] && echo "test-c4dos-net: all passed" || echo "test-c4dos-net: FAILED"
exit $fail
