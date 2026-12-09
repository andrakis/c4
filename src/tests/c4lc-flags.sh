#!/bin/sh
# c4lc-flags.sh: -D NAME[=VALUE], -U NAME and -I DIR, spaced, and joined as
# cc users write them (-DNAME, -DNAME=VALUE, -UNAME, -IDIR), give the same
# image: c4lc.lisp under c4sp, c4sc-host (compile and pp), and
# c4lc-ppdump.lisp; and a -U left out stops the compile (#error). test-c4fc
# runs it, and checks c4fc's -U against the same image.
set -e
T=src/tests/c4lc_flags.c
S="-D ONE -D TWO=2 -D GONE -U GONE -I src/tests/flagsinc"
J="-DONE -DTWO=2 -DGONE -UGONE -Isrc/tests/flagsinc"
fail () { echo "c4lc-flags: $*"; exit 1; }
./c4sp src/c4sp/lisp/c4lc.lisp $S $T .flags_s.c4r > /dev/null || fail "c4lc.lisp, spaced"
./c4sp src/c4sp/lisp/c4lc.lisp $J $T .flags_j.c4r > /dev/null || fail "c4lc.lisp, joined"
cmp -s .flags_s.c4r .flags_j.c4r || fail "c4lc.lisp: joined and spaced differ"
./c4sp src/c4sp/lisp/c4lc-ppdump.lisp $S $T > .flags_ps.txt || fail "c4lc-ppdump.lisp, spaced"
./c4sp src/c4sp/lisp/c4lc-ppdump.lisp $J $T > .flags_pj.txt || fail "c4lc-ppdump.lisp, joined"
cmp -s .flags_ps.txt .flags_pj.txt || fail "c4lc-ppdump.lisp: joined and spaced differ"
if [ -x ./c4sc-host ]; then
  ./c4sc-host compile $S $T .flags_hs.c4r > /dev/null || fail "c4sc-host, spaced"
  ./c4sc-host compile $J $T .flags_hj.c4r > /dev/null || fail "c4sc-host, joined"
  cmp -s .flags_hs.c4r .flags_hj.c4r || fail "c4sc-host: joined and spaced differ"
  cmp -s .flags_s.c4r .flags_hs.c4r || fail "c4sc-host's image is not c4lc.lisp's"
  ./c4sc-host pp $S $T > .flags_hps.txt || fail "c4sc-host pp, spaced"
  ./c4sc-host pp $J $T > .flags_hpj.txt || fail "c4sc-host pp, joined"
  cmp -s .flags_hps.txt .flags_hpj.txt || fail "c4sc-host pp: joined and spaced differ"
  # the Lisp driver's last line is its own value (nil), as test-c4fc's dumps have it
  head -n -1 .flags_ps.txt | cmp -s - .flags_hps.txt || fail "c4sc-host pp is not c4lc-ppdump.lisp's"
  # without the -U, GONE is defined and the #error stops it
  if ./c4sc-host compile -DONE -DTWO=2 -DGONE -Isrc/tests/flagsinc $T .flags_x.c4r > /dev/null 2>&1; then
    fail "c4sc-host: GONE defined and no #error"
  fi
fi
rm -f .flags_j.c4r .flags_hs.c4r .flags_hj.c4r .flags_x.c4r .flags_ps.txt .flags_pj.txt .flags_hps.txt .flags_hpj.txt
echo "c4lc-flags: -D, -U and -I, spaced and joined, the same image"
