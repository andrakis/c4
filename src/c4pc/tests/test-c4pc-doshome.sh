#!/bin/bash
# test-c4pc-doshome.sh -- a C4DOS guest's home drive, B: (pc/hv.c C_HOME,
# vm up and vm home; docs/c4pc-hypervisor.md; make test-c4pc-doshome), in
# QEMU as test-c4pc-hvrace.sh runs the hypervisor: c4pc.elf --hv with KVM, VM
# 0 the 32-bit C4IX at its text console on COM1, its hd0 an ext2 made here
# (mke2fs -d) with machine d: C4DOS's kernel, and its boot archive with an
# AUTOEXEC.BAT of the test's own:
#     TYPE B:SEEN.TXT, then ECHO boot-mark > B:SEEN.TXT
# Checks:
#   - vm up d gives it /vm/d/home.tar (none yet: empty) as B:, and DRIVES.SYS
#     says files are written to B: (before, it said HOME=B: cannot be written)
#   - the first boot: no SEEN.TXT to type; the second boot (vm stop, vm up
#     again: the machine made again, its home taken first): boot-mark typed
#   - read back here (debugfs): /vm/d/home.tar on VM 0's disk, a tar with
#     SEEN.TXT holding boot-mark, and no home.tar.new left
# Needs c4pc.elf, .c4pc/kernel/c4ix32.c4r, .c4pc/disk.tar, .c4pc/c4dos.tar,
# C4DOS's kernel ($C4PC_DOS/c4dos32.c4r), QEMU with KVM, mke2fs -d and debugfs.
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
DOS=${C4PC_DOS:-libjs/images/dos}
W=.c4pc/doshome; rm -rf $W; mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar .c4pc/c4dos.tar $DOS/c4dos32.c4r; do
  [ -f $f ] || { echo "test-c4pc-doshome: $f is not built (make c4pc.iso)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "a C4DOS guest's home drive in QEMU (no qemu-system-x86_64 with KVM)"; fi
PATH=$PATH:/sbin:/usr/sbin
command -v debugfs > /dev/null && command -v mke2fs > /dev/null || skip_all "a C4DOS guest's home drive (no e2fsprogs)"

# VM 0's disk: /vm/d with C4DOS's kernel and its archive, AUTOEXEC.BAT the test's
mkdir -p $W/root/vm/d $W/root/vm/images
cp $DOS/c4dos32.c4r $W/root/vm/images/
python3 -I - .c4pc/c4dos.tar $W/root/vm/d/boot.tar << 'PY'
import sys, tarfile, io
src, dst = sys.argv[1], sys.argv[2]
auto = b"@ECHO OFF\r\nECHO home-test-start\r\nTYPE B:SEEN.TXT\r\nECHO boot-mark > B:SEEN.TXT\r\nECHO home-test-done\r\n"
with tarfile.open(src) as t, tarfile.open(dst, "w", format=tarfile.USTAR_FORMAT) as o:
    seen = 0
    for m in t.getmembers():
        if m.name.lstrip("./").lower() == "autoexec.bat":
            m.size = len(auto); o.addfile(m, io.BytesIO(auto)); seen = 1
        else:
            o.addfile(m, t.extractfile(m) if m.isfile() else None)
    if not seen:
        m = tarfile.TarInfo("autoexec.bat"); m.size = len(auto); o.addfile(m, io.BytesIO(auto))
PY
printf 'system c4dos\nkernel /vm/images/c4dos32.c4r\nboot /vm/d/boot.tar\nmb 64\nmmu yes\nargs \nautostart no\n' > $W/root/vm/d/vm.cfg
mke2fs -q -t ext2 -b 1024 -d $W/root/vm $W/hd.img 192M || { echo "test-c4pc-doshome: mke2fs -d failed"; exit 1; }

rm -f $W/ser.sock $W/mon.sock $W/s.txt
timeout 600 "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-768} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -drive file=$W/hd.img,format=raw,if=ide,index=0 \
  -kernel c4pc.elf -append "--hv --mmu --no-store --gui 800x600 -- --no-top" \
  -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=120 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" "send:ls /vm/d\\n" "expect:vm.cfg" \
  "note:boot1" "send:vm up d\\n" "expect:d: home-test-done" "sleep:5" "note:boot1 over" \
  "send:vm stop d -f\\n" "expect:d halted" "sleep:5" \
  "send:ls -l /vm/d\\n" "expect:home.tar" "sleep:1" \
  "note:boot2" "send:vm up d\\n" "expect:d: home-test-done" "sleep:5" "note:boot2 over" \
  "send:vm stop d -f\\n" "expect:d halted" "sleep:5" "send:sync\\n" "sleep:2" \
  "send:shutdown\\n" "sleep:20" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
part () { sed -n "/^@@ $1\$/,/^@@ $1 over\$/p" $L; }
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
part boot1 > $W/b1.txt; part boot2 > $W/b2.txt
grep -qaF "vm: d: its home drive B: is /vm/d/home.tar (0 KB)" $W/b1.txt && ok "vm up: d given /vm/d/home.tar as B: (none yet: empty)" || bad "vm up said no home drive ($(grep -a 'home' $W/b1.txt | head -2))"
grep -qaF "files are written to B: (HOME=B:)" $W/b1.txt && ok "DRIVES.SYS: files are written to B:" || bad "DRIVES.SYS's home ($(grep -a 'HOME=' $W/b1.txt | head -1))"
! grep -qaF "d: boot-mark" $W/b1.txt && ok "the first boot: no SEEN.TXT to type yet" || bad "the first boot typed boot-mark"
grep -qaE "vm[0-9]+ d's home drive B:, [1-9][0-9]* files" $W/b2.txt && ok "the second start: its home given with what the first wrote (SEEN.TXT and DOS's directory list)" || bad "the second start's home ($(grep -a "home drive" $W/b2.txt | head -2))"
grep -qaF "d: boot-mark" $W/b2.txt && ok "the second boot typed B:SEEN.TXT: boot-mark" || bad "the second boot did not type boot-mark"
debugfs -R "dump /d/home.tar $W/home.tar" $W/hd.img > /dev/null 2>&1
if [ -s $W/home.tar ] && python3 -I -c "
import sys, tarfile
t = tarfile.open(sys.argv[1]); n = {m.name.upper(): m for m in t.getmembers()}
m = n.get('SEEN.TXT'); sys.exit(0 if m and b'boot-mark' in t.extractfile(m).read() else 1)" $W/home.tar; then
  ok "/vm/d/home.tar on VM 0's disk: SEEN.TXT holds boot-mark"
else bad "/vm/d/home.tar on VM 0's disk ($(python3 -I -c 'import sys,tarfile; print([m.name for m in tarfile.open(sys.argv[1]).getmembers()])' $W/home.tar 2>&1 | head -1))"; fi
debugfs -R "ls /d" $W/hd.img 2> /dev/null | grep -q "home.tar.new" && bad "home.tar.new left" || ok "no home.tar.new left"
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)" $L && { bad "a panic or a fault:"; grep -aE "panic|fault|killing" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-c4pc-doshome: passed" || echo "test-c4pc-doshome: FAILED (the serial log: $L)"
exit $fail
