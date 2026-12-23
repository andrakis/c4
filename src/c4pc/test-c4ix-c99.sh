#!/bin/bash
# test-c4ix-c99.sh -- c99, C4IX's cc driven as gcc is (src/c4ix/user/cc.c),
# with ar and ld beside it: what a configure script and the Makefile it
# writes ask of a compiler (helios ~/gate/plans/configure-investigation.md
# 3.2), at 32 bits (c4pc-host --mmu, this tree's images) and at 64
# (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-c99).
#
# One script of autoconf's probes: the program a plain `$CC conftest.c`
# leaves (a.out), -c's NAME.o, -o, objects as inputs, running what was
# built and its exit code, a call nothing defines failing the link (it
# did not, with cc's one-source programs), headers there and not there,
# errors on stderr and silence on success, gcc's flags taken, an unknown
# one refused, -E (autoconf's $CPP) with -D and stdin, -l and -L, and ar's
# archives, whose unwanted members stay out of the link; a VLA, L"...",
# a VLA longjmp comes back over and __STDC_VERSION__ (C99, configure step
# 3). ash runs it on
# C4IX with CC=c99 and the host's sh with CC=gcc: the two outputs must be
# the same, line for line.
#
# The tools are this tree's (C99_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits).
set -u
IMAGES=${C99_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/c99
fail=0
if ! command -v mke2fs > /dev/null || ! command -v gcc > /dev/null; then
  echo "  skip  c99 (no e2fsprogs or gcc)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
cat > $W/src/t.sh << 'EOF'
# t.sh DIR CC: what configure scripts ask of a C compiler, in DIR
cd $1 || exit 1
CC=$2
said() { if [ -s $1 ]; then echo "said something"; else echo "said nothing"; fi; }
cat > hello.c << 'EOT'
#include <stdio.h>
#include <string.h>
int main(void) { char b[8]; strcpy(b, "hello"); printf("%s %d\n", b, (int)strlen(b) - 1); return 0; }
EOT
$CC --version > /dev/null 2>&1; echo "--version rc=$?"
$CC -v > /dev/null 2>&1; echo "-v rc=$?"
[ -n "$($CC -print-prog-name=ld)" ] && echo "-print-prog-name ok"
$CC -dumpmachine > m.txt 2>&1 && [ -s m.txt ] && echo "-dumpmachine ok"
# the program a plain compile leaves, and the object
$CC hello.c > o.txt 2> e.txt; echo "plain rc=$?"; said o.txt; said e.txt
[ -f a.out ] && echo a.out && ./a.out
$CC -c hello.c > o.txt 2> e.txt; echo "-c rc=$?"; said o.txt; said e.txt; [ -f hello.o ] && echo hello.o
$CC -c -o sub.o hello.c && [ -f sub.o ] && echo sub.o
$CC -o fromobj hello.o && [ -x fromobj ] && ./fromobj
$CC -O2 -g -Wall -W -std=gnu99 -pipe -fPIC -MD -MP -MF dep.Po -o flags hello.c; echo "gcc flags rc=$?"
./flags
$CC -qlanglvl=extc89 -c hello.c > /dev/null 2>&1 || echo "an unknown flag fails"
# exit codes, files, a value from the program (AC_COMPUTE_INT's way)
cat > val.c << 'EOT'
#include <stdio.h>
int main(void) { FILE *f = fopen("conftest.val", "w"); if (!f) return 1; fprintf(f, "%d\n", (int)sizeof(char) + 3); return fclose(f) != 0 ? 1 : 3; }
EOT
$CC -o val val.c && ./val; echo "val rc=$?"; cat conftest.val
# a function nothing defines fails the link; one libc has links
printf 'char nosuch_fn(void);\nint main(void) { return nosuch_fn(); }\n' > nf.c
$CC -o nf nf.c > /dev/null 2>&1 || echo "undefined: the link fails"
printf 'char strdup();\nint main(void) { return strdup() != 0 ? 0 : 1; }\n' > sd.c
$CC -o sd sd.c 2> /dev/null && echo "strdup: links"
# headers there and not
for h in stdio.h stdlib.h string.h unistd.h sys/types.h sys/stat.h fcntl.h errno.h limits.h ctype.h signal.h time.h; do
  printf '#include <%s>\nint x;\n' $h > h.c
  if $CC -c h.c > /dev/null 2>&1; then echo "<$h> ok"; else echo "<$h> missing"; fi
done
printf '#include <ac_nonexistent.h>\nint x;\n' > nh.c
$CC -c nh.c > o.txt 2> e.txt || { echo "no such header: fails"; said o.txt; said e.txt; }
printf 'int main(void) { return 0 }\n' > se.c
$CC -c se.c > o.txt 2> e.txt || { echo "syntax error: fails"; said o.txt; said e.txt; }
# -E, as $CPP: its two probes, a grep, -D, and stdin
printf '#include <limits.h>\n\t\t     Syntax error\n' > p1.c
$CC -E p1.c > p1.i 2> e.txt; echo "cpp limits rc=$?"; said e.txt
printf '#include <ac_nonexistent.h>\n' > p2.c
$CC -E p2.c > p2.i 2> e.txt || { echo "cpp no header: fails"; said e.txt; }
printf '#ifdef __unix__\nyes it is so\n#endif\n#if __STDC__\nstdc is on\n#endif\nFOO and BAR\n' > p3.c
$CC -E -DFOO=42 -D BAR=fortytwo p3.c | grep -E 'yes it is so|stdc is on|42 and fortytwo'
echo 'from stdin STUFF' | $CC -E -DSTUFF=ok - | grep 'from stdin'
# two sources, -c of two, -l and -L, libm
printf 'int twice(int x) { return 2 * x; }\n' > tw.c
printf '#include <stdio.h>\nint twice(int);\nint main(void) { printf("twice %%d\\n", twice(21)); return 0; }\n' > main.c
$CC -o two main.c tw.c && ./two
$CC -c main.c tw.c && for f in main.o tw.o; do [ -f $f ] && echo $f; done
printf '#include <stdio.h>\n#include <math.h>\nint main(void) { printf("sqrt %%d\\n", (int)sqrt(16.0)); return 0; }\n' > m.c
$CC -o m m.c -lm && ./m
$CC -o nl hello.c -lnosuchlib > /dev/null 2>&1 || echo "-lnosuchlib: the link fails"
# ar: an archive, linked by name and as a file; its member that calls what
# nothing defines is not wanted, so stays out
printf 'int one(void) { return 1; }\n' > a1.c
printf 'int two(void) { return 2; }\n' > a2.c
printf 'int nosuch(void);\nint three(void) { return nosuch(); }\n' > a3.c
printf '#include <stdio.h>\nint one(void);\nint two(void);\nint main(void) { printf("ar %%d\\n", one() + two()); return 0; }\n' > am.c
$CC -c a1.c && $CC -c a2.c && $CC -c a3.c && $CC -c am.c
ar cru libt.a a1.o a2.o a3.o 2> /dev/null; echo "ar rc=$?"
ar t libt.a
mkdir -p lib && cp libt.a lib/
$CC -o ar1 am.o -Llib -lt && ./ar1
$CC -o ar2 am.o libt.a && ./ar2
$CC -s -o st hello.c && ./st
# C99 (c4lc-design 14.28): a VLA and L"...", and a VLA declared after a
# setjmp that 2000 longjmps come back over, each giving its words back
cat > vj.c << 'EOT'
#include <stdio.h>
#include <stddef.h>
#include <setjmp.h>
static jmp_buf jb;
static void bounce(int r) { longjmp(jb, r + 1); }
int main(void) {
  volatile int r = 0;
  volatile long t = 0;
  int n = 200;
  wchar_t *w = L"wide";
  if (setjmp(jb)) { }
  if (r < 2000) {
    int v[n + r % 5];
    v[0] = r; v[n - 1] = 2;
    t += v[0] + v[n - 1] + (int)(sizeof v / sizeof v[0]) - n;
    r++;
    bounce(r);
  }
  printf("vla %ld %d %d\n", (long)t, (int)w[3], (int)(sizeof L"ab" / sizeof(wchar_t)));
  return 0;
}
EOT
$CC -o vj vj.c && ./vj
printf '#if __STDC_VERSION__ >= 199901L\nint c99 = 1;\n#else\n#error "no C99"\n#endif\n' > sv.c
$CC -c sv.c > /dev/null 2>&1 && echo "__STDC_VERSION__ says C99"
echo "done"
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M

# the host's answers, gcc's
mkdir -p $W/host
LC_ALL=C sh $W/src/t.sh $PWD/$W/host gcc > $W/want.txt 2>&1
{
  echo 'mount hd0 /mnt/a'
  echo 'mkdir /tmp/ct'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh /tmp/ct c99 < /dev/null > /tmp/o 2>&1'
  echo 'cat /tmp/o'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt

run () {   # run BITS: the session, then its answers against gcc's
  local bits=$1 o=$W/out$1.txt n
  if [ $bits = 32 ]; then
    timeout 1200 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 1200 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts (the console
  # does not echo the commands, which come on stdin) and the kernel's word
  # on each tool that exits 1 (c4sc, c4rlink: the failures the script asks for)
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' > $W/got$bits.txt
  n=$(wc -l < $W/want.txt)
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) c99: its $n lines are gcc's"
  else
    echo "  FAIL  ($bits-bit) c99: not gcc's lines (<: the host's gcc, >: C4IX's c99)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   c99, ar and ld"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
