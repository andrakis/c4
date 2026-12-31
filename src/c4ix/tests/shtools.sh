#!/bin/sh
# shtools.sh WORK -- plan-shtools' programs (test-c4ix-shtools.sh): pwd,
# kill and test as programs, the small text and file tools, the sums, and
# the archives and patch, each on fixed inputs, against what it must print.
# Run by ash (Busybox's, /bin/ash) in C4IX at 32 and 64 bits, and by a host
# Busybox of the same configuration to check the expectations. pwd, kill
# and test go through env: ash's builtins of those names are not the
# programs. DATA (the directory this script is in) holds what C4IX has no
# program to make: an xz file and a zip file. Says "ok NAME" or "FAIL NAME",
# then "shtools: N ok, M failed". SHTOOLS_HOST=1: a host's run, without
# killall.
W=$1
D=$(cd "$(dirname "$0")" && pwd)
# WORK must not exist yet: nothing is removed
mkdir "$W" && cd "$W" || { echo "shtools: $W is there already"; exit 1; }
n=0; bad=0
# the helpers (mkdir -p, wc -l, sed, cut ...) Busybox's: C4IX's own mkdir, wc and
# the rest come first on its PATH and are not these. pwd, kill and test are
# /bin's by their paths in C4IX (P3), env's on a host
P0=$PATH
if [ -n "${SHTOOLS_HOST:-}" ]; then P3="env "; else P3=/bin/; PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:$PATH; fi
t() {
    name=$1; want=$2; shift 2
    # SHTOOLS_OFF: applets this Busybox leaves out (the 64-bit ILP64 disk,
    # src/c4pc/busybox-ilp64-off.txt): their checks not run, by NAME's first part
    case " ${SHTOOLS_OFF:-} " in *" ${name%%-*} "*) return 0 ;; esac
    got=$(eval "$*" 2>&1)
    if [ "$got" = "$want" ]; then n=$((n + 1)); echo "ok    $name"
    else bad=$((bad + 1)); echo "FAIL  $name: want [$want] got [$got]"; fi
}
nl='
'
printf 'one\ntwo\nthree\nfour\nfive\n' > five.txt
printf 'hello\n' > hello.txt

# the three that were builtins only
t pwd "W/p/q" 'mkdir -p p/q && cd p/q && ${P3}pwd | sed "s|^$W|W|"'
t test-num yes '${P3}test 3 -gt 2 && echo yes'
t test-file "d${nl}f" '${P3}[ -d p ] && echo d; ${P3}[ -f hello.txt ] && echo f; ${P3}[ -f p ] || true'
t kill "143" 'sleep 30 & p=$!; ${P3}kill $p; wait $p; echo $?'
# killall only in C4IX: on a host it would end every sleep of its user's
[ -n "${SHTOOLS_HOST:-}" ] ||
t killall "143" 'sleep 31 & p=$!; usleep 200000; killall -q sleep; wait $p; echo $?'

