#!/bin/ash
# p6-run.sh -- plan-cepg P6, run by C4IX's ash as root on p6-disk.sh's disk (/cepg), in the browser
# (libjs) or in cli.js: PostgreSQL started from /cepg/pg (its data in RAM, /var/pg), the store's
# builds loaded by cedb, then ce-dbtest's quick list answered by cedb -1 -T from PostgreSQL and
# from the store, each request timed (its machine ms and cycles), alone and with 2 and 4 copies at
# once; PostgreSQL's answers must equal the store's (PING's aside), the store's must be the bytes
# p6-disk.sh found for them on its host and checked against the oracle there (ces1-ref.txt); then
# the code engine's page through httpd, and cedb on TCP.
# Only short lines come out, each starting P6, for whoever drives the machine (p6-cdp.mjs).
C=/cepg
B=$C/pg/bin
ulimit -s 4096
t() { date +%s; }
say() { echo "P6 $*"; }
say "begin $(t) cpus $(grep -c '^processor[[:space:]]*:' /proc/cpuinfo 2>/dev/null)"
# /cepg from the disk's one archive, into RAM (a lazy disk's directories need listings of their own)
if [ ! -d $C/pg/bin ]; then
  t0=$(t)
  (cd / && tar xf /cepg.tar)
  say "unpack rc=$? $(( $(t) - t0 )) s"
fi
adduser -D -H -s /bin/ash postgres 2>/dev/null
chmod 1777 /tmp
mkdir /var/pg /var/pglog 2>/dev/null
chown postgres /var/pg /var/pglog; chmod 700 /var/pg
P() { su -s /bin/ash -c "export PATH=$B:/usr/busybox/mmu/bin:/usr/busybox/bin:\$PATH; $*" postgres; }
# memory and tasks every 10 s, for the summary at the end
( while [ ! -e /tmp/p6.end ]; do free | head -2 | tail -1; ps | grep -c 'postgres'; sleep 10; done > /tmp/p6.samples 2>&1 ) &
t0=$(t)
P "initdb -D /var/pg -U postgres --no-locale -E UTF8 --no-sync --no-instructions -c shared_buffers=16MB -c max_connections=12" > /var/pglog/initdb.out 2>&1
say "initdb rc=$? $(( $(t) - t0 )) s"
t0=$(t)
P "pg_ctl -D /var/pg -l /var/pglog/pg.log -w -t 900 -o \"-c listen_addresses=127.0.0.1 -c unix_socket_directories=''\" start" > /dev/null 2>&1
n=0; while ! $B/pg_isready -h 127.0.0.1 > /dev/null 2>&1 && [ $n -lt 120 ]; do sleep 1; n=$((n + 1)); done
$B/pg_isready -h 127.0.0.1 > /dev/null 2>&1
say "start rc=$? $(( $(t) - t0 )) s"
P "psql -h 127.0.0.1 -U postgres -d postgres -X -q -c 'CREATE ROLE cedb LOGIN' -c \"CREATE DATABASE ce OWNER cedb ENCODING 'SQL_ASCII' TEMPLATE template0 LC_COLLATE 'C' LC_CTYPE 'C'\""
say "createdb rc=$?"
for b in 1 2 3; do
  t0=$(t)
  $C/cedb.c4r load $b -D $C/db > /tmp/load$b.out 2>&1
  say "load $b rc=$? $(( $(t) - t0 )) s"
done
P "psql -h 127.0.0.1 -U cedb -d ce -X -At -c \"select pg_database_size('ce')\"" | sed 's/^/P6 size /'
# per request kind, from -T's lines (VERB MS CYCLES): n, median, p95 and slowest of the ms, median cycles
summ() {
  awk '{ n[$1]++; ms[$1, n[$1]] = $2; cy[$1, n[$1]] = $3 }
    function srt(a, k, m,   i, j, t) { for (i = 2; i <= m; i++) { t = a[k, i]; j = i - 1; while (j >= 1 && a[k, j] + 0 > t + 0) { a[k, j + 1] = a[k, j]; j-- } a[k, j + 1] = t } }
    END { for (k in n) { m = n[k]; srt(ms, k, m); srt(cy, k, m); p = int(0.95 * m + 0.999); if (p < 1) p = 1
      printf "P6 kind %s %s n %d median %s p95 %s max %s cycles %s\n", be, k, m, ms[k, int((m + 1) / 2)], ms[k, p], ms[k, m], cy[k, int((m + 1) / 2)] } }' be=$1 $2 | sort
}
# PING's answers name their backend: the rest must be the same bytes
nob() { awk 'NR % 2 == 1 { h = $0; next } $0 !~ /"backend":/ { print h; print }' $1; }
for be in pg ces1; do
  if [ $be = pg ]; then o="-b pg"; else o="-D $C/db"; fi
  t0=$(t)
  $C/cedb.c4r -1 $o -T /tmp/t-$be.txt - < $C/req.txt > /tmp/ans-$be.txt 2> /tmp/serve-$be.err
  say "serve $be rc=$? $(( $(t) - t0 )) s $(awk 'END { print NR }' /tmp/t-$be.txt) requests"
  summ $be /tmp/t-$be.txt
