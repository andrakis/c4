# The shell's language past its words (sh.c; docs/c4ix-design.md, "The
# shell"): lists, conditions, loops, case, functions, $(...), $((...)),
# ${...}, $@, redirections, here-documents, subshells, read, IFS, export,
# set, test. make test-c4ix-sh runs it with c4m and holds what it prints
# against shlang.txt. Section headers are single-quoted echo lines.
echo shlang: begin
echo '== lists: && || ! ;'
true && echo and1
false && echo never
false || echo or1
true || echo never
! false && echo bang
false; echo status $?
echo '== if, elif, else'
if true; then echo yes; else echo no; fi
if false; then echo no; elif true; then echo elif; else echo no; fi
x=3
if [ $x -gt 2 ]; then echo big; fi
if false; then echo no; fi; echo if-none $?
echo '== while, until'
i=0
while [ $i -lt 3 ]; do echo i=$i; i=$((i+1)); done
until [ $i -eq 0 ]; do i=$((i-1)); done; echo i=$i
echo '== for'
for a in one two "three four"; do echo "[$a]"; done
mkdir /tmp/fl; echo > /tmp/fl/b.c; echo > /tmp/fl/a.c; echo > /tmp/fl/c.h
for f in /tmp/fl/*.c; do echo $f; done
for f in /tmp/fl/[ab]*; do echo bracket $f; done
for f in /tmp/fl/[!a]*; do echo not-a $f; done
# */f with files beside the directories (newer entries are listed first)
mkdir /tmp/gw; mkdir /tmp/gw/d1; echo > /tmp/gw/d1/f; echo > /tmp/gw/a; mkdir /tmp/gw/z; echo > /tmp/gw/z/f; echo > /tmp/gw/m
echo through /tmp/gw/*/f
w=; for a in 1 2 3 4; do for b in x y; do w=$w$a$b; done; done; echo nested $w
echo '== break, continue, break 2, continue 2'
for a in 1 2 3 4 5; do
  if [ $a = 2 ]; then continue; fi
  if [ $a = 4 ]; then break; fi
  echo a=$a
done
for i in 1 2 3; do
  for j in a b c; do
    if [ $j = b ]; then continue 2; fi
    if [ $i = 3 ]; then break 2; fi
    echo $i$j
  done
done
echo '== case'
for w in apple banana cherry x.c; do
  case $w in
    a*) echo "$w starts with a";;
    b*|c*) echo "$w b or c";;
    *.[ch]) echo "$w is C";;
    *) echo other;;
  esac
done
case foo in (f*) echo matched-f
esac
case "a b" in "a b") echo quoted-pattern;; esac
p='*'
case abc in $p) echo star-from-a-variable;; esac
case abc in "$p") echo never;; *) echo quoted-variable-is-literal;; esac
echo '== functions'
greet() { echo "hello $1 ($#)"; return 3; }
greet world two
echo status $?
fact() { if [ $1 -le 1 ]; then echo 1; else echo $(( $1 * $(fact $(($1-1))) )); fi; }
echo fact5 $(fact 5)
loc() { local v=inner; echo in $v; }
v=outer; loc; echo out $v
fr() {
  cat <<END
in fr $1
END
} > /tmp/fr.out
fr arg; cat /tmp/fr.out
uf() { echo uf; }
uf; unset -f uf; uf
echo '== $(...) and backquotes'
y=$(echo hi there)
echo "[$y]"
echo "[`echo back quoted`]"
echo "nested: $(echo $(echo deep))"
m=$(
  echo a
  echo b
)
echo "$m"
(exit 4); echo subshell $?
v=$(echo x; exit 5); echo "substitution $? $v"
false; y=$(true); echo "assignment $?"
z=$(false); echo "assignment $?"
echo '== $((...))'
echo $((1+2*3)) $(( (1+2)*3 )) $((7/2)) $((7%3)) $((1<<4)) $((5>3)) $((x+=2)) $x $((0x10)) $((-3+1)) $((1 ? 7 : 8))
sh -c 'echo $((1/0))'
echo status $?
echo '== ${...}'
unset u
echo "${u:-dflt}" "${u-dflt2}" "${x:+set}" "[${u:+notset}]"
echo "${u:=assigned}" $u
p=/a/b/c.tar.gz
echo ${p#*/} ${p##*/} ${p%.*} ${p%%.*} ${#p}
echo '== $@, $*, set, shift'
set -- a "b c" d
for q in "$@"; do echo "<$q>"; done
for q in $@; do echo "($q)"; done
echo "$*"
echo $# ${#}
shift; echo $1
set --
for q in "$@"; do echo never; done
echo count $#
echo '== redirections'
echo one > /tmp/r1; echo two >> /tmp/r1; cat /tmp/r1
cat < /tmp/r1 > /tmp/r2; cat /tmp/r2
echo to-stderr >&2 2>/tmp/r4
{ echo a; echo b; } > /tmp/r5; cat /tmp/r5
exec_test() { echo in-function; } ; exec_test > /tmp/r6; cat /tmp/r6
echo '== here-documents'
cat <<EOF
here $x
  and $(echo sub)
EOF
cat <<'EOF'
literal $x
EOF
cat <<-EOF
	tabs gone $x
	EOF
cat <<A; cat <<B
first
A
second
B
echo '== pipelines'
echo piped | cat
greet pipe | cat
for n in 1 2 3; do echo n$n; done | cat
echo "p q r" | while read x y; do echo "x=$x y=$y"; done
inner() { echo i1 | cat; echo i2; }
outer() { inner | cat; }
outer | cat
echo '== subshells'
(cd /tmp; z=sub; echo in $z)
echo out ${z:-unset}
d=$(cd /tmp; pwd); pwd
echo '== read, IFS'
echo "r1 r2 r3 r4" > /tmp/rd
read a b c < /tmp/rd
echo "a=$a b=$b c=$c"
while read line; do echo "line: $line"; done < /tmp/r1
IFS=:
s="a:b::c"
for f in $s; do echo "f=[$f]"; done
unset IFS
echo '== export, NAME=VALUE cmd'
export EX=exported
NV=prefix sh -c 'echo $EX $NV'
echo after ${NV:-none}
echo '== ~'
HOME=/home/t
echo ~ ~/x
echo '== eval, .'
eval 'echo evaled $x'
echo 'echo dotted $1' > /tmp/dot.sh
. /tmp/dot.sh arg
echo '== test'
[ -d /tmp ] && echo dir
[ -f /tmp/r1 ] && echo file
[ abc = abc ] && echo same
[ -z "" ] && echo empty
test 3 -lt 2 || echo not-less
[ ! -e /nonexistent ] && echo absent
[ a = b -o 1 -eq 1 ] && echo or
echo '== set -e, -u, -x'
sh -c 'set -e; false || echo or-is-no-failure; if false; then :; fi; echo one; false; echo never'
echo status $?
sh -c 'set -u; echo $UNDEF; echo never'
echo status $?
sh -c 'set -x; echo traced' 2>&1
sh -c 'echo ${NO:?missing}; echo never'
echo status $?
echo '== syntax errors'
sh -c 'if true; then echo x'
echo status $?
sh -c 'echo a; fi'
sh -c 'echo )'
sh -c 'for x in 1 2; echo $x; done'
echo '== ls: a path not there'
# said on stderr, stdout left clean, and ls ends with 1 (as BusyBox's does):
# a script's `ls FILE > /dev/null 2>&1 || ...` must see the file is not there
ls /tmp/fl/nope > /tmp/ls1 2> /tmp/ls2; echo status $?
cat /tmp/ls1; echo stdout-end
cat /tmp/ls2
ls -l /tmp/fl/nope > /tmp/ls1 2> /dev/null; echo status $?
cat /tmp/ls1; echo stdout-end
ls /tmp/fl/a.c /tmp/fl/nope 2> /dev/null; echo status $?
ls /tmp/fl/a.c; echo status $?
ls -l /tmp/fl/a.c > /dev/null; echo status $?
ls /tmp/fl/nope > /dev/null 2>&1 || echo fallback ran
echo '== in the background'
{ { echo group > /tmp/bg1; } & wait; } > /dev/null; cat /tmp/bg1
{ (echo subshell > /tmp/bg2) & wait; } > /dev/null; cat /tmp/bg2
# A script says nothing of its jobs (only a prompt does, on stderr): wait
# gives the job's status, its own output before that
{ args job & p=$!; wait $p; echo "waited $?"; } > /tmp/bg3; cat /tmp/bg3
echo '== a prompt waits for the command to end'
echo 'if true
then
  echo inside
fi
cat <<E
doc
E' > /tmp/in
# -i: a file of commands is no terminal, and gets no prompt without it
sh -i < /tmp/in
echo shlang: end
