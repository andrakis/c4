#!/bin/bash
# test-c4pc-or1k.sh [STEP...] -- Linux on OpenRISC 1000 as a guest of c4pc
# (plan B, pc/hvor1k.c): jor1k's kernel and files on c4or1k's emulator,
# compiled into c4pc's kernels, in QEMU with KVM. STEP is b1 ... (default:
# all of them).
#   b1  c4pc.elf and c4pc64.elf with --or1k: Linux the PC's only machine,
#       its kernel and 9p root (the base set) as modules; the shell's
#       prompt on COM1, `uname -a`, within the plan's time; System V IPC
#       in the kernel (/proc/sysvipc's msg, sem and shm: kernel/c4pc.config)
#   b2  c4pc.elf --hv (4 processors and 1) and c4pc64.elf: VM 0's
#       vm create/up/send/stop of linux-openrisc1000, its kernel and base
#       files read from the CD's /boot/or1k; its console lines "vm1 l1: ..."
#       on COM1; up again after a stop; a second one refused
#   b3  idle: more than 90% of 10 s at its prompt (vm info's idle0), on its
#       own processor and in turns with VM 0; sleep 5 takes 5 s
#   b4  ethoc on the switch (nat): udhcpc's lease 10.4.0.2, ping the router
#       and VM 0, VM 0 pings it, wget of VM 0's /bin/sh from its httpd
#   b5  its framebuffer and keyboard in Machines' window: fb0 (ocfb); what
#       it writes to /dev/fb0 shown (vm info's screen, its kept thumbnail
#       not black); keys typed there (vm keys, Machines' INPUT) reach its
#       shell on tty1. (Its kernel has no framebuffer console: the boot is
#       on its serial console, which the view shows until fb0 is drawn on)
#   b6  the full set (packed; vm create's default): bash, python, gcc, g++, gfortran, no
#       Frontier, from the CD; then /boot/or1k copied to VM 0's
#       /vm/images/or1k and the same checks with no CD in the PC
#   b7  /home on its own disk (vm create's /vm/NAME/home.img, virtio-blk):
#       made ext2 at its first start only; a file kept over vm stop / vm up
#   b8  vm pause / vm resume (plan or1k-sparse P1): paused, vm info says so,
#       VM 0's ping has no answer and a line sent waits; resumed, the line
#       comes, its uptime went on by less than VM 0's less the pause (its
#       clock stopped), ping answers; a paused one stopped halts
#   b9  a sparse /home (plan or1k-sparse P2): little of it on VM 0's disk
#       made, and after Linux's mke2fs; 40 MB written into it with VM 0
#       20 MB from full: paused with the line, the ballast deleted, vm
#       resume, the file whole (md5sum); no I/O error; e2fsck of home.img
# Each step drives the serial line with or1k-expect.py: it waits for the
# shell's prompt, types a command at each one, and says when the first came.
#   QEMU=path    qemu-system-x86_64 (default: on PATH, or ~/opt/pctools/bin)
#   VMLINUX=...  b1's kernel (the Makefile's: its C4OR1K_KERNEL, by default ours,
#                .c4pc/or1kkernel/vmlinux.bin; with C4OR1K_KERNEL=jor1k,
#                ../jorconsole/jor1k-sysroot/or1k/vmlinux.bin); b2-b7's is the or1k set's. uname -a must
#                say the version each kernel's own banner gives
set -u
. src/c4pc/tests/skip.sh
W=.c4pc/or1k
mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
VMLINUX=${VMLINUX:-.c4pc/or1kkernel/vmlinux.bin}
IDX=src/c4or1k/images/bootfs.idx BLOB=src/c4or1k/images/bootfs.blob
[ -x "$Q" ] && [ -w /dev/kvm ] || skip_all "Linux on OpenRISC in QEMU (no qemu-system-x86_64 with KVM)"
[ -f "$VMLINUX" ] && [ -f $IDX ] || skip_all "Linux on OpenRISC (no $VMLINUX: make or1k-kernel)"
STEPS=${*:-b1 b2 b3 b4 b5 b6 b7 b8 b9}
# a kernel's release, from its "Linux version R (...)" banner (FILE, or stdin)
kver () { strings -a "$@" | sed -n 's/^Linux version \([^ ]*\) .*/\1/p' | head -1; }
KVER=$(kver $VMLINUX)
X=src/c4pc/tests/or1k-expect.py
PROMPT='[#$] $'

# qemu ELF APPEND INITRD: a PC of 512 MB, the serial line ours
qemu () {
  echo "$Q -accel kvm -cpu host -machine vmport=off -m 512 -display none -no-reboot -nic none -monitor none" \
       "-serial stdio -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel $1 -append \"$2\" -initrd \"$3\""
}

