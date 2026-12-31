#!/bin/bash
# test-c4ix-cpu1sig.sh -- signals on CPU 1 of 64-bit C4IX whose CPUs run at
# once (c4pc-host64w --cpus 2 --parallel), at 32 bits (compat32) and at 64
# (make test-c4ix-cpu1sig; test-c4pc.sh runs it too). cpu1sig
# (src/c4ix/tests/cpu1sig.c), linked with libc, pins itself to CPU 1 and
# takes its own SIGUSR1 and twenty children's SIGCHLD through a handler
# that writes to a pipe its poll waits on: PostgreSQL's latch, and how its
# postmaster learns that a child has ended.
#
# At 32 bits a handler's first run asked CPU 0 for an opcode (libc's
# trampoline, __opcode("OPCD")) through the parallel engine's records of
# the CPUs, which the engine's 32-bit copy laid out otherwise than the
# 64-bit engine (c4pc's par.c, struct pcpu): CPU 0 never saw the request,
# and CPU 1 waited for its answer for ever. PostgreSQL's fast shutdown hung
# so on Cyron's db at 2 CPUs (plan-cepg P5), its checkpointer "run" on CPU 1
# with its cycles stopped; its start too, the postmaster never learning
# that the startup process had ended. Also at 2 CPUs taking turns
# (--cpus 2, the simulated engine), which never had the fault.
#   CPU1_BITS=32   that size alone
set -u
cd "$(dirname "$0")/../../.."
I=${CPU1_IMAGES:-src/c4bb/images}
W=.c4pc/cpu1sig
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
for f in c4pc-host64w c4ix.c4r c4sc-host c4sc-host32 c4rlink c4rlink32 .c4pc/disk64 .c4pc/d64/lib/libc.c4s $I/disk/c4ix-libc.c4s $I/disk/c4ix-libc4ix.c4s; do
  [ -e $f ] || { echo "test-c4ix-cpu1sig: $f is not built"; exit 1; }
done
rm -rf $W; mkdir -p $W
cp -rs "$(realpath .c4pc/disk64)" $W/disk
# the 32-bit libc at /lib32, as lib32-32 puts it (and test-ce-pg64)
mkdir -p $W/disk/lib32
cp $I/disk/c4ix-libc.c4s $W/disk/lib32/libc.c4s
cp $I/disk/c4ix-libc4ix.c4s $W/disk/lib32/libc4ix.c4s
echo "  ---   signals on CPU 1, the CPUs at once"
./c4sc-host32 compile -O -fno-builtin -c -I src/c4ix/libc/include src/c4ix/tests/cpu1sig.c $W/t32.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink32 $W/t32.c4o -l $W/disk/lib32/libc.c4s -o $W/disk/cpu1sig32.c4r >> $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4ix-cpu1sig: FAILED (no 32-bit cpu1sig)"; exit 1; }
./c4sc-host compile -O -fno-builtin -c -I src/c4ix/libc/include src/c4ix/tests/cpu1sig.c $W/t64.c4o > $W/cc.txt 2>&1 &&
  ./c4rlink $W/t64.c4o -l .c4pc/d64/lib/libc.c4s -o $W/disk/cpu1sig64.c4r >> $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4ix-cpu1sig: FAILED (no 64-bit cpu1sig)"; exit 1; }
for bits in ${CPU1_BITS:-32 64}; do
  for how in parallel turns; do
    c="--cpus 2"; [ $how = parallel ] && c="--cpus 2 --parallel"
    printf 'wait 4\n/cpu1sig%s.c4r\necho cpu1sig-status $?\nexit\n' $bits > $W/in$bits.txt
    # a CPU that waits for ever never ends the session: the time out does
    timeout -k 5 ${CPU1_TIMEOUT:-300} ./c4pc-host64w -s --mmu -m 128 $c -d $W/disk ./c4ix.c4r < $W/in$bits.txt 2>&1 | tr -d '\r' > $W/s$bits-$how.out
    r=${PIPESTATUS[0]}
    L=$W/s$bits-$how.out
    what="$bits bits, 2 CPUs $([ $how = parallel ] && echo at once || echo taking turns)"
    if grep -q "^cpu1sig: a word of $((bits / 8)) bytes, on cpu 1$" $L &&
       grep -q '^cpu1sig: its own SIGUSR1 woke it, on cpu 1$' $L &&
       grep -q '^cpu1sig: SIGCHLD woke it 20 of 20 times, on cpu 1$' $L &&
       grep -q '^cpu1sig: done, 1 handled$' $L && grep -q '^cpu1sig-status 0' $L && [ $r = 0 ]; then
      ok "$what: on CPU 1, its own SIGUSR1 and 20 children's SIGCHLD each woke its poll"
    else
      bad "$what (the session's status $r):"; grep -a '^cpu1sig' $L | sed 's/^/        /'
      { [ $r = 124 ] || [ $r = 137 ]; } && echo "        (timed out: a CPU waiting for ever)"
    fi
  done
done
[ $fail = 0 ] && [ -z "${C4_KEEP_SCRATCH:-}" ] && rm -rf "$W"
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.out)"; exit 1; }
exit 0
