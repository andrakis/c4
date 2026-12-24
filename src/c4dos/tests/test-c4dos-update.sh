#!/bin/bash
# test-c4dos-update: C4DOS's updates (plan-c4dos-net.md N8, n8-design.md).
#   1. the boot (C4DOS itself): the home drive's \SYSTEM, by its VERSION
#      against the running one -- the same: its files stand in for the
#      system drive's (the overlay); newer: A:\NET\UPDATE /BOOT checks it
#      and only a good one is started (/UPDATED), which takes the overlay
#      and never starts another; a bad one, or an older VERSION: the
#      system as it is. UPDATE /BOOT is a stand-in here, exiting 0 or 1.
# C4DOS under cli.js, at 32 bits.
set -u
cd "$(dirname "$0")/../../.."
T=$(mktemp -d "${TMPDIR:-/tmp}/c4dosupd.XXXXXX")
trap 'rm -rf "$T"' EXIT
fail=0
ok()  { echo "test-c4dos-update: $1 OK"; }
bad() { echo "test-c4dos-update: $1 FAILED"; [ -n "${2:-}" ] && printf '%s\n' "$2" | tail -20 | sed 's/^/  /'; fail=1; }
has() { grep -qF -- "$2" <<<"$1"; }
for f in c4dos32.c4r cpp c4sc-host32 c4rlink32; do
  [ -e $f ] || { echo "test-c4dos-update: $f is missing (make test-c4dos-update builds it)"; exit 1; }
done
ls .libc-bare/libc-*.c4o > /dev/null 2>&1 || { echo "test-c4dos-update: no bare libc (make libc-bare-objs)"; exit 1; }

# a C4DOS 1.2: the same source with another minor version
./cpp -DC4DOS_CLOCK=1 -DC4DOS_VMINOR=2 src/c4dos/c4dos.c > $T/c4dos12.c
./c4sc-host32 -c 400000 compile -O $T/c4dos12.c $T/c4dos12.c4r > $T/c4dos12.log 2>&1 || { echo "test-c4dos-update: the 1.2 image did not build"; tail -3 $T/c4dos12.log; exit 1; }
# UPDATE /BOOT's stand-in: says what it was asked, and exits $1
stub() {
  printf '#include <stdio.h>\nint main(int argc, char **argv) { printf("stand-in UPDATE %%s: %s\\n", argc > 1 ? argv[1] : "-"); return %s; }\n' \
    "$([ $1 = 0 ] && echo good || echo bad)" $1 > $T/stub$1.c
  ./c4sc-host32 -c 400000 compile -O -c -fno-builtin -I src/c4ix/libc/include $T/stub$1.c $T/stub$1.c4o > /dev/null &&
    ./c4rlink32 $T/stub$1.c4o --start-lib .libc-bare/libc-*.c4o -o $T/stub$1.c4r > /dev/null
}
stub 0 && stub 1 || { echo "test-c4dos-update: the stand-in did not build"; exit 1; }

list() { (cd "$1" && { ls -p | grep '/$' || true; ls -p | grep -v '/$' | grep -v '^c4dos.dir$' || true; echo c4dos.dir; } > c4dos.dir); }
# boot NAME STUB [VERSION [STAGED]]: A: with NET\X.TXT "the disk's", B: with
# SYSTEM\VERSION, SYSTEM\NET\X.TXT "the update's" and the staged image
boot() {
  local a=$T/$1/a b=$T/$1/b
  mkdir -p $a/NET $b
  cp c4dos32.c4r $a/
  cp $T/stub$2.c4r $a/NET/UPDATE.C4R
  printf "the disk's X.TXT\r\n" > $a/NET/X.TXT
  printf 'DEVICE=CLOCK.SYS\r\nDEVICE=CONSOLE.SYS FLUSH\r\nDEVICE=DRIVES.SYS HOME=B:\r\n' > $a/config.sys
  printf '@ECHO OFF\r\nECHO autoexec ran\r\n' > $a/autoexec.bat
  if [ -n "${3:-}" ]; then
    mkdir -p $b/SYSTEM/NET
    printf '%s\r\n' "$3" > $b/SYSTEM/VERSION
    printf "the update's X.TXT\r\n" > $b/SYSTEM/NET/X.TXT
    [ -n "${4:-}" ] && cp $4 $b/SYSTEM/C4DOS32.C4R
    list $b/SYSTEM/NET; list $b/SYSTEM; list $b
  fi
  list $a/NET; list $a
  printf 'VER\nTYPE \\NET\\X.TXT\nEXIT\n' | timeout 120 node libjs/cli.js -d $a -w $b $a/c4dos32.c4r 2>&1 | tr -d '\r'
}

echo "  ---   the boot"
out=$(boot plain 0)
has "$out" "C4DOS version 1.1" && has "$out" "the disk's X.TXT" && ! has "$out" "SYSTEM" && ok "no \\SYSTEM on B:: the system as it is" || bad "no \\SYSTEM" "$out"
out=$(boot same 0 1.1)
has "$out" "the system: C4DOS 1.1's updated files from B:\\SYSTEM" && has "$out" "the update's X.TXT" && ! has "$out" "the disk's X.TXT" \
  && ok "VERSION 1.1, this C4DOS's: B:\\SYSTEM's files stand in for A:'s" || bad "the overlay" "$out"
out=$(boot chain 0 1.2 $T/c4dos12.c4r)
if has "$out" "1.2 is staged in B:\\SYSTEM: checking it" && has "$out" "stand-in UPDATE /BOOT: good" && has "$out" "starting C4DOS 1.2 from B:\\SYSTEM\\C4DOS32.C4R" \
   && has "$out" "C4DOS version 1.2"; then ok "VERSION 1.2, checked good: 1.2 started from B:\\SYSTEM"; else bad "the chain" "$out"; fi
has "$out" "the system: C4DOS 1.2's updated files from B:\\SYSTEM" && has "$out" "the update's X.TXT" \
  && ok "... which takes the overlay" || bad "the chained system's overlay" "$out"
[ "$(grep -c 'is staged in' <<<"$out")" = 1 ] && [ "$(grep -c 'autoexec ran' <<<"$out")" = 1 ] \
  && ok "... starts no other (/UPDATED), and runs AUTOEXEC.BAT once" || bad "the chain ran twice, or AUTOEXEC.BAT" "$out"
out=$(boot refused 1 1.2 $T/c4dos12.c4r)
has "$out" "stand-in UPDATE /BOOT: bad" && has "$out" "did not check out, so C4DOS 1.1 starts as it is" && ! has "$out" "C4DOS version 1.2" \
  && has "$out" "the disk's X.TXT" && ok "checked bad: 1.1 as it is, no overlay" || bad "a staged update that fails its check" "$out"
out=$(boot older 0 1.0)
! has "$out" "is staged" && ! has "$out" "updated files" && has "$out" "the disk's X.TXT" && ok "VERSION 1.0, older: left alone" || bad "an older VERSION" "$out"

[ $fail = 0 ] && echo "test-c4dos-update: all passed" || { echo "test-c4dos-update: FAILED"; exit 1; }
