#!/bin/bash
# test-c4ix-cmdsub.sh -- what $(...) prints, however much, kept whole and in
# time linear in its size (sh.c: x_cmdsub, x_puts, x_grow): at 32 bits
# (c4pc-host, this tree's images, with the MMU) and at 64 (c4pc-host64w,
# .c4pc/disk64), at 200 MHz. Run by test-c4pc.sh, or alone (make
# test-c4ix-cmdsub).
#
# - x=$(cat FILE) of a 1.3 MB file: its length and CRC are the host's, its
#   trailing newlines gone, in fewer than a bound of the machine's cycles
#   (/proc/uptime around it, 150 million). Until 2026-12-27 each character
#   went into the words' pool alone, and was copied again a character at a
#   time each time the pool grew: 376 million cycles at 32 bits, 363 at 64;
#   in pieces now, 62 and 52 million;
# - set -- $(cat FILE): a file of 6,000 words split at IFS into 6,000
#   arguments, the first and last as they are in the file;
# - a wildcard from $(...) is one outside quotes, and not in an assignment.
set -u
IMAGES=${CS_IMAGES:-src/c4bb/images}
D64=${CS_D64:-.c4pc/disk64}
W=.c4pc/cmdsub
fail=0
if ! command -v mke2fs > /dev/null; then echo "  skip  cmdsub (no e2fsprogs)"; exit 0; fi
rm -rf $W && mkdir -p $W/src
python3 - $W << 'PY'
import sys, zlib
w = sys.argv[1]
line = b'abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\n'
n = 1300 * 1024
big = (line * (n // len(line) + 1))[:n - 3] + b'\n\n\n'
open(f'{w}/src/big', 'wb').write(big)
v = big.rstrip(b'\n')
open(f'{w}/want.txt', 'w').write(f'len {len(v)}\ncrc {zlib.crc32(v + b"\n"):08x}\n')
open(f'{w}/src/words', 'w').write(''.join(f'w{i} x{i}\n' for i in range(1, 3001)))
PY
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 8M
printf '%s\n' 'mount hd0 /mnt/a' 'echo "== t"' \
  "s=\$(cut -d' ' -f1 /proc/uptime)" 'x=$(cat /mnt/a/big)' "e=\$(cut -d' ' -f1 /proc/uptime)" \
  'echo "took $s $e"' 'echo "len ${#x}"' "printf '%s\\n' \"\$x\" > /tmp/o" 'crc32 /tmp/o' \
  'set -- $(cat /mnt/a/words); eval "l=\${$#}"; echo "words $# $1 $l"' \
  "x=\$(echo '/mnt/a/b*'); echo \"one \$x\"; echo glob \$(echo '/mnt/a/b*')" \
  'echo "== end"' 'exit' > $W/in.txt

run () {   # run BITS LIMIT (millions of cycles)
  local bits=$1 lim=$2 o=$W/out$1.txt m c len crc
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host -hz 200 --mmu -m 128 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  else
    timeout 600 ./c4pc-host64w -hz 200 -m 256 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in.txt 2>&1 | tr -d '\r' > $o
  fi
  # millions of cycles: machine seconds at 200 MHz, times 200
  m=$(awk '/^took [0-9.]+ [0-9.]+$/ { printf "%d", ($3 - $2) * 200 }' $o)
  len=$(sed -n 's/^\(len [0-9]*\)$/\1/p' $o)
  c=$(awk '$3 == "/tmp/o" { c = $1; while (length(c) < 8) c = "0" c; print "crc " c }' $o)
  if [ "$len" != "$(sed -n 1p $W/want.txt)" ] || [ "$c" != "$(sed -n 2p $W/want.txt)" ]; then
    echo "  FAIL  ($bits-bit) \$(cat) of 1.3 MB: '$len' '$c', want '$(sed -n 1p $W/want.txt)' '$(sed -n 2p $W/want.txt)'"
    fail=1
  elif [ -z "$m" ] || [ "$m" -ge $lim ]; then
    echo "  FAIL  ($bits-bit) \$(cat) of 1.3 MB took ${m:-?} million cycles (want under $lim)"
    fail=1
  else
    echo "  ok    ($bits-bit) \$(cat) of 1.3 MB whole, in $m million cycles (under $lim)"
  fi
  if grep -qx "words 6000 w1 x3000" $o; then
    echo "  ok    ($bits-bit) \$(cat) of 6,000 words: 6,000 arguments"
  else
    echo "  FAIL  ($bits-bit) \$(cat) of 6,000 words: '$(grep "^words" $o)', want 'words 6000 w1 x3000'"
    fail=1
  fi
  if grep -qx 'one /mnt/a/b\*' $o && grep -qx 'glob /mnt/a/big' $o; then
    echo "  ok    ($bits-bit) a wildcard \$(...) printed: one outside quotes, not in an assignment"
  else
    echo "  FAIL  ($bits-bit) wildcards: '$(grep "^one" $o)' '$(grep "^glob" $o)', want 'one /mnt/a/b*' 'glob /mnt/a/big'"
    fail=1
  fi
}

echo "  ---   \$(...): what it prints, however much, whole and in linear time"
if [ -f $IMAGES/c4ix32.c4r ]; then run 32 150; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ]; then run 64 150; else echo "  skip  64-bit (no c4pc-host64w or $D64)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out*.txt)"; exit 1; }
exit 0
