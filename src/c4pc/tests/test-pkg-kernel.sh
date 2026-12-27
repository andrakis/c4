#!/bin/bash
# test-pkg-kernel.sh [32|64] -- a new kernel by pkg (make test-pkg-kernel,
# docs/c4ix-packages.md, "The kernel"), at 32 bits and at 64. A PC in QEMU
# with KVM, its disk installed from the CD, driven over COM1 (qser.py); the
# repositories are folders of a second disk. /proc/version's release tells
# the kernels apart: the disk starts with 0, which does not say its system
# calls either (a kernel from before 2026-12-17), and 2 and 3 are newer ones.
#   1. pkg upgrade: the kernel alone, for the new base waits for it; asked
#      for a restart, "no" leaves the machine as it is. A login says so; the
#      same command again says to restart first
#   2. a newer kernel still, before the restart: "y" restarts the machine,
#      and what is kept is the kernel that ran, not the one never started
#   3. the disk again: kernel 3. pkg upgrade now brings the base, and asks
#      nothing. No login says anything
#   4. GRUB's last entry: the kernel before, with the new system
#   5. on c4pc-host, its input a file and no one at a terminal: pkg says that
#      a restart is wanted and asks nothing, and the next command runs
#   6. the power gone part way: every write the upgrade makes to the disk is
#      kept (diskrec.c), and /boot looked at as it is after each one. Every
#      kernel file and the menu is a whole old one or a whole new one, always
#   7. a full disk: pkg says so, and /boot is as it was
# grub.cfg is one GRUB can read (grub-script-check), and e2fsck finds
# nothing wrong.
set -u
cd "$(dirname "$0")/../../.." || exit 1
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
REPO=.c4pc/pkgs
W=.c4pc/pkgkern
rm -rf "${W:?}"; mkdir -p $W
# no file of this test is over 1 GB (its disks): a mistake here must not fill
# the machine it runs on
ulimit -f 1100000
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
PATH=$PATH:/sbin
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "a new kernel by pkg (no qemu-system-x86_64 with KVM)"; fi
command -v debugfs > /dev/null || skip_all "a new kernel by pkg (no debugfs)"
gcc -shared -fPIC -O2 -o $W/diskrec.so src/c4pc/tests/diskrec.c -ldl || bad "diskrec.c does not compile"
boot () {   # NAME HOW (cd, disk) STEPS...
  local n=$1 how=$2; shift 2
  local k=(-drive file=$D,format=raw,if=ide,index=0 -drive file=$R,format=raw,if=ide,index=1)
  case $how$w in
    cd32) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    cd64) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pcw64.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive") ;;
    *) k+=(-boot c) ;;
  esac
  timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m ${QEMU_MEM:-512} -machine pc,vmport=off -display none -no-reboot \
    -nic none -serial unix:$W/$n.sock,server=on,wait=off "${k[@]}" 2> $W/$n-qemu.err &
  local q=$!
  QSER_T=${QSER_T:-240} python3 src/c4pc/tests/qser.py $W/$n.sock $W/$n.txt "$@" > $W/$n-qser.out; echo $? > $W/$n.st
  # (restarted by itself: with -no-reboot QEMU has ended)
  up=1; for i in 1 2 3 4 5 6; do case "$(ps -o stat= -p $q 2> /dev/null)" in ''|Z*) up=0; break ;; esac; sleep 0.5; done
  kill $q 2> /dev/null; wait $q 2> /dev/null
  tr -d '\r' < $W/$n.txt > $W/$n.lf
  [ "$(cat $W/$n.st)" = 0 ] || bad "$w: boot $n: a step's answer never came ($(tail -1 $W/$n-qser.out))"
}
sec () { awk -v a="==$2" -v b="==$3" '$0==a{on=1;next} $0==b{on=0} on' $W/$1.lf; }
# the KB free in the ext2 IMG (debugfs's IMG?offset=N too)
freekb () { debugfs -R stats "$1" 2> /dev/null | awk '/^Free blocks:/ {f = $3} /^Block size:/ {b = $3} END {if (f != "" && b) printf "%d\n", f * (b / 1024)}'; }
disk () { debugfs -R "$1" "$D?offset=$off" 2> /dev/null; }
END=("send:shutdown\\n" "sleep:12")
for w in ${1:-32 64}; do
  echo "  ---   $w bits"
  D=$W/hd$w.img; R=$W/repo$w.img; K=/boot/c4ix$w.c4r; t=text; [ $w = 64 ] && t=text64
  truncate -s 1G $D
  rm -rf $W/r; mkdir $W/r
  python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/r/r2 busybox-$w /usr/share/pkgbb.txt "a newer busybox" > /dev/null || bad "$w: the newer busybox"
  b2=$(python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/r/r2 base-$w /usr/share/pkgkern.txt "a newer base") || bad "$w: the newer base"
  k2=$(python3 -I src/c4pc/tests/pkgcheck.py kernel $REPO $W/r/r2 $w 1 'release 1\n' 'release 2\n') || bad "$w: kernel 2"
  k3=$(python3 -I src/c4pc/tests/pkgcheck.py kernel $REPO $W/r/r3 $w 2 'release 1\n' 'release 3\n') || bad "$w: kernel 3"
  k4=$(python3 -I src/c4pc/tests/pkgcheck.py kernel $REPO $W/r/r4 $w 3 'release 1\n' 'release 4\n') || bad "$w: kernel 4"
  mke2fs -q -t ext2 -b 4096 -d $W/r $R 160M
  s=(); for l in mode=install disk=hd0 "components=busybox" versions=$t swap=0; do s+=("cmd:echo $l >> /tmp/a"); done
  boot a$w cd "expect:c4ix-sh" "sleep:2" "cmd:mount cdrom" "${s[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" "${END[@]}"
  off=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[454:458])[0] * 512)' $D)
  disk "ls -l /usr/lib/pkg/records" | grep -q "kernel-$w.pkg" && ok "$w: the CD's install put kernel-$w on, with base" || bad "$w: no record of kernel-$w after the install"
  # the disk's kernel an older one
  disk "dump $K $W/k1"
  python3 -I -c 'import sys
