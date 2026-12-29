#!/bin/bash
# test-c4ix-libc64.sh -- libc at 64 bits (make test-c4ix-libc64).
#
# The programs of src/c4ix/libc/tests that test-libjs.sh holds to their
# .txt at 32 bits, run on the 64-bit machine (c4pc-host64w, the 64-bit disk):
# libjs has no 64-bit word, and an int, a long, a pointer and every structure
# libc hands out are of another size there, so what passes at 32 bits says
# little about it. The reference is the same file, or NAME.64.txt beside it
# where the word shows in what a program prints.
#
# Then LP64 (plan-lp64 L5): libctest, unixtest and nettest built -mlp64
# against the libraries' LP64 copies (/lib/lp64/libc.c4s; disk64.sh), as
# /bin/lp64-NAME on the same disk, beside the ILP64 programs above, which
# are as they were. Their reference is NAME.lp64.txt where an LP64 program
# prints otherwise (an int is 4 bytes), else the ILP64 build's.
#   LIBC64="libctest nettest"   only those (lp64-libctest: the LP64 one)
set -u
D64=${LIBC_DISK64:-.c4pc/disk64}
T=src/c4ix/libc/tests
W=.c4pc/libc64
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
rm -rf $W && mkdir -p $W
[ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] || { bad "no c4pc-host64w or $D64 (make c4pc-host64w .c4pc/disk64.tar)"; exit 1; }
want () { [ -z "${LIBC64:-}" ] || [[ " $LIBC64 " == *" $1 "* ]]; }
host () {   # host NAME IN ARGS...: a session; its output in $W/NAME.out
  local n=$1 in=$2; shift 2
  printf "$in" > $W/$n.in
  timeout 900 ./c4pc-host64w -s -m 256 -c 60000000000 --no-accel --no-osaccel "$@" -d $D64 $D64/c4ix.c4r < $W/$n.in 2> $W/$n.err | tr -d '\r' > $W/$n.out
}
held () {   # held NAME REF WHAT [lp64]: $W/NAME.got is the reference
  local ref=$T/$2.txt; [ -f $T/$2.64.txt ] && ref=$T/$2.64.txt
  [ -n "${4:-}" ] && [ -f $T/$2.lp64.txt ] && ref=$T/$2.lp64.txt
  if [ -s $W/$1.got ] && cmp -s $W/$1.got $ref; then ok "$1: $3"
  else bad "$1: $3"; diff $W/$1.got $ref | head -${LIBC64_LINES:-12}; tail -2 $W/$1.out; fi
}
# NAME  COMMANDS  FIRST  LAST  WHAT: what it prints from FIRST to LAST
lines () {
  want $1 || return
  for f in ${6:---mmu}; do
    local n=$1; [ $f = --mmu ] || n=$1$f
    host $n "$2" $f
    sed -n "/$3/,/$4/p" $W/$n.out > $W/$n.got
    held $n $1 "$5"
  done
}
echo "  ---   libc at 64 bits"
lines libctest 'wait 4\nlibctest -v -n 3 one two\nexit\n' '^printf: \[42' 'libctest: done' "strings, stdio, printf and scanf, stdlib, floats, time"
lines unixtest 'wait 4\nunixtest\nexit\n' '^lseek: set' 'unixtest: done' "vfork, execve, waitpid, lseek, fstat, links and truncate" "--mmu --no-mmu"
lines forktest 'wait 4\nforktest\nexit\n' '^copies: the child' 'forktest: done' "fork copies memory at its addresses, pipes, wait, exec, no leak"
lines regextest 'wait 4\nregextest\nexit\n' '^re BRE ' 'regextest: done' "regex, fnmatch, glob, wide characters"
lines nettest 'wait 4\nnettest\nexit\n' '^htons 0x1234' 'nettest: done' "BSD sockets over loopback, and the names"
lines randtest 'wait 4\nrandtest\nexit\n' '^getrandom 32: ' 'randtest: done' "getrandom, /dev/urandom, clock_gettime and time()"
lines bttest 'wait 4\nbttest\nexit\n' '^bttest: start' 'bttest: done' "stdio_ext.h, fflush of input, tmpfile, long double, posix_spawn" "--mmu --no-mmu"
lines strops 'wait 4\nstrops\nexit\n' '^strops: [0-9]* checks' 'strops: done' "libc's string functions, the c4str accelerators' and the loops" "--mmu --no-osaccel"
lines ptytest 'wait 4\nptytest\nexit\n' '^pair: master' 'ptytest: done' "ptys, their line discipline, Ctrl-C, SIGWINCH, the hang-up" "--mmu --no-mmu"
lines credtest 'wait 4\ncredtest\nexit\n' '^credtest: start' '^credtest: done' "user and group ids, set*id's rules" "--mmu --no-mmu"
lines iconvtest 'wait 4\niconvtest\nexit\n' 'UTF-8>ISO-8859-1 ' 'iconvtest: done' "iconv, popen, posix_memalign, mkdtemp"
if want pthreadtest; then
  for c in "" "--cpus 2 --parallel"; do
    n=pthreadtest${c:+-smp}
    host $n 'wait 4\npthreadtest\nexit\n' --mmu $c
    grep -a '^pthreadtest:' $W/$n.out > $W/$n.got
    held $n pthreadtest "pthread.h, errno per thread, FILEs from four threads${c:+, on 2 processors}"
    s=$(grep -ac -E '^pstorm [0-3] [0-9]+ xyz$' $W/$n.out)
    [ "$s" = 200 ] && ok "$n: 200 lines four threads print at once, every one whole" || bad "$n: lines four threads print at once: $s of 200 whole"
  done
fi
# LP64 NAME COMMANDS FIRST LAST WHAT [FLAGS]: as lines, for /bin/lp64-NAME
lp64lines () {
  want lp64-$1 || return
  for f in ${6:---mmu}; do
    local n=lp64-$1; [ $f = --mmu ] || n=lp64-$1$f
    host $n "$2" $f
    sed -n "/$3/,/$4/p" $W/$n.out > $W/$n.got
    held $n $1 "LP64, $5" lp64
  done
}
lp64lines libctest 'wait 4\nlp64-libctest -v -n 3 one two\nexit\n' '^printf: \[42' 'libctest: done' "strings, stdio, printf and scanf, stdlib, floats, time"
lp64lines unixtest 'wait 4\nlp64-unixtest\nexit\n' '^lseek: set' 'unixtest: done' "vfork, execve, waitpid, lseek, fstat, links and truncate" "--mmu --no-mmu"
lp64lines nettest 'wait 4\nlp64-nettest\nexit\n' '^htons 0x1234' 'nettest: done' "BSD sockets over loopback, and the names"
if want pictest; then
  host pictest 'wait 4\npictest A 15 > /tmp/a &\npictest B 15 > /tmp/b &\nwait\ncat /tmp/a\ncat /tmp/b\nexit\n' --mmu
  grep -qx "A: ok" $W/pictest.out && grep -qx "B: ok" $W/pictest.out && ! grep -q crossed $W/pictest.out &&
    ok "pictest: two tasks share libc's code and keep their own data" || { bad "pictest"; tail -5 $W/pictest.out; }
fi
[ $fail = 0 ] || { echo "  (the sessions: $W/*.out)"; exit 1; }
echo "test-c4ix-libc64: OK"
