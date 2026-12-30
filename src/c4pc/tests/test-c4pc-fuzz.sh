#!/bin/bash
# test-c4pc-fuzz.sh -- c4pc's engine and devices under ASan and UBSan, given
# random and damaged input (src/c4pc/tests/fuzz.c; make test-c4pc-fuzz): device
# registers, the accelerators' arguments, machine code, programs, boot
# archives, discs and network frames, at 32 bits and at 64. The same seeds
# each time, so that a failure is one again:
#   .c4pc/fuzz32 MODE SEED COUNT [FILE]
# FUZZ_SEEDS=N: seeds of each kind (8); FUZZ_FROM=N: the first (1), for a
# longer look at new ones; FUZZ_MODES="regs tar": those alone; FUZZ_JOBS=N at once.
set -u
cd "$(dirname "$0")/../../.."
W=.c4pc/fuzz; rm -rf $W; mkdir -p $W/src/dir $W/in
N=${FUZZ_SEEDS:-8}; F=${FUZZ_FROM:-1}; J=${FUZZ_JOBS:-$(nproc)}; [ $J -gt 6 ] && J=6
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
. src/c4pc/tests/skip.sh
export ASAN_OPTIONS=detect_leaks=0:max_allocation_size_mb=1500:allocator_may_return_null=0 UBSAN_OPTIONS=print_stacktrace=1
echo "  ---   the engine and its devices, under a sanitizer"
# the files to be damaged: a program, an archive with a compressed member and
# a long name, a disc with Rock Ridge and Joliet names
printf 'int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }\nchar *s = "hello";\nint main(int c, char **v) { printf("%%s %%d %%s\\n", s, fib(10), v[0]); return 0; }\n' > $W/p.c
./c4sc-host32 compile -O $W/p.c $W/in/p32.c4r > /dev/null 2>&1 && ./c4sc-host compile -O $W/p.c $W/in/p64.c4r > /dev/null 2>&1 || { bad "the program to damage does not compile"; exit 1; }
yes "a line of a" | head -c 3000 > $W/src/a; yes "and of b" | head -c 5000 > $W/src/b; head -c 2500 /dev/zero > $W/src/dir/c
cp $W/src/a $W/src/a_name_long_enough_that_the_archive_must_say_it_apart_$(printf 'x%.0s' $(seq 90)).text
gzip -n9 < $W/src/a > $W/src/z.c4pcz
tar --format=gnu --sort=name --owner=0 --group=0 --mtime=@0 -C $W/src -cf $W/in/t.tar a b dir z.c4pcz $(cd $W/src; ls -d a_name*)
iso=
for x in xorrisofs genisoimage mkisofs; do command -v $x > /dev/null && { iso=$x; break; }; done
[ -n "$iso" ] && $iso -quiet -R -J -o $W/in/d.iso $W/src > /dev/null 2>&1
[ -s $W/in/d.iso ] || rm -f $W/in/d.iso
one () {   # one BITS MODE SEED COUNT [FILE]
  local e=$W/$1.$2.$3.err
  ./.c4pc/fuzz$1 "${@:2}" > /dev/null 2> $e < /dev/null && rm -f $e || echo "run again: .c4pc/fuzz$1 ${*:2}" >> $e
}
for bits in 32 64; do
  for m in ${FUZZ_MODES:-regs accel user code boot tar iso net}; do
    f= c=3000
    case $m in boot) f=$W/in/p$bits.c4r; c=60 ;; tar) f=$W/in/t.tar; c=400 ;; iso) f=$W/in/d.iso; c=200 ;; code) c=600 ;; net) c=20000 ;; esac
    if [ $m = iso ] && [ ! -f $f ]; then [ "${C4_NO_SKIP:-0}" = 1 ] && bad "$bits bits: no discs (none of xorrisofs, genisoimage, mkisofs)" || echo "  skip  $bits bits: discs (none of xorrisofs, genisoimage, mkisofs)"; continue; fi
    for s in $(seq $F $((F + N - 1))); do
      while [ $(jobs -rp | wc -l) -ge $J ]; do wait -n; done
      one $bits $m $s $c $f &
    done
    wait
    n=$(ls $W/$bits.$m.*.err 2> /dev/null | wc -l)
    if [ $n = 0 ]; then ok "$bits bits, $m: $N seeds of $c"
    else bad "$bits bits, $m: $n of $N seeds"; for e in $(ls $W/$bits.$m.*.err | head -3); do grep -m2 -E "ERROR|runtime error|took more|out of host" $e | cut -c1-150; grep -E "^ +#[0-9]+ .*src/c4pc" $e | head -3 | cut -c1-120; tail -1 $e; done; fi
  done
done
[ $fail = 0 ] || exit 1
exit 0