b = open(sys.argv[1], "rb").read()
for x, y in ((b"release 1\n", b"release 0\n"), (b"\ncalls ", b"\ncallz ")):
    assert b.count(x) == 1, x
    b = b.replace(x, y)
open(sys.argv[2], "wb").write(b)' $W/k1 $W/k0 || bad "$w: the older kernel"
  printf 'rm %s\nwrite %s %s\n' $K $W/k0 $K > $W/dbg; debugfs -w -f $W/dbg "$D?offset=$off" > $W/put.log 2>&1
  D0=$W/hd0-$w.img; cp --sparse=always $D $D0
  # (plan-fonts) the CD's install put the display's faces in /boot; then the
  # disk as one from before the kernel packages had them: none in /boot, and
  # an entry with a screen (never booted here) that loads none
  disk "stat /boot/c4fonts.tar" | grep -q "^Inode:" && ok "$w: the CD's install put the faces in /boot (c4fonts.tar)" || bad "$w: no /boot/c4fonts.tar after the install"
  disk "dump /boot/grub/grub.cfg $W/g0-$w.cfg"
  ! grep -q c4fonts.tar $W/g0-$w.cfg && ok "$w: its menu, text alone, loads no faces" || bad "$w: the text menu names c4fonts.tar"
  m=c4pc.elf; [ $w = 64 ] && m=c4pcw64.elf
  printf 'menuentry "Fonts test, a screen" {\n  set gfxpayload=1024x768x32,1024x768\n  multiboot /boot/%s --gui 1024x768 --mmu -- --root hd0p1 --desktop --no-top\n  module %s %s\n}\n' $m $K ${K#/boot/} >> $W/g0-$w.cfg
  printf 'rm /boot/c4fonts.tar\nrm /boot/grub/grub.cfg\nwrite %s /boot/grub/grub.cfg\n' $W/g0-$w.cfg > $W/dbg; debugfs -w -f $W/dbg "$D?offset=$off" > $W/put2.log 2>&1
  boot b$w disk "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:mount hd1 /tmp/r" "cmd:echo ==U" \
    "send:pkg --repo /tmp/r/r2 upgrade\\n" "expect:[Y/n]" "send:y\\n" "expect:[y/N]" "cmd:n" "cmd:echo ==W" "cmd:cat /proc/version" "cmd:ls /boot" "cmd:echo ==S" \
    "cmd:sh" "cmd:exit" "cmd:echo ==A" "cmd:pkg --repo /tmp/r/r2 -y upgrade" "cmd:echo ==T" \
    "send:pkg --repo /tmp/r/r3 upgrade\\n" "expect:[Y/n]" "send:\\n" "expect:[y/N]" "send:y\\n" "expect:restarting the machine" "sleep:8"
  sec b$w V U | grep -qx "release 0" || bad "$w: the older kernel is not the one that booted: $(sec b$w V U | tr '\n' ' ')"
  sec b$w U W | grep -q "^pkg: the new kernel first: base-$w needs it" && sec b$w U W | grep -q "^pkg: installing kernel-$w $k2 " && ! sec b$w U W | grep -q "installing base-" &&
    ok "$w: pkg upgrade puts in kernel $k2 and leaves the base until it runs" || bad "$w: the first upgrade: $(sec b$w U W | tail -8 | tr '\n' ' ')"
  sec b$w U W | grep -q "^pkg: 1 package to upgrade:" && sec b$w U W | grep -qE "^  kernel-$w:ix$w [^ ]+ -> $k2 \([0-9]+ KB\)" && sec b$w U W | grep -q "more wait for the new kernel" && sec b$w U W | grep -qE "^  These wait for the new kernel, and are not installed yet:.* base-$w( |\.)" &&
    ok "$w: pkg upgrade at a terminal lists what it will upgrade and asks first [Y/n]" || bad "$w: the upgrade's question: $(sec b$w U W | head -6 | tr '\n' ' ')"
  sec b$w U W | grep -q "Not restarted" && sec b$w W S | grep -qx "release 0" && ok "$w: asked for a restart; \"n\" leaves it running" || bad "$w: after \"n\": $(sec b$w U S | tail -8 | tr '\n' ' ')"
  sec b$w W S | grep -qx "c4ix$w.c4r.old" && ok "$w: the old kernel is kept in /boot" || bad "$w: /boot: $(sec b$w W S | tr '\n' ' ')"
  sec b$w S A | grep -q "^A new kernel is installed" && ok "$w: a login says that a restart is wanted" || bad "$w: the login says nothing"
  sec b$w A T | grep -q "which is installed and not running yet: reboot first" && ok "$w: the same command before it: restart first" || bad "$w: again: $(sec b$w A T | tail -3 | tr '\n' ' ')"
  [ $up = 0 ] && ok "$w: \"y\" restarts the machine" || bad "$w: the machine did not restart"
  disk "dump $K.old $W/kept"; cmp -s $W/kept $W/k0 && ok "$w: what is kept is the kernel that ran, not the one never started" || bad "$w: $K.old is not the kernel that ran"
  disk "dump /boot/grub/grub.cfg $W/grub$w.cfg"
  if command -v grub-script-check > /dev/null; then grub-script-check $W/grub$w.cfg 2> $W/gsc && ok "$w: GRUB can read its menu" || bad "$w: grub.cfg: $(head -2 $W/gsc)"; fi
  # (plan-fonts) the kernel package brought the faces, and the entry with a
  # screen loads them -- it alone; in the kernel before's too
  sec b$w W S | grep -qx "c4fonts.tar" && disk "stat /boot/c4fonts.tar" | grep -q "^Inode:" && ok "$w: pkg upgrade put the faces in /boot" || bad "$w: no /boot/c4fonts.tar after the upgrade: $(sec b$w W S | tr '\n' ' ')"
  awk '/^# pkg: the kernel before/ { exit } { print }' $W/grub$w.cfg > $W/main$w.cfg
  [ "$(grep -c 'c4fonts.tar' $W/main$w.cfg)" = 1 ] && grep -A4 '^menuentry "Fonts test, a screen"' $W/main$w.cfg | sed '/^}/q' | grep -qx '  module /boot/c4fonts.tar c4fonts.tar fonts' &&
    ok "$w: GRUB's menu: the entry with a screen loads them, and it alone" || bad "$w: the faces in the menu: $(grep -n 'c4fonts\|^menuentry' $W/main$w.cfg | tr '\n' ' ')"
  grep -q '^    module /boot/c4fonts.tar[.a-z]* c4fonts.tar fonts$' $W/grub$w.cfg && ok "$w: ... and its entry under the kernel before loads faces too" || bad "$w: the kernel before's entry: $(grep -n 'c4fonts' $W/grub$w.cfg | tr '\n' ' ')"
  [ "$(grep -c '^submenu "The kernel before' $W/grub$w.cfg)" = 1 ] && [ "$(grep -c "module $K.old " $W/grub$w.cfg)" = "$(grep -c "^  module $K " $W/grub$w.cfg)" ] &&
    ok "$w: the menu has the old kernel once, with every entry" || bad "$w: grub.cfg: $(grep -n 'submenu\|module' $W/grub$w.cfg | tr '\n' ' ')"
  boot c$w disk "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:mount hd1 /tmp/r" "cmd:echo ==U" \
    "cmd:pkg --repo /tmp/r/r2 -y upgrade" "cmd:echo ==W" "cmd:sh" "cmd:exit" "cmd:echo ==L" "cmd:pkg list" "cmd:pkg verify" "cmd:echo ==M" "${END[@]}"
  sec c$w V U | grep -qx "release 3" && sec c$w V U | grep -q "^calls [1-9]" && ok "$w: started again: the new kernel" || bad "$w: after the restart: $(sec c$w V U | tr '\n' ' ')"
  sec c$w U W | grep -q "^pkg: installing base-$w $b2 " && ! sec c$w U W | grep -qi "restart" && ok "$w: the base goes in now, and nothing is asked" || bad "$w: the second upgrade: $(sec c$w U W | tail -5 | tr '\n' ' ')"
  sec c$w U W | grep -o "^pkg: installing [a-z]*" | tr '\n' ' ' | grep -q "installing base .*installing busybox" && ok "$w: the base before busybox, which needs it" || bad "$w: the order: $(sec c$w U W | grep '^pkg: inst' | tr '\n' ' ')"
  ! sec c$w W L | grep -q "new kernel" && ok "$w: no login speaks of a restart" || bad "$w: a login still speaks of a restart"
  sec c$w L M | grep -qF "i kernel-$w:ix$w $k3 " && sec c$w L M | grep -q "every file is as it was installed" && ok "$w: pkg list and verify agree" || bad "$w: pkg: $(sec c$w L M | tail -4 | tr '\n' ' ')"
  # GRUB's keys, over COM1: Ctrl-E the last entry, Enter into it, Enter its first
  boot d$w disk "expect:highlighted" "send:$(printf '\005')" "sleep:1" "send:\\r" "sleep:2" "send:\\r" "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:ls /usr/share/pkgkern.txt" "cmd:echo ==U" "${END[@]}"
  sec d$w V U | grep -qx "release 0" && sec d$w V U | grep -q "pkgkern.txt" && ok "$w: GRUB's last entry runs the kernel before" || bad "$w: the old entry: $(sec d$w V U | tr '\n' ' ')"
  m=./c4pc-host; [ $w = 64 ] && m=./c4pc-host64w
  disk "dump $K $W/kr"
  printf '%s\n' 'mount hd1 /tmp/r' 'echo ==U' 'pkg --repo /tmp/r/r4 upgrade' 'echo next ran' 'echo ==V' shutdown |
    timeout -k 10 300 $m --mmu -m 256 --disk $D --disk $R $W/kr --root hd0p1 --no-top 2>&1 | tr -d '\r' > $W/e$w.lf
  sec e$w U V | grep -q "^pkg: installing kernel-$w $k4 " && sec e$w U V | grep -q "Restart it when it suits you" && ! sec e$w U V | grep -q "y/N" && sec e$w U V | grep -qx "next ran" &&
    ok "$w: no one at a terminal: said, not asked" || bad "$w: with no terminal: $(sec e$w U V | tail -6 | tr '\n' ' ')"
  disk "dump $K.old $W/kept"; cmp -s $W/kept $W/kr && ok "$w: and the kernel kept is the one before that" || bad "$w: $K.old after the third"
  disk "dump /boot/grub/grub.cfg $W/grub$w.cfg"; [ "$(grep -c '^submenu "The kernel before' $W/grub$w.cfg)" = 1 ] && ok "$w: still once in the menu" || bad "$w: $(grep -c '^submenu "The kernel before' $W/grub$w.cfg) times in the menu"
  # the power gone after any write: the same upgrade again, recorded, from a
  # disk with nothing waiting, and once more on top (the kernel never started)
  # (the disk as boot a made it, its kernel the older one)
  k=$(basename $K); P=$W/cut; rm -rf $P; mkdir -p $P/old $P/new
  for f in $(tar -xOzf $(ls $W/r/r2/ix$w/kernel-${w}_*.pkg) +FILES | sed 's|/boot/\([^ ]*\) .*|\1|'); do tar -xOzf $(ls $W/r/r2/ix$w/kernel-${w}_*.pkg) boot/$f > $P/new/$f; done
  for f in $(ls $P/new) ; do debugfs -R "dump /boot/$f $P/old/$f" "$D0?offset=$off" 2> /dev/null; done
  debugfs -R "dump /boot/grub/grub.cfg $P/old/grub.cfg" "$D0?offset=$off" 2> /dev/null
  cp --sparse=always $D0 $P/hd.img
  printf '%s\n' 'mount hd1 /tmp/r' 'echo ==U' 'pkg --repo /tmp/r/r2 upgrade' 'echo ==V' shutdown > $P/in
  DISKREC=$P/hd.img DISKREC_OUT=$P/rec LD_PRELOAD=$PWD/$W/diskrec.so timeout -k 10 300 $m --mmu -m 256 --disk $P/hd.img --disk $R $W/k0 --root hd0p1 --no-top < $P/in 2>&1 | tr -d '\r' > $W/f$w.lf
  sec f$w U V | grep -q "^pkg: installing kernel-$w $k2 " || bad "$w: the recorded upgrade: $(sec f$w U V | tail -3 | tr '\n' ' ')"
  debugfs -R "dump /boot/grub/grub.cfg $P/new/grub.cfg" "$P/hd.img?offset=$off" 2> /dev/null
  python3 -I src/c4pc/tests/pkgcheck.py cuts $D0 $P/rec $w $P/old $P/new > $W/cuts$w.txt && ok "$w: the power gone after any write: /boot has whole kernels and a whole menu ($(tail -1 $W/cuts$w.txt | sed 's/.*cuts: //; s/: OK//'))" ||
    { bad "$w: the power gone part way:"; head -8 $W/cuts$w.txt; tail -1 $W/cuts$w.txt; }
  # a full disk: the filesystem made as small as it goes (resize2fs), then no
  # more than 3 MB of it left free. Nothing big is written here for it (in
  # 2026-12-17's first version a count that came out negative had head write
  # until the host's own disk was full)
  dd if=$D0 of=$P/part bs=1M skip=$((off / 1048576)) conv=sparse status=none
  e2fsck -fy $P/part > $P/small.txt 2>&1; resize2fs -M $P/part >> $P/small.txt 2>&1
  head -c $off $D0 > $P/full.img; cat $P/part >> $P/full.img; rm -f $P/part
  truncate -s 1G $P/full.img           # (as long as its partition table says: a hole)
  left=$(freekb "$P/full.img?offset=$off")
  case $left in ''|*[!0-9]*) bad "$w: the small disk's free room is not a number: '$left'"; left=0 ;; esac
  if [ $left -gt 65536 ]; then bad "$w: the small disk has $left KB free still"
  elif [ $left -gt 3072 ]; then
    dd if=/dev/urandom of=$P/fill bs=1K count=$((left - 3072)) status=none; debugfs -w -R "write $P/fill /root/fill" "$P/full.img?offset=$off" > /dev/null 2>&1; rm -f $P/fill
    left=$(freekb "$P/full.img?offset=$off")
  fi
  [ "${left:-9999}" -le 3072 ] || bad "$w: the small disk is not full: $left KB free"
  printf '%s\n' 'mount hd1 /tmp/r' 'df' 'echo ==U' 'pkg --repo /tmp/r/r2 upgrade' 'echo ==V' 'ls /boot' 'echo ==W' shutdown |
    timeout -k 10 300 $m --mmu -m 256 --disk $P/full.img --disk $R $W/k0 --root hd0p1 --no-top 2>&1 | tr -d '\r' > $W/g$w.lf
  same=1; for f in $(ls $P/old); do g=$f; [ $f = grub.cfg ] && g=grub/grub.cfg; debugfs -R "dump /boot/$g $P/now" "$P/full.img?offset=$off" 2> /dev/null; cmp -s $P/now $P/old/$f || same=0; done
  sec g$w U V | grep -q "kernel-$w: does not fit on the disk" && [ $same = 1 ] && ! sec g$w V W | grep -q "pkgnew\|\.old" && ! sec g$w U V | grep -qi restart &&
    ok "$w: a full disk ($left KB free): said, and /boot is as it was" || bad "$w: a full disk (same $same): $(sec g$w U W | tail -8 | tr '\n' ' ')"
  rm -rf $P; truncate -s 0 $D0
  grep -aqiE "page fault|permission denied|cannot start" $W/[bcde]$w.lf && bad "$w: $(grep -aiE -m1 'page fault|permission denied|cannot start' $W/[bcde]$w.lf)"
  dd if=$D of=$W/p.img bs=1M skip=$((off / 1048576)) status=none conv=sparse; e2fsck -fn $W/p.img > $W/fsck$w.txt 2>&1 && ok "$w: e2fsck: the disk is clean" || bad "$w: e2fsck: $(tail -2 $W/fsck$w.txt | head -1)"
  truncate -s 0 $D $R $W/p.img
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg-kernel: OK" || { echo "test-pkg-kernel: FAILED (logs in $W)"; exit 1; }
