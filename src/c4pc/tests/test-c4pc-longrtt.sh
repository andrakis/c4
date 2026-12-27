#!/bin/bash
# test-c4pc-longrtt.sh -- TCP over a long round trip (make
# test-c4pc-longrtt; docs/c4pc-network.md, "Long round trips").
#
# Two PCs, A and B, each c4pc.elf --hv in QEMU with KVM, their e1000s
# joined by rttrelay.py, a wire that holds each frame LONGRTT_MS / 2 each
# way (default 376 ms round trip: a home LAN to a server in Germany), a
# link of LONGRTT_KBPS (default 2048 KB/s, 16 Mbit/s) each way with a
# router's queue of 384 KB, and drops a share of the frames when told to
# (netem would need root):
#   - B's control bridged (192.168.77.21) makes LONGRTT_MB (default 8) of
#     random bytes, notes their crc32 and serves them (httpd);
#   - A's control bridged (.11) pings B (the round trip); A's guest b,
#     bridged (.12) and of 64 MB as a Pi is, loads the file on 8
#     connections at once (hload -c 8: the rings' budget, B's httpd with
#     8 big sends), none failing, and shows its memory after;
#   - then A, with no loss, loads the file by hload (its "Transfer rate")
#     and copies it by wget, crc32 the same as B's; then the relay drops
#     LONGRTT_LOSS percent (default 1) of the frames each way and A does
#     both again. netstat at the end: A's segments held out of order,
#     B's sent again early.
# Both ends are C4IX: B's sends (window scaling, the congestion window,
# fast retransmit, SACK taken), A's receives (out-of-order segments held,
# SACK given). With no loss the rate must be well above what a 32 KB
# window allows (32 KB a round trip, 87 KB/s at 376 ms: C4IX's window
# before 2026-12-21); with loss, the copy must still be whole. Both rates
# are printed ("note").
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r and .c4pc/disk.tar
# (make c4pc.iso), QEMU with KVM (~/opt/pctools) and python3.
#   LONGRTT_MS=N    the round trip   LONGRTT_MB=N   the file's size
#   LONGRTT_LOSS=P  percent lost in the second part   LONGRTT_KBPS=N  the link
#   PORT=N          the relay's first port
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/longrtt; mkdir -p $W; rm -f $W/*.done $W/*.ready $W/*.set $W/*.txt $W/*.lf $W/loss
trap 'rm -f $W/A.img $W/B.img; [ -n "${rp:-}" ] && kill $rp 2> /dev/null' EXIT
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "test-c4pc-longrtt: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "a long round trip in QEMU (no qemu-system-x86_64 with KVM)"; fi
RTT=${LONGRTT_MS:-376}
MB=${LONGRTT_MB:-8}
LOSS=${LONGRTT_LOSS:-1}
KBPS=${LONGRTT_KBPS:-2048}
SIZE=$((MB * 1048576))
PA=${PORT:-$((25000 + $$ % 2000 * 4))}
PB=$((PA + 2))
echo 0 > $W/loss
RTTRELAY_PCAP=$W/relay.pcap RTTRELAY_KBPS=$KBPS python3 src/c4pc/tests/rttrelay.py $PA $PB $((RTT / 2)) $W/loss > $W/relay.out 2> $W/relay.err &
rp=$!

# one PC: NAME, its card's MAC, the router's outside address, its relay
# port, then the steps; its serial log $W/NAME.lf
pc () {
  local n=$1 mac=$2 nicip=$3 port=$4; shift 4
  rm -f $W/$n.sock $W/$n.txt $W/$n.img; truncate -s 512M $W/$n.img
  timeout 3000 "$Q" -accel kvm -cpu host -smp ${SMP:-2} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
    -netdev socket,id=lan,udp=127.0.0.1:$port,localaddr=127.0.0.1:$((port + 1)) -device e1000,netdev=lan,mac=$mac \
    -serial unix:$W/$n.sock,server=on,wait=off \
    -drive file=$W/$n.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on \
    -kernel c4pc.elf -append "--hv --mmu --no-store --gui 1024x768 --nic-ip $nicip -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=1500 python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out
  echo $? > $W/$n.st
  touch $W/$n.done
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $W/$n.img
  tr -d '\r' < $W/$n.txt > $W/$n.lf
}
pc B 52:54:00:12:34:0b 192.168.77.2/24 $PB "expect:c4ix-sh" "sleep:2" \
  "send:vm net control bridge 192.168.77.21/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:mkdir /w\\n" "sleep:1" \
  "send:busybox head -c $SIZE /dev/urandom > /w/big\\n" "sleep:2" \
  "send:crc32 /w/big\\n" "expect: /w/big" "sleep:1" \
  "send:httpd -d /w &\\n" "expect:httpd: serving" "sleep:1" \
  "send:echo B-ready\\n" "expect:B-ready" "until:2900:$W/A.done" \
  "send:netstat\\n" "expect:tcp: " "sleep:1" \
  "send:shutdown\\n" "sleep:20" &
bp=$!
# a part: the load timed (hload), then a copy and its crc32; then a mark
# ("X=done; echo partK-\$X": its echo is not the mark)
get=("send:hload -n 1 -s 1200 http://192.168.77.21/big\\n" "expect:(longest request)" "sleep:1"
  "send:busybox wget -q -T 600 -O /w/f http://192.168.77.21/big\\n" "sleep:1")
part0=("${get[@]}" "send:crc32 /w/f; rm /w/f; X=done; echo part0-\$X\\n" "expect:part0-done")
part1=("${get[@]}" "send:crc32 /w/f; rm /w/f; X=done; echo part1-\$X\\n" "expect:part1-done")
pc A 52:54:00:12:34:0a 192.168.77.1/24 $PA "expect:c4ix-sh" "sleep:2" \
  "send:mount cdrom\\n" "sleep:1" "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create b 64 0 c4ix-text\\n" "expect:vm up b starts it" \
  "send:vm net b bridge 192.168.77.12/24\\n" "expect:vm: b bridged onto the LAN" \
  "send:vm net control bridge 192.168.77.11/24\\n" "expect:vm: control bridged onto the LAN" "sleep:1" \
  "send:vm up b\\n" "expect:vm1 b: c4ix-sh" "sleep:2" \
  "send:mkdir /w\\n" "sleep:1" \
  "until:600:$W/B.ready" \
  "send:ping -c 3 192.168.77.21\\n" "expect:rtt min" "sleep:1" \
  "send:vm send b hload -q -n 8 -c 8 -s 1200 http://192.168.77.21/big\\n" "expect:vm1 b: Transfer rate:" "sleep:1" \
  "send:vm send b cat /proc/meminfo\\n" "expect:vm1 b: largest" "sleep:1" \
  "send:vm send b netstat\\n" "expect:vm1 b: tcp: " "sleep:1" \
  "send:vm stop b -f\\n" "expect:vm1 b halted" "sleep:1" \
  "${part0[@]}" "until:60:$W/loss.set" \
  "${part1[@]}" \
  "send:ifconfig\\n" "expect:RX packets" "sleep:1" \
  "send:netstat\\n" "expect:tcp: " "sleep:2" \
  "send:shutdown\\n" "sleep:20" &
ap=$!
until grep -qa "^B-ready" $W/B.txt 2> /dev/null || [ -e $W/B.done ]; do sleep 1; done
touch $W/B.ready
until grep -qa "^part0-done" $W/A.txt 2> /dev/null || [ -e $W/A.done ]; do sleep 1; done
echo $LOSS > $W/loss; sleep 1
touch $W/loss.set
wait $ap; wait $bp
kill $rp 2> /dev/null; wait $rp 2> /dev/null; rp=

[ "$(cat $W/A.st)" = 0 ] && ok "A: every step's answer came" || bad "A: a step's answer never came (qser: $(cat $W/A-qser.out))"
[ "$(cat $W/B.st)" = 0 ] && ok "B: every step's answer came" || bad "B: a step's answer never came (qser: $(cat $W/B-qser.out))"
L=$W/A.lf
rtt=$(grep -a "^rtt min" $L | head -1)
[ -n "$rtt" ] && ok "A pings B over the relay: $rtt" || bad "A's ping of B"
want=$(grep -aoE "^[0-9a-f]{8} $SIZE /w/big" $W/B.lf | head -1 | cut -d' ' -f1-2)
[ -n "$want" ] && ok "B made $MB MB of random bytes: crc32 $want" || bad "B's file: no crc32 line for /w/big"
n=$(grep -ac "^$want /w/f" $L)
k=$(grep -ac "^Transfer rate:" $L)
rates=($(grep -a "^Transfer rate:" $L | awk '{print $3}'))
floor=$((32768 * 1000 / RTT / 1024))
r0=${rates[0]:-0}; r1=${rates[1]:-0}
[ "$k" = 2 ] && ok "hload loaded the file twice" || bad "hload's loads: $k of 2 finished"
grep -qa "^Failed requests:        [1-9]" $L && bad "an hload request failed: $(grep -a '^Failed requests' $L | tr '\n' ' ')"
[ "$(grep -ac "^Complete requests:      1$" $L)" = 2 ] && ok "... both complete" || bad "hload's complete requests: $(grep -a '^Complete requests' $L | tr '\n' ' ')"
awk -v r=$r0 -v f=$floor 'BEGIN { exit !(r >= 4 * f) }' && ok "no loss, $RTT ms: $r0 KB/s, more than 4 times a 32 KB window's $floor KB/s" \
  || bad "no loss, $RTT ms: $r0 KB/s, not 4 times a 32 KB window's $floor KB/s"
[ "$(grep -ac "^part0-done" $L)" -ge 1 ] && [ "$(sed -n '/^part0-done/q;p' $L | grep -ac "^$want /w/f")" = 1 ] \
  && ok "no loss: wget's copy the same as B's" || bad "no loss: wget's copy ($(sed -n '/^part0-done/q;p' $L | grep -a '/w/f$' | tail -1))"
[ "$n" = 2 ] && ok "$LOSS% lost each way: wget's copy the same as B's too" || bad "$LOSS% lost: wget's copies the same as B's: $n of 2"
grep -qa "^vm1 b: Complete requests:      8$" $L && grep -qa "^vm1 b: Failed requests:        0$" $L \
  && ok "b (64 MB, as a Pi) loaded it on 8 connections at once, none failed: $(grep -a '^vm1 b: Transfer rate:' $L | sed 's/^vm1 b: Transfer rate: *//')" \
  || bad "b's 8 loads at once: $(grep -a '^vm1 b: \(Complete\|Failed\) requests' $L | tr '\n' ' ')"
grep -qa "^vm1 b: largest " $L && ok "... b's memory after: $(grep -a '^vm1 b: \(free\|largest\) ' $L | sed 's/^vm1 b: //' | tr '\n' ' ')" || bad "b's /proc/meminfo"
awk -v r=$r1 'BEGIN { exit !(r > 0) }' && ok "$LOSS% lost each way: $r1 KB/s" || bad "$LOSS% lost: no rate"
echo "  note  rates at $RTT ms: no loss $r0 KB/s, $LOSS% lost $r1 KB/s (a 32 KB window: $floor KB/s at most)"
echo "  note  $(cat $W/relay.out)"
echo "  note  A (receiving): $(grep -a '^tcp: ' $W/A.lf | tail -1)"
echo "  note  B (sending): $(grep -a '^tcp: ' $W/B.lf | tail -1)"
for p in A B; do
  grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $W/$p.lf && { bad "$p: a panic or a fault:"; grep -aE "panic|fault|killing" $W/$p.lf | head -5; }
done
[ $fail = 0 ] && echo "test-c4pc-longrtt: passed" || echo "test-c4pc-longrtt: FAILED (the serial logs: $W/A.lf, $W/B.lf; $W/relay.out)"
exit $fail
