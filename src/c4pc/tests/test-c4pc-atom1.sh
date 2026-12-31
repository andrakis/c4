#!/bin/bash
# test-c4pc-atom1.sh -- CAS, XCHG and FADD as instructions on a machine of
# one CPU (plan-pgaccel A1; make test-c4pc-atom1). They used to trap there,
# and C4IX ran each one in the trap (sched.c sched_atomic).
#  1. src/c4pc/tests/atom-bare.c on a bare machine with no CPUs and no trap
#     handler: c4pc-host, c4pc-host64w and libjs print the same results, and
#     c4pc-host and libjs run the same number of cycles (it halted before);
#  2. src/c4ix/tests/atomtest.c in C4IX at one CPU: on the 32-bit C4IX under
#     c4pc-host and libjs, and on the 64-bit C4IX under c4pc-host64w, built
#     32-bit (compat32) and 64-bit. Each op's result, 100,000 FADDs with a
#     handful of traps (not one each), a CAS after fork on its own copy, a
#     CAS that misses on a read-only map living, and the stores to one, and
#     a FADD on an unmapped page, ending in SIGSEGV.
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/atom1
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
I=src/c4bb/images
for f in c4pc-host c4pc-host64w c4sc-host c4sc-host32 c4ix.c4r $I/c4ix32.c4r $I/disk .c4pc/disk64; do
  [ -e $f ] || { echo "test-c4pc-atom1: $f is not built"; exit 1; }
done
rm -rf $W; mkdir -p $W
cc () { "$@" > $W/cc.txt 2>&1 || { cat $W/cc.txt; echo "test-c4pc-atom1: FAILED (compiling)"; exit 1; }; }
cc ./c4sc-host32 compile -O src/c4pc/tests/atom-bare.c $W/bare32.c4r
cc ./c4sc-host compile -O src/c4pc/tests/atom-bare.c $W/bare64.c4r

# 1. the bare machine
echo "test-c4pc-atom1: a bare machine, no CPUs, no trap handler"
want='bare: cas match 5 9
bare: cas miss 9 9
bare: xchg 9 -3
bare: fadd -3 7
bare: fadd wraps 1
bare: 1000 fadds 2000'
cyc () { grep -aoE '^(c4pc|libjs): [0-9]+ cycles' "$1" | grep -oE '[0-9]+ cycles' | grep -oE '^[0-9]+'; }
timeout 60 ./c4pc-host -s $W/bare32.c4r < /dev/null > $W/b-pc32.txt 2>&1
timeout 60 ./c4pc-host64w -s $W/bare64.c4r < /dev/null > $W/b-pc64.txt 2>&1
timeout 120 node libjs/cli.js -s $W/bare32.c4r < /dev/null > $W/b-js.txt 2>&1
for e in pc32 pc64 js; do
  [ "$(grep -a '^bare:' $W/b-$e.txt)" = "$want" ] && ok "$e: each op's result and word" || { bad "$e: each op's result and word"; head -5 $W/b-$e.txt; }
done
a=$(cyc $W/b-pc32.txt); b=$(cyc $W/b-js.txt)
[ -n "$a" ] && [ "$a" = "$b" ] && ok "c4pc-host and libjs: the same cycles ($a)" || bad "c4pc-host and libjs: the same cycles ($a, $b)"

# 2. C4IX at one CPU
cp -rs "$(realpath $I/disk)" $W/d32
cp -rs "$(realpath .c4pc/disk64)" $W/d64
cc ./c4sc-host32 compile -O src/c4ix/tests/atomtest.c $W/d32/atomtest.c4r
cc ./c4sc-host32 compile -O src/c4ix/tests/atomtest.c $W/d64/atom32.c4r
cc ./c4sc-host compile -O src/c4ix/tests/atomtest.c $W/d64/atom64.c4r
printf 'wait 4\n/atomtest.c4r\necho status $?\nexit\n' > $W/in32.txt
printf 'wait 4\n/atom32.c4r\necho status $?\n/atom64.c4r\necho status $?\nexit\n' > $W/in64.txt
timeout 300 ./c4pc-host --as-libjs -s --mmu -m 64 -c 20000000000 -d $W/d32 $I/c4ix32.c4r < $W/in32.txt > $W/x-pc32.txt 2>&1
timeout 900 node libjs/cli.js --mmu -m 64 -c 3000000000 -d $W/d32 $I/c4ix32.c4r < $W/in32.txt > $W/x-js.txt 2>&1
timeout 300 ./c4pc-host64w --as-libjs -s --mmu -m 64 -c 20000000000 -d $W/d64 c4ix.c4r < $W/in64.txt > $W/x-pc64.txt 2>&1
# the 64-bit run holds two programs' lines: each half checked on its own
awk '/word of 4/ { p = 1 } /word of 8/ { p = 0 } p' $W/x-pc64.txt > $W/x-compat32.txt
awk '/word of 8/ { p = 1 } p' $W/x-pc64.txt > $W/x-c64.txt
for e in pc32 js compat32 c64; do
  L=$W/x-$e.txt
  w=4; [ $e = c64 ] && w=8
  echo "test-c4pc-atom1: atomtest in C4IX ($e)"
  has () { grep -qaF -- "$2" $L && ok "$e: $1" || bad "$e: $1 ('$2')"; }
  has "its word is $w bytes" "atom: word of $w"
  has "a CAS that matches" "atom: cas match 5 9"
  has "a CAS that misses" "atom: cas miss 9 9"
  has "XCHG" "atom: xchg 9 -3"
  has "FADD" "atom: fadd -3 7"
  has "FADD wraps at the word" "atom: fadd wraps 1"
  has "100,000 FADDs, and a handful of traps over them" "atom: 100000 fadds 100000 traps"
  grep -qaE "atom: 100000 fadds 100000 traps [0-9]+ few 1" $L && ok "$e: ... not one each" || bad "$e: ... not one each ($(grep -a '100000 fadds' $L))"
  has "after fork, the child's CAS on its own copy" "atom: fork child cas 12 parent's word 1"
  has "a CAS that misses on a read-only map: no fault" "atom: ro cas miss waited 1 status 0 signal 0"
  has "a CAS that matches there: SIGSEGV" "atom: ro cas match waited 1 status -1 signal 11"
  has "an XCHG there: SIGSEGV" "atom: ro xchg waited 1 status -1 signal 11"
  has "a FADD on an unmapped page: SIGSEGV" "atom: unmapped fadd waited 1 status -1 signal 11"
  has "the kernel never runs one in the trap" "atom: done"
  ! grep -qaF "atomic opcode" $L || bad "$e: the kernel ran one in the trap"
done
[ "$(grep -ac '^status 0' $W/x-pc64.txt)" = 2 ] && ok "compat32 and 64: both programs' status 0" || bad "compat32 and 64: both programs' status 0"
[ $fail = 0 ] && echo "test-c4pc-atom1: passed" || echo "test-c4pc-atom1: FAILED (the logs: $W)"
exit $fail
