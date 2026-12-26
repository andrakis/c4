#!/bin/bash
# test-c4ix-shexec.sh -- C4IX's sh: exec (docs/c4ix-design.md 6.1, "exec"),
# at 32 bits (c4pc-host --mmu, this tree's images) and at 64 (c4pc-host64w,
# .c4pc/disk64). Run by test-c4pc.sh, or alone (make test-c4ix-shexec).
#
# - exec with redirections only, as autoconf's configure has them (exec
#   5>file, exec 6>&1, exec 7<file, exec N>&-): the shell's descriptors from
#   then on; in a ( ... ) or $(...) only to its end; (exec 3>&0) as
#   configure's probe; descriptors kept go to the program a later exec runs;
# - exec CMD: the shell replaced, NAME=VALUE before exec in CMD's
#   environment; in a ( ... ) or $(...) CMD runs and ends only that; not
#   found 127 and not runnable 126, in a subshell and as a script's last
#   word (the script ends there);
# - sh -c (and a script) keeps the PATH it is given;
# - pcre2's own ./configure (autoconf 2.72, "#! /bin/sh"), run by sh with no
#   ash named: it stays in sh (since plan-shell M6, 2026-12-26, sh passes
#   autoconf's POSIX check; before, it ran itself again in /bin/ksh), and
#   goes to the end, config.status making the Makefile. As c4configure would, the package
#   gets C4IX's config.guess and config.sub, PATH has Busybox first and CC
#   is c99 (SX_CFG=0: not this part; SX_CFG64=1: at 64 bits too).
#
# The tools are this tree's (SX_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits).
set -u
IMAGES=${SX_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/shexec
CFG=${SX_CFG:-1}
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  shexec (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
S=$W/src
cat > $S/t.sh << 'EOF'
exec 5>/tmp/five
echo to-five >&5
echo more >&5
exec 5>&-
cat /tmp/five
exec 6>&1
echo via-six >&6
exec 7</tmp/five
read l <&7
echo "read $l"
exec 7<&-
(exec 8>/tmp/eight; echo in-sub >&8)
echo after-sub >&8
cat /tmp/eight
if (exec 3>&0) 2>/dev/null; then echo "fd 0 open"; fi
x=$(exec 5>/tmp/c5; echo cs >&5; echo out)
echo "cmdsub $x"
cat /tmp/c5
echo late >&5
(exec /bin/echo sub-exec; echo not-here)
echo "rc $?"
y=$(exec /bin/echo cmdsub-exec; echo not-here)
echo "y $y"
(exec /no/such/prog)
echo "rc $?"
(exec /tmp/five)
echo "rc $?"
exec
echo "rc $?"
PATH=/x:/bin sh -c 'echo "sh -c path $PATH"'
FOO=bar exec /bin/sh /mnt/a/t2.sh one two
echo not-reached
EOF
cat > $S/t2.sh << 'EOF'
echo "t2 $0 $# $* FOO=$FOO"
echo "fd six" >&6
EOF
printf 'exec /no/such/prog\necho not-reached\n' > $S/t3.sh
{
  echo 'mount hd0 /mnt/a'
  echo 'echo "== t"'
  echo 'sh /mnt/a/t.sh < /dev/null > /tmp/o 2>&1'
  echo 'echo "rc $?" >> /tmp/o'
  echo 'sh /mnt/a/t3.sh < /dev/null >> /tmp/o 2>&1'
  echo 'echo "rc3 $?" >> /tmp/o'
  echo 'cat /tmp/o'
  echo 'echo "== end"'
} > $W/in.txt
printf '%s\n' "to-five" "more" "via-six" "read to-five" "/mnt/a/t.sh: line 13: dup2(8,1): Bad file descriptor" "in-sub" "fd 0 open" \
  "cmdsub out" "cs" "/mnt/a/t.sh: line 19: dup2(5,1): Bad file descriptor" "sub-exec" "rc 0" "y cmdsub-exec" \
  "/mnt/a/t.sh: line 24: /no/such/prog: not found" "rc 127" "/mnt/a/t.sh: line 26: /tmp/five: cannot run it" "sh: the kernel says: /tmp/five is not a .c4r" "rc 126" "rc 0" "sh -c path /x:/bin" \
  "t2 /mnt/a/t2.sh 2 one two FOO=bar" "fd six" "rc 0" "/mnt/a/t3.sh: exec: line 1: /no/such/prog: not found" "rc3 127" > $W/want.txt
# pcre2's configure, as it comes (less its tests, documents and other builds)
if [ $CFG = 1 ]; then
  rsync -a --exclude .git --exclude doc --exclude testdata --exclude deps --exclude maint --exclude c4 \
    --exclude patches --exclude vms --exclude meson --exclude cmake ports/pcre2/ $S/pcre2/
  cat > $S/cfg.sh << 'EOF'
export PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin
cd /mnt/a/pcre2
cp /usr/share/misc/config.guess /usr/share/misc/config.sub .
CC=c99 ./configure --disable-dependency-tracking < /dev/null > /tmp/cfg 2>&1
echo "configure rc $?"
grep -c '^config.status: creating Makefile$' /tmp/cfg
grep "^SHELL='" config.log | head -1
EOF
  printf '%s\n' "configure rc 0" "1" "SHELL='/bin/sh'" > $W/wantcfg.txt
fi
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 64M

run () {   # run BITS CFG: the session, then its lines against what they must be
  local bits=$1 cfg=$2 o=$W/out$1.txt n
  cp $W/in.txt $W/in$bits.txt
  # wait for a task that is no child of the shell: init's root-archive
  # unpacker, task 4 (vfsload), as a boot's scripts and the tests wait for it
  printf '%s\n' 'echo "== w"' 'wait 4' 'echo "wait rc $?"' 'echo "== wend"' >> $W/in$bits.txt
  if [ $cfg = 1 ]; then
    { echo 'echo "== c"'; echo 'sh /mnt/a/cfg.sh > /tmp/c 2>&1'; echo 'cat /tmp/c'; echo 'echo "== cend"'; } >> $W/in$bits.txt
  fi
  echo 'exit' >> $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 1800 ./c4pc-host --mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in$bits.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 1800 ./c4pc-host64w --mmu -m 256 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in$bits.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts (the console
  # does not echo the commands, which come on stdin) and the kernel's lines
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' \
    -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' -e '^c4ix: loader: ' > $W/got$bits.txt
  n=$(wc -l < $W/want.txt)
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) exec: redirections kept, CMD in the shell's place, $n lines"
  else
    echo "  FAIL  ($bits-bit) exec: not the lines wanted (<: wanted, >: C4IX)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
  sed -n '/^== w$/,/^== wend$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' > $W/gotw$bits.txt
  if printf '%s\n' "[4] done (0)" "wait rc 0" | cmp -s - $W/gotw$bits.txt; then
    echo "  ok    ($bits-bit) wait 4: init's root-archive unpacker, no child of the shell, waited for and said"
  else
    echo "  FAIL  ($bits-bit) wait 4 (init's unpacker): not [4] done (0), wait rc 0"
    head -5 $W/gotw$bits.txt
    fail=1
  fi
  [ $cfg = 1 ] || return
  sed -n '/^== c$/,/^== cend$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' \
    -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' -e '^c4ix: loader: ' > $W/gotcfg$bits.txt
  if cmp -s $W/wantcfg.txt $W/gotcfg$bits.txt; then
    echo "  ok    ($bits-bit) pcre2's ./configure run by sh: in sh, to the end"
  else
    echo "  FAIL  ($bits-bit) pcre2's ./configure run by sh (<: wanted, >: C4IX)"
    diff $W/wantcfg.txt $W/gotcfg$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   sh's exec"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32 $CFG; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64 ${SX_CFG64:-0}; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt; configure's output is in the session's /tmp/c)"; exit 1; }
exit 0
