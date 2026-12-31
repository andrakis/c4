#!/bin/bash
# test-c4pc-or1kpg.sh -- PostgreSQL 17 in Linux on OpenRISC 1000, a guest of c4pc's
# hypervisor (plan-or1kpg O4). make or1k-pg's install (src/c4pc/or1k/pg) on the
# guest's own /home disk: an ext2 image made here (mke2fs -d) with /home/pg, an empty
# /home/pgdata and the guest's script (or1kpg-run.sh), on VM 0's disk (also made here,
# by mke2fs -d, as C4IX's test-postgres makes its disk), and a CD of the disc's
# /boot/or1k (make or1k-set). In QEMU/KVM, c4pc64.elf --hv: VM 0 makes l1, a 512 MB
# linux-openrisc1000, moves the image in as its /vm/l1/home.img, starts it, and
# runs the script there with vm send: initdb, the server on 127.0.0.1, psql,
# regression batch A (C4IX's test-postgres's 21 tests), pgbench -i and 20 s of
# TPC-B and of -S, a stop. Then home.img, read back from VM 0's disk, is clean
# (e2fsck) and holds the logs.
#   QEMU=path   qemu-system-x86_64 (default: on PATH, or ~/opt/pctools/bin)
#   PG_T=S      the guest's run, seconds at most (1500)
set -u
. src/c4pc/tests/skip.sh
W=.c4pc/or1kpg-t
fail=0
ok () { echo "  ok    $*"; }
bad () { echo "  FAIL  $*"; fail=1; }
Q=${QEMU:-$(command -v qemu-system-x86_64 || echo ~/opt/pctools/bin/qemu-system-x86_64)}
[ -x "$Q" ] && [ -w /dev/kvm ] || skip_all "PostgreSQL on OpenRISC in QEMU (no qemu-system-x86_64 with KVM)"
[ -f ~/opt/pctools/env.sh ] && . ~/opt/pctools/env.sh
for c in mke2fs debugfs e2fsck xorrisofs; do command -v $c > /dev/null || skip_all "PostgreSQL on OpenRISC (no $c)"; done
for f in .c4pc/or1kpg/root.stamp .c4pc/or1kset/boot/or1k/full.blob c4pc64.elf .c4pc/kernel/c4ix32.c4r .c4pc/disk.tar; do
  [ -f $f ] || { echo "  FAIL  no $f (make test-c4pc-or1kpg makes it)"; exit 1; }
done
P=.c4pc/or1kpg/root/opt/pgsql
echo "  ---   PostgreSQL on OpenRISC: $(cat .c4pc/or1kpg-opt.txt 2>/dev/null), $(basename "$(cat .c4pc/or1kpg/cache.txt)")"
rm -rf $W && mkdir -p $W/home/pg $W/home/or1kpg $W/home/pgdata $W/home/pglog $W/cd/boot $W/vm0
cp -a $P/. $W/home/pg/ || { bad "the install not copied"; exit 1; }
cp src/c4pc/tests/or1kpg-run.sh $W/home/or1kpg/run.sh
echo "test_setup boolean char name varchar text int2 int4 int8 oid float4 float8 bit numeric txid uuid enum money rangetypes pg_lsn regproc" > $W/home/or1kpg/tests.txt
chmod 700 $W/home/pgdata
# the guest's /home: 256 MB, ext2 (its kernel's only disk filesystem); the data and
# log folders its user's (1000: the sysroot's /etc/passwd), the rest readable
mke2fs -q -t ext2 -d $W/home -L home $W/vm0/home.img 256M || { bad "mke2fs -d"; exit 1; }
for d in /pgdata /pglog; do
  debugfs -w -R "sif $d uid 1000" $W/vm0/home.img > /dev/null 2>&1 && debugfs -w -R "sif $d gid 1000" $W/vm0/home.img > /dev/null 2>&1 ||
    { bad "debugfs: $d not given to uid 1000"; exit 1; }
done
e2fsck -fn $W/vm0/home.img > $W/fsck0.txt 2>&1 || { bad "e2fsck of the new image"; tail -4 $W/fsck0.txt; exit 1; }
t=$W/run
rm -f $t.*
# VM 0's disk: ext2 with 4 KB blocks (C4IX's), home.img in it at its root, its holes kept
mke2fs -q -t ext2 -b 4096 -d $W/vm0 $t.hd 1024M || { bad "mke2fs -d of VM 0's disk"; exit 1; }
rm -rf $W/vm0
cp -r .c4pc/or1kset/boot/or1k $W/cd/boot/
xorrisofs -quiet -R -V C4PC -o $W/cd.iso $W/cd 2> /dev/null || { bad "the CD was not made"; exit 1; }
rm -rf $W/cd
ok "/home image: $(du -sk $W/home | cut -f1) KB in a 256 MB ext2; VM 0's disk $(du -k $t.hd | cut -f1) KB of 1 GB"
timeout $(( ${PG_T:-1500} + 300 )) "$Q" -accel kvm -cpu host -smp 2 -m 2048 -machine pc,vmport=off -display none -no-reboot \
  -serial unix:$t.sock,server=on,wait=off \
  -drive file=$t.hd,format=raw,if=ide,index=0 -drive file=$W/cd.iso,media=cdrom,if=ide,index=2 \
  -kernel c4pc64.elf -append "--hv --mmu --no-store --gui 1024x768 -- --no-top" -initrd ".c4pc/kernel/c4ix32.c4r,.c4pc/disk.tar drive" 2> $t.err &
