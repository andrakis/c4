#!/bin/bash
# test-pkg-revert.sh [32|64] -- pkg revert and its hold (make test-pkg-revert;
# docs/c4ix-packages.md, "Going back"; plan-pkghistory.md H3), at 32 bits
# and at 64. A PC in QEMU with KVM, its disk installed from the CD (base,
# the kernel and busybox), driven over COM1 (qser.py) as test-pkg-kernel.sh's
# is; the repository a folder of a second disk, in the layout
# tools/pkgsets.py makes, keeping three sets of what was installed:
#   O  older, made before pkg revert (its base says no pkg-has: revert),
#      and without busybox;
#   A  the packages the CD installed;
#   B  the newest: base and busybox a version on, and kernel 2.
# After the install, every boot after it has REVERT_MEM MB (64: the Pi's):
#   1. pkg upgrade to B, and the restart asked for: kernel 2 runs
#   2. pkg revert lists the three sets, B the newest; -P -n revert A is the
#      plan as the installer and the desktop read it (@need ..., the kernel
#      last, @total); -n revert O says O is older than pkg revert, and keeps
#      busybox, which O has not
#   3. pkg revert A asks first [Y/n], then puts base and busybox back, the
#      kernel last, and asks for the restart: kernel 1 runs again; the shell
#      runs; pkg list is A's; pkg verify is clean; /usr/lib/pkg/held names A
#   4. held: pkg upgrade passes them over, and says so; pkg install busybox
#      is refused; pkg revert marks A as held
#   5. pkg revert --undo: the hold lifted, then B's again, and its kernel 2
#      after the restart; nothing held
# e2fsck finds nothing wrong.
set -u
cd "$(dirname "$0")/../../.." || exit 1
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
REPO=.c4pc/pkgs
W=.c4pc/pkgrev
MEM=${REVERT_MEM:-64}
rm -rf "${W:?}"; mkdir -p $W
ulimit -f 1100000
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
PATH=$PATH:/sbin
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "pkg revert (no qemu-system-x86_64 with KVM)"; fi
command -v debugfs > /dev/null || skip_all "pkg revert (no debugfs)"
boot () {   # NAME HOW (cd, disk) MB STEPS...
  local n=$1 how=$2 mb=$3; shift 3
  local k=(-drive file=$D,format=raw,if=ide,index=0 -drive file=$R,format=raw,if=ide,index=1)
  case $how$w in
    cd32) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pc.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive") ;;
    cd64) k+=(-drive file=c4pc.iso,media=cdrom,if=ide,index=2,readonly=on -kernel c4pcw64.elf -append "--mmu --no-store -- --no-top" -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive") ;;
    *) k+=(-boot c) ;;
  esac
  timeout 900 "$Q" -accel kvm -cpu host -smp 2 -m $mb -machine pc,vmport=off -display none -no-reboot \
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
disk () { debugfs -R "$1" "$D?offset=$off" 2> /dev/null; }
END=("send:shutdown\\n" "sleep:12")
SA=$(sed -n '1s/^serial: //p' $REPO/INDEX)
[ -n "$SA" ] || { echo "test-pkg-revert: $REPO/INDEX has no serial (make c4ix-pkgs)"; exit 1; }
read SO SB < <(python3 -I -c 'import sys, time, calendar
t = calendar.timegm(time.strptime(sys.argv[1], "%Y%m%dT%H%M%SZ"))
print(*(time.strftime("%Y%m%dT%H%M%SZ", time.gmtime(t + d)) for d in (-86400, 86400)))' $SA)
O=$SO-00000000 A=$SA-aaaaaaaa B=$SB-bbbbbbbb
for w in ${1:-32 64}; do
  echo "  ---   $w bits"
  D=$W/hd$w.img; R=$W/repo$w.img; t=text; [ $w = 64 ] && t=text64
  truncate -s 1G $D; truncate -s 0 $R
  s=(); for l in mode=install disk=hd0 "components=busybox" versions=$t swap=0; do s+=("cmd:echo $l >> /tmp/a"); done
  boot a$w cd 512 "expect:c4ix-sh" "sleep:2" "cmd:mount cdrom" "${s[@]}" "send:c4si -a /tmp/a --progress\\n" "expect:@done" "sleep:2" "${END[@]}"
  off=$(python3 -c 'import sys,struct; b=open(sys.argv[1],"rb").read(512); print(struct.unpack("<I", b[454:458])[0] * 512)' $D)
  names=$(disk "ls /usr/lib/pkg/records" | tr ' \t' '\n\n' | sed -n 's/^\([a-z0-9][a-z0-9.-]*\)\.pkg$/\1/p' | sort -u)
  echo "$names" | grep -qx "busybox-$w" && echo "$names" | grep -qx "kernel-$w" && ok "$w: the CD installed $(echo $names)" ||
    { bad "$w: the CD's install: $(echo $names)"; continue; }
  # the three sets, of what was installed
  rm -rf $W/s $W/r; mkdir -p $W/s/bump $W/r
  vb=$(python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/s/bump busybox-$w /usr/share/pkgrev-busybox.txt "set B") &&
  vbase=$(python3 -I src/c4pc/tests/pkgcheck.py bump $REPO $W/s/bump base-$w /usr/share/pkgrev-base.txt "set B") &&
  k2=$(python3 -I src/c4pc/tests/pkgcheck.py kernel $REPO $W/s/bump $w 1 'release 1\n' 'release 2\n') || { bad "$w: set B's packages"; continue; }
  python3 -I - $REPO $W/s $w $SO $SA $SB $names << 'EOF' || { bad "$w: the sets"; continue; }
import os, shutil, sys
repo, out, w, so, sa, sb, names = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5], sys.argv[6], sys.argv[7:]
def stanzas(text):
    if text.startswith('serial:'):
        text = text.split('\n', 1)[1]
    return [s.strip('\n') + '\n' for s in text.split('\n\n') if s.strip()]
