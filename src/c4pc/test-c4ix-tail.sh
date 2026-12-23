#!/bin/bash
# test-c4ix-tail.sh -- Busybox's tail, echo -e's \x, ftpd's timeout and
# ping's, and sntp's dates past 2038, at 32 bits (c4pc-host, this tree's
# images) and at 64 (c4pc-host64w, .c4pc/disk64).
# Run by test-c4pc.sh, or alone (make test-c4ix-tail).
#
# tail -n N, -N, -c N, -n +N, -c +N and plain, of a file on a disk and of
# a pipe: a short file, one longer than tail's buffer and one with no
# newline at its end. Each answer is held against the host's tail, by its
# CRC-32 and length. Until 2026-12-17 the 64-bit system's tail -n printed
# nothing of a file (an off_t was an int, which against an unsigned int is
# unsigned: docs/c4lc-design.md 14.23), and its tail -c +N was a write
# error when N was past the first read (Busybox's patch 0014, gone since
# c4lc gives an unsigned made an int its sign from bit 31: c4lc-design 14.27).
#
# echo -e's \xHH: a character after the digits that is none, '@' (just
# before 'a', so its digit is "below zero"), 'g', 'G', ends them; at 64 bits
# '@' was once taken for a 9 (the same patch).
# ftpd -t 1, over loopback: a transfer of some seconds, which at 64 bits the
# first alarm cut off ("421 Timeout": the same patch),
# 1 MB of it: since the minimal root archive (2026-12-18) the 64-bit system
# sends half that in under 2 s. ping -w 2, which stopped at once there,
# before its first packet.
#
# sntp -t NTPSECONDS (a server's answer, no network): 2024, and past NTP's
# era rollover (2036) 2038-01-19 03:14:08, 2040 and 2100; sntp -t -s, then
# date +%s: 2040 at 64 bits (an int of it was below 0 there), 2030 at 32,
# whose clock is a 32-bit word and ends in 2038.
#
# The tools are this tree's (TAIL_IMAGES, default src/c4bb/images;
# .c4pc/disk64 at 64 bits), not test-c4pc's IMAGES.
set -u
IMAGES=${TAIL_IMAGES:-src/c4bb/images}
D64=.c4pc/disk64
W=.c4pc/tail
fail=0
if ! command -v mke2fs > /dev/null; then
  echo "  skip  tail (no e2fsprogs)"
  exit 0
fi
rm -rf $W && mkdir -p $W/src
seq -f 'line %g' 20 > $W/src/short
seq -f 'line %05g of a file longer than a buffer' 3000 > $W/src/long
printf 'one\ntwo\nthree' > $W/src/noeol
mke2fs -q -t ext2 -b 1024 -d $W/src $W/disk.img 4M

# the questions, and the host's answers (want.txt: TAG CRC LENGTH)
python3 -I - $W << 'PY'
import subprocess, sys, zlib
w = sys.argv[1]
cmds, want = ['mount hd0 /mnt/a'], []
for f in 'short', 'long', 'noeol':
    for a in ('', '-n 3', '-3', '-n 400', '-n 0', '-c 9', '-c 1500', '-c 1k', '-c 0',
              '-n +0', '-n +3', '-n +2900', '-c +5', '-c +1500', '-c +100000'):
        data = open(f'{w}/src/{f}', 'rb').read()
        out = subprocess.run(['tail'] + a.split(), input=data, stdout=subprocess.PIPE, check=True).stdout
        for how, cmd in (('file', f'busybox tail {a} /mnt/a/{f} > /tmp/o'),
                         ('pipe', f'cat /mnt/a/{f} | busybox tail {a} > /tmp/o')):
            tag = f'{f}:{how}:{a.replace(" ", "_") or "plain"}'
            cmds += [cmd, f'echo "== {tag}"', 'crc32 /tmp/o']
            want.append(f'{tag} {zlib.crc32(out):08x} {len(out)}')
open(f'{w}/in.txt', 'w').write('\n'.join(cmds + [
    'mkdir /tmp/ftp', 'cat /mnt/a/long /mnt/a/long /mnt/a/long /mnt/a/long /mnt/a/long /mnt/a/long /mnt/a/long /mnt/a/long > /tmp/ftp/big',
    '/usr/busybox/bin/tcpsvd -vE 127.0.0.1 2121 /usr/busybox/bin/ftpd -t 1 -a root /tmp/ftp &',
    'busybox ping -c 1 127.0.0.1', 'echo "== ftp:from"', 'cat /proc/uptime',
    'busybox ftpget -P 2121 127.0.0.1 /tmp/got big', 'echo "== ftp:to"', 'cat /proc/uptime',
    'crc32 /tmp/ftp/big', 'crc32 /tmp/got', 'kill %1', 'echo "== ping"', 'busybox ping -w 2 127.0.0.1',
    "busybox echo -e '\\x4@\\x41\\x4f\\x4g\\x4G' > /tmp/e", 'crc32 /tmp/e',
    'sntp -t 3913056000', 'sntp -t 61505152', 'sntp -t 123010304', 'sntp -t 2016466304',
    'SNTPSET', 'echo "== date"', 'date +%s', 'exit']) + '\n')
e = bytes([4, 0x40, 0x41, 0x4f, 4, 0x67, 4, 0x47, 10])
open(f'{w}/echo.txt', 'w').write(f'{zlib.crc32(e):08x} {len(e)}\n')
open(f'{w}/want.txt', 'w').write('\n'.join(want) + '\n')
PY

