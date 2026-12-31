#!/bin/sh
# c4pc-w32.sh OUT.o DIR "CFLAGS" SRC MOD... -- the 32-bit engine for
# c4pcw64.elf (plan-mixedword, docs/c4pc-hypervisor.md "Two words"): the
# engine's modules again at the 32-bit word (C4PC_WSECOND), their names
# w32_..., as one object to link beside the 64-bit engine.
#
# 1. each module compiled as it is, into DIR/raw;
# 2. DIR/w32names.h: a #define for every name those define, NAME to
#    w32_NAME, but SHARED's (the device lock's pointers and the parallel
#    engine's poll, the platform's to set: the first copy's alone);
# 3. each compiled again with the header first, into DIR;
# 4. ld -r into OUT.o, and every name it defines checked: w32_..., or the
#    build stops. A shared name defined twice would be two of a thing the
#    PC has one of (its disks' queue, the switch); the devices are not in
#    the second copy at all, and a name here that is not w32_ says so.
set -e
export LC_ALL=C
out=$1; dir=$2; cflags=$3; src=$4; shift 4
SHARED="eng_lock_fn eng_lock_depth_fn par_poll_fn"
rm -rf "$dir"; mkdir -p "$dir/raw"
for m in "$@"; do
  o=$(echo "$m" | tr / _)
  gcc $cflags -DC4PC_WSECOND -c "$src/$m.c" -o "$dir/raw/$o.o"
done
{
  echo "/* made by c4pc-w32.sh: the 32-bit engine's names in c4pcw64.elf */"
  nm -g --defined-only "$dir"/raw/*.o | awk 'NF == 3 { print $3 }' | sort -u | while read s; do
    case " $SHARED " in *" $s "*) continue ;; esac
    echo "#define $s w32_$s"
  done
} > "$dir/w32names.h"
for m in "$@"; do
  o=$(echo "$m" | tr / _)
  gcc $cflags -DC4PC_WSECOND -include "$dir/w32names.h" -c "$src/$m.c" -o "$dir/$o.o"
done
ld -m elf_x86_64 -r -o "$out" "$dir"/*.o
bad=$(nm -g --defined-only "$out" | awk 'NF == 3 && $3 !~ /^w32_/ { print $3 }')
if [ -n "$bad" ]; then echo "c4pc-w32.sh: the 32-bit engine defines names not its own: $bad" >&2; rm -f "$out"; exit 1; fi
# what it uses of the rest: the devices', the platform's and SHARED's, never
# a name the engine's modules define (that would be the 64-bit engine's)
nm -g --defined-only "$dir"/raw/*.o | awk 'NF == 3 { print $3 }' | sort -u > "$dir/defs.txt"
und=$(nm -u "$out" | awk '{ print $2 }' | sort -u | comm -12 - "$dir/defs.txt" | grep -v -x -E "$(echo $SHARED | tr ' ' '|')" || true)
if [ -n "$und" ]; then echo "c4pc-w32.sh: the 32-bit engine reaches the 64-bit one's: $und" >&2; rm -f "$out"; exit 1; fi
# a machine laid out as the 64-bit engine lays it out (hv.c checks the
# fields the shared code reads as it starts; here every field, by gdb where
# there is one): engops.c compiled as the first copy compiles it, beside
# the second's
if command -v gdb > /dev/null; then
  gcc $(echo "$cflags" | sed 's/-Werror=[a-z-]*//g') -DC4PC_W64 -c "$src/engops.c" -o "$dir/l64.o"
  # ... and an MMU (plan-compat32: the 32-bit copy runs a 32-bit task on
  # the 64-bit engine's)
  for st in machine mmu; do
    gdb -batch -ex "ptype /o struct $st" "$dir/l64.o" 2> /dev/null | grep -v local_pad | sed 's/|.*\*\//|/'
  done > "$dir/l64.txt"
  for st in machine mmu; do
    gdb -batch -ex "ptype /o struct $st" "$dir/raw/engops.o" 2> /dev/null | grep -v local_pad | sed 's/|.*\*\//|/'
  done > "$dir/l32.txt"
  if ! cmp -s "$dir/l64.txt" "$dir/l32.txt" || [ ! -s "$dir/l64.txt" ]; then
    echo "c4pc-w32.sh: the 32-bit engine lays a machine or an MMU out otherwise than the 64-bit one:" >&2
    diff "$dir/l64.txt" "$dir/l32.txt" | head -20 >&2; rm -f "$out"; exit 1
  fi
  # ... and the parallel engine's CPUs (par.c): the 32-bit copy asks CPU 0
  # through the same records. A CPU's was 24 bytes shorter there (its words
  # 4 bytes), and CPU 1 of a 64-bit machine waited for ever for an answer
  # to a 32-bit task's opcode
  if [ -f "$dir/raw/par.o" ]; then
    gcc $(echo "$cflags" | sed 's/-Werror=[a-z-]*//g') -DC4PC_W64 -c "$src/par.c" -o "$dir/p64.o"
    for st in par pcpu smp; do
      gdb -batch -ex "ptype /o struct $st" "$dir/p64.o" 2> /dev/null | grep -v local_pad | sed 's/|.*\*\//|/'
    done > "$dir/p64.txt"
    for st in par pcpu smp; do
      gdb -batch -ex "ptype /o struct $st" "$dir/raw/par.o" 2> /dev/null | grep -v local_pad | sed 's/|.*\*\//|/'
    done > "$dir/p32.txt"
    if ! cmp -s "$dir/p64.txt" "$dir/p32.txt" || [ ! -s "$dir/p64.txt" ]; then
      echo "c4pc-w32.sh: the 32-bit engine lays the parallel engine's CPUs (par.c) out otherwise than the 64-bit one:" >&2
      diff "$dir/p64.txt" "$dir/p32.txt" | head -20 >&2; rm -f "$out"; exit 1
    fi
  fi
fi
echo "c4pc-w32.sh: $out, $(nm -g --defined-only "$out" | wc -l) names"
