#!/bin/bash
# test-c4pc-typeahead.sh -- keys typed at C4IX's prompt as it appears (plan-
# hvweb W10, Hyper-V 2026-12-25/26: on Hyper-V, Gen 1 and 2, the first key of
# a command sent the moment "c4ix@" showed was lost: "m create b" for "vm
# create b"). QEMU with KVM, the hypervisor (VM 0 at its shell, the desktop
# running beside it, a guest started), COM1: each command's first byte is
# sent as soon as the prompt's first characters are seen, the rest 10 ms
# apart, as the Hyper-V test's driver does; half of them while the guest is
# printing to VM 0's console (vm send b ls -l /bin). Every command must come
# back whole: its echo and its output, no "cannot find".
# Needs c4pc.elf / c4pc64.elf, c4ix32.c4r, disk.tar, c4pc.iso (make c4pc.iso);
# QEMU with KVM.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/typeahead; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. src/c4pc/tests/skip.sh
for f in c4pc.elf c4pc64.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar c4pc.iso; do
  [ -f $f ] || { echo "test-c4pc-typeahead: $f is not built (make c4pc.iso)"; exit 1; }
done
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "keys at the prompt in QEMU (no qemu-system-x86_64 with KVM)"; fi
N=${TYPEAHEAD_N:-40}
cat > $W/drive.py <<'EOF'
# drive.py SOCK LOG N: VM 0's shell, a guest b, then N commands each typed
# the moment "c4ix@" shows (its first byte at once, the rest 10 ms apart)
import os, re, socket, sys, time
sock, logf, n = sys.argv[1], sys.argv[2], int(sys.argv[3])
for _ in range(300):
    try:
        s = socket.socket(socket.AF_UNIX); s.connect(sock); break
    except OSError: time.sleep(0.2)
s.setblocking(False)
log = open(logf, "wb"); buf = b""
def pump(t=0.02):
    global buf
    time.sleep(t)
    try:
        d = s.recv(65536)
    except BlockingIOError: return
    if d: log.write(d); log.flush(); buf += d
def wait(pat, limit=240):
    global buf
    t0 = time.time()
    while time.time() - t0 < limit:
        m = re.search(pat, buf)
        if m: buf = buf[m.end():]; return True
        pump()
    print("drive: never saw %r" % pat); return False
def typed(line, first_now=True):
    for k, c in enumerate(line.encode()):
        s.send(bytes([c])); pump(0 if (k == 0 and first_now) else 0.01)
def cmd(line):                      # at a settled prompt, its answer waited for
    typed(line + "\n", False)
    return wait(rb"c4ix@control:[^\r\n]*\$ ")
if not wait(rb"c4ix-sh"): sys.exit(1)
pump(3)
for c in ("mount cdrom", "mkfs hd0", "mkdir /vm", "mount hd0 /vm"): cmd(c); pump(1)
typed("vm create b 0 0 c4ix-text\n", False)
if not wait(rb"vm up b starts it", 300): sys.exit(1)
pump(1); typed("vm up b\n", False)
if not wait(rb"vm1 b: c4ix-sh", 300): sys.exit(1)
pump(3); buf = b""
typed("echo ready\n", False)
for i in range(n):
    # VM 0's prompt's first characters (not the guest's, "vm1 b: c4ix@b"),
    # then the next at once, as the prompt is still coming (w10run.py's expect:c4ix@)
    if not wait(rb"c4ix@c", 60): sys.exit(1)
    if i % 2:
        typed("vm send b ls -l /bin\n")      # the guest prints while the next is typed
        if not wait(rb"c4ix@c", 60): sys.exit(1)
    typed("echo key%d-x%d\n" % (i, i))
wait(rb"key%d-x%d\r?\n" % (n - 1, n - 1), 60); pump(3)
EOF
run () {   # NAME KERNEL
  local n=$1 k=$2 d=$W/$1
  mkdir -p $d
  truncate -s 512M $d/hd.img
  echo "test-c4pc-typeahead: $k, the hypervisor, $N commands typed as the prompt appears"
  timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m 1024 -machine pc,vmport=off -display none -no-reboot \
    -nic user,model=e1000 -serial unix:$d/ser.sock,server=on,wait=off \
    -drive file=$d/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
    -kernel $k -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" \
    -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $d/qemu.err &
  local q=$!
  timeout 800 python3 $W/drive.py $d/ser.sock $d/s.txt $N > $d/drive.out
  local st=$?
  kill $q 2> /dev/null; wait $q 2> /dev/null
  rm -f $d/hd.img
  tr -d '\r' < $d/s.txt | sed 's/\x1b\[[0-9;?]*[a-zA-Z]//g; s/\x1b_T.\x1b\\//g' > $d/s.lf
  local L=$d/s.lf
  [ $st = 0 ] && ok "($n) every step's answer came" || bad "($n) a step's answer never came ($(cat $d/drive.out))"
  local got=0 lost=0 i
  for i in $(seq 0 $((N - 1))); do
    if grep -aqx "key$i-x$i" $L; then got=$((got + 1)); else lost=$((lost + 1)); [ $lost -le 3 ] && echo "        key$i: $(grep -a "key$i-x$i\|cannot find" $L | head -2 | tr '\n' '|')"; fi
  done
  [ $lost = 0 ] && ok "($n) $got of $N commands typed as the prompt appeared came back whole" || bad "($n) $lost of $N lost or garbled (first: above)"
  local cf=$(grep -ac "cannot find" $L)
  [ "$cf" = 0 ] && ok "($n) no 'cannot find' (no key lost)" || bad "($n) 'cannot find' $cf times: $(grep -a 'cannot find' $L | head -3 | tr '\n' '|')"
  local bl=$(grep -ac "vm1 b: .*c4ix-sh\|vm1 b:.*bin" $L)
  [ "$bl" -gt 0 ] && ok "($n) the guest printed meanwhile" || bad "($n) the guest printed nothing"
  grep -aq "^c4pc: COM1: a 16550A, its FIFOs on" $L && ok "($n) COM1 said: a 16550A, its FIFOs on" || bad "($n) no COM1 line ($(grep -a '^c4pc: COM1' $L | head -1))"
  grep -aq "^c4pc: COM1: .* lost so far" $L && bad "($n) $(grep -a '^c4pc: COM1: .* lost so far' $L | tail -1)" || ok "($n) no COM1 overrun said"
}
run k32 c4pc.elf
run k64 c4pc64.elf
[ $fail = 0 ] && echo "test-c4pc-typeahead: passed" || echo "test-c4pc-typeahead: FAILED"
exit $fail
