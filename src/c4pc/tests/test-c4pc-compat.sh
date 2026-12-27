#!/bin/bash
# test-c4pc-compat.sh -- 32-bit programs on the 64-bit C4IX in QEMU
# (plan-compat32; make test-c4pc-compat), as test-c4pc-view.sh runs:
# c4pcw64.elf --hv with KVM on 4 processors, VM 0 the 64-bit C4IX at its
# desktop, its console's shell on COM1 (qser.py), the PC's keyboard QEMU's
# monitor (sendkey: Shift+Alt+Tab to the desktop's Terminal, under the
# Machines and System Monitor windows --hv opens, then typed into it), its screen QEMU's
# screendump, its sound an SB16 that QEMU records to a WAV.
#   - pkg install doom netsurf from a package set on hd0: no ix64 package
#     of either, so the ix32 ones (doom-32, netsurf-32) with lib32-32, its
#     libraries at /lib32 (C6), and doom-shareware, which doom recommends
#   - Doom, 32-bit, typed into the desktop's Terminal with -window: its
#     demo in that window (the screen has a picture's colours, and moves
#     between two dumps 2 s apart); ps names it "(32)"
#   - NetSurf, 32-bit, typed as "netsurf &": a window of its own with
#     about:welcome drawn (white the screen did not have before); ps "(32)"
#   - Doom, 32-bit, from COM1 with no window: the whole display (a
#     picture, moving), then the desktop back when it ends
#   - its sound: the WAV is not silence (PCM_START from a 32-bit task)
#   - no panic, no task killed, no loader's complaint
# Needs c4pcw64.elf, .c4pc/disk64/c4ix.c4r and .c4pc/disk64.tar (make
# c4pc.iso), the package set (make c4ix-pkgs), e2fsprogs, and QEMU with KVM.
#   QEMU=path       the emulator
#   COMPAT_REPO=dir another package set (default .c4pc/pkgs)
set -u
cd "$(dirname "$0")/../../.."
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
REPO=${COMPAT_REPO:-.c4pc/pkgs}
W=.c4pc/compat; rm -rf $W; mkdir -p $W/repo
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pcw64.elf .c4pc/disk64/c4ix.c4r .c4pc/disk64.tar $REPO/INDEX; do
  [ -f $f ] || { echo "test-c4pc-compat: $f is not built (make c4pc.iso c4ix-pkgs)"; exit 1; }
done
. src/c4pc/tests/skip.sh
if [ ! -x "$Q" ] || [ ! -w /dev/kvm ]; then skip_all "32-bit programs on the 64-bit C4IX in QEMU (no qemu-system-x86_64 with KVM)"; fi
command -v mke2fs > /dev/null || skip_all "32-bit programs on the 64-bit C4IX in QEMU (no e2fsprogs)"
accel="-accel kvm -cpu host"
# the package set on hd0: its INDEX and the packages these need
cp $REPO/INDEX $W/repo/
[ -f $REPO/INDEX.sig ] && cp $REPO/INDEX.sig $W/repo/
for d in ix32 ix64 all; do [ -d $REPO/$d ] && cp -r $REPO/$d $W/repo/; done
mb=$(( $(du -sm $W/repo | cut -f1) * 5 / 4 + 32 ))
mke2fs -q -t ext2 -b 4096 -d $W/repo $W/repo.img ${mb}M
rm -rf $W/repo
P=$(realpath $W)
# keys on the PC's keyboard (QEMU's sendkey): TEXT and Enter, as qser steps in K
keys () {
  K=(); local i c k
  for (( i = 0; i < ${#1}; i++ )); do
    c=${1:i:1}
    case "$c" in
      " ") k=spc;; "-") k=minus;; "/") k=slash;; ".") k=dot;; "&") k=shift-7;; *) k=$c;;
    esac
    K+=("mon:sendkey $k" "sleep:0.1")
  done
  K+=("mon:sendkey ret" "sleep:0.2")
}
WAD=/usr/games/doom/doom1.wad
keys "doom -window -iwad $WAD"; KD=("${K[@]}")
keys "netsurf &"; KN=("${K[@]}")
timeout 900 "$Q" $accel -smp 4 -m ${QEMU_MEM:-2048} -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$W/ser.sock,server=on,wait=off -monitor unix:$W/mon.sock,server=on,wait=off \
  -audiodev wav,id=snd0,path=$P/sound.wav -device sb16,audiodev=snd0 \
  -drive file=$W/repo.img,format=raw,if=ide,index=0 \
  -kernel c4pcw64.elf -append "--hv --mmu --no-store --gui 1024x768 -- --desktop --no-top" \
  -initrd ".c4pc/disk64/c4ix.c4r,.c4pc/disk64.tar drive" 2> $W/qemu.err &
