#!/bin/bash
# test-c4ix-bigtgz.sh -- a gzip archive whose tar is more than the machine's
# memory, listed (tar t) in 32 MB at 32 bits, on one processor and on four
# (c4pc-host, this tree's images). Run by test-c4pc.sh, or alone (make
# test-c4ix-bigtgz).
#
# libarc inflates such an archive into one buffer, user memory that swap
# pages, and checks the gzip trailer's CRC over all of it. The host's CRC
# (accel.c, accel.mjs) reads every page of what it is given before it starts
# and, after a fault, runs again from the first byte: given the whole tar in
# one call it may never have all its pages in at once, and go round for good,
# each fault's page in for one put out that a later byte wanted -- the boot's
# own unpack of the root archive in 32 MB, 9 million pages out and back in two
# minutes (2026-12-18). arc_crc32 now hands it 64 KB at a time.
#
# And the boot's own unpack of the root archive there, into RAM (no second
# drive keeps its tar): where its tar is more than the heap less its sixteenth
# (the gzip trailer's size, against /proc/meminfo's heap), persist says so at
# once and unpacks nothing; it unpacked half, and the machine had no memory
# left to start cat with (2026-12-18). Where the tar is under that, it is not
# refused.
#
# BIG_IMAGES: other images than this tree's; BIG_W: the work folder; BIG_SECS:
# how long a run may take (300 s).
set -u
IMAGES=${BIG_IMAGES:-src/c4bb/images}
W=${BIG_W:-.c4pc/bigtgz}
T=${BIG_SECS:-300}
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
if ! command -v mke2fs > /dev/null; then
  echo "  skip  a gzip archive bigger than memory (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src/big
echo "  ---   a gzip archive bigger than memory, listed in 32 MB"
# four files of 10 MB, numbered lines: 40 MB of tar, some 9 MB of gzip
for f in 0 1 2 3; do seq -f "file $f line %.0f of a tar bigger than memory" 1 220000 | head -c 10485760 > $W/src/big/f$f; done
tar --format=ustar -C $W/src/big -czf $W/src/big.tgz f0 f1 f2 f3 && rm -rf $W/src/big
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 32M || { bad "mke2fs"; exit 1; }
printf 'mount hd0 /mnt/a\necho == list\ntar tzf /mnt/a/big.tgz\necho == end\ncat /proc/meminfo\nexit\n' > $W/in.txt
run () {   # run NAME PROGRAM...: the session, its listing, and what the boot's unpack said
  local n="$1" s; shift
  s=$(date +%s)
  timeout $T "$@" --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > "$W/$n.txt"
  if ! grep -qx "== end" "$W/$n.txt"; then bad "$n: the listing did not come to its end in $T s"; tail -3 "$W/$n.txt"; return; fi
  [ "$(sed -n '/^== list$/,/^== end$/p' "$W/$n.txt" | grep -c '^f[0-3] 10228895$')" = 4 ] &&
    ok "$n: its four files listed, in $(( $(date +%s) - s )) s ($(grep -h "^swapouts" "$W/$n.txt") pages out)" ||
    { bad "$n: not its four files"; sed -n '/^== list$/,/^== end$/p' "$W/$n.txt" | head -5; }
  local heap room said
  heap=$(sed -n 's/^heap \([0-9]*\)$/\1/p' "$W/$n.txt" | head -1)
  [ -n "$heap" ] || { bad "$n: no heap in /proc/meminfo"; return; }
  room=$(( heap - heap / 16 ))
  said=$(grep -c "^persist: c4ix-root.tgz: its files are more than the heap can hold: not unpacked" "$W/$n.txt")
  if [ $ROOT -gt $room ]; then
    [ $said = 1 ] && ok "$n: the root archive ($ROOT KB of tar, $room KB of room) refused at once, not unpacked" ||
      { bad "$n: the root archive ($ROOT KB of tar, $room KB of room) not refused at once"; grep "^persist\|^tar:" "$W/$n.txt" | head -3; }
  else
    [ $said = 0 ] && ok "$n: the root archive ($ROOT KB of tar, $room KB of room) not refused" ||
      bad "$n: the root archive ($ROOT KB of tar, $room KB of room) refused"
  fi
}
# the root archive's tar, in KB: its gzip trailer's size
ROOT=$(( $(od -An -tu4 -j $(( $(stat -c %s $IMAGES/disk/c4ix-root.tgz) - 4 )) -N4 $IMAGES/disk/c4ix-root.tgz) / 1024 ))
run "1 processor" ./c4pc-host --mmu -m 32 -d $IMAGES/disk
run "4 processors" ./c4pc-host --mmu -m 32 --cpus 4 --parallel -d $IMAGES/disk
rm -f $W/disk.img
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/*.txt)"; exit 1; }
exit 0
