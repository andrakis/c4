#!/bin/bash
# test-c4ix-links.sh -- symbolic links (docs/c4ix-files.md, plan-basics F1):
# on a disk mke2fs makes, mounted in C4IX, and in the RAM; at 32 bits
# (c4pc-host, this tree's images) and at 64 (c4pc-host64w, .c4pc/disk64).
# Run by test-c4pc.sh, or alone (make test-c4ix-links).
#
# The disk comes with Linux's own links: a fast one (its target in the
# inode; with a block of extended attributes, and removed at the end), a slow one (a block of its own), one to a directory, an absolute
# one. C4IX reads through each, and ls -l shows them. Then C4IX makes its
# own on the disk: fast and slow, to a directory (a file made through it),
# a hard link, one naming nothing, a loop (refused with ELOOP, not hung);
# ln refuses a NAME that is there, ln -sf replaces it; mv moves a link and
# rm -r of a link to a directory leaves the directory; cp -r copies a link
# as a link. Busybox (ln -s, readlink, realpath, ls -l) where the disk has
# it. A link in the RAM to the disk. Then the disk is mounted again and
# its links read once more; debugfs finds each link C4IX made (fast ones'
# targets in the inode, slow ones' in a block), and e2fsck nothing wrong.
#
# The kernel and tools are this tree's (LINKS_IMAGES, default
# src/c4bb/images; .c4pc/disk64 at 64 bits), not test-c4pc's IMAGES.
set -u
IMAGES=${LINKS_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/links
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null || ! command -v debugfs > /dev/null; then
  echo "  skip  links (no e2fsprogs)"
  exit 0
fi
LONG="sub/$(printf './%.0s' $(seq 30))deep.txt"     # 72 bytes: a slow link
# the line after the marker "== TAG" in OUT, the shell's prompts passed over
after () { awk -v t="== $2" 'p && !/^c4ix@[^ ]*\$ ?$/ { print; exit } $0 == t { p = 1 }' "$1"; }

run () {   # run BITS: the session, then the checks
  local bits=$1 o=$W/out$1.txt img=$W/disk$1.img dbg
  rm -rf $W/src$bits && mkdir -p $W/src$bits/sub
  echo "file here" > $W/src$bits/file.txt
  echo "abs here" > $W/src$bits/abs.txt
  echo "deep here" > $W/src$bits/sub/deep.txt
  echo "dir here" > $W/src$bits/sub/d2.txt
  ln -s file.txt $W/src$bits/lnfast
  ln -s "$LONG" $W/src$bits/lnslow
  ln -s sub $W/src$bits/lndir
  ln -s /mnt/a/abs.txt $W/src$bits/lnabs
  mke2fs -q -t ext2 -b 1024 -d $W/src$bits $img 4M
  # Linux's fast link given a block of extended attributes (as mke2fs -d
  # copies a file's): its blocks are then that one, and it is still a fast
  # link. Read through, then removed (rm lnfast below)
  head -c 200 /dev/zero | tr '\0' x > $W/ea.val
  debugfs -w -R "ea_set -f $W/ea.val /lnfast user.c4test" $img > /dev/null 2>&1
  printf '%s\n' 'mount hd0 /mnt/a' 'cd /mnt/a' \
    'echo == fast' 'cat lnfast' 'echo == slow' 'cat lnslow' 'echo == dir' 'cat lndir/d2.txt' \
    'echo == abs' 'cat lnabs' 'echo == ls' 'ls -l lnfast' \
    'test -L lnfast && echo testL-yes' 'test -L file.txt || echo testL-no' 'test -h dangle-none || echo testh-none' \
    'ln -s file.txt mkfast' "ln -s $LONG mkslow" 'ln -s sub mkdir' \
    'echo through > mkdir/made.txt' 'ln file.txt hard.txt' 'ln -s nowhere dangle' \
    'ln -s loopb loopa' 'ln -s loopa loopb' 'cat loopa' 'echo == after-loop' 'echo alive' \
    'echo == there' 'ln -s x file.txt' 'ln -s abs.txt file2' 'ln -sf sub/deep.txt file2' \
    'mv mkfast mkfast2' 'ln -s sub gonedir' 'rm -r gonedir' 'echo == rm' 'cat sub/deep.txt' \
    'mkdir cpsrc' 'ln -s ../file.txt cpsrc/up' 'cp -r cpsrc cpdst' 'echo == cp' 'cat cpdst/up' \
    'busybox ln -s file.txt bblink' 'echo == bbreadlink' 'busybox readlink bblink' \
    'echo == bbrealpath' 'busybox realpath mkdir/made.txt' 'echo == bbls' 'busybox ls -l bblink' \
    'rm lnfast' 'cd /tmp' 'ln -s /mnt/a/file.txt tl' 'echo == ram' 'cat tl' 'echo == ramls' 'ls -l tl' \
    'cd /' 'umount /mnt/a' 'mount hd0 /mnt/a' \
    'echo == again-fast' 'cat /mnt/a/mkfast2' 'echo == again-slow' 'cat /mnt/a/mkslow' \
    'echo == again-dir' 'cat /mnt/a/mkdir/made.txt' 'umount /mnt/a' 'exit' > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $img $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $img $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  dbg () { debugfs -R "$1" $img 2> /dev/null; }
  islink () { dbg "stat $1" | grep -q "Type: symlink"; }
  fast () { dbg "stat $1" | grep -qF "Fast link dest: \"$2\""; }
  b="($bits-bit)"
  [ "$(after $o fast)" = "file here" ] && [ "$(after $o slow)" = "deep here" ] && ok "$b Linux's fast and slow links read through" || bad "$b Linux's fast and slow links"
  [ "$(after $o dir)" = "dir here" ] && [ "$(after $o abs)" = "abs here" ] && ok "$b ... a link to a directory, and an absolute one" || bad "$b a link to a directory, an absolute one"
  after $o ls | grep -qE '^lrwxrwxrwx .* lnfast -> file\.txt$' && ok "$b ls -l: l, and NAME -> TARGET" || bad "$b ls -l of a link: $(after $o ls)"
  grep -qx testL-yes $o && grep -qx testL-no $o && grep -qx testh-none $o && ok "$b the shell's test -L and -h" || bad "$b test -L"
  ! islink /lnfast && [ "$(dbg 'cat /file.txt')" = "file here" ] && ok "$b rm of Linux's fast link with a block of extended attributes: gone, its target kept" || bad "$b rm of a fast link with extended attributes"
  islink /mkfast2 && fast /mkfast2 file.txt && ok "$b ln -s: a fast link on the disk (debugfs), moved by mv" || bad "$b a fast link made, and moved"
  islink /mkslow && [ "$(dbg 'cat /mkslow')" = "$LONG" ] && ! dbg "stat /mkslow" | grep -q "Fast link" && ok "$b ... a slow one, its 72-byte target in a block" || bad "$b a slow link made"
  islink /mkdir && [ "$(dbg 'cat /sub/made.txt')" = through ] && ok "$b ... one to a directory, a file made through it" || bad "$b a file made through a link to a directory"
  [ "$(dbg 'stat /file.txt' | sed -n 's/.*Links: \([0-9]*\).*/\1/p')" = 2 ] && [ "$(dbg 'cat /hard.txt')" = "file here" ] && ok "$b ln: a hard link, the file's link count 2" || bad "$b a hard link"
  fast /dangle nowhere && fast /loopa loopb && fast /loopb loopa && [ "$(after $o after-loop)" = alive ] && ok "$b a link naming nothing, and a loop read without hanging" || bad "$b a dangling link, a loop"
  grep -qF "ln: file.txt is there already" $o && [ "$(dbg 'cat /file.txt')" = "file here" ] && fast /file2 sub/deep.txt && ok "$b ln refuses a NAME there, ln -sf replaces one" || bad "$b ln's NAME there, -f"
  ! islink /gonedir && [ "$(after $o rm)" = "deep here" ] && ok "$b rm -r of a link to a directory: the link went, the directory stayed" || bad "$b rm -r of a link"
  fast /cpdst/up ../file.txt && [ "$(after $o cp)" = "file here" ] && ok "$b cp -r: a link copied as a link" || bad "$b cp -r of a link"
  if grep -q "busybox: not found\|cannot run busybox" $o; then echo "  skip  $b Busybox (not on the disk)"
  else
    fast /bblink file.txt && [ "$(after $o bbreadlink)" = file.txt ] && [ "$(after $o bbrealpath)" = /mnt/a/sub/made.txt ] &&
      after $o bbls | grep -qE '^lrwxrwxrwx .* bblink -> file\.txt$' && ok "$b Busybox: ln -s, readlink, realpath, ls -l" || bad "$b Busybox's ln, readlink, realpath, ls: $(after $o bbls)"
  fi
  [ "$(after $o ram)" = "file here" ] && after $o ramls | grep -qE ' tl -> /mnt/a/file\.txt$' && ok "$b a link in the RAM, to the disk" || bad "$b a link in the RAM"
  [ "$(after $o again-fast)" = "file here" ] && [ "$(after $o again-slow)" = "deep here" ] && [ "$(after $o again-dir)" = through ] && ok "$b mounted again: its own links read back" || bad "$b the links read back after a new mount"
  e2fsck -fn $img > $W/fsck$bits.txt 2>&1 && ok "$b e2fsck finds nothing wrong (file types, link counts)" || { bad "$b e2fsck"; tail -8 $W/fsck$bits.txt; }
}

rm -rf $W && mkdir -p $W
echo "  ---   symbolic links: on a disk and in the RAM"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-ln.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-ln.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-ln.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with ln)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