q=$!
QSER_T=120 QSER_MON=$W/mon.sock python3 src/c4pc/tests/qser.py $W/ser.sock $W/s.txt "expect:c4ix-sh" "sleep:8" \
  "send:mount hd0 /mnt/r\\n" "sleep:2" \
  "send:pkg --repo /mnt/r install doom netsurf; echo pkg-done-\$?\\n" "expect:pkg-done-" "sleep:1" \
  "send:ls /lib32\\n" "sleep:1" "send:grep compat32 /proc/cpuinfo\\n" "sleep:1" \
  "mon:screendump $P/desk.ppm" "sleep:1" \
  "mon:sendkey alt-shift-tab" "sleep:2" "note:doom window" "${KD[@]}" "sleep:30" "mon:screendump $P/win1.ppm" "sleep:2" "mon:screendump $P/win2.ppm" \
  "send:ps\\n" "sleep:2" "note:doom window over" \
  "send:pkill doom; echo killed-1\\n" "expect:killed-1" "sleep:4" \
  "mon:screendump $P/desk2.ppm" "sleep:1" \
  "note:netsurf" "${KN[@]}" "sleep:40" "mon:screendump $P/ns.ppm" \
  "send:ps\\n" "sleep:2" "note:netsurf over" \
  "send:pkill netsurf; echo killed-2\\n" "expect:killed-2" "sleep:4" \
  "note:doom full" "send:doom -iwad $WAD > /tmp/doomfull.txt 2>&1 &\\n" "sleep:30" \
  "mon:screendump $P/full1.ppm" "sleep:2" "mon:screendump $P/full2.ppm" \
  "send:ps\\n" "sleep:2" "note:doom full over" \
  "send:pkill doom; echo killed-3\\n" "expect:killed-3" "sleep:5" "mon:screendump $P/back.ppm" \
  "send:cat /tmp/doomfull.txt\\n" "sleep:2" \
  "send:shutdown\\n" "sleep:20" > $W/qser.out
st=$?
kill $q 2> /dev/null; wait $q 2> /dev/null
cat $W/qser.out
tr -d '\r' < $W/s.txt > $W/s.lf
L=$W/s.lf
[ $st = 0 ] && ok "every step's answer came" || bad "a step's answer never came (qser: $(cat $W/qser.out))"
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
S () { python3 -I src/c4pc/tests/compat-screen.py "$@" 2> /dev/null || echo 0; }
ge () { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a + 0 >= b + 0) }'; }
has "/proc/cpuinfo says compat32" " compat32"
has "pkg: doom has no 64-bit package, the 32-bit one taken" "doom: no 64-bit package; the 32-bit one"
has "pkg: netsurf has no 64-bit package, the 32-bit one taken" "netsurf: no 64-bit package; the 32-bit one"
has "pkg: lib32-32 installed with them" "installing lib32-32"
has "pkg: doom-shareware, which doom recommends" "installing doom-shareware"
has "pkg: done" "pkg-done-0"
has "/lib32 holds the 32-bit libc4ix" "libc4ix.c4s"
between () { sed -n "/^@@ $1\$/,/^@@ $1 over\$/p" $L; }
between "doom window" | grep -aqE "doom(\.c4r)? \(32\)" && ok "ps: the windowed Doom is 32-bit, (32)" || bad "ps: no doom (32) while windowed"
between "netsurf" | grep -aqE "netsurf(\.c4r)? \(32\)" && ok "ps: NetSurf is 32-bit, (32)" || bad "ps: no netsurf (32)"
between "doom full" | grep -aqE "doom(\.c4r)? \(32\)" && ok "ps: the full-display Doom is 32-bit, (32)" || bad "ps: no doom (32) on the full display"
c=$(S colours $W/win1.ppm); m=$(S diff $W/win1.ppm $W/win2.ppm); d=$(S diff $W/desk.ppm $W/win1.ppm)
ge $c 64 && ge $m 0.5 && ge $d 3 && ok "Doom in a window: $c colours, $d% of the screen changed, $m% moving" \
  || bad "Doom in a window: $c colours (64), $d% changed (3), $m% moving between dumps (0.5)"
nw=$(S newwhite $W/desk2.ppm $W/ns.ppm)
ge $nw 3 && ok "NetSurf's window: about:welcome drawn, $nw% of the screen new white" || bad "NetSurf's window: $nw% new white (3)"
c=$(S colours $W/full1.ppm); m=$(S diff $W/full1.ppm $W/full2.ppm); dd=$(S diff $W/desk2.ppm $W/full1.ppm)
ge $c 64 && ge $m 0.5 && ge $dd 30 && ok "Doom on the full display: $c colours, $dd% of the screen changed, $m% moving" \
  || bad "Doom on the full display: $c colours (64), $dd% changed (30), $m% moving (0.5)"
b=$(S diff $W/desk2.ppm $W/back.ppm)
ge 20 $b && ok "the desktop back after the full-display Doom ($b% unlike it was)" || bad "the desktop not back: $b% unlike it was (20 at most)"
r=$(python3 -I src/c4pc/tests/compat32-media.py $W/full1.ppm $W/sound.wav 2>&1 | sed 's/.*, //')
case "$r" in *"sound ok"*) ok "the 32-bit Doom's sound through the SB16: $r";; *) bad "sound: $r";; esac
grep -aqE "panic|c4ix: task [0-9]+ .*(fault|killing)|not on the 64-bit kernel yet|loader:" $L && { bad "a panic, a fault or a loader's complaint:"; grep -aE "panic|fault|killing|not on the 64-bit kernel yet|loader:" $L | head -5; }
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"   # passed: its scratch goes (failed, or C4_KEEP_SCRATCH=1: kept)
[ $fail = 0 ] && echo "test-c4pc-compat: passed" || echo "test-c4pc-compat: FAILED (the serial log: $L)"
exit $fail
