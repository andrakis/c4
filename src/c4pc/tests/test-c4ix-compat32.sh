#!/bin/bash
# test-c4ix-compat32.sh -- a 32-bit program on the 64-bit C4IX (plan-compat32
# C2; make test-c4ix-compat32): c4pc-host64w, which has the 32-bit engine
# for a task's user mode, boots the 64-bit kernel on the 64-bit disk, and
# runs src/c4ix/tests/compat32-hello.c built by the 32-bit c4lc, beside a
# 64-bit program. The boot says 32-bit programs run (MMU_WMODE); the
# program says its word is 4 bytes, its argv in 4-byte words, a sum that
# wraps at 32 bits, its pid and SYS_SBRK's memory, a file written and read
# back, and exits 7; a 64-bit program runs after it as before. Then
# compat32-calls.c: records in and out, vectors, transfers past one step
# (plan-compat32 C3); then compat32-more.c: signals, fork, vfork, execve
# both ways, printf as a host opcode, a compare-and-swap, futex (C3b).
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/compat32
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r c4sc-host32 .c4pc/disk64; do
  [ -e $f ] || { echo "test-c4ix-compat32: $f is not built"; exit 1; }
done
rm -rf $W; mkdir -p $W
cp -rs "$(realpath .c4pc/disk64)" $W/disk
for p in compat32-hello compat32-calls compat32-more; do
  ./c4sc-host32 compile -O src/c4ix/tests/$p.c $W/disk/$p.c4r > $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4ix-compat32: FAILED (no $p.c4r)"; exit 1; }
done
printf 'wait 4\n/compat32-hello.c4r one two\necho status $?\n/c4ix-echo.c4r a 64-bit program after it\n/compat32-calls.c4r\necho calls-status $?\n/compat32-more.c4r\necho more-status $?\ndmesg\nexit\n' > $W/in.txt
timeout 300 ./c4pc-host64w --as-libjs -s --mmu -m 64 -c 20000000000 -d $W/disk c4ix.c4r < $W/in.txt > $W/out.txt 2> $W/err.txt
r=$?
L=$W/out.txt
has () { grep -qaF -- "$2" $L && ok "$1" || bad "$1 ('$2')"; }
[ $r = 0 ] && ok "the session ends with status 0" || bad "the session's status $r"
has "the boot says 32-bit programs run here" "mmu: 32-bit programs run beside 64-bit ones"
has "its word is 4 bytes" "compat32: a word of 4 bytes"
has "its argv, in 4-byte words" "compat32: argc 3 [/compat32-hello.c4r] [one] [two]"
has "2147483647 + 1 wraps at 32 bits" "compat32: 2147483647 + 1 = -2147483648"
has "a pid of its own" "compat32: pid 1"
has "SYS_SBRK's memory, touched" "compat32: 64 KB from SYS_SBRK, touched: 1"
has "a file written and read back" "compat32: read back: kept"
has "its exit status, 7" "status 7"
has "a 64-bit program after it" "a 64-bit program after it"
# compat32-calls.c: records, vectors and long transfers (plan-compat32 C3)
has "stat: its record, out (a RAM file of 300 KB)" "calls: stat 0 type 2 size 307200"
has "pipe: its two fds, out, and bytes through it" "calls: pipe fds 1 carried pipe!"
has "300 KB written and read, past one step each" "calls: wrote 307200 fstat size 307200 read 307200 differing 0"
has "lseek64: its two words, in and out" "calls: lseek64 0 at 100 0"
has "clock: its two words, out" "calls: clock 0 seconds>=0 1 ns<1e9 1"
has "getcwd: bytes" "calls: cwd /"
has "environ: a vector of 4-byte pointers" "calls: environ 1 first"
has "spawn: a 64-bit program, its argv 4-byte pointers" "spawned-by-a-32-bit-program"
has "waitpid: its record, out" "calls: spawn 1 waitpid 1 status 0"
has "the calls program's status, 0" "calls-status 0"
# compat32-more.c: signals, forks, execs, host opcodes, atomics, futex (C3b)
has "a signal to itself, its handler run (a 4-byte frame)" "more: signal handled 1"
has "fork: the child runs" "more: the fork's child"
has "fork: its status waited for" "more: fork 1 status 3"
has "vfork and an execve of a 64-bit program" "execd-64-from-32"
has "... waited for" "more: vfork and execve 1 status 0"
has "fork and an execve of a 32-bit program" "more: exec'd again, a word of 4"
has "... waited for" "more: execve 32 to 32 1 status 5"
has "printf, a host opcode, its arguments 4-byte words" "more: printf 42 ok -7"
has "a compare-and-swap" "more: cas 5 9"
has "futex: a 4-byte word compared" "more: futex 1"
has "the more program's status, 0" "more-status 0"
grep -aqE "not on the 64-bit kernel yet|killed|panic" $L && { bad "a refusal or a kill:"; grep -aE "not on the 64-bit kernel yet|killed|panic" $L | head -5; }
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-c4ix-compat32: passed" || echo "test-c4ix-compat32: FAILED (the log: $L)"
exit $fail