q=$!
sleep 1
t0=$(date +%s)
# (one qser.py for the whole run: QEMU drops COM1's bytes while no one is on the line)
QSER_T=${PG_T:-1500} python3 src/c4pc/tests/qser.py $t.sock $t.log "expect:c4ix-sh" "sleep:2" \
  "send:mkdir /vm\\n" "send:mount hd0 /vm\\n" "sleep:1" \
  "send:vm create l1 512 256 linux-openrisc1000\\n" "expect:vm up l1 starts it" \
  "cmd:rm /vm/l1/home.img" "cmd:mv /vm/home.img /vm/l1/home.img" "cmd:ls -l /vm/l1" "cmd:sync" \
  "send:vm up l1\\n" "expect:vm1 l1: home: /dev/vda on /home" "expect:vm1 l1: Note, you can exit" "sleep:1" \
  "send:vm send l1 sh /home/or1kpg/run.sh\\n" "expect:vm1 l1: PG done" "sleep:2" \
  "send:vm info l1\\n" "expect:disk /vm/l1/home.img" "send:vm stop l1\\n" "expect:vm1 l1 halted" "send:sync\\n" "sleep:3" \
  "send:exit\\n" > /dev/null 2>&1
st=$?
kill $q 2>/dev/null; wait $q 2>/dev/null
tr -d '\r' < $t.log > $t.txt
G=$t.txt
[ $st = 0 ] && ok "the run's every step, $(( $(date +%s) - t0 )) s from QEMU's start" || { bad "qser.py stopped (status $st)"; tail -12 $G | sed 's/^/        /'; }
grep -aq 'vm1 l1 started, Linux on OpenRISC 1000, 512 MB,' $G && ok "l1: Linux on OpenRISC 1000, 512 MB" || bad "l1: $(grep -a -m1 'vm1 l1 started' $G)"
grep -aq 'its /home on a disk of 256 MB' $G && ok "l1: its /home on a disk of 256 MB (the image made here)" || bad "l1: its disk ($(grep -a -m1 'vm1 l1 started' $G))"
grep -aq 'vm1 l1: home: making' $G && bad "l1: its /home was made anew (the image not taken)" || ok "l1: /dev/vda on /home, the image's ext2 as it was made"
for s in lo initdb start regress pgbench-init pgbench pgbench-S stop; do
  grep -aq "^vm1 l1: PG $s rc=0" $G && ok "$s" || bad "$s: $(grep -a "^vm1 l1: PG $s rc=" $G | head -1)"
done
grep -aq '^vm1 l1: PG psql: PostgreSQL 17\.[0-9]* on or1k-.*-linux-musl' $G && grep -aq '^vm1 l1: PG psql: 42$' $G &&
  ok "psql: $(grep -a '^vm1 l1: PG psql: PostgreSQL' $G | sed 's/^vm1 l1: PG psql: //; s/, compiled by.*//'); 6 * 7 is 42" ||
  bad "psql: $(grep -a '^vm1 l1: PG psql:' $G | head -2 | tr '\n' ' ')"
n=$(grep -a -c '^vm1 l1: PG regress: ok' $G); nb=$(grep -a -c '^vm1 l1: PG regress: not ok' $G)
[ "$n" -ge 21 ] && [ "$nb" = 0 ] && ok "regression batch A: $n ok, none not" ||
  { bad "regression batch A: $n ok, $nb not"; grep -a '^vm1 l1: PG regress: not ok' $G | head -5 | sed 's/^/        /'; }
for k in pgbench pgbench-S; do
  tps=$(grep -a "^vm1 l1: PG $k: tps" $G | sed 's/.*tps = \([0-9.]*\).*/\1/'); lat=$(grep -a "^vm1 l1: PG $k: latency" $G | sed 's/.*= \([0-9.]*\) ms.*/\1/')
  grep -aq "^vm1 l1: PG $k: number of failed transactions: 0 " $G && [ -n "$tps" ] && ok "$k, 1 client, 20 s: $tps tps, $lat ms, no failures" ||
    bad "$k: $(grep -a "^vm1 l1: PG $k:" $G | tr '\n' ' ')"
done
# the guest's steps by its clock ("PG time NAME SECONDS")
grep -a '^vm1 l1: PG time ' $G | awk '{ if (p) printf "%s %d s, ", $5, $6 - p; p = $6 } END { print "" }' | sed 's/, $//; s/^/  --    the guest'"'"'s times: /'
# home.img as the guest left it, from VM 0's disk: clean, its logs there
rm -f $W/home-after.img
debugfs -R "dump /l1/home.img $W/home-after.img" $t.hd > /dev/null 2>&1
if [ -s $W/home-after.img ]; then
  e2fsck -fn $W/home-after.img > $W/fsck1.txt 2>&1 && ok "e2fsck of home.img after the run: clean" || { bad "e2fsck of home.img after the run"; tail -5 $W/fsck1.txt | sed 's/^/        /'; }
  rm -rf $W/pglog && debugfs -R "rdump /pglog $W" $W/home-after.img > /dev/null 2>&1
  [ -s $W/pglog/regress.out ] && ok "its logs kept on /home ($W/pglog: $(ls $W/pglog | wc -l) files)" || bad "no logs in home.img's /pglog"
  rm -f $W/home-after.img
else
  bad "home.img not read back from VM 0's disk"
fi
[ $fail = 0 ] && rm -f $t.hd $W/cd.iso
exit $fail