# text and file tools
t dd "cdef" 'printf abcdefgh | dd bs=2 skip=1 count=2 2>/dev/null'
t du "3" 'mkdir -p dd1/dd2 && echo x > dd1/a && du -a dd1 | wc -l | tr -d " "'
t cksum "3015617425 6" 'cksum < hello.txt'
t sum "36979     1" 'sum < hello.txt | sed "s/ *$//"'
t md5sum "b1946ac92492d2347c6235b4d2611184" 'md5sum hello.txt | cut -d" " -f1'
t md5sum-c "hello.txt: OK" 'md5sum hello.txt > h.md5 && md5sum -c h.md5'
t sha1sum "f572d396fae9206628714fb2ce00f72e94f2258f" 'sha1sum < hello.txt | cut -d" " -f1'
t sha256sum "5891b5b522d5df086d0ff0b110fbd9d21bb4fc7163af34d08286a2e846f6be03" 'sha256sum < hello.txt | cut -d" " -f1'
t sha512sum "e7c22b994c59d9cf2b48e549b1e24666636045930d3da7c1acb299d1c3b7f931f94aae41edda2c2b207a36e10f8bcb8d45223e54878f5b316e7ce3b6bc019629" 'sha512sum < hello.txt | cut -d" " -f1'
t base64 "aGVsbG8K${nl}hello" 'base64 hello.txt; base64 hello.txt | base64 -d'
t nohup "hi" 'nohup echo hi > nh.out 2>/dev/null; cat nh.out'
t tty "not a tty 1" 'r=$(tty < /dev/null); echo "$r $?"'
t yes "y${nl}y${nl}y" 'yes | head -3'
t nproc "ok" 'k=$(nproc); [ "$k" -ge 1 ] && echo ok'
t printenv "bar" 'FOO=bar printenv FOO'
t which "yes" 'which yes | sed "s|.*/||"'
t time "1" 'time true 2>&1 | grep -c real'
t truncate "5 0" 'printf 0123456789 > tr.txt; truncate -s 5 tr.txt; a=$(wc -c < tr.txt); truncate -s 0 tr.txt; echo $a $(wc -c < tr.txt) | tr -s " "'
t link-unlink "2 1" 'link hello.txt hl.txt; a=$(stat -c %h hello.txt); unlink hl.txt; echo $a $(stat -c %h hello.txt)'
t tac "five${nl}four${nl}three${nl}two${nl}one" 'tac five.txt'
t rev "olleh" 'rev hello.txt'
t fold "abc${nl}def${nl}g" 'echo abcdefg | fold -w 3'
t paste "one	two${nl}three	four${nl}five	" 'paste - - < five.txt'
t nl "     1	one${nl}     2	two" 'head -2 five.txt | nl'
t expand "a       b" 'printf "a\tb\n" | expand'
t unexpand "a	b" 'printf "a       b\n" | unexpand -a'
t split "xaa xab xac 2 2 1" 'split -l 2 five.txt && echo xa? $(wc -l < xaa) $(wc -l < xab) $(wc -l < xac)'
t strings "hello world" 'printf "\001\002hello world\003\004" | strings'
t hexdump "00000000  68 65 6c 6c 6f 0a                                 |hello.|${nl}00000006" 'hexdump -C hello.txt'
t xxd "00000000: 6865 6c6c 6f0a                           hello." 'xxd hello.txt'
t xxd-r "hello" 'xxd -p hello.txt | xxd -r -p'
t cal "   February 2000" 'cal 2 2000 | head -1'
t cal-days "27 28 29" 'cal 2 2000 | tr -s " \n" " " | sed "s/.* 27 /27 /; s/ *$//"'
t factor "360: 2 2 2 3 3 5" 'factor 360'
t tsort "a${nl}b${nl}c" 'printf "a b\nb c\n" | tsort'
t usleep "0" 'usleep 1000; echo $?'
t shuf "1 2 3 4 5" 'shuf -i 1-5 | sort -n | tr "\n" " " | sed "s/ $//"'
t watch "ok" '[ -x "$(which watch)" ] && echo ok'
t logname "ok" 'logname > /dev/null 2>&1; echo ok'

# the archives and patch
seq 1 2000 > big.txt
t gzip "same" 'gzip -c big.txt > big.gz && zcat big.gz | cmp -s - big.txt && echo same'
t gzip-d "same" 'cp big.gz b2.gz && gzip -d b2.gz && cmp -s b2 big.txt && echo same'
t bzip2 "same" 'bzip2 -c big.txt > big.bz2 && bzcat big.bz2 | cmp -s - big.txt && echo same'
t bunzip2 "same" 'cp big.bz2 b3.bz2 && bunzip2 b3.bz2 && cmp -s b3 big.txt && echo same'
t xzcat "xz says hello" 'xzcat "$D/shtools.xz"'
t unxz "xz says hello" 'cp "$D/shtools.xz" u.xz && unxz u.xz && cat u'
t unzip "zip says hello" 'mkdir -p z && cd z && unzip -q "$D/shtools.zip" && cat zipped.txt'
t cpio "hello" 'mkdir -p ci co && cp hello.txt ci/ && (cd ci && echo hello.txt | cpio -o -H newc 2>/dev/null) > a.cpio && cd co && cpio -i < ../a.cpio 2>/dev/null && cat hello.txt'
t patch "one${nl}TWO${nl}three" 'head -3 five.txt > p1.txt; sed "s/two/TWO/" p1.txt > p2.txt; diff -u p1.txt p2.txt > p.diff; patch p1.txt < p.diff > /dev/null && cat p1.txt'

# every new name on the default PATH (C4IX's: /bin, then /usr/bin)
[ -n "${SHTOOLS_HOST:-}" ] ||
t onpath "" 'for c in pwd kill test dd du cksum sum md5sum sha1sum sha256sum sha512sum base64 nohup tty yes nproc printenv which time truncate link unlink tac rev fold paste nl expand unexpand split strings hexdump xxd watch cal factor tsort usleep logname shuf gzip zcat bzip2 bunzip2 bzcat unxz xzcat unzip cpio patch killall; do case " ${SHTOOLS_OFF:-} " in *" $c "*) continue ;; esac; PATH=$P0 command -v $c > /dev/null || echo "no $c"; done'
# ... and what SHTOOLS_OFF names is in none of the folders the disk left it
# out of: /usr/bin and Busybox's (gunzip in /bin is C4IX's own)
[ -z "${SHTOOLS_OFF:-}" ] ||
t offpath "" 'for c in $SHTOOLS_OFF; do for d in /usr/bin /usr/busybox/bin /usr/busybox/mmu/bin; do [ -e $d/$c ] && echo "$d/$c there"; done; done; true'
echo "shtools: $n ok, $bad failed"
