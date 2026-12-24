#!/bin/bash
# test-c4pc-or1k.sh [STEP...] -- Linux on OpenRISC 1000 as a guest of c4pc
# (plan B, pc/hvor1k.c): jor1k's kernel and files on c4or1k's emulator,
# compiled into c4pc's kernels, in QEMU with KVM. STEP is b1 ... (default:
# all of them).
#   b1  c4pc.elf and c4pc64.elf with --or1k: Linux the PC's only machine,
#       its kernel and 9p root (the base set) as modules; the shell's
#       prompt on COM1, `uname -a`, within the plan's time
# Each step drives the serial line with or1k-expect.py: it waits for the
# shell's prompt, types a command at each one, and says when the first came.
#   QEMU=path    qemu-system-x86_64 (default: on PATH, or ~/opt/pctools/bin)
#   VMLINUX=...  the kernel (the Makefile's: ../jorconsole/jor1k-sysroot/or1k/vmlinux.bin)
set -u
. src/c4pc/skip.sh
W=.c4pc/or1k
mkdir -p $W
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
VMLINUX=${VMLINUX:-../jorconsole/jor1k-sysroot/or1k/vmlinux.bin}
IDX=src/c4or1k/images/bootfs.idx BLOB=src/c4or1k/images/bootfs.blob
[ -x "$Q" ] && [ -w /dev/kvm ] || skip_all "Linux on OpenRISC in QEMU (no qemu-system-x86_64 with KVM)"
[ -f "$VMLINUX" ] && [ -f $IDX ] || skip_all "Linux on OpenRISC (no $VMLINUX: ~/git/jorconsole)"
STEPS=${*:-b1}
X=src/c4pc/or1k-expect.py
PROMPT='[#$] $'

# qemu ELF APPEND INITRD: a PC of 512 MB, the serial line ours
qemu () {
  echo "$Q -accel kvm -cpu host -machine vmport=off -m 512 -display none -no-reboot -nic none -monitor none" \
       "-serial stdio -device isa-debug-exit,iobase=0xf4,iosize=4 -kernel $1 -append \"$2\" -initrd \"$3\""
}

b1 () {
  echo "  ---   b1: --or1k, Linux the PC's only machine"
  printf 'uname -a\necho B1-$((6*7))\n' > $W/b1-cmds.txt
  for e in c4pc.elf c4pc64.elf; do
    local log=$W/b1-$e.log
    eval "python3 $X 60 '$PROMPT' $W/b1-cmds.txt -- $(qemu $e "--or1k --no-cdrom --no-store" "$VMLINUX or1k-kernel,$IDX or1k-idx,$BLOB or1k-blob")" \
      > $log 2>&1 < /dev/null
    local st=$? t
    t=$(sed -n 's/^\[expect\] first prompt after \([0-9.]*\) s.*/\1/p' $log)
    [ $st = 0 ] && ok "$e: the shell's prompt on COM1 after ${t:-?} s (QEMU's start included; the plan: 4 to 6 s)" ||
      { bad "$e: no shell (or1k-expect.py: $(grep -a '\[expect\]' $log | tail -1))"; tail -5 $log | sed 's/^/        /'; continue; }
    grep -aq 'Linux openrisc 4.1.0' $log && ok "$e: uname -a says Linux openrisc 4.1.0" || bad "$e: uname -a"
    grep -aq '^B1-42' $log && ok "$e: the shell runs a command (B1-42)" || bad "$e: echo B1-\$((6*7))"
    awk -v t="${t:-99}" 'BEGIN { exit !(t < 10) }' && ok "$e: under 10 s to the prompt" || bad "$e: ${t:-?} s to the prompt (10 at most)"
  done
}

for s in $STEPS; do $s; done
[ $fail = 0 ] && echo "test-c4pc-or1k: OK ($STEPS)" || echo "test-c4pc-or1k: FAILED"
exit $fail
