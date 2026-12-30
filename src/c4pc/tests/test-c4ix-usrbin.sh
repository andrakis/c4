#!/bin/bash
# test-c4ix-usrbin.sh -- Busybox's tools on the default PATH (plan-shell
# D11, docs/busybox-port.md): /usr/bin's links, USR_BIN to /bin/busybox and
# USR_BIN_MMU to /bin/busybox-mmu (src/c4bb/fs/c4ix.vfs.txt), at 32 bits
# (c4pc-host, this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64),
# each with no MMU and with it. Run by test-c4pc.sh, or alone (make
# test-c4ix-usrbin).
#
# - the shell's default PATH, /bin:/usr/bin:/usr/games/bin;
# - each name found in /usr/bin (or the shell's own builtin: rm, mv,
#   printf), and /usr/bin/NAME there;
# - grep, head, tail, sed, sort, awk, uniq, cut, tr, xargs, find -exec,
#   env, expr, basename, dirname, cmp, diff, od, mktemp, tee, rmdir, comm,
#   printf, sleep, stat, readlink, realpath, mv, flock and pidof run, with
#   the MMU and without it: none of these fork;
# - the boot drops no manifest entry ("vfsload: too many entries", which
#   lost the games' names to MAX_ENTRIES);
# - the re-vendored Busybox's (2026-12-27): seq; timeout ending what runs
#   too long (143) and not what does not; uptime; clear's escapes; less and
#   more copying where stdout is a pipe; reset doing nothing there.
set -u
IMAGES=${UB_IMAGES:-src/c4bb/images}
D64=${UB_D64:-.c4pc/disk64}
W=.c4pc/usrbin
fail=0
rm -rf $W && mkdir -p $W
U="chgrp chown cryptpw flock ftpget ftpput grep head mv pgrep pidof pkill readlink realpath rm stat tail telnet wget timeout seq less uptime reset clear more"
M="ar awk basename cmp comm cut diff dirname egrep env expr fgrep find mktemp od printf rmdir sed sleep sort tee tr uniq xargs"
{
  echo 'echo "== t"'
  echo 'echo "PATH=$PATH"'
  echo "for n in $U $M; do p=\$(command -v \$n); case \$p in /usr/bin/\$n|\$n) ;; *) echo \"where \$n: \$p\";; esac; [ -e /usr/bin/\$n ] || echo \"no /usr/bin/\$n\"; done"
  echo 'echo "names checked"'
  echo 'cd /tmp; printf "b 2\na 1\nc 3\n" > f'
  echo 'grep a f; head -1 f; tail -1 f; sed s/b/B/ f | sort | /usr/bin/head -1; awk "{s+=\$2} END {print s}" f'
  echo 'sort -k2 -r f | uniq | cut -d" " -f1 | tr "\n" ,; echo'
  echo 'echo a b | xargs echo xargs; find /tmp -name f -exec echo found {} \;'
  echo 'env A=1 sh -c "echo env \$A"; expr 6 \* 7; basename /a/b.c .c; dirname /a/b.c'
  echo 'cp f g; cmp f g && echo cmp same; echo x >> g; diff f g | tail -1; od -c g | head -1'
  echo 't=$(mktemp); echo mk ${t%%.*}; echo hi | tee $t > /dev/null; cat $t; /usr/bin/rm $t; mkdir dd; rmdir dd && echo rmdir ok'
  echo 'comm -12 f g | head -1; /usr/bin/printf "%05d\n" 42; sleep 1 && echo slept'
  echo 'stat -c %s f; ln -s f l; readlink l; realpath l; /usr/bin/mv g h; ls h'
  echo 'flock /tmp/lk echo flocked; pidof nonesuch || echo pidof none'
  # the re-vendored Busybox's (2026-12-27): with no terminal on stdout
  # (a pipe: the console is one), less and more copy, as cat does, and
  # reset does nothing
  echo 'seq 3 | tr "\n" ,; echo; seq -s - 2 4'
  echo 'timeout 1 sleep 5; echo "timeout rc $?"; timeout 5 true && echo "in time"'
  echo 'uptime | grep -c "load average"'
  echo 'clear | od -c | head -1'
  echo 'printf "l1\nl2\n" | less | cat; printf "m1\n" | more | cat; reset | od -c | head -1; echo "reset rc $?"'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt
printf '%s\n' "PATH=/bin:/usr/bin:/usr/games/bin" "names checked" "a 1" "b 2" "c 3" "B 2" "6" "c,b,a," \
  "xargs a b" "found /tmp/f" "env 1" "42" "b" "/a" "cmp same" "+x" \
  "0000000   b       2  \\n   a       1  \\n   c       3  \\n   x  \\n" \
  "mk /tmp/tmp" "hi" "rmdir ok" "b 2" "00042" "slept" "12" "f" "/tmp/f" "h" "flocked" "pidof none" \
  "1,2,3," "2-3-4" "timeout rc 143" "in time" "1" "0000000 033   [   H 033   [   J" "l1" "l2" "m1" "reset rc 0" > $W/want.txt

run () {   # run BITS MMU: the session, then its lines against what they must be
  local bits=$1 mmu=$2 o=$W/out$1$2.txt g=$W/got$1$2.txt n how
  how=$([ -n "$mmu" ] && echo "with the MMU" || echo "no MMU")
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host $mmu -m 128 -d $IMAGES/disk $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w $mmu -m 128 -d $D64 $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' > $g
  n=$(wc -l < $W/want.txt)
  # a manifest past vfsload's MAX_ENTRIES loses files at boot, and says
  # only this: never again unseen (2026-12-27, the games' names)
  if grep -a "vfsload: too many" $o > /dev/null; then
    echo "  FAIL  ($bits-bit, $how) the boot dropped manifest entries: $(grep -ac 'vfsload: too many' $o) of them"
    grep -a "vfsload: too many" $o | head -3
    fail=1
  fi
  if cmp -s $W/want.txt $g; then
    echo "  ok    ($bits-bit, $how) /usr/bin: the names on PATH, and they run, $n lines"
  else
    echo "  FAIL  ($bits-bit, $how) /usr/bin: not the lines wanted (<: wanted, >: C4IX)"
    diff $W/want.txt $g | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   Busybox's tools in /usr/bin, on the default PATH"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32 ""; run 32 --mmu; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64 ""; run 64 --mmu; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