run () {   # run BITS: the session, then the answers against the host's
  local bits=$1 o=$W/out$1.txt n set=4102444800 want=1893456000
  [ $bits = 64 ] && set=123010304 want=2208988800
  sed "s/^SNTPSET$/sntp -t $set -s/" $W/in.txt > $W/in$bits.txt
  if [ $bits = 32 ]; then
    timeout 600 ./c4pc-host --mmu -m 64 -d $IMAGES/disk --disk $W/disk.img $IMAGES/c4ix32.c4r < $W/in$bits.txt > $o 2>&1
  else
    timeout 600 ./c4pc-host64w -m 64 -d $D64 --disk $W/disk.img $D64/c4ix.c4r < $W/in$bits.txt > $o 2>&1
  fi
  awk '/^== /{ t = $2; next } t && NF == 3 && $3 == "/tmp/o" { printf "%s %8s %s\n", t, $1, $2; t = "" }' $o |
    awk '{ while (length($2) < 8) $2 = "0" $2; print }' > $W/got$bits.txt
  n=$(wc -l < $W/want.txt)
  if cmp -s $W/want.txt $W/got$bits.txt; then
    echo "  ok    ($bits-bit) tail: its $n answers, of files and of pipes, are the host's"
  else
    echo "  FAIL  ($bits-bit) tail: not the host's answers (<: the host, >: C4IX; TAG CRC LENGTH)"
    diff $W/want.txt $W/got$bits.txt | grep '^[<>]' | head -20
    fail=1
  fi
  local a b t
  a=$(awk '$3 == "/tmp/ftp/big" { print $1, $2 }' $o) b=$(awk '$3 == "/tmp/got" { print $1, $2 }' $o)
  t=$(awk '/^== ftp:/ { p = 1; next } p && /^[0-9]+\.[0-9]+ / { print $1; p = 0 }' $o | awk 'NR == 1 { f = $1 } NR == 2 { print int($1 - f) }')
  if [ -n "$a" ] && [ "$a" = "$b" ] && [ "${t:-0}" -ge 2 ]; then
    echo "  ok    ($bits-bit) ftpd -t 1: a transfer of $t seconds is not cut off"
  else
    echo "  FAIL  ($bits-bit) ftpd -t 1, a transfer of ${t:-no} seconds: sent '$a', got '$b' $(grep -a 'ftpget:' $o | head -1)"
    fail=1
  fi
  n=$(sed -n '/^== ping/,$s/^\([0-9]*\) packets transmitted, \([0-9]*\) packets received.*/\1 \2/p' $o)
  case $n in
  "2 2" | "3 3") echo "  ok    ($bits-bit) ping -w 2: ${n% *} packets, and it stops" ;;
  *) echo "  FAIL  ($bits-bit) ping -w 2, packets sent and answered: '$n'"; fail=1 ;;
  esac
  n=$(awk '$3 == "/tmp/e" { print $1, $2 }' $o | awk '{ while (length($1) < 8) $1 = "0" $1; print }')
  if [ "$n" = "$(cat $W/echo.txt)" ]; then
    echo "  ok    ($bits-bit) echo -e '\\x4@\\x41\\x4f\\x4g\\x4G': 04 40 41 4f 04 67 04 47, the digits end at a non-digit"
  else
    echo "  FAIL  ($bits-bit) echo -e's \\x: '$n', not '$(cat $W/echo.txt)'"; fail=1
  fi
  local d
  for d in "2024-01-01 00:00:00" "2038-01-19 03:14:08" "2040-01-01 00:00:00" "2100-01-01 00:00:00"; do
    if grep -aq "^sntp: $d UTC from -t" $o; then echo "  ok    ($bits-bit) sntp -t: $d"
    else echo "  FAIL  ($bits-bit) sntp -t: no $d ($(grep -a '^sntp' $o | head -5 | tr '\n' ' '))"; fail=1; fi
  done
  n=$(sed -n '/^== date/,$p' $o | grep -aE '^-?[0-9]+$' | head -1)
  if [ -n "$n" ] && [ "$n" -ge $want ] && [ "$n" -le $((want + 30)) ]; then
    echo "  ok    ($bits-bit) sntp -t -s sets the date: $n s, $(grep -a '^sntp: the date set' $o | head -1 | cut -d' ' -f6-7)"
  else
    echo "  FAIL  ($bits-bit) sntp -t -s, then date +%s: '${n:-nothing}', not $want ($(grep -a '^sntp: the date set' $o | head -1))"; fail=1
  fi
}

echo "  ---   Busybox's tail, echo's \\x, ftpd's timeout and ping's; sntp's dates"
if [ -f $IMAGES/c4ix32.c4r ] && [ -f $IMAGES/disk/c4ix-busybox.c4r ]; then run 32; else echo "  skip  32-bit (no $IMAGES/c4ix32.c4r or c4ix-busybox.c4r)"; fi
if [ -x ./c4pc-host64w ] && [ -f $D64/c4ix.c4r ] && [ -f $D64/c4ix-busybox.c4r ]; then run 64; else echo "  skip  64-bit (no c4pc-host64w or $D64 with busybox)"; fi
[ $fail = 0 ] || { echo "  (C4IX's sessions: $W/out32.txt, $W/out64.txt)"; exit 1; }
exit 0