b1 () {
  echo "  ---   b1: --or1k, Linux the PC's only machine"
  printf 'uname -a\necho B1-$((6*7))\necho IPC-$(ls /proc/sysvipc)\n' > $W/b1-cmds.txt
  for e in c4pc.elf c4pc64.elf; do
    local log=$W/b1-$e.log
    eval "python3 $X 60 '$PROMPT' $W/b1-cmds.txt -- $(qemu $e "--or1k --no-cdrom --no-store" "$VMLINUX or1k-kernel,$IDX or1k-idx,$BLOB or1k-blob")" \
      > $log 2>&1 < /dev/null
    local st=$? t
    t=$(sed -n 's/^\[expect\] first prompt after \([0-9.]*\) s.*/\1/p' $log)
    [ $st = 0 ] && ok "$e: the shell's prompt on COM1 after ${t:-?} s (QEMU's start included; the plan: 4 to 6 s)" ||
      { bad "$e: no shell (or1k-expect.py: $(grep -a '\[expect\]' $log | tail -1))"; tail -5 $log | sed 's/^/        /'; continue; }
    grep -aqF "Linux openrisc $KVER " $log && ok "$e: uname -a says Linux openrisc $KVER" || bad "$e: uname -a (not Linux openrisc $KVER)"
    grep -aq '^B1-42' $log && ok "$e: the shell runs a command (B1-42)" || bad "$e: echo B1-\$((6*7))"
    grep -aq '^IPC-msg sem shm' $log && ok "$e: System V IPC: /proc/sysvipc has msg, sem and shm" \
      || bad "$e: no System V IPC ($(grep -a '^IPC-' $log | head -1))"
    awk -v t="${t:-99}" 'BEGIN { exit !(t < 10) }' && ok "$e: under 10 s to the prompt" || bad "$e: ${t:-?} s to the prompt (10 at most)"
  done
}

# the first time PAT is in LOG, as `date +%s.%N`, into FILE (in the background)
when () { local log=$1 pat=$2 out=$3; ( for i in $(seq 1 1500); do grep -aq "$pat" $log 2>/dev/null && { date +%s.%N > $out; exit; }; sleep 0.1; done ) & }
secs () { awk -v a="$(cat $1 2>/dev/null)" -v b="$(cat $2 2>/dev/null)" 'BEGIN { if (a == "" || b == "") print "?"; else printf "%.1f", b - a }'; }

b2 () {
  echo "  ---   b2: --hv, vm create/up/send/stop of linux-openrisc1000, its files from the CD"
  for f in .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do [ -f $f ] || { bad "b2: $f is not built (make .c4pc/disk.tar .c4pc/kernel/c4ix32.c4r)"; return; }; done
  [ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
  command -v xorrisofs > /dev/null || { bad "b2: no xorrisofs (~/opt/pctools)"; return; }
  # a CD of the C4PC disc's /boot/or1k alone (make or1k-set; c4pc.iso has it too)
  [ -f .c4pc/or1kset/boot/or1k/full.blob ] || { bad "b2: no .c4pc/or1kset (make or1k-set)"; return; }
  rm -rf $W/cd && mkdir -p $W/cd/boot && cp -r .c4pc/or1kset/boot/or1k $W/cd/boot/
  SVER=$(zcat .c4pc/or1kset/boot/or1k/vmlinux.gz | kver)
  xorrisofs -quiet -R -V C4PC -o $W/or1k-cd.iso $W/cd 2> /dev/null || { bad "b2: the CD was not made"; return; }
  local e smp
  for run in "c4pc.elf 4" "c4pc.elf 1" "c4pc64.elf 4"; do
    set -- $run; e=$1; smp=$2
    local t=$W/b2-$e-$smp; rm -f $t.* ; truncate -s 512M $t.hd
    timeout 300 "$Q" -accel kvm -cpu host -smp $smp -m 1024 -machine pc,vmport=off -display none -no-reboot -nic none \
      -serial unix:$t.sock,server=on,wait=off \
      -drive file=$t.hd,format=raw,if=ide,index=0 -drive file=$W/or1k-cd.iso,media=cdrom,if=ide,index=2 \
      -kernel $e -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $t.err &
    local q=$!
    sleep 1
    when $t.log "hv: vm1 l1 started" $t.t0; when $t.log "vm1 l1: Note, you can exit" $t.t1
    QSER_T=90 python3 src/c4pc/tests/qser.py $t.sock $t.log "expect:c4ix-sh" "sleep:2" \
      "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
      "send:vm create l1 0 0 linux-openrisc1000\\n" "expect:vm up l1 starts it" \
      "send:vm up l1\\n" "expect:vm1 l1: Note, you can exit" "sleep:1" \
      "send:vm send l1 uname -a\\n" "expect:vm1 l1: Linux openrisc" \
      "send:vm send l1 cat /proc/cpuinfo\\n" "expect:vm1 l1: cpu" "sleep:1" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted" \
      "send:vm up l1\\n" "expect:vm1 l1 started" "expect:vm1 l1: Note, you can exit" "sleep:1" \
      "send:vm send l1 echo again-AB\\n" "expect:vm1 l1: again-AB" \
      "send:vm create l2 0 0 linux-openrisc1000\\n" "expect:vm up l2 starts it" \
      "send:vm up l2\\n" "expect:one Linux on OpenRISC at a time" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted" "send:exit\\n" > /dev/null 2>&1
    local st=$?
    kill $q 2>/dev/null; wait $q 2>/dev/null
    tr -d '\r' < $t.log > $t.txt
    [ $st = 0 ] && ok "$e, $smp processors: every step ($(grep -c 'vm1 l1:' $t.txt) lines of l1's console)" ||
      { bad "$e, $smp processors: qser.py stopped (status $st)"; tail -6 $t.txt | sed 's/^/        /'; continue; }
    local where="its own processor"; [ $smp = 1 ] && where="in turns with VM 0"
    local s=$(secs $t.t0 $t.t1)
    ok "$e, $smp processors: vm up to l1's shell in $s s ($where; the plan: $([ $smp = 1 ] && echo 10 to 15 || echo 5 to 8) s)"
    grep -aqF "vm1 l1: Linux openrisc $SVER " $t.txt && ok "$e: vm send l1 uname -a: Linux openrisc $SVER" || bad "$e: uname -a (not Linux openrisc $SVER)"
    local ci=$(grep -a -m1 'vm1 l1: cpu[[:space:]]*: ' $t.txt | sed 's/^vm1 l1: cpu[[:space:]]*: //')
    case "$ci" in OpenRISC*) ok "$e: /proc/cpuinfo's cpu: $ci";; *) bad "$e: /proc/cpuinfo's cpu: '$ci'";; esac
    [ "$(grep -ac 'vm1 l1 halted' $t.txt)" -ge 2 ] && grep -aq 'vm1 l1: again-AB' $t.txt && ok "$e: stopped, up again, and it answers" ||
      bad "$e: stop and up again"
    grep -aq 'one Linux on OpenRISC at a time' $t.txt && ok "$e: a second one is refused while l1 runs" || bad "$e: a second Linux guest not refused"
  done
}