def name(s):
    return s.split('\n', 1)[0][len('name: '):]
def put(d, serial, sts, src):
    os.makedirs(d)
    for s in sts:
        f = next(l[6:] for l in s.split('\n') if l.startswith('file: '))
        os.makedirs(os.path.dirname(os.path.join(d, f)), exist_ok=True)
        shutil.copy(os.path.join(src[name(s)], f), os.path.join(d, f))
    open(os.path.join(d, 'INDEX'), 'w').write(f'serial: {serial}\n' + '\n'.join(sts))
a = {name(s): s for s in stanzas(open(os.path.join(repo, 'INDEX')).read()) if name(s) in names}
assert sorted(a) == sorted(names), (sorted(a), names)
bump = {name(s): s for s in stanzas(open(os.path.join(out, 'bump', 'INDEX')).read())}
put(os.path.join(out, 'a'), sa, [a[n] for n in names], {n: repo for n in names})
put(os.path.join(out, 'b'), sb, [bump.get(n, a[n]) for n in names], {n: os.path.join(out, 'bump') if n in bump else repo for n in names})
o = [''.join(l for l in a[n].splitlines(True) if not l.startswith('pkg-has:')) for n in names if n != 'busybox-' + w]
put(os.path.join(out, 'o'), so, o, {n: repo for n in names})
EOF
  grep -q '^pkg-has: revert$' $W/s/a/INDEX && ok "$w: base's stanza says pkg-has: revert" || bad "$w: no pkg-has: revert in set A's base"
  python3 -I tools/pkgsets.py add $W/r/repo $W/s/o --commit 00000000 > /dev/null &&
  python3 -I tools/pkgsets.py add $W/r/repo $W/s/a --commit aaaaaaaa > /dev/null &&
  python3 -I tools/pkgsets.py add $W/r/repo $W/s/b --commit bbbbbbbb > /dev/null &&
  python3 -I tools/pkgsets.py check $W/r/repo > $W/check$w.txt || { bad "$w: pkgsets: $(tail -2 $W/check$w.txt)"; continue; }
  va=$(sed -n "/^name: base-$w\$/,/^\$/s/^version: //p" $W/s/a/INDEX)
  vba=$(sed -n "/^name: busybox-$w\$/,/^\$/s/^version: //p" $W/s/a/INDEX)
  ka=$(sed -n "/^name: kernel-$w\$/,/^\$/s/^version: //p" $W/s/a/INDEX)
  mke2fs -q -t ext2 -b 4096 -d $W/r $R 96M
  P="pkg --repo /tmp/r/repo"
  # 1. to B
  boot b$w disk $MEM "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:mount hd1 /tmp/r" "cmd:echo ==U" \
    "send:$P -y upgrade\\n" "expect:[y/N]" "send:y\\n" "expect:restarting the machine" "sleep:8"
  sec b$w U Z | grep -q "^pkg: installing kernel-$w $k2 " && sec b$w U Z | grep -q "^pkg: installing base-$w $vbase " &&
    ok "$w: pkg upgrade to set B: kernel $k2, base $vbase" || bad "$w: the upgrade to B: $(sec b$w U Z | grep '^pkg' | tail -5 | tr '\n' ' ')"
  [ $up = 0 ] && ok "$w: and the restart" || bad "$w: the machine did not restart after the upgrade"
  # 2., 3.
  boot c$w disk $MEM "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:mount hd1 /tmp/r" "cmd:echo ==L" "cmd:pkg list" \
    "cmd:echo ==S" "cmd:$P revert" "cmd:echo ==P" "cmd:$P -P -n revert $SA" "cmd:echo ==O" "cmd:$P -n revert 00000000" "cmd:echo ==R" \
    "send:$P revert aaaaaaaa\\n" "expect:[Y/n]" "send:\\n" "expect:[y/N]" "send:y\\n" "expect:restarting the machine" "sleep:8"
  sec c$w V L | grep -qx "release 2" && sec c$w L S | grep -qE "^i base-$w:ix$w $vbase " && ok "$w: kernel 2 runs, base $vbase" ||
    bad "$w: after the upgrade: $(sec c$w V S | tr '\n' ' ')"
  l=$(sec c$w S P)
  echo "$l" | grep -qE "^  $B  base $vbase, [0-9]+ packages  <- the newest$" && echo "$l" | grep -qE "^  $A  base $va, " && echo "$l" | grep -qE "^  $O  base $va, " &&
    [ "$(echo "$l" | grep -c '^  2')" = 3 ] && ok "$w: pkg revert lists the three sets, B the newest" || bad "$w: the list: $(echo "$l" | tr '\n' '|')"
  p=$(sec c$w P O | grep '^@')
  echo "$p" | grep -qx "@need base-$w $va ix$w [0-9]*" && echo "$p" | grep -qx "@need busybox-$w $vba ix$w [0-9]*" &&
    echo "$p" | grep '^@need' | tail -1 | grep -qx "@need kernel-$w $ka ix$w [0-9]*" && echo "$p" | tail -1 | grep -qx "@total [0-9]*" &&
    ok "$w: -P -n revert: @need base, busybox, the kernel last, @total" || bad "$w: -P -n revert: $(echo "$p" | tr '\n' '|')"
  sec c$w O R | grep -q "^pkg: $O was made before pkg revert" && sec c$w O R | grep -qx "pkg: kept, as $O has none of it: busybox-$w" &&
    ok "$w: -n revert to O: said to be older than pkg revert; busybox kept" || bad "$w: -n revert O: $(sec c$w O R | tr '\n' '|')"
  r=$(sec c$w R Z)
  echo "$r" | grep -q "back to $A:" && echo "$r" | grep -qE "^  kernel-$w:ix$w $k2 -> $ka " && ok "$w: pkg revert A lists what goes back and asks [Y/n]" ||
    bad "$w: the question: $(echo "$r" | head -6 | tr '\n' '|')"
  echo "$r" | grep -o "^pkg: installing [a-z0-9-]*" | tr '\n' ' ' | grep -qE "installing base-$w .*installing kernel-$w $" &&
    ok "$w: base first, the kernel last" || bad "$w: the order: $(echo "$r" | grep '^pkg: inst' | tr '\n' '|')"
  echo "$r" | grep -q "the set's kernel is installed" && [ $up = 0 ] && ok "$w: the restart asked for, and made" || bad "$w: the restart after the revert: $(echo "$r" | tail -4 | tr '\n' '|')"
  # 3., 4., 5.
  boot d$w disk $MEM "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:mount hd1 /tmp/r" "cmd:sh" "cmd:echo shell ran" "cmd:exit" \
    "cmd:echo ==L" "cmd:pkg list" "cmd:pkg verify" "cmd:echo ==H" "cmd:cat /usr/lib/pkg/held" "cmd:echo ==U" "cmd:$P upgrade" \
    "cmd:echo ==I" "cmd:$P install busybox-$w" "cmd:echo ==S" "cmd:$P revert" "cmd:echo ==X" \
    "send:$P -y revert --undo\\n" "expect:[y/N]" "send:y\\n" "expect:restarting the machine" "sleep:8"
  sec d$w V L | grep -qx "release 1" && sec d$w V L | grep -qx "shell ran" && ok "$w: kernel 1 runs again, and the shell" || bad "$w: after the revert: $(sec d$w V L | tr '\n' '|')"
  sec d$w L H | grep -qE "^i base-$w:ix$w $va " && sec d$w L H | grep -qE "^i busybox-$w:ix$w $vba " && sec d$w L H | grep -qE "^i kernel-$w:ix$w $ka " &&
    sec d$w L H | grep -q "every file is as it was installed" && ok "$w: pkg list is set A's, and pkg verify is clean" || bad "$w: list and verify: $(sec d$w L H | tr '\n' '|')"
  h=$(sec d$w H U)
  echo "$h" | grep -qx "$A /tmp/r/repo" && echo "$h" | grep -qx "busybox-$w" && echo "$h" | grep -qx "kernel-$w" &&
    ok "$w: /usr/lib/pkg/held: $A, and what it put back" || bad "$w: held: $(echo "$h" | tr '\n' '|')"
  sec d$w U I | grep -q "^pkg: the packages pkg revert put back are held at $A" && sec d$w U I | grep -q "nothing to upgrade" && ! sec d$w U I | grep -q "installing" &&
    ok "$w: pkg upgrade passes the held ones over, and says so" || bad "$w: upgrade while held: $(sec d$w U I | tr '\n' '|')"
  sec d$w I S | grep -q "^pkg: busybox-$w: is held at $A by pkg revert" && ok "$w: pkg install of a held package refused" || bad "$w: install while held: $(sec d$w I S | tr '\n' '|')"
  sec d$w S X | grep -qE "^  $A  .*<- held here \(pkg revert\)$" && sec d$w S X | grep -qE "^  $B  .*\(the newest\)$" &&
    ok "$w: pkg revert marks A as held" || bad "$w: the list while held: $(sec d$w S X | tr '\n' '|')"
  x=$(sec d$w X Z)
  echo "$x" | grep -q "^pkg: the hold at $A lifted" && echo "$x" | grep -q "^pkg: installing kernel-$w $k2 " && echo "$x" | grep -q "^pkg: installing base-$w $vbase " && [ $up = 0 ] &&
    ok "$w: pkg revert --undo: the hold lifted, set B again, and the restart" || bad "$w: --undo: $(echo "$x" | grep '^pkg' | tr '\n' '|')"
  boot e$w disk $MEM "expect:c4ix-sh" "sleep:8" "cmd:echo ==V" "cmd:cat /proc/version" "cmd:echo ==L" "cmd:pkg list" "cmd:pkg verify" \
    "cmd:ls /usr/lib/pkg" "cmd:echo ==M" "${END[@]}"
  sec e$w V L | grep -qx "release 2" && sec e$w L M | grep -qE "^i base-$w:ix$w $vbase " && sec e$w L M | grep -qE "^i busybox-$w:ix$w $vb " &&
    sec e$w L M | grep -q "every file is as it was installed" && ! sec e$w L M | grep -qw held &&
    ok "$w: kernel 2, set B's packages, verify clean, nothing held" || bad "$w: at the end: $(sec e$w V M | tr '\n' '|')"
  grep -aqiE "page fault|permission denied|cannot start|out of memory" $W/[bcde]$w.lf && bad "$w: $(grep -aiE -m1 'page fault|permission denied|cannot start|out of memory' $W/[bcde]$w.lf)"
  dd if=$D of=$W/p.img bs=1M skip=$((off / 1048576)) status=none conv=sparse; e2fsck -fn $W/p.img > $W/fsck$w.txt 2>&1 && ok "$w: e2fsck: the disk is clean" || bad "$w: e2fsck: $(tail -2 $W/fsck$w.txt | head -1)"
  truncate -s 0 $D $R $W/p.img
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept, for a look)
[ $fail = 0 ] && echo "test-pkg-revert: OK" || { echo "test-pkg-revert: FAILED (logs in $W)"; exit 1; }