done
nob /tmp/ans-pg.txt > /tmp/a-pg; nob /tmp/ans-ces1.txt > /tmp/a-ces1
cmp -s /tmp/a-pg /tmp/a-ces1 && say "check pg = ces1 ok" || say "check pg = ces1 DIFFER $(cmp /tmp/a-pg /tmp/a-ces1 2>&1 | head -1)"
if cmp -s /tmp/ans-ces1.txt $C/ces1-ref.txt; then say "check ces1 = the oracle-checked reference ok"
else
  say "check ces1 = reference DIFFER $(cmp /tmp/ans-ces1.txt $C/ces1-ref.txt 2>&1 | head -1)"
  # the first line that differs, both sides, and its request (each answer is a status line and a body)
  awk 'NR == FNR { a[FNR] = $0; next } a[FNR] != $0 { print FNR; print substr(a[FNR], 1, 160); print substr($0, 1, 160); exit }' \
    /tmp/ans-ces1.txt $C/ces1-ref.txt > /tmp/d1
  if [ -s /tmp/d1 ]; then
    l=$(head -1 /tmp/d1)
    say "differ line $l (request $(( (l + 1) / 2 )): $(sed -n "$(( (l + 1) / 2 ))p" $C/req.txt | cut -c1-80))"
    say "differ here: $(sed -n 2p /tmp/d1)"
    say "differ reference: $(sed -n 3p /tmp/d1)"
  fi
fi
# clients at once: N copies, each its own connection (its own PostgreSQL backend), each the whole list
for be in pg ces1; do
  if [ $be = pg ]; then o="-b pg"; else o="-D $C/db"; fi
  for n in 2 4; do
    # (their own pids waited for: a bare wait would wait for the sampler too, which runs to the end)
    t0=$(t); i=1; pids=""
    while [ $i -le $n ]; do $C/cedb.c4r -1 $o - < $C/req.txt > /tmp/cl-$be-$i.txt 2>&1 & pids="$pids $!"; i=$((i + 1)); done
    wait $pids
    bad=0; i=1
    while [ $i -le $n ]; do cmp -s /tmp/cl-$be-$i.txt /tmp/ans-$be.txt || bad=$((bad + 1)); i=$((i + 1)); done
    say "clients $be $n $(( $(t) - t0 )) s, $(( n * $(awk 'END { print NR }' $C/req.txt) )) requests, $bad not as alone"
  done
done
# the code engine's page through httpd, and cedb on TCP, in this machine
$C/cedb.c4r -f -p 7070 -b pg > /tmp/cedb-tcp.log 2>&1 &
cp=$!
httpd -q -p 8080 $C/www > /tmp/httpd.log 2>&1 &
hp=$!
n=0; r=""
while [ $n -lt 60 ]; do r=$(echo PING | nc -w 3 127.0.0.1 7070 2>/dev/null); case "$r" in *'"cedb"'*) break ;; esac; sleep 2; n=$((n + 1)); done
say "tcp ping $(echo "$r" | tail -1)"
# (C4IX's wc -c says "N bytes M lines": its first word)
say "page $(wget -q -O - http://127.0.0.1:8080/index.html 2>/dev/null | wc -c | awk '{ print $1 }') bytes of index.html, $(wget -q -O - http://127.0.0.1:8080/ce.js 2>/dev/null | wc -c | awk '{ print $1 }') of ce.js; files $(cat $C/www/index.html | wc -c | awk '{ print $1 }') and $(cat $C/www/ce.js | wc -c | awk '{ print $1 }')"
kill $cp $hp 2>/dev/null
touch /tmp/p6.end; sleep 1
awk 'NR % 2 == 1 { u = $4; if (mx == "" || u + 0 > mx) mx = u + 0; if (mn == "" || u + 0 < mn) mn = u + 0 } NR % 2 == 0 { if ($1 + 0 > pg) pg = $1 + 0 }
  END { printf "P6 memory used, K: least %d, most %d; postgres tasks at most %d\n", mn, mx, pg }' /tmp/p6.samples
P "pg_ctl -D /var/pg -w -t 600 -m fast stop" > /dev/null 2>&1
# stopped when its pid file is gone or its task is: until C4IX unlinks an open file
# (c4pc-openunlink), the postmaster's own unlink of postmaster.pid fails while pg_ctl reads it
pp=$(head -1 /var/pg/postmaster.pid 2>/dev/null)
n=0; while [ -e /var/pg/postmaster.pid ] && kill -0 $pp 2>/dev/null && [ $n -lt 60 ]; do sleep 1; n=$((n + 1)); done
if [ -e /var/pg/postmaster.pid ] && kill -0 $pp 2>/dev/null; then say "stop rc=1"; else say "stop rc=0"; fi
say "end $(t)"