# hvrun T ELF SMP STEP...: QEMU's PC (SMP processors) with c4pc ELF --hv,
# VM 0 from the modules, the CD $W/or1k-cd.iso (b2 makes it), QEMU's
# network card (c4pc's router is on only with a card of the PC's); l1, a
# linux-openrisc1000, made and up to its shell; then qser.py's STEPs.
# The log in T.txt; its status qser.py's. VM 0's shell exits at the end:
# C4IX shuts down and the PC powers off, so qser.py's line closes
# HV_T: QEMU's limit, seconds (300; b6's copy of the full set wants more)
hvrun () {
  local t=$1 e=$2 smp=$3; shift 3
  rm -f $t.*; truncate -s 512M $t.hd
  timeout ${HV_T:-300} "$Q" -accel kvm -cpu host -smp $smp -m 1024 -machine pc,vmport=off -display none -no-reboot \
    -serial unix:$t.sock,server=on,wait=off \
    -drive file=$t.hd,format=raw,if=ide,index=0 -drive file=$W/or1k-cd.iso,media=cdrom,if=ide,index=2 \
    -kernel $e -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $t.err &
  local q=$!
  sleep 1
  QSER_T=90 python3 src/c4pc/tests/qser.py $t.sock $t.log "expect:c4ix-sh" "sleep:2" \
    "send:mkfs hd0\\n" "sleep:2" "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm create l1 0 0 linux-openrisc1000\\n" "expect:vm up l1 starts it" \
    "send:vm up l1\\n" "expect:vm1 l1: Note, you can exit" "sleep:1" "$@" "send:exit\\n" > /dev/null 2>&1
  local st=$?
  kill $q 2>/dev/null; wait $q 2>/dev/null
  tr -d '\r' < $t.log > $t.txt
  return $st
}

