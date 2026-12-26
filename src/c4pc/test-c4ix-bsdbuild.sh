#!/bin/bash
# test-c4ix-bsdbuild.sh -- building BSD games inside C4IX (helios
# ~/gate/plans/plan-bsdbuild.md), at 32 bits (c4pc-host --mmu, this tree's
# images) and at 64 (c4pc-host64w, .c4pc/disk64). Run alone: make
# test-c4ix-bsdbuild.
#
# 1. curses for building (B1): ncurses's headers in /usr/include/libc
#    (ports/ncurses/c4/headers.txt, tools/port-headers.sh) and c99's -lncurses
#    finding /lib/libncurses.c4s. A program that draws with curses and asks
#    terminfo and termcap is built on C4IX by c99, once from its source and
#    once from its object, and by gcc here against gcc's build of the same
#    ncurses (.ncurses/host/libncurses.a). Both run with TERM=vt100 and the
#    screen 24 by 80 (LINES, COLUMNS), stdout a file: the bytes drawn must be
#    gcc's (crc32 and size), and its report, on stderr, gcc's line for line.
# 2. configure and make (B2): games/bsdgames' own configure, run by ash on
#    C4IX with the fork's answers (c4/config.params: c99, /usr/local, no
#    dab, hunt, dm or atc), must write gcc's host's GNUmakefile and
#    subst.rules byte for byte (configure writes each object's own rule,
#    for pdpmake, which has no % rules), and find in libc what it has
#    (getloadavg; sig_t, which libc has not, but c4lc takes configure's
#    "sig_t s;" at file scope; not fgetln, strlcpy or getprogname). Then
#    /bin/make reads that GNUmakefile: make -n of bcd, primes and caesar, and
#    of all (which stops at the word list the build will make), as the
#    host's pdpmake has them. Building them is B3's (#include_next, libc's
#    missing headers). Each run has its own copy of the disk, which
#    configure writes.
set -u
IMAGES=${BSDBUILD_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/bsdbuild
fail=0
if ! command -v mke2fs > /dev/null || ! command -v gcc > /dev/null || ! command -v python3 > /dev/null; then
  echo "  skip  bsdbuild (no e2fsprogs, gcc or python3)"
  exit 0
fi
if ! [ -f ports/ncurses/c4/headers.txt ] || ! [ -f .ncurses/host/libncurses.a ]; then
  echo "  FAIL  bsdbuild: no ports/ncurses with c4/headers.txt, or no .ncurses/host/libncurses.a (make ncurses-host)"
  exit 1
fi
BSD=games/bsdgames
PM=.pdpmake/host/make
ROOT=$PWD
if ! [ -f $BSD/c4/config.params ] || ! [ -x $PM ]; then
  echo "  FAIL  bsdbuild: no $BSD/c4/config.params, or no $PM (make pdpmake-host)"
  exit 1
fi
rm -rf $W && mkdir -p $W/src $W/host
cat > $W/src/nc.c << 'EOF'
/* nc.c: curses for a program built inside C4IX (test-c4ix-bsdbuild) */
#include <stdio.h>
#include <string.h>
#include <curses.h>
#include <ncurses.h>
#include <term.h>
#include <termcap.h>
#include <unctrl.h>

static void shown(char *what, char *s) {
    fprintf(stderr, "%s ", what);
    if (!s || s == (char *)-1) { fprintf(stderr, "(none)\n"); return; }
    while (*s) { if (*s < ' ' || *s > '~') fprintf(stderr, "\\%03o", *s & 255); else fputc(*s, stderr); ++s; }
    fputc('\n', stderr);
}

int main(void) {
    int y, x, by, bx;
    bool colors;
    WINDOW *w;
    initscr();
    mvaddstr(2, 5, "hello from curses");
    attron(A_BOLD);
    mvaddstr(3, 5, "bold");
    attroff(A_BOLD);
    attron(A_REVERSE);
    mvprintw(4, 5, "%d + %d = %d", 2, 3, 2 + 3);
    attroff(A_REVERSE);
    w = newwin(5, 20, 10, 30);
    box(w, 0, 0);
    mvwaddstr(w, 2, 2, "a window");
    refresh();
    wrefresh(w);
    getmaxyx(stdscr, y, x);
    getbegyx(w, by, bx);
    colors = has_colors();
    endwin();
    fprintf(stderr, "size %d %d, stdscr %d %d, window at %d %d\n", LINES, COLS, y, x, by, bx);
    fprintf(stderr, "colors %d, terminfo colors %d cols %d\n", colors ? 1 : 0, tigetnum("colors"), tigetnum("cols"));
    shown("clear", tigetstr("clear"));
    shown("cup", tparm(tigetstr("cup"), 5, 10, 0, 0, 0, 0, 0, 0, 0));
    fprintf(stderr, "termcap co %d li %d am %d\n", tgetnum("co"), tgetnum("li"), tgetflag("am"));
    fprintf(stderr, "unctrl %s %s, keyname %s\n", unctrl(1), unctrl('a'), keyname(KEY_UP));
    fprintf(stderr, "%s\n", curses_version());
    return 0;
}
EOF
cat > $W/src/t.sh << 'EOF'
# t.sh: c99 -lncurses, from the source and from the object, then each run
mkdir /tmp/nc && cd /tmp/nc || exit 1
cp /mnt/a/nc.c . || exit 1
c99 -o nc nc.c -lncurses; echo "c99=$?"
c99 -c nc.c && c99 -o nc2 nc.o -lncurses; echo "c99 -c=$?"
for p in nc nc2; do
  TERM=vt100 LINES=24 COLUMNS=80 ./$p > $p.out 2> $p.err < /dev/null; echo "$p=$?"
  crc32 $p.out
  cat $p.err
done
EOF
# the bsd-games tree as git has it, and what C4IX does with it
mkdir -p $W/src/bsdgames
(cd $BSD && git ls-files | tar -cf - -T -) | tar -xf - -C $W/src/bsdgames || exit 1
cat > $W/src/t2.sh << 'EOF'
# t2.sh: configure, then make builds three programs, each run
cd /mnt/a/bsdgames || exit 1
cp c4/config.params . || exit 1
ash ./configure > /tmp/cfg.out 2>&1; echo "configure=$?"
grep '^Checking' /tmp/cfg.out
crc32 GNUmakefile subst.rules
cat include/bsd-games.h
make -n -f GNUmakefile nodep=true bcd/bcd primes/primes caesar/caesar 2>&1; echo "make -n=$?"
make -n -f GNUmakefile nodep=true all > /tmp/mk.out 2>&1; echo "make -n all=$?"
wc -l < /tmp/mk.out
tail -1 /tmp/mk.out
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 48M

# gcc's: the same program against gcc's build of the same ncurses, with the
# same terminfo (c4.mk's ncurses-terminfo) and the headers C4IX has
mkdir -p $W/host/include && sh tools/port-headers.sh $W/host/include ports/ncurses || exit 1
gcc -m32 -O1 -w -I $W/host/include -o $W/host/nc $W/src/nc.c .ncurses/host/libncurses.a || { echo "  FAIL  gcc's build of nc.c"; exit 1; }
TI=$PWD/.ncurses/terminfo
(cd $W/host && TERMINFO=$TI TERM=vt100 LINES=24 COLUMNS=80 ./nc > nc.out 2> nc.err < /dev/null; echo "nc=$?" > rc)
crc () { python3 -c 'import sys,zlib;d=open(sys.argv[1],"rb").read();print("%08x %d %s"%(zlib.crc32(d)&0xffffffff,len(d),sys.argv[2]))' "$1" "$2"; }
{
  echo "c99=0"
  echo "c99 -c=0"
  for p in nc nc2; do
    cat $W/host/rc | sed "s/^nc=/$p=/"
    crc $W/host/nc.out $p.out
    cat $W/host/nc.err
  done
} > $W/want.txt

# the host's: the same configure (sh), the same answers, then the host's
# pdpmake over its GNUmakefile. The host has no c99, so its five checks
# find nothing: what C4IX's libc has is written below.
H=$W/host/bsdgames
cp -r $W/src/bsdgames $H
(cd $H && cp c4/config.params . && LC_ALL=C sh ./configure > cfg.out 2>&1) || { echo "  FAIL  configure on the host"; tail -5 $H/cfg.out; exit 1; }
(cd $H && $ROOT/$PM -n -f GNUmakefile nodep=true bcd/bcd primes/primes caesar/caesar > mkn.out 2>&1; echo "make -n=$?" >> mkn.out)
(cd $H && $ROOT/$PM -n -f GNUmakefile nodep=true all > mk.out 2>&1; echo "make -n all=$?" > mkall.out; wc -l < mk.out >> mkall.out; tail -1 mk.out >> mkall.out)
{
  echo "configure=0"
  echo "Checking for getloadavg...found."
  echo "Checking for fgetln...not found."
  echo "Checking for strlcpy...not found."
  echo "Checking for sig_t...found."
  echo "Checking for getprogname...not found."
  crc $H/GNUmakefile GNUmakefile
  crc $H/subst.rules subst.rules
  echo "#ifndef LINUX_BSD_GAMES_H"
  echo "#define LINUX_BSD_GAMES_H 1"
  echo "#define HAVE_getloadavg 1"
  echo "#define HAVE_sig_t 1"
  echo "#endif /* !defined(LINUX_BSD_GAMES_H) */"
  cat $H/mkn.out $H/mkall.out
} > $W/want2.txt

{
  echo 'mount hd0 /mnt/a'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null > /tmp/o 2>&1'
  echo 'cat /tmp/o'
  echo 'echo "== t2"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t2.sh < /dev/null > /tmp/o2 2>&1'
  echo 'cat /tmp/o2'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt

between () {   # between FROM TO FILE: the lines between the markers, less sh's prompts and the console's task exits
  sed -n "/^$1\$/,/^$2\$/p" $3 | sed -e '1d' -e '$d' | grep -v '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' | grep -v '^c4ix: task [0-9]* exited via '
}
run () {   # run BITS: the session, then its lines against gcc's
  local bits=$1 o=$W/out$1.txt t0=$(date +%s)
  cp $W/disk.img $W/disk$bits.img
  if [ $bits = 32 ]; then
    timeout 1200 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk$bits.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 1200 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk$bits.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  rm -f $W/disk$bits.img
  between '== t' '== t2' $o > $W/got$bits.txt
  between '== t2' '== end' $o > $W/got2-$bits.txt
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) c99 -lncurses with ncurses's headers, from the source and the object: the screen and the report gcc's"
  else
    echo "  FAIL  ($bits-bit) c99 -lncurses (<: gcc's, >: C4IX)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
  if cmp -s $W/want2.txt $W/got2-$bits.txt; then
    echo "  ok    ($bits-bit) configure: the host's GNUmakefile and subst.rules, libc's functions; make -n: the host pdpmake's ($(( $(date +%s) - t0 )) s)"
  else
    echo "  FAIL  ($bits-bit) configure and make (<: the host's, >: C4IX)"
    diff $W/want2.txt $W/got2-$bits.txt | grep '^[<>]' | head -30
    fail=1
  fi
}

echo "  ---   bsdbuild: building BSD games inside C4IX"
if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  FAIL  32-bit: no $IMAGES/c4ix32.c4r"; fail=1; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  FAIL  64-bit: no c4pc-host64w or $D64"; fail=1; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt; the host's: $W/want.txt, $W/want2.txt)"; exit 1; }
exit 0
