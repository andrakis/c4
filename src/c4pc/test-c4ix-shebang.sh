#!/bin/bash
# test-c4ix-shebang.sh -- #! scripts (kernel 1.1.0; docs/c4ix-design.md,
# exec): a file that begins "#!" runs the interpreter its first line names,
# as Linux's do, at 32 bits (c4pc-host --mmu, this tree's images) and at 64
# (c4pc-host64w, .c4pc/disk64). Run by test-c4pc.sh, or alone (make
# test-c4ix-shebang).
#
# From ash (vfork and execve; busybox env says the errno exactly) and from
# C4IX's own sh (SYS_SPAWN):
# - "#! /bin/ash -e": the argument given, $0 the script's path, the
#   caller's arguments after it (-e: false ends it, status 1);
# - "#!/usr/busybox/mmu/bin/sed -f": sed reads the script as its program,
#   on stdin and on a file named;
# - a script that runs scripts, and one whose interpreter is a script
#   (with an argument): INTERP [ARG] SCRIPT ARGS..., a level at a time;
# - an interpreter that is not there: ENOENT (sh: the kernel's word for it);
#   a script that names itself: ELOOP, not run for ever; no x bit: EACCES;
#   "#!" and no interpreter, or one past the line's 128 bytes: ENOEXEC;
# - uname -r: c4ix.h's C4IX_VERSION.
#
# The tools are this tree's (SB_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits).
set -u
IMAGES=${SB_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/shebang
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  shebang (no e2fsprogs)"
  exit 0
fi
V=$(sed -n 's/^#define C4IX_VERSION "\(.*\)"$/\1/p' src/c4ix/c4ix.h)
rm -rf $W && mkdir -p $W/src
S=$W/src
printf '#! /bin/ash -e\necho "a $0 $# $*"\nfalse\necho "a went on past false"\n' > $S/a.sh
printf '#!/usr/busybox/mmu/bin/sed -f\ns/hello/bye/\n' > $S/b.sed
printf '#!/no/such/interp\necho "c ran"\n' > $S/c.sh
printf '#!/mnt/a/d.sh\necho "d ran"\n' > $S/d.sh
cat > $S/e.sh << 'EOF'
#! /bin/ash
echo "e $0 $*"
/mnt/a/a.sh from-e
echo "e: a.sh rc $?"
echo "hello from e" | /mnt/a/b.sed
EOF
printf '#!/mnt/a/g.sh f-arg  \necho "f ran"\n' > $S/f.sh
printf '#! /bin/ash\necho "g $0 $*"\n' > $S/g.sh
printf '#! /bin/ash\necho "h ran"\n' > $S/h.sh
printf '#!  \t \necho "i ran"\n' > $S/i.sh
printf '#!/%0130d\necho "j ran"\n' 0 > $S/j.sh
chmod 755 $S/a.sh $S/b.sed $S/c.sh $S/d.sh $S/e.sh $S/f.sh $S/g.sh $S/i.sh $S/j.sh
chmod 644 $S/h.sh
# execve's, under ash
cat > $S/t.sh << 'EOF'
echo "uname $(uname -r)"
/mnt/a/a.sh x "y z"
echo "rc $?"
echo hello world | /mnt/a/b.sed
printf 'hello\nhello hello\n' > /tmp/in
/mnt/a/b.sed /tmp/in
/mnt/a/e.sh e1
echo "rc $?"
/mnt/a/f.sh x y
for s in c d h i j; do env /mnt/a/$s.sh; echo "rc $?"; done
EOF
# SYS_SPAWN's, under C4IX's sh
cat > $S/t2.sh << 'EOF'
/mnt/a/a.sh s1 "s 2"
echo "rc $?"
echo hello there | /mnt/a/b.sed
/mnt/a/e.sh e2
/mnt/a/f.sh y
/mnt/a/c.sh
echo "rc $?"
/mnt/a/d.sh
echo "rc $?"
/mnt/a/h.sh
echo "rc $?"
EOF
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M
{
  echo 'mount hd0 /mnt/a'
  echo 'echo "== t"'
  echo 'PATH=/usr/busybox/mmu/bin:/usr/busybox/bin:/bin ash /mnt/a/t.sh < /dev/null > /tmp/o 2>&1'
  echo 'cat /tmp/o'
  echo 'echo "== s"'
  echo 'sh /mnt/a/t2.sh < /dev/null > /tmp/o2 2>&1'
  echo 'cat /tmp/o2'
  echo 'echo "== end"'
  echo 'exit'
} > $W/in.txt
cn="can't execute"
printf '%s\n' "uname $V" "a /mnt/a/a.sh 2 x y z" "rc 1" "bye world" "bye" "bye hello" \
  "e /mnt/a/e.sh e1" "a /mnt/a/a.sh 1 from-e" "e: a.sh rc 1" "bye from e" "rc 0" \
  "g /mnt/a/g.sh f-arg /mnt/a/f.sh x y" \
  "env: $cn '/mnt/a/c.sh': No such file or directory" "rc 127" \
  "env: $cn '/mnt/a/d.sh': Too many levels of symbolic links" "rc 126" \
  "env: $cn '/mnt/a/h.sh': Permission denied" "rc 126" \
  "env: $cn '/mnt/a/i.sh': Exec format error" "rc 126" \
  "env: $cn '/mnt/a/j.sh': Exec format error" "rc 126" \
  "== s" \
  "a /mnt/a/a.sh 2 s1 s 2" "rc 1" "bye there" \
  "e /mnt/a/e.sh e2" "a /mnt/a/a.sh 1 from-e" "e: a.sh rc 1" "bye from e" \
  "g /mnt/a/g.sh f-arg /mnt/a/f.sh y" \
  "/mnt/a/t2.sh: line 6: /mnt/a/c.sh: cannot run it" "sh: the kernel says: /mnt/a/c.sh: its interpreter /no/such/interp is not there" "rc 126" \
  "/mnt/a/t2.sh: line 8: /mnt/a/d.sh: cannot run it" "sh: the kernel says: /mnt/a/d.sh: scripts more than 4 deep" "rc 126" \
  "/mnt/a/t2.sh: line 10: /mnt/a/h.sh: Permission denied" "rc 126" > $W/want.txt

run () {   # run BITS: the session, then its lines against what they must be
  local bits=$1 o=$W/out$1.txt n
  if [ $bits = 32 ]; then
    timeout 900 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 900 ./c4pc-host64w --mmu -m 128 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # what C4IX printed between the markers, less sh's prompts (the console
  # does not echo the commands, which come on stdin) and the kernel's own
  # lines on the console (its words for sh are checked, from its log)
  sed -n '/^== t$/,/^== end$/p' $o | sed -e '1d' -e '$d' | grep -v -e '^[a-z0-9]*@[a-z0-9-]*:[^ ]*[$#] *$' \
    -e '^c4ix: task [0-9]* exited via EXIT opcode, status [0-9]*$' -e '^c4ix: loader: ' > $W/got$bits.txt
  n=$(wc -l < $W/want.txt)
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) #! scripts: ash's execve and sh's spawn, $n lines"
  else
    echo "  FAIL  ($bits-bit) #! scripts: not the lines wanted (<: wanted, >: C4IX)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
}

echo "  ---   #! scripts"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox-mmu.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox-mmu.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox-mmu.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox-mmu)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