b3 () {
  echo "  ---   b3: idle (the guest dozes, its slices end STOP_SLEEP) and the real clock"
  [ -f $W/or1k-cd.iso ] || { bad "b3: no $W/or1k-cd.iso (b2 makes it)"; return; }
  for run in "c4pc.elf 4" "c4pc.elf 1"; do
    set -- $run; local e=$1 smp=$2 t=$W/b3-$1-$2
    hvrun $t $e $smp "sleep:3" "send:cat /proc/uptime\\n" "sleep:1" "send:vm info l1\\n" "expect:idle0" "sleep:10" \
      "send:cat /proc/uptime\\n" "sleep:1" "send:vm info l1\\n" "expect:idle0" \
      "send:vm send l1 time sleep 5\\n" "expect:vm1 l1: real" "sleep:1" "send:vm stop l1\\n" "expect:vm1 l1 halted"
    local st=$?
    [ $st = 0 ] || { bad "$e, $smp processors: qser.py stopped (status $st)"; tail -6 $t.txt | sed 's/^/        /'; continue; }
    local i1 i2 c1 c2
    i1=$(grep -a '^idle0 ' $t.txt | sed -n 1p | cut -d' ' -f2); i2=$(grep -a '^idle0 ' $t.txt | sed -n 2p | cut -d' ' -f2)
    c1=$(grep -a '^cpu0 ' $t.txt | sed -n 1p | cut -d' ' -f2); c2=$(grep -a '^cpu0 ' $t.txt | sed -n 2p | cut -d' ' -f2)
    # the interval by VM 0's clock (its /proc/uptime, read just before each vm info)
    local u1 u2 pct
    u1=$(grep -a -E '^[0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 1p | cut -d' ' -f1); u2=$(grep -a -E '^[0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 2p | cut -d' ' -f1)
    pct=$(awk -v a="$i1" -v b="$i2" -v s="$u1" -v e="$u2" 'BEGIN { if (a == "" || b == "" || s == "" || e <= s) print "?"; else printf "%d", (b - a) / ((e - s) * 10) }')
    awk -v p="$pct" 'BEGIN { exit !(p != "?" && p > 90) }' && ok "$e, $smp processors: idle at its prompt, ${pct}% of $(awk -v s="$u1" -v e="$u2" 'BEGIN { printf "%.1f", e - s }') s ($(( (${c2:-0} - ${c1:-0}) / 10 )) instructions a second)" ||
      bad "$e, $smp processors: idle ${pct}% at its prompt (more than 90 wanted; idle0 $i1 then $i2, uptime $u1 then $u2)"
    local real=$(grep -a 'vm1 l1: real' $t.txt | head -1 | sed 's/.*real[^0-9]*0m *\([0-9.]*\)s.*/\1/')
    awk -v r="$real" 'BEGIN { exit !(r != "" && r >= 4.8 && r <= 5.5) }' && ok "$e, $smp processors: sleep 5 takes ${real} s by its clock" ||
      bad "$e, $smp processors: sleep 5 took '${real}' s ($(grep -a 'vm1 l1: real' $t.txt | head -1))"
  done
}

b4 () {
  echo "  ---   b4: its ethoc on c4pc's switch: a lease on nat, the router, VM 0's httpd, VM 0 and it ping each other"
  [ -f $W/or1k-cd.iso ] || { bad "b4: no $W/or1k-cd.iso (b2 makes it)"; return; }
  for run in "c4pc.elf 4" "c4pc64.elf 4"; do
    set -- $run; local e=$1 smp=$2 t=$W/b4-$1-$2
    hvrun $t $e $smp "send:vm send l1 busybox ifconfig eth0\\n" "expect:vm1 l1:           inet addr" \
      "send:vm send l1 busybox ping -c 2 10.4.0.254\\n" "expect:vm1 l1: 2 packets transmitted" \
      "send:ping -c 2 10.4.0.2\\n" "expect:packet loss" \
      "send:vm send l1 busybox ping -c 2 10.4.0.1\\n" "expect:vm1 l1: 2 packets transmitted" \
      "send:httpd -d /\\n" "expect:serving / on TCP port 80" "sleep:1" \
      "send:vm send l1 busybox wget -O - http://10.4.0.1/bin/\\n" "expect:vm1 l1: </ul>" "sleep:1" \
      "send:vm send l1 \"busybox wget -q -O /tmp/sh http://10.4.0.1/bin/sh && echo wget-done\"\\n" "expect:vm1 l1: wget-done" \
      "send:vm send l1 ls -l /tmp/sh\\n" "expect:vm1 l1: -rw" \
      "send:ls -l /bin/sh\\n" "sleep:1" "send:vm info l1\\n" "expect:netip" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted"
    local st=$?
    [ $st = 0 ] || { bad "$e: qser.py stopped (status $st)"; tail -6 $t.txt | sed 's/^/        /'; continue; }
    grep -aq 'vm1 l1: udhcpc: lease of 10.4.0.2' $t.txt && ok "$e: udhcpc's lease 10.4.0.2 (c4pc's DHCP for nat)" || bad "$e: no lease of 10.4.0.2 ($(grep -a 'vm1 l1: udhcpc' $t.txt | tail -1))"
    grep -aq 'vm1 l1:.*inet addr:10.4.0.2' $t.txt && ok "$e: ifconfig eth0 says 10.4.0.2" || bad "$e: ifconfig eth0"
    [ "$(grep -ac 'vm1 l1: 2 packets transmitted, 2 packets received' $t.txt)" = 2 ] && ok "$e: it pings the router (10.4.0.254) and VM 0 (10.4.0.1)" ||
      bad "$e: its pings: $(grep -a 'vm1 l1: 2 packets transmitted' $t.txt | tr '\n' ';')"
    grep -aq ' 0% packet loss' $t.txt && ok "$e: VM 0 pings it" || bad "$e: VM 0's ping: $(grep -a 'packet loss' $t.txt | grep -v 'vm1' | head -1)"
    local want got
    want=$(grep -a '^-r.* /bin/sh$' $t.txt | tail -1 | awk '{print $5}')
    got=$(grep -a 'vm1 l1: -rw.*/tmp/sh' $t.txt | tail -1 | awk '{print $7}')
    [ -n "$got" ] && [ "$got" = "$want" ] && ok "$e: wget of VM 0's /bin/sh from its httpd: $got bytes, as VM 0's ls says" ||
      bad "$e: wget /bin/sh: $got bytes against VM 0's $want"
  done
}

b5 () {
  echo "  ---   b5: its framebuffer (ocfb) and keyboard in Machines' window"
  [ -f $W/or1k-cd.iso ] || { bad "b5: no $W/or1k-cd.iso (b2 makes it)"; return; }
  for run in "c4pc.elf 4" "c4pc64.elf 4"; do
    set -- $run; local e=$1 smp=$2 t=$W/b5-$1-$2
    hvrun $t $e $smp "sleep:2" "send:vm send l1 cat /proc/fb\\n" "expect:vm1 l1: 0 OC VGA/LCD" "sleep:1" "send:vm info l1\\n" "expect:attached" \
      "send:vm send l1 \"head -c 512000 /dev/urandom > /dev/fb0\"\\n" "sleep:4" "send:vm info l1\\n" "expect:attached" \
      "send:vm keys l1 touch typedhi\\n" "sleep:3" \
      "send:vm send l1 \"test -f typedhi && echo found-it\"\\n" "expect:vm1 l1: found-it" \
      "send:vm keys l1 Echo HI\\n" "sleep:2" "send:vm info l1\\n" "expect:attached" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted" "send:vm info l1\\n" "expect:attached"
    local st=$?
    [ $st = 0 ] || { bad "$e: qser.py stopped (status $st)"; tail -6 $t.txt | sed 's/^/        /'; continue; }
    # (its kernel has no framebuffer console -- "Console: colour dummy device":
    # the boot is on its serial console; X and SDL programs draw on fb0)
    grep -aq 'vm1 l1: 0 OC VGA/LCD' $t.txt && ok "$e: its framebuffer, fb0: OC VGA/LCD (ocfb)" || bad "$e: no fb0 in /proc/fb"
    echo "  info  $e: before fb0 was written its view showed its $(grep -a '^screen ' $t.txt | head -1 | cut -d' ' -f2) screen"
    grep -a '^screen ' $t.txt | sed -n 2p | grep -q display && ok "$e: what it wrote to /dev/fb0 is what Machines' view shows (vm info: screen display)" || bad "$e: vm info's screen: $(grep -a '^screen ' $t.txt | head -1)"
    grep -aq '^kept [0-9]' $t.txt && ok "$e: its thumbnail is not black ($(grep -a -m1 '^kept' $t.txt))" || bad "$e: no thumbnail kept (all black?)"
    grep -aq 'vm1 l1: found-it' $t.txt && ok "$e: keys typed in the window reach its shell on the framebuffer (touch typedhi there, seen on its serial console)" ||
      bad "$e: the window's keys"
  done
}

# b6's checks of the full set, at l1's console (its output on COM1)
FULLCHK=("send:vm send l1 bash --version\\n" "expect:vm1 l1: GNU bash" \
  "send:vm send l1 \"python -c 'print(6*7)'\"\\n" "expect:vm1 l1: 42" \
  "send:vm send l1 \"echo 'int main(){char s[]={103,99,99,45,111,107,10};write(1,s,7);return 0;}' > /tmp/h.c\"\\n" "sleep:1" \
  "send:vm send l1 \"gcc -o /tmp/h /tmp/h.c && /tmp/h\"\\n" "expect:vm1 l1: gcc-ok" \
  "send:vm send l1 \"echo '#include <iostream>' > /tmp/c.cc\"\\n" "sleep:1" \
  "send:vm send l1 \"echo 'int main() { std::cout << 7 * 881 << std::endl; return 0; }' >> /tmp/c.cc\"\\n" "sleep:1" \
  "send:vm send l1 \"g++ -o /tmp/c /tmp/c.cc && /tmp/c\"\\n" "expect:vm1 l1: 6167" \
  "send:vm send l1 \"echo 'program p' > /tmp/f.f90\"\\n" "sleep:1" \
  "send:vm send l1 \"echo 'print *, 6 * 1031' >> /tmp/f.f90\"\\n" "sleep:1" \
  "send:vm send l1 \"echo 'end program p' >> /tmp/f.f90\"\\n" "sleep:1" \
  "send:vm send l1 \"gfortran -o /tmp/f /tmp/f.f90 && /tmp/f\"\\n" "expect:6186" \
  "send:vm send l1 nmap --version\\n" "expect:vm1 l1: Nmap version" \
  "send:vm send l1 \"coremark 0x0 0x0 0x66 1\"\\n" "expect:crcfinal" "sleep:1" \
  "send:vm send l1 \"dfbinfo 2>&1 | head -3\"\\n" "sleep:8" \
  "send:vm send l1 \"links -version\"\\n" "expect:vm1 l1: Links 2.8" \
  "send:vm send l1 ls /usr/share/games/frontier\\n" "expect:vm1 l1: ls: /usr/share/games/frontier")
fullchk () {   # E T WHERE: what FULLCHK found in T.txt
  grep -aq 'vm1 l1: GNU bash' $2.txt && ok "$1, $3: bash --version ($(grep -a -m1 'vm1 l1: GNU bash' $2.txt | sed 's/^vm1 l1: //'))" || bad "$1, $3: bash"
  grep -aq '^vm1 l1: 42' $2.txt && ok "$1, $3: python -c 'print(6*7)' says 42" || bad "$1, $3: python"
  grep -aq 'vm1 l1: gcc-ok' $2.txt && ok "$1, $3: gcc compiles a program there, which runs" || bad "$1, $3: gcc"
  grep -aq 'vm1 l1: 6167' $2.txt && ok "$1, $3: g++ compiles a C++ program (iostream) there, which runs" || bad "$1, $3: g++"
  grep -aqE 'vm1 l1: +6186' $2.txt && ok "$1, $3: gfortran compiles a Fortran program there, which runs" || bad "$1, $3: gfortran"
  grep -aq 'vm1 l1: Nmap version' $2.txt && ok "$1, $3: nmap, a C++ program of the set, runs on its libstdc++ and libgcc_s" || bad "$1, $3: nmap --version"
  # one iteration: too short for a score ("Errors detected" says so), but its CRCs
  # are checked: CoreMark's own known ones for the 2K performance run
  [ "$(grep -a -c -E 'vm1 l1: (seedcrc +: 0xe9f5|\[0\]crclist +: 0xe714|\[0\]crcmatrix +: 0x1fd7|\[0\]crcstate +: 0x8e3a)$' $2.txt)" = 4 ] &&
    ok "$1, $3: coremark (ours, 1.01) computes CoreMark's known CRCs (list e714, matrix 1fd7, state 8e3a)" || bad "$1, $3: coremark's CRCs ($(grep -a -E 'vm1 l1: .*crc' $2.txt | tr '\n' ' '))"
  grep -aq 'vm1 l1: .*DirectFB.*1\.7\.7' $2.txt && ok "$1, $3: dfbinfo is DirectFB 1.7.7 (ours)" || bad "$1, $3: dfbinfo ($(grep -a -m1 'vm1 l1: .*DirectFB' $2.txt))"
  grep -aq 'vm1 l1: Links 2.8' $2.txt && ok "$1, $3: links (rebuilt against DirectFB 1.7.7) starts" || bad "$1, $3: links -version"
  grep -aq 'vm1 l1: ls: /usr/share/games/frontier: No such file' $2.txt && ok "$1, $3: no Frontier (not ours to give)" || bad "$1, $3: Frontier is there"
}
b6 () {
  echo "  ---   b6: the full set, packed, from the CD; then from VM 0's disk with no CD"
  [ -f $W/or1k-cd.iso ] || { bad "b6: no $W/or1k-cd.iso (b2 makes it)"; return; }
  local e=c4pc.elf t=$W/b6
  # its full set copied to VM 0's disk (111 MB): about 4 minutes idle, far more
  # at check-full's load of 10-15; a whole run took over 300 s at load 3
  HV_T=2400 QSER_T=1800 hvrun $t $e 4 "${FULLCHK[@]}" \
    "cmd:mount cdrom" "cmd:mkdir /vm/images" "cmd:mkdir /vm/images/or1k" \
    "cmd:cp /mnt/cdrom/boot/or1k/vmlinux.gz /vm/images/or1k/vmlinux.gz" "cmd:cp /mnt/cdrom/boot/or1k/full.idx /vm/images/or1k/full.idx" \
    "cmd:cp /mnt/cdrom/boot/or1k/full.blob /vm/images/or1k/full.blob" "cmd:sync" \
    "send:vm stop l1\\n" "expect:vm1 l1 halted"
  local st=$?
  [ $st = 0 ] || { bad "$e: qser.py stopped (status $st)"; tail -8 $t.txt | sed 's/^/        /'; return; }
  grep -aq 'vm1 l1 started, Linux on OpenRISC 1000, 64 MB, its full set from the CD' $t.txt && ok "$e: its full set from the CD" || bad "$e: $(grep -a 'vm1 l1 started' $t.txt | head -1)"
  fullchk $e $t "from the CD"
  # the same disk, booted again with no CD: its copy in /vm/images/or1k
  local t2=$W/b6-disk
  rm -f $t2.*
  timeout 1200 "$Q" -accel kvm -cpu host -smp 4 -m 1024 -machine pc,vmport=off -display none -no-reboot \
    -serial unix:$t2.sock,server=on,wait=off -drive file=$t.hd,format=raw,if=ide,index=0 \
    -kernel $e -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $t2.err &
  local q=$!
  sleep 1
  QSER_T=300 python3 src/c4pc/tests/qser.py $t2.sock $t2.log "expect:c4ix-sh" "sleep:2" "send:mount hd0 /vm\\n" "sleep:1" \
    "send:vm up l1\\n" "expect:vm1 l1: Note, you can exit" "sleep:1" "${FULLCHK[@]}" \
    "send:vm stop l1\\n" "expect:vm1 l1 halted" "send:exit\\n" > /dev/null 2>&1
  st=$?
  kill $q 2>/dev/null; wait $q 2>/dev/null
  tr -d '\r' < $t2.log > $t2.txt
  [ $st = 0 ] || { bad "$e, no CD: qser.py stopped (status $st)"; tail -8 $t2.txt | sed 's/^/        /'; return; }
  grep -aq "its full set from VM 0's disk" $t2.txt && ok "$e, no CD: its full set from VM 0's disk (/vm/images/or1k)" || bad "$e, no CD: $(grep -a 'vm1 l1 started' $t2.txt | head -1)"
  fullchk $e $t2 "no CD"
}

b7 () {
  echo "  ---   b7: /home kept on its own disk (virtio-blk), from one start to the next"
  [ -f $W/or1k-cd.iso ] || { bad "b7: no $W/or1k-cd.iso (b2 makes it)"; return; }
  for e in c4pc.elf c4pc64.elf; do
    local t=$W/b7-$e
    QSER_T=200 hvrun $t $e 4 "send:vm send l1 touch /home/user/x-kept\\n" "sleep:1" "send:vm send l1 sync\\n" "sleep:2" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted" "send:vm up l1\\n" "expect:vm1 l1: Note, you can exit" "sleep:1" \
      "send:vm send l1 \"test -f /home/user/x-kept && echo kept-ok\"\\n" "expect:vm1 l1: kept-ok" \
      "send:vm send l1 \"grep vda /proc/mounts\"\\n" "expect:vm1 l1: /dev/vda /home" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted"
    local st=$?
    [ $st = 0 ] || { bad "$e: qser.py stopped (status $st)"; tail -8 $t.txt | sed 's/^/        /'; continue; }
    grep -aq 'its /home on a disk of 128 MB' $t.txt && ok "$e: vm create gave it a 128 MB disk (vm.cfg's disk /vm/l1/home.img)" || bad "$e: no disk: $(grep -a 'vm1 l1 started' $t.txt | head -1)"
    [ "$(grep -ac 'vm1 l1: home: making an ext2 filesystem' $t.txt)" = 1 ] && ok "$e: its first start made the filesystem, its second did not" ||
      bad "$e: home made $(grep -ac 'vm1 l1: home: making' $t.txt) times"
    [ "$(grep -ac 'vm1 l1: home: /dev/vda on /home' $t.txt)" = 2 ] && ok "$e: /dev/vda on /home at both starts" || bad "$e: /home mounted $(grep -ac 'vm1 l1: home: /dev/vda on /home' $t.txt) times"
    grep -aq 'vm1 l1: kept-ok' $t.txt && ok "$e: /home/user/x-kept, touched before vm stop, is there after vm up" || bad "$e: x-kept is gone"
  done
}

b8 () {
  echo "  ---   b8: vm pause and vm resume: its clock stopped, its console and network waiting"
  [ -f $W/or1k-cd.iso ] || { bad "b8: no $W/or1k-cd.iso (b2 makes it)"; return; }
  for run in "c4pc.elf 4" "c4pc.elf 1" "c4pc64.elf 4"; do
    set -- $run; local e=$1 smp=$2 t=$W/b8-$1-$2
    # its lease first (b4's), then VM 0's uptime and its, the pause, 8 s of it, the resume, both again
    QSER_T=120 hvrun $t $e $smp "send:vm send l1 busybox ifconfig eth0\\n" "expect:vm1 l1:           inet addr" \
      "send:ping -c 1 10.4.0.2\\n" "expect:packet loss" \
      "send:cat /proc/uptime\\n" "sleep:1" "send:vm send l1 cat /proc/uptime\\n" "expect:vm1 l1: " "sleep:1" \
      "send:vm pause l1\\n" "expect:vm1 l1 paused" "send:vm info l1\\n" "expect:state" \
      "send:vm send l1 echo while-paused\\n" "sleep:1" "send:ping -c 2 10.4.0.2\\n" "expect:packet loss" "sleep:5" \
      "send:echo mark-resume\\n" "sleep:1" "send:vm resume l1\\n" "expect:vm1 l1 resumed" "expect:vm1 l1: while-paused" \
      "send:cat /proc/uptime\\n" "sleep:1" "send:vm send l1 cat /proc/uptime\\n" "expect:vm1 l1: " "sleep:1" \
      "send:ping -c 2 10.4.0.2\\n" "expect:packet loss" \
      "send:vm pause l1\\n" "expect:vm1 l1 paused" "send:vm stop l1\\n" "expect:vm1 l1 halted"
    local st=$?
    [ $st = 0 ] || { bad "$e, $smp processors: qser.py stopped (status $st)"; tail -8 $t.txt | sed 's/^/        /'; continue; }
    grep -aq '^state paused' $t.txt && ok "$e, $smp processors: vm pause, and vm info says paused" || bad "$e, $smp processors: vm info: $(grep -a '^state' $t.txt | head -1)"
    # VM 0's uptimes (its own lines) and the guest's (vm1 l1: N N), before and after
    local h1 h2 g1 g2
    h1=$(grep -a -E '^[0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 1p | cut -d' ' -f1); h2=$(grep -a -E '^[0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 2p | cut -d' ' -f1)
    g1=$(grep -a -E '^vm1 l1: [0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 1p | cut -d' ' -f3); g2=$(grep -a -E '^vm1 l1: [0-9]+\.[0-9]+ [0-9]+' $t.txt | sed -n 2p | cut -d' ' -f3)
    awk -v a="$h1" -v b="$h2" -v c="$g1" -v d="$g2" 'BEGIN { exit !(a != "" && b != "" && c != "" && d != "" && d > c && (b - a) - (d - c) >= 6) }' &&
      ok "$e, $smp processors: its clock stopped while paused (VM 0's uptime $h1 to $h2, its $g1 to $g2)" ||
      bad "$e, $smp processors: its clock while paused: VM 0's uptime $h1 to $h2, its $g1 to $g2 (it should go on by at least the pause's 6 s less)"
    # the line sent while paused comes only after the resume; VM 0's ping: no answer paused, answers after
    local lr lw
    lr=$(grep -an 'vm1 l1 resumed' $t.txt | head -1 | cut -d: -f1); lw=$(grep -an '^vm1 l1: while-paused' $t.txt | head -1 | cut -d: -f1)
    [ -n "$lr" ] && [ -n "$lw" ] && [ "$lw" -gt "$lr" ] && ok "$e, $smp processors: a line sent while paused waits, and comes after vm resume" ||
      bad "$e, $smp processors: while-paused at line '$lw', resumed at '$lr'"
    [ "$(grep -a 'packets transmitted' $t.txt | sed -n 2p | grep -c -E ', 0 (packets )?received')" = 1 ] && ok "$e, $smp processors: VM 0's ping has no answer while it is paused" ||
      bad "$e, $smp processors: ping while paused: $(grep -a 'packets transmitted' $t.txt | sed -n 2p)"
    [ "$(grep -a 'packets transmitted' $t.txt | sed -n 3p | grep -c -E '2 packets transmitted, 2 (packets )?received')" = 1 ] && ok "$e, $smp processors: ping answers once it is resumed" ||
      bad "$e, $smp processors: ping after resume: $(grep -a 'packets transmitted' $t.txt | sed -n 3p)"
    grep -aq 'vm1 l1 halted' $t.txt && ok "$e, $smp processors: vm stop of a paused one: halted" || bad "$e, $smp processors: a paused one stopped did not halt"
    rm -f $t.hd
  done
}

# MB of home.img on VM 0's disk, from vm info's Nth disk line ("disk /vm/l1/home.img 128 MB, U MB of it ...")
home_used () { grep -a '^disk /vm/l1/home.img' $1 | sed -n ${2}p | sed -n 's/.* MB, \([0-9]*\) MB of it.*/\1/p'; }
b9 () {
  echo "  ---   b9: a sparse /home: VM 0's disk gives it what it writes; paused when VM 0 is full, resumed, its file whole"
  [ -f $W/or1k-cd.iso ] || { bad "b9: no $W/or1k-cd.iso (b2 makes it)"; return; }
  local n=41943040 want
  want=$(yes abcdefgh | head -c $n | md5sum | cut -d' ' -f1)
  for e in c4pc.elf c4pc64.elf; do
    local t=$W/b9-$e
    # vm info after vm up's first start (its mke2fs), then the ballast: VM 0 left 20 MB
    QSER_T=300 HV_T=900 hvrun $t $e 4 "send:vm info l1\\n" "expect:disk /vm/l1/home.img" "sleep:1" \
      "send:df\\n" "sleep:1" \
      "send:echo 'f=\$(df | busybox-mmu awk /hd0/{print\\\$5})' > /tmp/b.sh\\n" \
      "send:echo 'vm mkdisk /vm/ballast \$((f / 1024 - 20))' >> /tmp/b.sh\\n" \
      "send:ash /tmp/b.sh; echo bal-''done\\n" "expect:bal-done" "send:df\\n" "sleep:2" \
      "send:vm send l1 \"yes abcdefgh | head -c $n > /home/user/f; sync; echo w-''done\"\\n" \
      "expect:VM 0's disk is full" "sleep:2" "send:vm info l1\\n" "expect:state" \
      "send:rm /vm/ballast\\n" "send:sync\\n" "sleep:2" "send:vm resume l1\\n" "expect:vm1 l1: w-done" \
      "send:vm send l1 \"busybox md5sum /home/user/f; echo m-''done\"\\n" "expect:vm1 l1: m-done" \
      "send:vm stop l1\\n" "expect:vm1 l1 halted" "sleep:3" "send:vm info l1\\n" "expect:disk /vm/l1/home.img" "send:sync\\n" "sleep:3"
    local st=$?
    [ $st = 0 ] || { bad "$e: qser.py stopped (status $st)"; tail -10 $t.txt | sed 's/^/        /'; continue; }
    grep -a 'vm: /vm/l1/home.img' $t.txt | head -2 | sed 's/^/        /'
    local u1 u2
    u1=$(home_used $t.txt 1); u2=$(home_used $t.txt '$')
    [ -n "$u1" ] && [ "$u1" -lt 16 ] && ok "$e: its 128 MB /home sparse, $u1 MB of it on VM 0's disk after Linux made its ext2" ||
      bad "$e: /home on VM 0's disk after its first start: '$u1' MB ($(grep -a '^disk /vm/l1/home.img' $t.txt | head -1))"
    grep -aq "vm1 l1: paused, VM 0's disk is full (28)" $t.txt && ok "$e: VM 0's disk full: it paused, the line says so" || bad "$e: no pause when VM 0's disk filled"
    grep -aq '^state paused' $t.txt && ok "$e: vm info says paused" || bad "$e: vm info while full: $(grep -a '^state' $t.txt | head -1)"
    grep -aq '^vm1 l1: w-done' $t.txt && ok "$e: resumed with room, its write and sync finished" || bad "$e: its write did not finish"
    grep -aq "^vm1 l1: $want  /home/user/f" $t.txt && ok "$e: its 40 MB file whole (md5sum $want)" ||
      bad "$e: md5sum: $(grep -a 'vm1 l1: .*/home/user/f' $t.txt | tail -1), not $want"
    [ -n "$u2" ] && [ "$u2" -ge 40 ] && [ "$u2" -lt 64 ] && ok "$e: then $u2 MB of it on VM 0's disk" || bad "$e: then '$u2' MB on VM 0's disk"
    grep -aiE 'vm1 l1: .*(I/O error|EXT[24]-fs error|blk_update_request)' $t.txt | head -3 > $t.ioerr
    [ ! -s $t.ioerr ] && ok "$e: no I/O error in the guest" || { bad "$e: the guest saw errors:"; sed 's/^/        /' $t.ioerr; }
    if command -v debugfs > /dev/null && command -v e2fsck > /dev/null; then
      rm -f $t.home; debugfs -R "dump /l1/home.img $t.home" $t.hd 2> /dev/null
      [ -s $t.home ] && e2fsck -fn $t.home > $t.fsck 2>&1 && ok "$e: e2fsck of home.img: clean" || { bad "$e: e2fsck of home.img"; tail -5 $t.fsck | sed 's/^/        /'; }
      rm -f $t.home
    fi
    rm -f $t.hd
  done
}

for s in $STEPS; do $s; done
[ $fail = 0 ] && echo "test-c4pc-or1k: OK ($STEPS)" || echo "test-c4pc-or1k: FAILED"
exit $fail
