#!/bin/bash
# test-c4ix-ash.sh -- Busybox's ash and the configure tools of the MMU
# Busybox (/bin/ash, /bin/ksh, /usr/busybox/mmu/bin: helios
# ~/gate/plans/configure-investigation.md), at 32 bits (c4pc-host --mmu,
# this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64). Run by
# test-c4pc.sh, or alone (make test-c4ix-ash).
#
# One script, the shell and tool calls configure scripts make: functions,
# arithmetic (64-bit), parameter expansions, subshells and their codes,
# set -e, traps, here-documents, getopts, eval, descriptors; sed, awk,
# sort, uniq, tr, expr, cut, basename, dirname, mktemp, diff, cmp, find,
# xargs, env. ash runs it on C4IX and the host's sh (dash, GNU tools) runs
# it here: the two outputs must be the same, line for line. Every exit,
# subshell and error of ash's longjmps, so this holds libc's setjmp and
# longjmp too (2026-12-20); its first pwd is libc's getcwd(NULL, 0), which
# had been empty, so configure could not say where it was. diff -u at 64
# bits had hung (Busybox's patches 0023, 0024). Then ksh, which is ash by
# another name.
#
# The tools are this tree's (ASH_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits).
set -u
IMAGES=${ASH_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/ash
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  ash (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
cat > $W/src/t.sh << 'EOF'
# t.sh DIR: what configure scripts ask of a shell and its tools
T=$1
p=$(pwd); [ -n "$p" ] && [ "$p" = "$PWD" ] && echo "pwd ok"
(cd $T && [ "$(pwd)" = "$T" ] && echo "cd pwd ok")
f() { echo "f:$#:$1:${2:-none}"; return 3; }
f a; echo "rc=$?"
f a b
echo "math $((7 * 6)) $(( (1 << 40) / 1024 )) $((17 % 5)) $((-7 / 2)) $((0x1f)) $((3 > 2 && 1))"
x=abc.tar.gz; echo "pe ${x%.*} ${x%%.*} ${x#*.} ${x##*.} ${#x}"
unset u; echo "def ${u-unset} ${u:=set} $u ${u:+alt}"
echo "nest $(echo $(echo inner) `echo back`)"
(exit 4); echo "subshell=$?"
v=$( (exit 5) ); echo "cmdsub=$?"
for i in 1 2; do for j in a b; do printf '%s%s ' $i $j; done; done; echo
i=0; while [ $i -lt 3 ]; do i=$((i + 1)); done; echo "while $i"
until [ $i -eq 0 ]; do i=$((i - 1)); done; echo "until $i"
for c in conftest.c conftest.o a.out; do
  case $c in *.c) echo "case $c c";; *.o | *.obj) echo "case $c o";; *) echo "case $c other";; esac
done
cat << EOT
here $x $((1 + 1))
EOT
cat << 'EOT'
quoted $x
EOT
v=a:b:c; IFS=:; set -- $v; echo "ifs $# $2"; IFS='
'
set -- -a -b val rest
while getopts ab: o; do echo "opt $o ${OPTARG-}"; done
shift $((OPTIND - 1)); echo "after $*"
command -v cat > /dev/null && echo "command -v ok"
type f | sed 1q > /dev/null && echo "type ok"
( set -e; false; echo "not here" ); echo "set -e=$?"
( set -e; false || true; echo "or ok" )
( trap 'echo trapped' EXIT; exit 0 )
r=$(echo hi; exit 7); echo "r=$r rc=$?"
exec 7>&1; echo "fd7" >&7; exec 7>&-
echo err 2>&1 >&2 | cat > /dev/null; echo "redir ok"
( readonly ro=1; ro=2 ) 2> /dev/null && echo "readonly no" || echo "readonly yes"
eval 'e=$((2 + 3))'; echo "eval $e"
g() { local l=in; echo "local $l"; }; l=out; g; echo "outer $l"
test -n "$x" && [ -z "" ] && [ "a" != "b" ] && echo "test ok"
# the tools
printf 'b 2\na 1\nc 3\nb 2\n' > $T/in
sort $T/in | uniq -c | sed 's/^ *//'
sort -k2 -n -r $T/in | sed 1q
sort -u $T/in | tr '\n' ' '; echo
awk '{ s += $2; n[$1]++ } END { print "awk", s, NR, n["b"]; printf "%05.2f %s\n", 3.14159, substr("configure", 4, 3) }' $T/in
awk -F, -v k=2 '{ print $k }' << EOT
x,y,z
EOT
echo "Hello World" | tr 'a-z' 'A-Z'; echo "a1b2" | tr -d '0-9'; echo "a  b" | tr -s ' '
expr 6 \* 7; expr "conftest.c" : '.*\.\(c\)'; expr 3 \> 2; expr length abcd
echo "a,b,c" | cut -d, -f2; echo "abcdef" | cut -c2-4
basename /usr/lib/libz.a .a; dirname /usr/lib/libz.a; basename /usr/lib/
t=$(mktemp $T/x.XXXXXX) && [ -f "$t" ] && echo "mktemp ok"
d=$(mktemp -d $T/d.XXXXXX) && [ -d "$d" ] && echo "mktemp -d ok"
printf 'x\ny\n' > $T/a; printf 'x\nz\n' > $T/b
diff -u $T/a $T/b | tail -n +3; printf 'w\nx\ny\nq\n' > $T/c; diff -u $T/c $T/a | tail -n +3
diff $T/a $T/b > /dev/null; echo "diff=$?"; cmp -s $T/a $T/a; echo "cmp=$?"; cmp -s $T/a $T/b; echo "cmp=$?"
mkdir -p $T/d/e; : > $T/d/e/f.c; : > $T/d/g.h; : > $T/d/h.o
(cd $T/d && find . -name '*.c' -o -name '*.h' | sort | tr '\n' ' '; echo)
(cd $T/d && find . -type d | sort | tr '\n' ' '; echo)
echo "1 2 3" | xargs -n 1 echo x | tr '\n' ' '; echo
printf '#define VERSION "1.0"\n#define HAVE_X 1\nint x;\n' > $T/h
sed -n 's/^#define \([A-Z_]*\) \(.*\)/\1=\2/p' $T/h
sed -e 's/@CC@/cc/g' -e '/^$/d' << EOT
CC = @CC@

LD = @CC@
EOT
sed '2,$d' $T/h; sed -n '$p' $T/h
env A=1 B=2 env | grep '^[AB]=' | sort | tr '\n' ' '; echo
echo "done"
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M

# the host's answers
mkdir -p $W/host
LC_ALL=C sh $W/src/t.sh $PWD/$W/host > $W/want.txt 2>&1
echo "ksh: ksh" >> $W/want.txt
{
  echo 'mount hd0 /mnt/a'
  echo 'mkdir /tmp/at'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh /tmp/at < /dev/null > /tmp/o 2>&1'
  echo 'ksh -c '"'"'echo ksh: $0'"'"' < /dev/null >> /tmp/o'
  echo 'cat /tmp/o'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt

run () {   # run BITS: the session, then its answers against the host's
  local bits=$1 o=$W/out$1.txt n
  if [ $bits = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts (the console
  # does not echo the commands, which come on stdin)
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' > $W/got$bits.txt
  n=$(wc -l < $W/want.txt)
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) ash: its $n lines are the host sh's"
  else
    echo "  FAIL  ($bits-bit) ash: not the host sh's lines (<: the host, >: C4IX)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   Busybox's ash and configure's tools"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
