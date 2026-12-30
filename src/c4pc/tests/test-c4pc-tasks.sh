#!/bin/bash
# test-c4pc-tasks.sh -- the hypervisor's C_TASKS (52): a guest's tasks for
# VM 0's vmtop (docs/c4pc-vmtop.md, plan-vmtop V1). In QEMU, as
# test-c4pc-hvrace.sh runs the hypervisor: tasksprobe
# (src/c4ix/tests/tasksprobe.c) plays a guest's kernel in a guest (from its
# disk) and vmtop on VM 0, with made-up records. Checks:
#   - the guest's ask before VM 0 asked: 0; VM 0's read then: the header
#     alone (HVT1, state 2, 32 bits, no record); the guest's ask after: 1
#   - the guest's put (a call record): 1; at once again: -1 (250 ms between)
#   - refused, -1: too short, too long, not TSK1, more tasks than its length
#     holds; the guest asking in VM 0's form (an id, a buffer): nothing written
#     to it; the guest asking another machine's INFO
#   - VM 0's read: the three tasks as put, the escape-named one's name and
#     command line '?' for each byte not printable and its state '?', the
#     bytes past each NUL 0; its age under 5 s
#   - VM 0's read into 40 bytes: 40; of VM 0, of 99, into 31 bytes: -1
#   - paused: state 4, the record kept, its age past the pause
#   - stopped: state 3, the record dropped
# (vm create copies every system off the CD to /vm/images first, minutes:
# where the ISO's files are here, .c4pc/iso from make c4pc.iso, VM 0's disk
# is given them, the same sizes, and vm copies none.)
# Needs c4pc.elf, c4pc.iso, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar, QEMU
# with KVM, mke2fs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
W=.c4pc/tasks; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf c4pc.iso .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/lib/libc4ix.c4s c4sc-host32 c4rlink32; do
  [ -f $f ] || { echo "test-c4pc-tasks: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ] || ! command -v mke2fs > /dev/null; then skip_all "a guest's tasks for VM 0 (C_TASKS), in QEMU (no qemu-system-x86_64 with KVM, or no e2fsprogs)"; fi

# the probe; the guest's disk with it (8 MB), and VM 0's with both
rm -rf $W/src $W/gsrc $W/hd.img $W/ser.sock $W/s.txt; mkdir -p $W/src $W/gsrc
./c4sc-host32 -c 400000 compile -O -c -I src/c4ix/include src/c4ix/tests/tasksprobe.c $W/p.c4o > /dev/null &&
  ./c4rlink32 $W/p.c4o -l .c4pc/lib/libc4ix.c4s -o $W/gsrc/tasksprobe.c4r > /dev/null || { echo "  FAIL  tasksprobe did not build"; exit 1; }
chmod 755 $W/gsrc/tasksprobe.c4r
cp $W/gsrc/tasksprobe.c4r $W/src/
I=.c4pc/iso/boot
if [ -f $I/c4ix32.c4r ] && [ -f $I/disk.tar ] && [ -d $I/or1k ]; then
  mkdir -p $W/src/images/or1k
  cp $I/c4ix32.c4r $W/src/images/c4ix32.c4r; cp $I/disk.tar $W/src/images/c4ix.tar
  for f in c4ke32.c4r c4dos32.c4r c4dos.tar; do cp $I/images/$f $W/src/images/; done
  cp $I/or1k/* $W/src/images/or1k/
fi
mke2fs -q -t ext2 -b 1024 -d $W/gsrc $W/src/tp.img 8M || { echo "  FAIL  mke2fs (the guest's disk)"; exit 1; }
mke2fs -q -t ext2 -b 4096 -d $W/src $W/hd.img 640M || { echo "  FAIL  mke2fs"; exit 1; }
timeout 1500 "$Q" -accel kvm -cpu host -smp ${SMP:-4} -m ${QEMU_MEM:-1024} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -pidfile $W/qemu.pid \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 -drive file=c4pc.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err < /dev/null &
q=$!
sleep 1
P=/vm/tasksprobe.c4r
QSER_T=1000 python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create tp 0 8 c4ix-text --full\\n" "expect:vm up tp starts it" \
  "send:cp /vm/tp.img /vm/tp/disk0.img && echo disk-''copied\\n" "expect:disk-copied" \
  "send:vm up tp\\n" "expect:vm1 tp: c4ix-sh" "sleep:3" \
  "send:vm send tp mount hd0 /mnt/a\\n" "sleep:2" \
  "send:vm send tp /mnt/a/tasksprobe.c4r ask\\n" "expect:vm1 tp: tasksprobe ask:" \
  "send:echo mark-''first; $P read 1\\n" "expect:tasksprobe read 1:" "sleep:1" \
  "send:vm send tp /mnt/a/tasksprobe.c4r put\\n" "expect:vm1 tp: tasksprobe records:" \
  "send:echo mark-''put; $P read 1; $P read 1 40; $P read 0; $P read 99; $P read 1 31; echo mark-''reads\\n" "expect:mark-reads" "sleep:1" \
  "send:vm pause tp\\n" "sleep:4" \
  "send:echo mark-''paused; $P read 1; echo mark-''pend\\n" "expect:mark-pend" "sleep:1" \
  "send:vm resume tp\\n" "sleep:2" "send:vm stop tp -f\\n" "sleep:4" \
  "send:echo mark-''stopped; $P read 1; echo mark-''send\\n" "expect:mark-send" "sleep:1" \
  "send:shutdown\\n" "expect:processors parked" "sleep:3" > $W/qser.out
st=$?
[ -f $W/qemu.pid ] && kill "$(cat $W/qemu.pid)" 2> /dev/null; wait $q 2> /dev/null; rm -f $W/qemu.pid
tr -d '\r' < $W/s.txt > $W/t.txt
T=$W/t.txt
# the lines between marks (a mark's own line, not the echo typed)
part () { sed -n "/^mark-$1\$/,/^mark-$2\$/p" $T; }
[ $st = 0 ] && ok "the session, to VM 0's end" || { bad "the session: $(cat $W/qser.out)"; grep -v -E "^c4pc: hv: (the device lock|frames a second|vm[0-9] [a-z]+: [0-9]+k instructions)" $T | tail -30; }
g () { grep -q "^vm1 tp: tasksprobe $1: $2\$" $T; }
g ask 0 && ok "the guest's ask before VM 0 asked: 0" || bad "the guest's first ask: $(grep -m1 'vm1 tp: tasksprobe ask' $T)"
part first put > $W/first.txt
grep -q "^tasksprobe read 1: 32\$" $W/first.txt && grep -q "^hdr len 32 state 2 bits 32 put no age -1\$" $W/first.txt &&
  ok "VM 0's read before a put: the header alone (state 2, 32 bits, no record)" || bad "VM 0's first read: $(tr '\n' '|' < $W/first.txt)"
[ "$(grep -c '^vm1 tp: tasksprobe ask: 1$' $T)" = 1 ] && ok "the guest's ask after VM 0's read: 1" || bad "the guest's ask after: $(grep 'vm1 tp: tasksprobe ask' $T | tr '\n' '|')"
g put 1 && g again -1 && ok "the guest's put: 1 (wanted); at once again: -1" || bad "the put: $(grep -E 'vm1 tp: tasksprobe (put|again)' $T | tr '\n' '|')"
g short -1 && g long -1 && g magic -1 && g many -1 && ok "refused: too short, too long, not TSK1, more tasks than its length" ||
  bad "the bad puts: $(grep -E 'vm1 tp: tasksprobe (short|long|magic|many)' $T | tr '\n' '|')"
g "asvm0 untouched" -1 && ok "the guest in VM 0's form: -1, nothing written to its buffer" || bad "VM 0's form from the guest: $(grep 'vm1 tp: tasksprobe asvm0' $T)"
g info -1 && ok "the guest asking another machine's INFO: -1" || bad "the guest's INFO: $(grep 'vm1 tp: tasksprobe info' $T)"
g records 1 && ok "the guest's calls went by records" || bad "records: $(grep 'vm1 tp: tasksprobe records' $T)"
part put reads > $W/put.txt
age=$(sed -n 's/^hdr len 32 state 2 bits 32 put yes age \([0-9]*\)$/\1/p' $W/put.txt | head -1)
grep -q "^tasksprobe read 1: 480\$" $W/put.txt && [ -n "$age" ] && [ "$age" -lt 5000 ] &&
  ok "VM 0's read: 480 bytes, the record $age ms old" || bad "VM 0's read after the put: $(head -3 $W/put.txt | tr '\n' '|')"
grep -q "^task 1 0 1 S 0 0 -1 100 0 0 1000000 5000 name=init cmd=/sbin/init tail0=yes\$" $W/put.txt &&
  grep -q "^task 7 1 7 R 1000 0 -1 101 1000 7 2000000 10000 name=spin cmd=spin --forever tail0=yes\$" $W/put.txt &&
  ok "the tasks as put: init, spin (user 1000), every number" || bad "the tasks: $(grep '^task' $W/put.txt | tr '\n' '|')"
grep -q "^task 9 1 9 ? 0 0 -1 102 2000 14 3000000 15000 name=?\[31mevil? cmd=evil ?\]0;pwned? ?end tail0=yes\$" $W/put.txt &&
  ok "the escape-named task: name, command line and state cleaned to '?', zeros past each NUL" || bad "the escape-named task: $(grep '^task 9' $W/put.txt)"
grep -q "^tasksprobe read 1: 40\$" $W/put.txt && grep -q "^tasksprobe read 0: -1\$" $W/put.txt && grep -q "^tasksprobe read 99: -1\$" $W/put.txt &&
  grep -q "^tasksprobe read 1: -1\$" $W/put.txt && ok "reads into 40 bytes: 40; of VM 0, of 99, into 31 bytes: -1" ||
  bad "the short and refused reads: $(grep '^tasksprobe read' $W/put.txt | tr '\n' '|')"
part paused pend > $W/paused.txt
pa=$(sed -n 's/^hdr len 32 state 4 bits 32 put yes age \([0-9]*\)$/\1/p' $W/paused.txt | head -1)
[ -n "$pa" ] && [ "$pa" -ge 3000 ] && grep -q "name=spin" $W/paused.txt && ok "paused: state 4, the record kept, $pa ms old" || bad "paused: $(head -3 $W/paused.txt | tr '\n' '|')"
part stopped send > $W/stopped.txt
grep -q "^tasksprobe read 1: 32\$" $W/stopped.txt && grep -q "^hdr len 32 state 3 bits 32 put no age -1\$" $W/stopped.txt &&
  ok "stopped: state 3, the record dropped" || bad "stopped: $(tr '\n' '|' < $W/stopped.txt)"
rm -f $W/hd.img
[ $fail = 0 ] || exit 1
exit 0
