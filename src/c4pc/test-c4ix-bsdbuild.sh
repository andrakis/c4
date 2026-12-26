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
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M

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

{
  echo 'mount hd0 /mnt/a'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null > /tmp/o 2>&1'
  echo 'cat /tmp/o'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt

between () {   # between FROM TO FILE: the lines between the markers, less sh's prompts
  sed -n "/^$1\$/,/^$2\$/p" $3 | sed -e '1d' -e '$d' | grep -v '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$'
}
run () {   # run BITS: the session, then its lines against gcc's
  local bits=$1 o=$W/out$1.txt
  if [ $bits = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  between '== t' '== end' $o > $W/got$bits.txt
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) c99 -lncurses with ncurses's headers, from the source and the object: the screen and the report gcc's"
  else
    echo "  FAIL  ($bits-bit) c99 -lncurses (<: gcc's, >: C4IX)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   bsdbuild: building BSD games inside C4IX"
if [ -f $IMAGES/c4ix32.c4r ]; then run 32; else echo "  FAIL  32-bit: no $IMAGES/c4ix32.c4r"; fail=1; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64; else echo "  FAIL  64-bit: no c4pc-host64w or $D64"; fail=1; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt; gcc's: $W/want.txt)"; exit 1; }
exit 0
